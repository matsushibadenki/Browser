import {
  MP4_EXCLUSION_BYTES, WEB_ORIGINS, displayName, mediaCandidate, mergeCandidates,
  passesMp4SizeRule, safeFilename, webUrl
} from "./media.js";
import { alertText, canRecordTab, elapsed, formatByteCount, formatBytes, localize, openRecorder, t, workerMessage } from "./ui.js";
import { responseFilename } from "./download-names.js";
import { readPlaylist } from "./hls.js";
import { selectMediaCandidates } from "./media-selection.js";

const SIZE_MINIMUMS = [
  0, 100_000, 250_000, 500_000, 750_000,
  1_000_000, 2_000_000, 5_000_000, 10_000_000, 20_000_000, 50_000_000,
  100_000_000, 200_000_000, 500_000_000, 750_000_000,
  1_000_000_000, 2_000_000_000, 5_000_000_000, 10_000_000_000, 20_000_000_000,
  50_000_000_000, 100_000_000_000
];
const METADATA_BATCH_SIZE = 4;

localize();
const query = selector => document.querySelector(selector);
const items = query("#items");
items.setAttribute("aria-label", t("mediaHeading"));
const site = query("#site");
const access = query("#site-access");
const refresh = query("#refresh");
const record = query("#record");
record.hidden = !canRecordTab;
const downloads = query("#downloads");
downloads.hidden = typeof chrome.runtime.getBrowserInfo === "function";
const notice = query("#notice");
const downloadStatus = query("#download-status");
const saveLocation = query("#save-location");
const sizeFilter = query("#size-filter");
const sizeLimit = query("#size-limit");
const sizeValue = query("#size-value");
const sizeReset = query("#size-reset");
const videoCount = query("#count");
const formatTabs = query("#format-tabs");
const formatPanel = query("#format-panel");
const selectionButton = query("#select-media");
const selectionCount = query("#selection-count");
sizeLimit.max = String(SIZE_MINIMUMS.length - 1);
sizeLimit.value = sizeLimit.min;
sizeLimit.title = t("sizeFilterHelp") + " " + t("mp4DisplayRule");
let tab;
let pageUrl;
let pageCandidates = [];
let candidates = [];
const fileMetadata = new Map();
let metadataScan;
let networkAllowed = false;
let scanAvailable = false;
let recordStatus = { state: "idle" };
let scanning = false;
let renderVersion = 0;
let activeFormat = "all";
let filterAuxiliaryMedia = true;
let saveAs = false;
let downloadId;
let downloadStatusVersion = 0;

