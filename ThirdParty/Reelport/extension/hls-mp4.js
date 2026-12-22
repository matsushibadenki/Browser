const MAX_SEGMENT_BYTES = 128 * 1024 * 1024;
const H264 = 0x1b;
const ADTS_AAC = 0x0f;
const TIMED_METADATA = 0x15;

function incompatible() {
  throw new Error("hlsMp4Unsupported");
}

function tableSection(packet) {
  if (!(packet[1] & 0x40) || !(packet[3] & 0x10)) return null;
  const payload = packet[3] & 0x20 ? 5 + packet[4] : 4;
  const start = payload + 1 + packet[payload];
  if (start + 3 > packet.length) incompatible();
  const end = start + 3 + ((packet[start + 1] & 0x0f) << 8 | packet[start + 2]);
  // mux.js requires the program tables to fit in a single transport packet.
  if (end > packet.length || end < start + 12) incompatible();
  return packet.subarray(start, end - 4);
}

function singleProgramPid(table) {
  const programs = [];
  for (let offset = 8; offset + 4 <= table.length; offset += 4) {
    const program = (table[offset] << 8) | table[offset + 1];
    if (program) programs.push(((table[offset + 2] & 0x1f) << 8) | table[offset + 3]);
  }
  if (programs.length !== 1) incompatible();
  return programs[0];
}

function programTracks(table, type) {
  let offset = 12 + ((table[10] & 0x0f) << 8 | table[11]);
  const tracks = new Map();
  while (offset + 5 <= table.length) {
    const type = table[offset];
    const pid = ((table[offset + 1] & 0x1f) << 8) | table[offset + 2];
    offset += 5 + ((table[offset + 3] & 0x0f) << 8 | table[offset + 4]);
    if (type === TIMED_METADATA) continue;
    // Reject unsupported or multiple A/V tracks before the transmuxer can drop them.
    if (![H264, ADTS_AAC].includes(type) || tracks.has(type)) incompatible();
    tracks.set(type, pid);
  }
  if (offset !== table.length || !tracks.has(type === "audio" ? ADTS_AAC : H264)) incompatible();
  return { video: tracks.get(H264), audio: tracks.get(ADTS_AAC) };
}

function fragmentDecodeTimes(probe, data, timescales) {
  return probe.findBox(data, ["moof", "traf"]).map(traf => {
    const [header] = probe.findBox(traf, ["tfhd"]);
    const [decodeTime] = probe.findBox(traf, ["tfdt"]);
    if (!header || header.length < 8 || decodeTime?.length !== 12 || decodeTime[0] !== 1) incompatible();
    const track = new DataView(header.buffer, header.byteOffset, header.byteLength).getUint32(4);
    if (!timescales[track]) incompatible();
    const field = new DataView(decodeTime.buffer, decodeTime.byteOffset, decodeTime.byteLength);
    return { field, time: field.getBigUint64(4), scale: BigInt(timescales[track]) };
  });
}

export async function createTsTransmuxer(signal, type = "muxed") {
  try {
    await import("./vendor/mux-7.1.1.min.js");
  } catch (error) {
    throw new Error("hlsMp4Failed", { cause: error });
  }
  signal.throwIfAborted();
  const { mp4, mp2t } = globalThis.muxjs;
  const packets = new mp2t.TransportPacketStream();
  // Preserve early audio samples as well as the original relative A/V timing.
  const transmuxer = new mp4.Transmuxer({ keepOriginalTimestamps: true, remux: type === "muxed" });
  let programPid;
  let tracks;
  let inputBytes = 0;
  let fragments = [];

  packets.on("data", packet => {
    const pid = ((packet[1] & 0x1f) << 8) | packet[2];
    if (pid !== 0 && pid !== programPid) return;
    const table = tableSection(packet);
    if (!table || !(table[5] & 1)) return;
    if (pid === 0 && table[0] === 0) {
      const next = singleProgramPid(table);
      if (programPid !== undefined && programPid !== next) incompatible();
      programPid = next;
    } else if (pid === programPid && table[0] === 2) {
      const next = programTracks(table, type);
      if (tracks && (tracks.video !== next.video || tracks.audio !== next.audio)) incompatible();
      tracks = next;
    }
  });
  transmuxer.on("data", segment => fragments.push(segment));

  return {
    write(chunk) {
      signal.throwIfAborted();
      inputBytes += chunk.length;
      if (inputBytes > MAX_SEGMENT_BYTES) throw new Error("hlsMp4SegmentTooLarge");
      packets.push(chunk);
      transmuxer.push(chunk);
    },
    finishSegment() {
      signal.throwIfAborted();
      packets.flush();
      if (!tracks) incompatible();
      transmuxer.flush();
      const expected = type === "muxed" ? (tracks.audio === undefined ? "video" : "combined") : type;
      const selected = fragments.filter(segment => segment.type === expected);
      fragments = [];
      inputBytes = 0;
      if (selected.length !== 1 || !selected[0].data.length) incompatible();
      return selected[0];
    },
    dispose() {
      packets.dispose();
      transmuxer.dispose();
    }
  };
}

export async function createMp4Writer(output, signal) {
  const transport = await createTsTransmuxer(signal);
  const { probe } = globalThis.muxjs.mp4;
  let initialization;
  let timescales;
  let origin;
  let fragmentNumber = 1;
  return {
    write: transport.write,
    async finishSegment() {
      const { initSegment, data } = transport.finishSegment();
      let bytes = 0;
      if (initialization) {
        if (initialization.length !== initSegment.length ||
            !initialization.every((value, index) => value === initSegment[index])) incompatible();
      } else {
        signal.throwIfAborted();
        await output.write(initSegment);
        initialization = initSegment;
        timescales = probe.timescale(initSegment);
        if (!timescales) incompatible();
        bytes += initSegment.length;
      }
      const timestamps = fragmentDecodeTimes(probe, data, timescales);
      if (!timestamps.length) incompatible();
      if (!origin) origin = timestamps.reduce((earliest, current) =>
        current.time * earliest.scale < earliest.time * current.scale ? current : earliest);
      for (const { field, time, scale } of timestamps) {
        const offset = origin.time * scale / origin.scale;
        if (time < offset) incompatible();
        field.setBigUint64(4, time - offset);
      }
      for (const mfhd of probe.findBox(data, ["moof", "mfhd"])) {
        new DataView(mfhd.buffer, mfhd.byteOffset, mfhd.byteLength).setUint32(4, fragmentNumber++);
      }
      signal.throwIfAborted();
      await output.write(data);
      return bytes + data.length;
    },
    dispose: transport.dispose
  };
}
