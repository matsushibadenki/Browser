export const WEB_ORIGINS = ["http://*/*", "https://*/*"];
export const MAX_CANDIDATES = 32;
export const RECORDING_FILE = "reelport-recording.webm";
export const MP4_EXCLUSION_BYTES = 1_000_000;

export function passesMp4SizeRule(candidate) {
  if (candidate.kind !== "file" || candidate.ext !== "mp4") return true;
  if (candidate.bytes !== undefined) return candidate.bytes > MP4_EXCLUSION_BYTES;
  return Boolean(candidate.playerSource || candidate.explicitDownload);
}

export function limitMediaCandidates(candidates) {
  if (candidates.length <= MAX_CANDIDATES) return candidates;
  const prioritized = candidates.filter(candidate => !candidate.playerSource &&
    (candidate.kind === "hls" || candidate.explicitDownload));
  const playerSources = candidates.filter(candidate => candidate.playerSource);
  const kept = new Set([...prioritized, ...playerSources].slice(-MAX_CANDIDATES));
  for (let index = candidates.length - 1; index >= 0 && kept.size < MAX_CANDIDATES; index--) {
    kept.add(candidates[index]);
  }
  return candidates.filter(candidate => kept.has(candidate));
}

const videoTypes = {
  "video/mp4": "mp4", "video/webm": "webm", "video/ogg": "ogv",
  "video/quicktime": "mov", "video/x-matroska": "mkv", "video/x-msvideo": "avi",
  "video/x-flv": "flv", "video/mpeg": "mpeg", "video/3gpp": "3gp",
  "video/x-m4v": "m4v", "video/avi": "avi"
};
const videoExtensions = new Set([...Object.values(videoTypes), "mpg"]);
const hlsTypes = new Set([
  "application/vnd.apple.mpegurl", "application/x-mpegurl", "audio/mpegurl",
  "audio/x-mpegurl", "application/mpegurl"
]);

export function webUrl(raw, base) {
  try {
    const url = new URL(raw, base);
    if (!["http:", "https:"].includes(url.protocol) || url.username || url.password) return null;
    url.hash = "";
    return url;
  } catch {
    return null;
  }
}

export function filePart(url) {
  const tail = url.pathname.split("/").pop() || "";
  try {
    return decodeURIComponent(tail);
  } catch {
    return tail;
  }
}

export function mediaCandidate(raw, options = {}) {
  const url = webUrl(raw);
  if (!url || url.href.length > 4096) return null;
  const evidence = {
    playerSource: Boolean(options.playerSource),
    playingSource: Boolean(options.playingSource),
    explicitDownload: Boolean(options.explicitDownload)
  };
  const mime = options.mime?.split(";")[0].trim().toLowerCase();
  const file = filePart(url);
  const pathExt = file.match(/\.([a-z0-9]+)$/i)?.[1].toLowerCase();
  const nameExt = options.responseName?.match(/\.([a-z0-9]+)$/i)?.[1].toLowerCase();
  if (hlsTypes.has(mime) || pathExt === "m3u8" || nameExt === "m3u8" && !mime?.startsWith("video/")) {
    return { url: url.href, kind: "hls", ext: "m3u8", file, responseName: options.responseName,
      source: options.source, ...evidence };
  }
  if (["m4s", "cmfv", "cmfa", "ts", "m4a"].some(ext => ext === pathExt || ext === nameExt) ||
      ["video/mp2t", "application/mp2t", "video/mpegts"].includes(mime) || mime?.startsWith("audio/")) return null;

  const mimeFormat = Object.hasOwn(videoTypes, mime) ? videoTypes[mime] : undefined;
  const ext = mimeFormat || (videoExtensions.has(pathExt) ? pathExt
    : videoExtensions.has(nameExt) ? nameExt : options.video || mime?.startsWith("video/") ? "" : null);
  if (ext === null) return null;
  return {
    url: url.href, kind: "file", ext, mimeFormat, file, responseName: options.responseName, source: options.source,
    bytes: Number.isSafeInteger(options.bytes) && options.bytes > 0 ? options.bytes : undefined,
    height: options.height,
    ...evidence
  };
}

export function mergeCandidates(...lists) {
  const found = new Map();
  for (const candidate of lists.flat()) {
    const previous = found.get(candidate.url);
    if (previous && previous.kind !== candidate.kind && previous.kind === "hls") continue;
    const mimeFormat = candidate.kind === "file" ? candidate.mimeFormat || previous?.mimeFormat : undefined;
    found.set(candidate.url, {
      ...candidate,
      ext: candidate.kind === "hls" ? candidate.ext : mimeFormat || candidate.ext || previous?.ext || "",
      mimeFormat,
      file: candidate.file || previous?.file || "",
      responseName: candidate.responseName || previous?.responseName,
      height: candidate.height || previous?.height,
      bytes: candidate.bytes || previous?.bytes,
      playerSource: candidate.playerSource || previous?.playerSource,
      playingSource: candidate.playingSource || previous?.playingSource,
      explicitDownload: candidate.explicitDownload || previous?.explicitDownload,
      source: previous?.source === "page" ? "page" : candidate.source
    });
  }
  return limitMediaCandidates([...found.values()]);
}

export function safeFilename(value, extension) {
  let name = value.replace(/[<>:"/\\|?*\u0000-\u001f\u007f\u202a-\u202e\u2066-\u2069]/g, "_")
    .trim().replace(/^[. ]+|[. ]+$/g, "");
  if (extension) name = name.replace(new RegExp("\\." + extension + "$", "i"), "");
  if (/^(con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\.|$)/i.test(name)) name = "_" + name;
  name = Array.from(name).slice(0, 64).join("").replace(/[. ]+$/, "") || "video";
  return extension ? name + "." + extension : name;
}

export function displayName(candidate, pageTitle) {
  if (candidate.responseName) return candidate.responseName;
  return candidate.file || pageTitle || new URL(candidate.url).hostname;
}
