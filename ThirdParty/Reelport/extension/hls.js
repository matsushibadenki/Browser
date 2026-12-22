import { webUrl } from "./media.js";
import { createMp4Writer } from "./hls-mp4.js";
import { writeRenditions } from "./hls-renditions.js";

const MAX_PLAYLIST = 2 * 1024 * 1024;
const MAX_SEGMENTS = 25000;
const MAX_RELOAD_ATTEMPTS = 3;

export class HlsHttpError extends Error {
  constructor(status, origin) {
    super("hlsHttpError");
    this.status = status;
    this.origin = origin;
  }

  get accessDenied() {
    return this.status === 401 || this.status === 403;
  }
}

function fail(code = "hlsUnsupported") {
  throw new Error(code);
}

function resolveUri(uri, base) {
  if (!base && !/^[a-z][\w+.-]*:/i.test(uri)) fail("hlsBaseRequired");
  const url = webUrl(uri, base);
  if (!url || (base && new URL(base).protocol === "https:" && url.protocol !== "https:")) fail("hlsInvalid");
  return url.href;
}

function attributes(line) {
  const result = {};
  const pattern = /([A-Z0-9-]+)=("[^"]*"|[^,]*)/g;
  for (const [, key, value] of line.matchAll(pattern)) result[key] = value.replace(/^"|"$/g, "");
  return result;
}

function resource(uri, base, rangeSpec, previous) {
  const url = resolveUri(uri, base);
  if (rangeSpec === undefined) return { url };
  const match = /^(\d+)(?:@(\d+))?$/.exec(rangeSpec);
  if (!match) fail("hlsInvalid");
  const length = Number(match[1]);
  const start = match[2] === undefined
    ? previous?.url === url && previous.range ? previous.range.end + 1 : NaN
    : Number(match[2]);
  const end = start + (length - 1);
  if (length < 1 || !Number.isSafeInteger(length) || !Number.isSafeInteger(start) || !Number.isSafeInteger(end)) {
    fail("hlsInvalid");
  }
  return { url, range: { start, end } };
}

function sameResource(first, second) {
  return first?.url === second?.url &&
    first?.range?.start === second?.range?.start && first?.range?.end === second?.range?.end;
}

