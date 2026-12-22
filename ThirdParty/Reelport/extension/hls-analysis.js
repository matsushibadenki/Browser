export function sourceEntries(playlist, measured = new Map()) {
  const resources = playlist.map ? [playlist.map, ...playlist.segments] : playlist.segments;
  const entries = resources.map(({ url, range }) => ({
    url, range, bytes: range ? range.end - range.start + 1 : measured.get(url)
  }));
  if (!playlist.audio) return entries;
  return [
    ...entries.map(entry => ({ ...entry, track: "video" })),
    ...sourceEntries(playlist.audio, measured).map(entry => ({ ...entry, track: "audio" }))
  ];
}

export function largestSources(entries) {
  const groups = new Map();
  for (const { url, bytes } of entries) {
    const source = groups.get(url) || { url, count: 0, bytes: 0 };
    source.count++;
    const total = source.bytes + bytes;
    source.bytes = Number.isSafeInteger(total) ? total : undefined;
    groups.set(url, source);
  }
  return [...groups.values()].sort((a, b) => (b.bytes ?? -1) - (a.bytes ?? -1));
}

export function playlistSize(playlist, bandwidth, entries = sourceEntries(playlist)) {
  if (entries.length && entries.every(entry => entry.bytes !== undefined)) {
    const bytes = entries.reduce((total, entry) => total + entry.bytes, 0);
    if (Number.isSafeInteger(bytes)) return { bytes, estimated: false };
  }
  const estimate = Math.round(playlist.duration * bandwidth / 8);
  if (Number.isSafeInteger(estimate) && estimate > 0) return { bytes: estimate, estimated: true };
  return null;
}

export async function inBatches(tasks, signal, run, progress = () => {}) {
  const results = [];
  const batchSize = 4;
  for (let offset = 0; offset < tasks.length; offset += batchSize) {
    signal.throwIfAborted();
    const next = await Promise.all(tasks.slice(offset, offset + batchSize).map((task, index) => run(task, offset + index)));
    results.push(...next);
    signal.throwIfAborted();
    progress(results.length, tasks.length);
  }
  return results;
}

export async function sourceLength(url, signal, credentialOrigins) {
  const authenticated = credentialOrigins?.has(new URL(url).origin);
  try {
    const response = await fetch(url, {
      method: "HEAD", credentials: authenticated ? "include" : "omit",
      redirect: authenticated ? "error" : "follow",
      signal: AbortSignal.any([signal, AbortSignal.timeout(5000)])
    });
    const type = response.headers.get("Content-Type") || "";
    const encoding = response.headers.get("Content-Encoding");
    const bytes = Number(response.headers.get("Content-Length"));
    if (response.status === 200 && !/^(text\/html|application\/json)\b/i.test(type) &&
        (!encoding || encoding.toLowerCase() === "identity") &&
        (!url.startsWith("https:") || response.url.startsWith("https:")) &&
        Number.isSafeInteger(bytes) && bytes > 0) return bytes;
  } catch {
    signal.throwIfAborted();
  }
}

export function sourceManifest(entries) {
  const split = entries.some(entry => entry.track);
  return ["url\trange\tbytes" + (split ? "\ttrack" : ""), ...entries.map(({ url, range, bytes, track }) => {
    const fields = [url, range ? "bytes=" + range.start + "-" + range.end : "", bytes ?? ""];
    if (split) fields.push(track);
    return fields.join("\t");
  })].join("\n") + "\n";
}
