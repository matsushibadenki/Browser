import { createTsTransmuxer } from "./hls-mp4.js";

const MAX_PART_BYTES = 128 * 1024 * 1024;
const tag = (bytes, start = 0) => String.fromCharCode(...bytes.subarray(start, start + 4));
const view = bytes => new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);

function unsupported() {
  throw new Error("hlsSeparateAudioFormat");
}

function boxes(bytes) {
  const result = [];
  const data = view(bytes);
  for (let offset = 0; offset < bytes.length;) {
    if (bytes.length - offset < 8 || result.length === 4096) unsupported();
    const length = data.getUint32(offset);
    const header = length === 1 ? 16 : 8;
    if (bytes.length - offset < header) unsupported();
    const size = length === 1 ? Number(data.getBigUint64(offset + 8)) : length || bytes.length - offset;
    if (size < header || size > bytes.length - offset) unsupported();
    const end = offset + size;
    result.push({ type: tag(bytes, offset + 4), raw: bytes.subarray(offset, end), data: bytes.subarray(offset + header, end) });
    offset = end;
  }
  return result;
}

function required(entries, type, minLength = 0) {
  const found = entries.filter(entry => entry.type === type);
  if (found.length !== 1 || found[0].data.length < minLength) unsupported();
  return found[0];
}

function box(type, ...parts) {
  const bytes = new Uint8Array(parts.reduce((length, part) => length + part.length, 8));
  view(bytes).setUint32(0, bytes.length);
  bytes.set(new TextEncoder().encode(type), 4);
  let offset = 8;
  for (const part of parts) {
    bytes.set(part, offset);
    offset += part.length;
  }
  return bytes;
}

function versionedField(bytes) {
  const offset = bytes[0] === 1 ? 20 : 12;
  if (bytes[0] > 1 || bytes.length < offset + 4) unsupported();
  return offset;
}

function trackInitialization(bytes, handler, id) {
  const root = boxes(bytes.slice());
  const fileType = required(root, "ftyp", 8);
  const movie = boxes(required(root, "moov").data);
  const header = required(movie, "mvhd", 100);
  const track = required(movie, "trak");
  const children = boxes(track.data);
  const trackHeader = required(children, "tkhd", 20);
  const trackIdField = versionedField(trackHeader.data);
  const originalId = view(trackHeader.data).getUint32(trackIdField);
  const media = boxes(required(children, "mdia").data);
  const mediaHeader = required(media, "mdhd", 20);
  const scale = BigInt(view(mediaHeader.data).getUint32(versionedField(mediaHeader.data)));
  const movieScale = BigInt(view(header.data).getUint32(versionedField(header.data)));
  const mediaInfo = boxes(required(media, "minf").data);
  const references = boxes(required(mediaInfo, "dinf").data);
  const urls = boxes(required(references, "dref", 8).data.subarray(8));
  const sampleTable = boxes(required(mediaInfo, "stbl").data);
  const sampleEntries = boxes(required(sampleTable, "stsd", 8).data.subarray(8));
  const extendsTrack = required(boxes(required(movie, "mvex").data), "trex", 24);
  if (tag(required(media, "hdlr", 12).data, 8) !== handler || !scale || !movieScale || !originalId ||
      children.some(entry => entry.type === "tref") || view(extendsTrack.data).getUint32(4) !== originalId ||
      urls.length !== 1 || urls[0].type !== "url " || urls[0].data.length !== 4 || view(urls[0].data).getUint32(0) !== 1 ||
      !sampleEntries.length || sampleEntries.some(entry => entry.type === "encv" || entry.type === "enca")) unsupported();
  view(trackHeader.data).setUint32(trackIdField, id);
  view(extendsTrack.data).setUint32(4, id);
  return { fileType, header, track, extendsTrack, originalId, id, scale, movieScale, edit: children.find(entry => entry.type === "edts") };
}

function rescaleEdits(track, movieScale) {
  if (!track.edit || track.movieScale === movieScale) return;
  const edits = required(boxes(track.edit.data), "elst", 8).data;
  const data = view(edits);
  const entries = data.getUint32(4);
  const width = edits[0] === 1 ? 20 : 12;
  if (edits[0] > 1 || edits.length !== 8 + entries * width) unsupported();
  for (let offset = 8; offset < edits.length; offset += width) {
    if (width === 20) data.setBigUint64(offset, data.getBigUint64(offset) * movieScale / track.movieScale);
    else {
      const duration = BigInt(data.getUint32(offset)) * movieScale / track.movieScale;
      if (duration > 0xffffffffn) unsupported();
      data.setUint32(offset, Number(duration));
    }
  }
}