function scanFrames() {
  const found = [];
  const add = (raw, options = {}) => {
    if (!raw) return;
    try {
      const url = new URL(raw, document.baseURI);
      if (url.protocol === "https:" || url.protocol === "http:") found.push({ url: url.href, ...options });
    } catch {
      // The page can contain incomplete or relative sources.
    }
  };
  for (const video of Array.from(document.querySelectorAll("video")).slice(0, 32)) {
    // Encrypted Media Extensions content is not offered as a file candidate.
    if (video.mediaKeys) continue;
    const current = video.currentSrc;
    add(current || video.getAttribute("src"), {
      video: true, playerSource: true, playingSource: Boolean(current && !video.paused && !video.ended),
      height: video.videoHeight
    });
    for (const source of Array.from(video.querySelectorAll("source[src]")).slice(0, 8)) {
      add(source.getAttribute("src"), { mime: source.type, video: true, playerSource: true });
    }
  }
  const mediaPattern = /\.(?:m3u8|mp4|webm|mov|mkv|ogv|m4v|avi|flv|mpeg|mpg|3gp)$/i;
  function addKnown(raw, options) {
    try {
      if (mediaPattern.test(new URL(raw, document.baseURI).pathname)) add(raw, options);
    } catch {
      // Ignore URL parse failures from the document.
    }
  }
  addKnown(location.href);
  for (const link of Array.from(document.querySelectorAll("a[href]")).slice(0, 1200)) {
    addKnown(link.href, { explicitDownload: link.hasAttribute("download") });
  }
  for (const { name } of performance.getEntriesByType("resource").slice(-800)) {
    try {
      if (/\.m3u8$/i.test(new URL(name).pathname)) add(name);
    } catch {
      // Resource timing can include non-HTTP entries.
    }
  }
  const priority = candidate => {
    if (candidate.video) return 3;
    if (/\.m3u8(?:[?#]|$)/i.test(candidate.url)) return 2;
    return candidate.explicitDownload ? 1 : 0;
  };
  return found.sort((a, b) => priority(b) - priority(a)).slice(0, 64);
}

function emptyState(title, detail = "") {
  query("#empty").hidden = false;
  query("#empty-title").textContent = t(title);
  query("#empty-detail").textContent = detail ? t(detail) : "";
  items.hidden = true;
  videoCount.hidden = true;
}

async function openHls(candidate, name) {
  const id = crypto.randomUUID();
  const key = "hls:" + id;
  await chrome.storage.session.set({
    [key]: { url: candidate.url, name, tabId: tab.id, pageUrl: pageUrl?.href, pageTitle: tab.title }
  });
  try {
    await chrome.tabs.create({ url: chrome.runtime.getURL("task.html#" + id) });
  } catch (error) {
    await chrome.storage.session.remove(key);
    throw error;
  }
}

function formatKey(candidate) {
  return candidate.kind === "hls" ? "hls" : candidate.ext || "unknown";
}

function formatLabel(key) {
  if (key === "all") return t("allFileTypes");
  if (key === "unknown") return t("unknownFormat");
  return key === "webm" ? "WebM" : key.toUpperCase();
}

function makeRow(candidate) {
  const name = displayName(candidate, tab.title);
  const row = document.createElement("li");
  row.className = "media-row";
  row.dataset.url = candidate.url;
  row.dataset.format = formatKey(candidate);
  const mark = document.createElement("span");
  mark.className = "media-mark" + (candidate.kind === "hls" ? " stream-mark" : "");
  mark.setAttribute("aria-hidden", "true");
  const glyph = document.createElement("i");
  glyph.className = candidate.kind === "hls" ? "glyph waves" : "glyph play";
  mark.append(glyph);

  const body = document.createElement("div");
  body.className = "media-copy";
  const title = document.createElement("div");
  title.className = "media-name";
  title.textContent = title.title = name;
  const info = document.createElement("div");
  info.className = "media-meta";
  const type = document.createElement("span");
  type.className = "file-type";
  const isHls = candidate.kind === "hls";
  type.classList.toggle("stream-type", isHls);
  type.textContent = formatLabel(row.dataset.format);
  const size = document.createElement("span");
  size.className = "media-size";
  const bytes = isHls ? undefined : candidate.bytes;
  if (bytes) {
    const formatted = formatBytes(bytes, 2);
    const exact = formatByteCount(bytes);
    size.textContent = candidate.ext === "mp4" && formatted === formatBytes(MP4_EXCLUSION_BYTES, 2)
      ? exact : formatted;
    size.title = exact;
    row.dataset.bytes = String(bytes);
  } else {
    size.classList.add("size-unknown");
    size.textContent = t("unknownSize");
    size.title = t(isHls ? "hlsSizeHelp" : "unknownSizeHelp");
  }
  const details = document.createElement("span");
  details.className = "meta-details";
  details.textContent = [candidate.height && candidate.height + "p",
    new URL(candidate.url).hostname].filter(Boolean).join(" · ");
  info.append(type, size, details);
  body.append(title, info);

  const action = document.createElement("button");
  action.className = "icon-button row-action";
  action.title = t(candidate.kind === "hls" ? "openHls" : "download");
  action.setAttribute("aria-label", action.title + " · " + name);
  const icon = document.createElement("i");
  icon.className = "glyph download";
  icon.setAttribute("aria-hidden", "true");
  action.append(icon);
  action.addEventListener("click", async () => {
    action.disabled = true;
    try {
      if (candidate.kind === "hls") {
        await openHls(candidate, name);
      } else {
        const result = await workerMessage("download-start", {
          tabId: tab.id, url: candidate.url, filename: safeFilename(name, candidate.ext), saveAs
        });
        if (result?.error || !Number.isInteger(result)) throw new Error("Download did not start");
        alertText(notice, "");
        await updateDownload();
      }
    } catch (error) {
      console.warn(error);
      alertText(notice, t("downloadError"), "error");
    } finally {
      action.disabled = false;
    }
  });
  row.append(mark, body, action);
  return row;
}

function applyFilters() {
  const minimum = SIZE_MINIMUMS[sizeLimit.valueAsNumber];
  const limited = minimum > 0;
  sizeValue.value = limited ? t("sizeLimitValue", formatBytes(minimum)) : t("sizeUnlimited");
  sizeLimit.setAttribute("aria-valuetext", sizeValue.value);
  sizeReset.hidden = !limited;
  let shown = 0;
  let inFormat = 0;
  for (const row of items.children) {
    const bytes = Number(row.dataset.bytes);
    const matchesFormat = activeFormat === "all" || row.dataset.format === activeFormat;
    if (matchesFormat) inFormat++;
    row.hidden = !matchesFormat || (limited && (!bytes || bytes < minimum));
    if (!row.hidden) shown++;
  }
  if (!items.children.length) return;
  if (!shown) emptyState("sizeFilterEmpty", "sizeFilterEmptyHint");
  else {
    query("#empty").hidden = true;
    items.hidden = false;
  }
  videoCount.textContent = limited ? shown + " / " + inFormat : String(shown);
  videoCount.title = t("sizeResultCount", [String(shown), String(inFormat)]);
  videoCount.hidden = false;
}

function updateTabSelection() {
  for (const button of formatTabs.children) {
    const active = button.dataset.format === activeFormat;
    button.setAttribute("aria-selected", String(active));
    button.tabIndex = active ? 0 : -1;
  }
  formatPanel.setAttribute("aria-labelledby", "format-tab-" + activeFormat);
}

function renderFormatTabs(eligible) {
  const formats = [...new Set(eligible.map(formatKey))].sort((a, b) => a.localeCompare(b));
  const keys = formats.length ? ["all", ...formats] : [];
  if (!keys.includes(activeFormat)) activeFormat = "all";
  const focused = formatTabs.contains(document.activeElement);
  const unchanged = keys.length === formatTabs.children.length &&
    keys.every((key, index) => key === formatTabs.children[index].dataset.format);
  if (!unchanged) {
    formatTabs.replaceChildren(...keys.map(key => {
      const button = document.createElement("button");
      button.className = "format-tab";
      button.id = "format-tab-" + key;
      button.dataset.format = key;
      button.setAttribute("role", "tab");
      button.setAttribute("aria-controls", formatPanel.id);
      button.textContent = formatLabel(key);
      return button;
    }));
  }
  formatTabs.hidden = !keys.length;
  if (!keys.length) {
    formatPanel.removeAttribute("role");
    formatPanel.removeAttribute("aria-labelledby");
    if (focused) refresh.focus();
    return;
  }
  formatPanel.setAttribute("role", "tabpanel");
  updateTabSelection();
  if (focused && !unchanged) query("#format-tab-" + activeFormat).focus();
}

function resolvedCandidate(candidate) {
  if (candidate.kind === "hls") return candidate;
  const metadata = fileMetadata.get(candidate.url);
  return {
    ...candidate,
    ext: candidate.mimeFormat || metadata?.mimeFormat || candidate.ext || metadata?.ext || "",
    bytes: candidate.bytes || metadata?.bytes,
    responseName: candidate.responseName || metadata?.responseName,
    resolvedUrl: metadata?.resolvedUrl
  };
}

function renderCandidates() {
  const resolved = candidates.map(resolvedCandidate);
  const eligible = resolved.filter(candidate =>
    (candidate.ext || fileMetadata.has(candidate.url)) && passesMp4SizeRule(candidate));
  const selection = selectMediaCandidates(eligible, metadataScan?.playlists || new Map());
  const visible = filterAuxiliaryMedia ? selection.selected : selection.ordered;
  selectionButton.hidden = !eligible.length;
  selectionButton.setAttribute("aria-pressed", String(filterAuxiliaryMedia));
  selectionButton.title = t("mediaSelectionHelp");
  selectionCount.textContent = String(selection.auxiliary.length);
  selectionCount.hidden = !filterAuxiliaryMedia || !selection.auxiliary.length;
  sizeFilter.hidden = !visible.length;
  renderFormatTabs(visible);
  if (!visible.length) {
    items.replaceChildren();
    if (eligible.length) emptyState("selectionEmpty", "selectionEmptyHint");
    else if (resolved.some(candidate => (!candidate.ext || !passesMp4SizeRule(candidate) && !candidate.bytes) &&
        !fileMetadata.has(candidate.url))) emptyState("checkingMediaSizes");
    else if (resolved.length) emptyState("noEligibleMedia", "mp4DisplayRule");
    else if (!pageUrl || !scanAvailable) emptyState("pageUnavailable", "pageUnavailableHint");
    else emptyState("noMedia", networkAllowed ? "tryPlaying" : "tryNetwork");
    return;
  }
  const focused = document.activeElement?.closest(".media-row")?.dataset.url;
  items.replaceChildren(...visible.map(makeRow));
  applyFilters();
  if (focused) [...items.children].find(row => row.dataset.url === focused && !row.hidden)?.querySelector("button").focus();
}

async function renderMedia() {
  const version = ++renderVersion;
  const observed = networkAllowed ? await workerMessage("observed", { tabId: tab.id }).catch(() => []) : [];
  if (version !== renderVersion) return;
  candidates = mergeCandidates(Array.isArray(observed) ? observed : [], pageCandidates)
    .sort((a, b) => Number(b.source === "page") - Number(a.source === "page"));
  renderCandidates();
  if (!scanning && metadataScan) analyzeCandidates(metadataScan);
}

async function probeMetadata(candidate, signal, method) {
  let response;
  try {
    response = await fetch(candidate.url, {
      method, credentials: "omit",
      headers: method === "GET" ? { Range: "bytes=0-0" } : undefined,
      signal: AbortSignal.any([signal, AbortSignal.timeout(3500)])
    });
    if (response.status !== 200 && !(method === "GET" && response.status === 206)) return;
    const mime = response.headers.get("content-type")?.split(";")[0].trim().toLowerCase();
    const responseName = responseFilename(response.headers.get("content-disposition"));
    const generic = !mime || mime === "application/octet-stream";
    if (!mime?.startsWith("video/") && !generic) return;
    const length = response.status === 206
      ? /^bytes 0-0\/(\d+)$/i.exec(response.headers.get("content-range") || "")?.[1]
      : response.headers.get("content-length");
    const encoding = response.headers.get("content-encoding");
    const bytes = !encoding || encoding.toLowerCase() === "identity" ? Number(length) : undefined;
    const result = mediaCandidate(candidate.url, {
      mime, bytes, video: Boolean(candidate.ext), responseName
    });
    return result?.kind === "file" ? { ...result, resolvedUrl: webUrl(response.url)?.href } : undefined;
  } catch {
    // Some servers decline HEAD or require authentication for metadata.
  } finally {
    await response?.body?.cancel().catch(() => {});
  }
}

async function fetchFileMetadata(candidate, signal) {
  const head = await probeMetadata(candidate, signal, "HEAD");
  const format = candidate.mimeFormat || head?.mimeFormat || candidate.ext;
  if (signal.aborted || (format && (format !== "mp4" || head?.bytes || candidate.bytes))) return head;
  // A one-byte range can supply the full length when HEAD has no usable length.
  const range = await probeMetadata(candidate, signal, "GET");
  if (!range) return head;
  return mergeCandidates(head ? [head] : [], [range])[0];
}

async function loadFileMetadata(scan) {
  const { signal } = scan.controller;
  if (scan.probing || signal.aborted) return;
  scan.probing = true;
  const urls = new Set(candidates.map(candidate => candidate.url));
  for (const url of fileMetadata.keys()) {
    if (!urls.has(url)) fileMetadata.delete(url);
  }
  try {
    while (!signal.aborted) {
      const batch = candidates.filter(candidate => candidate.kind === "file" && (!candidate.bytes || !candidate.ext) &&
        !scan.checked.has(candidate.url)).slice(0, METADATA_BATCH_SIZE);
      if (!batch.length) break;
      const result = await Promise.all(batch.map(candidate => fetchFileMetadata(candidate, signal)));
      if (signal.aborted) return;
      let changed = false;
      for (const [batchIndex, metadata] of result.entries()) {
        const { url } = batch[batchIndex];
        scan.checked.add(url);
        const previous = fileMetadata.get(url);
        if (!fileMetadata.has(url) || metadata?.bytes !== previous?.bytes || metadata?.ext !== previous?.ext ||
            metadata?.mimeFormat !== previous?.mimeFormat || metadata?.resolvedUrl !== previous?.resolvedUrl ||
            metadata?.responseName !== previous?.responseName) changed = true;
        fileMetadata.set(url, metadata || null);
      }
      if (changed) renderCandidates();
    }
  } finally {
    scan.probing = false;
  }
}

async function inspectPlaylists(scan) {
  const { signal } = scan.controller;
  if (scan.inspecting || signal.aborted || !filterAuxiliaryMedia) return;
  scan.inspecting = true;
  try {
    while (filterAuxiliaryMedia && !signal.aborted && candidates.length > 1) {
      const batch = candidates.filter(candidate => candidate.kind === "hls" && !scan.playlists.has(candidate.url))
        .slice(0, METADATA_BATCH_SIZE);
      if (!batch.length) break;
      const results = await Promise.all(batch.map(candidate =>
        readPlaylist(candidate.url, AbortSignal.any([signal, AbortSignal.timeout(4500)])).catch(() => null)));
      if (signal.aborted) return;
      for (const [index, playlist] of results.entries()) scan.playlists.set(batch[index].url, playlist);
      if (results.some(Boolean)) renderCandidates();
    }
  } finally {
    scan.inspecting = false;
  }
}

function analyzeCandidates(scan) {
  void loadFileMetadata(scan);
  void inspectPlaylists(scan);
}

async function scan() {
  if (!tab || scanning) return;
  scanning = true;
  refresh.disabled = true;
  metadataScan?.controller.abort();
  metadataScan = {
    controller: new AbortController(), checked: new Set(), probing: false,
    playlists: new Map(), inspecting: false
  };
  const currentScan = metadataScan;
  try {
    const current = await chrome.tabs.get(tab.id);
    if (current.url) tab = current;
    const nextPageUrl = webUrl(tab.url);
    if (nextPageUrl?.href !== pageUrl?.href) fileMetadata.clear();
    pageUrl = nextPageUrl;
    site.textContent = pageUrl?.hostname || t("browserPage");
    site.title = pageUrl?.hostname || "";
    scanAvailable = false;
    pageCandidates = [];
    if (pageUrl) {
      let frames;
      try {
        frames = await chrome.scripting.executeScript({ target: { tabId: tab.id, allFrames: true }, func: scanFrames });
      } catch {
        // Chrome can reject allFrames when an embedded frame belongs to another origin.
        frames = await chrome.scripting.executeScript({ target: { tabId: tab.id }, func: scanFrames });
      }
      scanAvailable = frames.length > 0;
      pageCandidates = mergeCandidates(frames.flatMap(frame => (frame.result || []).map(result =>
        mediaCandidate(result.url, { ...result, source: "page" })).filter(Boolean)));
    }
  } catch {
    // Restricted Chrome pages remain usable for opening the downloads manager.
  } finally {
    await renderMedia();
    scanning = false;
    refresh.disabled = false;
    renderRecording();
    analyzeCandidates(currentScan);
  }
}

function renderAccess() {
  access.setAttribute("aria-pressed", String(networkAllowed));
  access.title = t(networkAllowed ? "networkOn" : "networkOff");
  access.setAttribute("aria-label", t("networkControl"));
}

async function networkDetectionEnabled() {
  const settings = await chrome.storage.local.get("observeNetwork");
  return settings.observeNetwork === true && chrome.permissions.contains({ origins: WEB_ORIGINS });
}

function renderRecording() {
  const active = ["starting", "recording", "finalizing"].includes(recordStatus.state);
  let label = t(recordStatus.state === "idle" ? "recordTab" : "openRecording");
  if (recordStatus.state === "recording") label += " · " + elapsed(recordStatus.startedAt);
  record.disabled = !pageUrl && recordStatus.state === "idle";
  record.classList.toggle("active-recording", active);
  query("#record-action").textContent = label;
}

async function updateRecording() {
  try {
    const latest = await workerMessage("record-status");
    if (latest.state) recordStatus = latest;
  } catch {
    // The extension can reload while the popup is open.
  }
  renderRecording();
}

function showDownload(item) {
  if (!item) {
    alertText(downloadStatus, "");
    return;
  }
  const filename = item.filename?.split(/[\\/]/).pop() || new URL(item.url).hostname;
  if (item.state === "complete") {
    alertText(downloadStatus, t("downloadComplete", filename), "success");
  } else if (item.state === "interrupted") {
    const key = {
      USER_CANCELED: "downloadCanceled", FILE_NO_SPACE: "downloadNoSpace",
      FILE_ACCESS_DENIED: "downloadAccessDenied"
    }[item.error] || (item.error?.startsWith("NETWORK_") ? "downloadNetwork" : "downloadInterrupted");
    alertText(downloadStatus, t(key, filename), item.error === "USER_CANCELED" ? "" : "error");
  } else {
    alertText(downloadStatus, t(item.paused ? "downloadPaused" : "downloadInProgress", filename));
  }
}

async function updateDownload() {
  if (tab?.id === undefined) return;
  const version = ++downloadStatusVersion;
  try {
    const key = "download:" + tab.id;
    const id = (await chrome.storage.session.get(key))[key];
    if (version !== downloadStatusVersion) return;
    downloadId = id;
    const [item] = downloadId === undefined ? [] : await chrome.downloads.search({ id: downloadId });
    if (version === downloadStatusVersion) showDownload(item);
  } catch {
    // Chrome can reload the extension while the popup is open.
  }
}

record.disabled = true;
access.disabled = true;
record.addEventListener("click", async () => {
  record.disabled = true;
  try {
    if (recordStatus.state === "idle") {
      const result = await workerMessage("record-start", { tab: { id: tab.id, title: tab.title } });
      if (result.error) throw new Error(result.error);
      recordStatus = result;
    }
    await openRecorder();
  } catch (error) {
    console.warn(error);
    alertText(notice, t("recordError"), "error");
  } finally {
    renderRecording();
  }
});

downloads.addEventListener("click", () => {
  chrome.tabs.create({ url: "chrome://downloads/" }).catch(error => {
    console.warn(error);
    alertText(notice, t("genericError"), "error");
  });
});
saveLocation.addEventListener("click", async () => {
  saveLocation.disabled = true;
  try {
    await chrome.storage.local.set({ confirmSaveLocation: !saveAs });
    saveAs = !saveAs;
    saveLocation.setAttribute("aria-pressed", String(saveAs));
  } catch {
    alertText(notice, t("genericError"), "error");
  } finally {
    saveLocation.disabled = false;
  }
});
query("#hls-inspector").addEventListener("click", () => {
  chrome.tabs.create({ url: chrome.runtime.getURL("task.html#analyze") }).catch(() => {
    alertText(notice, t("genericError"), "error");
  });
});
refresh.addEventListener("click", scan);
selectionButton.addEventListener("click", () => {
  filterAuxiliaryMedia = !filterAuxiliaryMedia;
  chrome.storage.local.set({ filterAuxiliaryMedia }).catch(() => alertText(notice, t("genericError"), "error"));
  renderCandidates();
  if (metadataScan) void inspectPlaylists(metadataScan);
});
sizeLimit.addEventListener("input", applyFilters);
sizeReset.addEventListener("click", () => {
  sizeLimit.value = sizeLimit.min;
  sizeLimit.focus();
  applyFilters();
});
function activateFormat(button) {
  activeFormat = button.dataset.format;
  updateTabSelection();
  applyFilters();
}
formatTabs.addEventListener("click", event => {
  const button = event.target.closest('[role="tab"]');
  if (button) activateFormat(button);
});
formatTabs.addEventListener("keydown", event => {
  const buttons = Array.from(formatTabs.children);
  const index = buttons.indexOf(event.target);
  if (index < 0) return;
  const next = { ArrowLeft: (index + buttons.length - 1) % buttons.length,
    ArrowRight: (index + 1) % buttons.length, Home: 0, End: buttons.length - 1 }[event.key];
  if (next === undefined) return;
  event.preventDefault();
  activateFormat(buttons[next]);
  buttons[next].focus();
});
query("[data-tooltip=help]").addEventListener("click", () => {
  alertText(notice, notice.dataset.help === "true" && !notice.hidden ? "" : t(canRecordTab ? "help" : "browserHelp"));
  notice.dataset.help = String(!notice.hidden);
});
access.addEventListener("click", async () => {
  access.disabled = true;
  try {
    const wasAllowed = networkAllowed;
    if (networkAllowed) {
      await chrome.storage.local.remove("observeNetwork");
    } else if (await chrome.permissions.request({ origins: WEB_ORIGINS })) {
      await chrome.storage.local.set({ observeNetwork: true });
    }
    networkAllowed = await networkDetectionEnabled();
    renderAccess();
    await scan();
    if (!wasAllowed && networkAllowed) alertText(notice, t("networkEnabled"));
    if (wasAllowed && !networkAllowed) alertText(notice, "");
  } catch (error) {
    console.warn(error);
    alertText(notice, t("genericError"), "error");
  } finally {
    access.disabled = false;
  }
});
chrome.storage.onChanged.addListener((changes, area) => {
  if (area === "session" && networkAllowed && tab && changes["media:" + tab.id]) renderMedia();
  if (area === "session" && tab && changes["download:" + tab.id]) void updateDownload();
});
chrome.downloads.onChanged.addListener(change => {
  if (change.id === downloadId) void updateDownload();
});
chrome.downloads.onErased.addListener(id => {
  if (id === downloadId) void updateDownload();
});

[tab] = await chrome.tabs.query({ active: true, currentWindow: true });
const settings = await chrome.storage.local.get(["filterAuxiliaryMedia", "confirmSaveLocation"]);
filterAuxiliaryMedia = settings.filterAuxiliaryMedia !== false;
saveAs = settings.confirmSaveLocation === true;
saveLocation.setAttribute("aria-pressed", String(saveAs));
saveLocation.disabled = false;
void updateDownload();
networkAllowed = await networkDetectionEnabled();
renderAccess();
access.disabled = false;
if (tab?.id >= 0) await scan();
else emptyState("pageUnavailable", "pageUnavailableHint");
if (canRecordTab) {
  await updateRecording();
  setInterval(updateRecording, 1500);
}