export function parsePlaylist(text, base) {
  const lines = text.split(/\r?\n/).map(line => line.trim()).filter(Boolean);
  if (lines[0] !== "#EXTM3U") fail(lines[0]?.startsWith("<") ? "hlsHtmlResponse" : "hlsInvalid");
  if (lines.some(line => line.startsWith("#EXT-X-SESSION-KEY:") ||
      (line.startsWith("#EXT-X-KEY:") && attributes(line.slice(11)).METHOD !== "NONE"))) fail("hlsEncrypted");
  if (lines.some(line => /^#EXT-X-(?:DEFINE|GAP|SKIP|I-FRAMES-ONLY)(?::|$)/.test(line))) fail();

  if (lines.some(line => line.startsWith("#EXT-X-STREAM-INF:"))) {
    const audioGroups = new Map();
    for (const line of lines) {
      if (!line.startsWith("#EXT-X-MEDIA:")) continue;
      const { TYPE, "GROUP-ID": group, URI, NAME, LANGUAGE, DEFAULT, AUTOSELECT } = attributes(line.slice(13));
      if (TYPE !== "AUDIO" || !group || !NAME) continue;
      if (!audioGroups.has(group)) audioGroups.set(group, []);
      const tracks = audioGroups.get(group);
      if (tracks.length >= 64) fail();
      tracks.push({ name: NAME, language: LANGUAGE, url: URI ? resolveUri(URI, base) : null,
        default: DEFAULT === "YES", auto: AUTOSELECT === "YES" });
    }
    const variants = [];
    for (const [index, line] of lines.entries()) {
      if (!line.startsWith("#EXT-X-STREAM-INF:")) continue;
      const props = attributes(line.slice(18));
      const uri = lines[index + 1];
      if (!uri || uri.startsWith("#")) continue;
      if (props.AUDIO && !audioGroups.has(props.AUDIO)) continue;
      const height = Number(props.RESOLUTION?.split("x")[1]) || 0;
      const bandwidth = Number(props["AVERAGE-BANDWIDTH"] || props.BANDWIDTH) || 0;
      variants.push({ url: resolveUri(uri, base), height, bandwidth, audioTracks: audioGroups.get(props.AUDIO) || [] });
    }
    if (!variants.length) fail();
    return { variants: variants.sort((a, b) => b.height - a.height || b.bandwidth - a.bandwidth) };
  }

  const ended = lines.includes("#EXT-X-ENDLIST");
  const segments = [];
  let map = null;
  let range;
  let sequence = 0;
  let continuity = 0;
  let targetDuration = 0;
  let duration = 0;
  let nextSegment = false;
  for (const line of lines.slice(1)) {
    if (line === "#EXT-X-DISCONTINUITY") fail();
    if (line.startsWith("#EXT-X-MEDIA-SEQUENCE:")) {
      sequence = Number(line.slice(22));
      if (!Number.isSafeInteger(sequence) || sequence < 0 || segments.length) fail("hlsInvalid");
    } else if (line.startsWith("#EXT-X-DISCONTINUITY-SEQUENCE:")) {
      continuity = Number(line.slice("#EXT-X-DISCONTINUITY-SEQUENCE:".length));
      if (!Number.isSafeInteger(continuity) || continuity < 0 || segments.length) fail("hlsInvalid");
    } else if (line.startsWith("#EXT-X-TARGETDURATION:")) {
      targetDuration = Number(line.slice(22));
      if (!Number.isSafeInteger(targetDuration) || targetDuration < 1 || targetDuration > 86400) fail("hlsInvalid");
    } else if (line.startsWith("#EXT-X-MAP:")) {
      const { URI, BYTERANGE } = attributes(line.slice(11));
      if (!URI) fail("hlsInvalid");
      const initialization = resource(URI, base, BYTERANGE, map);
      if ((map && !sameResource(map, initialization)) || (!map && segments.length)) fail();
      map = initialization;
    } else if (line.startsWith("#EXTINF:")) {
      if (nextSegment) fail("hlsInvalid");
      const seconds = Number(line.slice(8).split(",")[0]);
      if (!Number.isFinite(seconds) || seconds < 0) fail("hlsInvalid");
      duration += seconds;
      nextSegment = true;
    } else if (line.startsWith("#EXT-X-BYTERANGE:")) {
      if (range !== undefined) fail("hlsInvalid");
      range = line.slice(17);
    } else if (!line.startsWith("#")) {
      if (!nextSegment) fail("hlsInvalid");
      segments.push(resource(line, base, range, segments.at(-1)));
      nextSegment = false;
      range = undefined;
    }
  }
  if (nextSegment || range !== undefined || (ended && !segments.length) ||
      (!ended && !targetDuration) || !Number.isSafeInteger(sequence + segments.length)) fail("hlsInvalid");
  if (segments.length > MAX_SEGMENTS) fail();
  return { segments, map, ext: map ? "mp4" : "ts", sequence, continuity, targetDuration, ended, duration };
}

export async function readLocalPlaylist(file, base) {
  if (file.size > MAX_PLAYLIST) fail("hlsInvalid");
  const parsed = parsePlaylist(await file.text(), base);
  if (parsed.variants || parsed.ended) return parsed;
  if (!parsed.segments.length) fail("hlsNoSegments");
  return { ...parsed, ended: true, snapshot: true };
}

async function responseFor({ url, range }, signal, credentialOrigins, timeout = 120_000) {
  const requestSignal = AbortSignal.any([signal, AbortSignal.timeout(timeout)]);
  const origin = new URL(url).origin;
  const request = (requestUrl, authenticated = false) => fetch(requestUrl, {
    signal: requestSignal,
    headers: range ? { Range: `bytes=${range.start}-${range.end}` } : undefined,
    credentials: authenticated ? "include" : "omit",
    redirect: authenticated ? "error" : "follow",
    cache: "no-store"
  });
  let response;
  try {
    if (credentialOrigins?.has(origin)) {
      try {
        response = await request(url, true);
      } catch {
        requestSignal.throwIfAborted();
        // Discover redirect destinations anonymously. Credentialed requests never follow redirects.
        response = await request(url);
      }
    } else {
      response = await request(url);
    }
    const destination = webUrl(response.url);
    if (!destination || (url.startsWith("https:") && destination.protocol !== "https:")) {
      await response.body?.cancel();
      fail("hlsNetwork");
    }
    if (response.redirected && credentialOrigins?.has(destination.origin)) {
      await response.body?.cancel();
      response = await request(destination.href, true);
    }
  } catch {
    signal.throwIfAborted();
    fail("hlsNetwork");
  }
  if (!response.ok) {
    await response.body?.cancel();
    throw new HlsHttpError(response.status, new URL(response.url).origin);
  }
  if (!response.body) {
    await response.body?.cancel();
    fail("hlsNetwork");
  }
  if (range) {
    const received = /^bytes (\d+)-(\d+)\/(?:\d+|\*)$/i.exec(response.headers.get("Content-Range") || "");
    const encoding = response.headers.get("Content-Encoding");
    if (response.status !== 206 || !received || Number(received[1]) !== range.start || Number(received[2]) !== range.end ||
        (encoding && encoding.toLowerCase() !== "identity")) {
      await response.body.cancel();
      fail("hlsRangeResponse");
    }
  } else if (response.status !== 200) {
    await response.body.cancel();
    fail("hlsNetwork");
  }
  return response;
}

export async function readPlaylist(url, signal, credentialOrigins) {
  const loadedAt = Date.now();
  const response = await responseFor({ url }, signal, credentialOrigins, 30_000);
  const reader = response.body.getReader();
  const decoder = new TextDecoder();
  let text = "";
  let bytes = 0;
  try {
    while (true) {
      const { value, done } = await reader.read();
      if (done) break;
      bytes += value.length;
      if (bytes > MAX_PLAYLIST) fail("hlsInvalid");
      text += decoder.decode(value, { stream: true });
    }
    return { ...parsePlaylist(text + decoder.decode(), response.url), url, resolvedUrl: response.url, loadedAt };
  } catch (error) {
    if (error.message === "hlsHtmlResponse") error.origin = new URL(url).origin;
    throw error;
  } finally {
    await reader.cancel().catch(() => {});
  }
}

export function preferredAudioTrack(variant, preferred) {
  const tracks = variant?.audioTracks || [];
  return tracks.find(track => preferred && track.name === preferred.name && track.language === preferred.language) ||
    tracks.find(track => track.default) || tracks.find(track => track.auto) || tracks[0];
}

export async function readVariant(variant, track, load, signal) {
  const video = await load(variant.url, signal);
  if (video.variants) fail();
  if (!track?.url) return video;
  const audio = await load(track.url, signal);
  if (audio.variants) fail();
  if (!video.ended || !audio.ended) fail("hlsSeparateAudioLive");
  if (video.continuity !== audio.continuity) fail("hlsSeparateAudioTiming");
  return { ...video, audio };
}

export function segmentCount(playlist) {
  return playlist.segments.length + (playlist.audio?.segments.length || 0);
}

function matchesContainer(bytes, ext, initialization) {
  if (ext === "ts") return bytes[0] === 0x47 && bytes[188] === 0x47;
  const tag = String.fromCharCode(...bytes.subarray(4, 8));
  return (initialization ? ["ftyp", "moov"] : ["moof", "styp", "sidx", "emsg", "prft"]).includes(tag);
}

async function writeSegment(segment, output, ext, initialization, signal, credentialOrigins) {
  const response = await responseFor(segment, signal, credentialOrigins);
  const reader = response.body.getReader();
  // Check the container before writing to catch HTML responses and unsupported audio-only streams.
  const sample = new Uint8Array(ext === "ts" ? 189 : 8);
  const initialChunks = [];
  const expected = segment.range ? segment.range.end - segment.range.start + 1 : Infinity;
  let sampled = 0;
  let transferred = 0;
  async function writeChunk(chunk) {
    signal.throwIfAborted();
    if (transferred + chunk.length > expected) fail("hlsNetwork");
    await output.write(chunk);
    transferred += chunk.length;
  }
  try {
    while (sampled < sample.length) {
      const { value, done } = await reader.read();
      if (done) fail("hlsInvalid");
      initialChunks.push(value);
      const read = Math.min(value.length, sample.length - sampled);
      sample.set(value.subarray(0, read), sampled);
      sampled += read;
    }
    if (!matchesContainer(sample, ext, initialization)) fail();
    for (const chunk of initialChunks) await writeChunk(chunk);
    while (true) {
      const { value, done } = await reader.read();
      if (done) break;
      await writeChunk(value);
    }
    if (Number.isFinite(expected) && transferred !== expected) fail("hlsNetwork");
    return transferred;
  } finally {
    await reader.cancel().catch(() => {});
  }
}

function wait(ms, signal) {
  signal.throwIfAborted();
  if (ms <= 0) return Promise.resolve();
  return new Promise((resolve, reject) => {
    const abort = () => {
      clearTimeout(timer);
      reject(signal.reason);
    };
    const timer = setTimeout(() => {
      signal.removeEventListener("abort", abort);
      resolve();
    }, ms);
    signal.addEventListener("abort", abort, { once: true });
  });
}

async function reloadPlaylist(previous, delay, signal, credentialOrigins) {
  await wait(previous.loadedAt + delay - Date.now(), signal);
  for (let attempt = 1; ; attempt++) {
    try {
      return await readPlaylist(previous.url, signal, credentialOrigins);
    } catch (error) {
      signal.throwIfAborted();
      const isNetworkError = error.message === "hlsNetwork" || error.name === "TypeError" || error.name === "TimeoutError" ||
        (error instanceof HlsHttpError && !error.accessDenied);
      if (!isNetworkError || attempt === MAX_RELOAD_ATTEMPTS) throw error;
      await wait(delay, signal);
    }
  }
}

export async function savePlaylist(playlist, handle, signal, progress, {
  stopSignal, format = playlist.audio ? "mp4" : playlist.ext, credentialOrigins
} = {}) {
  const writable = await handle.createWritable();
  const live = !playlist.ended;
  const reloadSignal = stopSignal ? AbortSignal.any([signal, stopSignal]) : signal;
  let bytes = 0;
  let saved = 0;
  let partial = false;
  let mp4Writer;
  try {
    if (playlist.audio) {
      if (format !== "mp4" || !playlist.ended || !playlist.audio.ended) fail("hlsSeparateAudioFormat");
      try {
        await writeRenditions(playlist, playlist.audio, writable, signal,
          (resource, output, ext, initialization) =>
            writeSegment(resource, output, ext, initialization, signal, credentialOrigins), progress);
      } catch (error) {
        if (["hlsUnsupported", "hlsMp4Unsupported"].includes(error.message)) fail("hlsSeparateAudioFormat");
        throw error;
      }
      signal.throwIfAborted();
      await writable.close();
      return { partial: false };
    }
    if (format === "mp4" && playlist.ext === "ts") mp4Writer = await createMp4Writer(writable, signal);
    try {
      // Refresh live windows after the save picker. Segments may have expired while it was open.
      let current = live ? await readPlaylist(playlist.url, reloadSignal, credentialOrigins) : playlist;
      let nextSequence = current.sequence;
      if (current.variants || current.ext !== playlist.ext) fail();
      if (current.map) bytes += await writeSegment(current.map, writable, current.ext, true, signal, credentialOrigins);
      const initialization = current.map;
      const continuity = current.continuity;
      while (!stopSignal?.aborted) {
        if (nextSequence < current.sequence) fail("hlsMissingSegment");
        const offset = nextSequence - current.sequence;
        for (const segment of current.segments.slice(offset)) {
          if (stopSignal?.aborted) break;
          const received = await writeSegment(segment, mp4Writer || writable, current.ext, false, signal, credentialOrigins);
          bytes += mp4Writer ? await mp4Writer.finishSegment() : received;
          nextSequence++;
          saved++;
          progress(saved, live ? null : current.segments.length, bytes);
        }
        if (current.ended || stopSignal?.aborted) break;
        const interval = Math.max(500, current.targetDuration * (offset < current.segments.length ? 1000 : 500));
        current = await reloadPlaylist(current, interval, reloadSignal, credentialOrigins);
        if (current.variants || current.ext !== playlist.ext || current.continuity !== continuity ||
            !sameResource(initialization, current.map)) fail();
      }
    } catch (error) {
      if (!(stopSignal?.aborted && !signal.aborted && error.name === "AbortError")) {
        if (!live || !saved || signal.aborted || error.message === "hlsBufferLimit") throw error;
        // Remove any incomplete segment. Only finished segments are included in the saved prefix.
        await writable.truncate(bytes);
        partial = true;
      }
    }
    signal.throwIfAborted();
    if (!saved) fail("hlsNoSegments");
    await writable.close();
    return { partial };
  } catch (error) {
    await writable.abort().catch(() => {});
    throw error;
  } finally {
    mp4Writer?.dispose();
  }
}