function fragmentParts(bytes, track) {
  const entries = boxes(bytes);
  const fragments = [];
  for (let index = 0; index < entries.length; index++) {
    const entry = entries[index];
    if (["styp", "sidx", "emsg", "prft", "free", "mfra"].includes(entry.type)) continue;
    const media = entries[++index];
    if (entry.type !== "moof" || media?.type !== "mdat" || !media.data.length ||
        view(entry.raw).getUint32(0) === 0 || view(media.raw).getUint32(0) === 0) unsupported();
    const movie = boxes(entry.data);
    const sequence = view(required(movie, "mfhd", 8).data);
    const children = boxes(required(movie, "traf").data);
    const header = view(required(children, "tfhd", 8).data);
    const decode = view(required(children, "tfdt", 8).data);
    const run = children.find(field => field.type === "trun");
    if (header.getUint32(4) !== track.originalId || header.getUint32(0) & 1 ||
        children.some(field => ["senc", "saiz", "saio"].includes(field.type)) ||
        !run || run.data.length < 12 || !(view(run.data).getUint32(0) & 1)) unsupported();
    const offset = view(run.data).getInt32(8);
    // Moving an adjacent moof/mdat pair preserves the data offsets measured from the moof.
    const firstByte = entry.raw.length + media.raw.length - media.data.length;
    if (offset < firstByte || offset >= entry.raw.length + media.raw.length) unsupported();
    const version = decode.getUint8(0);
    if (version > 1 || (version === 1 && decode.byteLength < 12)) unsupported();
    const time = version === 1 ? decode.getBigUint64(4) : BigInt(decode.getUint32(4));
    if (track.previous !== undefined && time <= track.previous) throw new Error("hlsSeparateAudioTiming");
    track.previous = time;
    header.setUint32(4, track.id);
    fragments.push({ time, scale: track.scale, sequence, decode, version, bytes: [entry.raw, media.raw] });
  }
  if (!fragments.length) unsupported();
  return fragments;
}

async function readPart(resource, read, initialization) {
  const chunks = [];
  let length = 0;
  await read(resource, {
    write(chunk) {
      length += chunk.length;
      if (length > MAX_PART_BYTES) throw new Error("hlsMp4SegmentTooLarge");
      chunks.push(chunk);
    }
  }, initialization);
  const bytes = new Uint8Array(length);
  let offset = 0;
  for (const chunk of chunks) {
    bytes.set(chunk, offset);
    offset += chunk.length;
  }
  return bytes;
}

async function* trackSegments(playlist, read, signal, type, id) {
  const transport = playlist.map ? null : await createTsTransmuxer(signal, type);
  const handler = type === "video" ? "vide" : "soun";
  try {
    let init = playlist.map ? await readPart(playlist.map, read, true) : null;
    let track = init ? trackInitialization(init, handler, id) : null;
    for (const resource of playlist.segments) {
      let data;
      if (transport) {
        await read(resource, transport, false);
        const { initSegment, data: fragment } = transport.finishSegment();
        if (!init) {
          init = initSegment;
          track = trackInitialization(init, handler, id);
        } else if (init.length !== initSegment.length || !init.every((byte, index) => byte === initSegment[index])) {
          unsupported();
        }
        data = fragment;
      } else data = await readPart(resource, read, false);
      yield { track, fragments: fragmentParts(data, track) };
    }
  } finally {
    transport?.dispose();
  }
}

function before(first, second) {
  return first.time * second.scale <= second.time * first.scale;
}

async function initialize(picture, sound, tolerance, write) {
  const { time: videoTime, scale: videoScale } = picture.fragments[0];
  const { time: audioTime, scale: audioScale } = sound.fragments[0];
  const gap = videoTime * audioScale - audioTime * videoScale;
  if ((gap < 0n ? -gap : gap) > videoScale * audioScale * tolerance) throw new Error("hlsSeparateAudioTiming");

  const { header, movieScale, fileType } = picture.track;
  rescaleEdits(sound.track, movieScale);
  view(header.data).setUint32(header.data.length - 4, 3);
  await write(fileType.raw);
  await write(box("moov", header.raw, picture.track.track.raw, sound.track.track.raw,
    box("mvex", picture.track.extendsTrack.raw, sound.track.extendsTrack.raw)));
  // Edit lists already anchor the media clocks. Otherwise shift both clocks by the same time.
  if (picture.track.edit || sound.track.edit) return null;
  return gap <= 0n ? { time: videoTime, scale: videoScale } : { time: audioTime, scale: audioScale };
}

export async function writeRenditions(video, audio, output, signal, read, progress) {
  const playlists = [video, audio];
  const streams = playlists.map((playlist, index) => trackSegments(playlist,
    (resource, writer, initialization) => read(resource, writer, playlist.ext, initialization),
    signal, index === 0 ? "video" : "audio", index + 1));
  let bytes = 0;
  const write = async data => {
    signal.throwIfAborted();
    await output.write(data);
    bytes += data.length;
  };
  try {
    const upcoming = [await streams[0].next(), await streams[1].next()];
    if (upcoming.some(entry => entry.done)) unsupported();
    const tolerance = BigInt(Math.max(video.targetDuration, audio.targetDuration, 2));
    const origin = await initialize(upcoming[0].value, upcoming[1].value, tolerance, write);
    const offsets = [0, 0];
    const total = video.segments.length + audio.segments.length;
    let sequence = 1;
    let saved = 0;
    while (!upcoming.every(entry => entry.done)) {
      const [first, second] = upcoming.map((entry, index) => entry.value?.fragments[offsets[index]]);
      // Audio and video playlists can use different segment boundaries and sequence numbers.
      const index = !second || first && before(first, second) ? 0 : 1;
      const fragment = index === 0 ? first : second;
      fragment.sequence.setUint32(4, sequence++);
      if (origin) {
        const time = fragment.time - origin.time * fragment.scale / origin.scale;
        if (fragment.version === 1) fragment.decode.setBigUint64(4, time);
        else fragment.decode.setUint32(4, Number(time));
      }
      for (const data of fragment.bytes) await write(data);
      if (++offsets[index] === upcoming[index].value.fragments.length) {
        progress(++saved, total, bytes);
        upcoming[index] = await streams[index].next();
        offsets[index] = 0;
      }
    }
  } finally {
    await Promise.all(streams.map(stream => stream.return()));
  }
}
