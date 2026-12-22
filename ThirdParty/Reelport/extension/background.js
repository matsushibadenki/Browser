import { WEB_ORIGINS, limitMediaCandidates, mediaCandidate, mergeCandidates, passesMp4SizeRule, webUrl } from "./media.js";
import { responseFilename } from "./download-names.js";

const SESSION = chrome.storage.session;
const RECORDER_URL = chrome.runtime.getURL("offscreen.html");
const pendingWrites = new Map();
const OBSERVED_TTL = 40 * 60 * 1000;
let observeNetwork = chrome.storage.local.get("observeNetwork").then(state => state.observeNetwork === true);

function trackTab(tabId, run) {
  const previous = pendingWrites.get(tabId) || Promise.resolve();
  const next = previous.catch(() => {}).then(run);
  pendingWrites.set(tabId, next);
  next.finally(() => {
    if (pendingWrites.get(tabId) === next) pendingWrites.delete(tabId);
  }).catch(console.error);
  return next;
}

function tabKey(tabId) {
  return "media:" + tabId;
}

async function startDownload({ tabId, url, filename, saveAs }) {
  const source = webUrl(url);
  if (!source || !Number.isInteger(tabId) || tabId < 0) throw new Error("Invalid download source");
  const id = await chrome.downloads.download({
    url: source.href, filename, saveAs: saveAs === true, conflictAction: "uniquify"
  });
  const key = "download:" + tabId;
  await trackTab(tabId, async () => {
    if (!await chrome.tabs.get(tabId).catch(() => null)) return;
    const previous = (await SESSION.get(key))[key];
    if (previous === undefined || id > previous) await SESSION.set({ [key]: id });
  });
  return id;
}

async function tabEntries(tabId) {
  const key = tabKey(tabId);
  const state = (await SESSION.get(key))[key] || { since: 0, entries: [] };
  state.entries = state.entries.filter(entry => Date.now() - entry.observedAt < OBSERVED_TTL);
  return state;
}

async function badge(tabId, count) {
  try {
    await chrome.action.setBadgeText({ tabId, text: count ? String(count) : "" });
  } catch {
    // The tab can close while a webRequest event is still being handled.
  }
}

async function clearObserved() {
  const keys = Object.keys(await SESSION.get(null)).filter(key => key.startsWith("media:"));
  await Promise.all(keys.map(key => {
    const tabId = Number(key.slice(6));
    return trackTab(tabId, async () => {
      await SESSION.remove(key);
      await badge(tabId, 0);
    });
  }));
}

chrome.action.setBadgeBackgroundColor({ color: "#5b51cc" }).catch(console.error);
chrome.storage.onChanged.addListener((changes, area) => {
  if (area !== "local" || !changes.observeNetwork) return;
  const enabled = changes.observeNetwork.newValue === true;
  observeNetwork = Promise.resolve(enabled);
  if (!enabled) clearObserved().catch(console.error);
});
chrome.permissions.onRemoved.addListener(change => {
  if (change.origins?.length) {
    observeNetwork = Promise.resolve(false);
    chrome.storage.local.remove("observeNetwork").catch(console.error);
    clearObserved().catch(console.error);
  }
});
chrome.tabs.onRemoved.addListener(tabId => {
  trackTab(tabId, () => SESSION.remove([tabKey(tabId), "download:" + tabId]));
});
chrome.tabs.onUpdated.addListener((tabId, change) => {
  if (change.status !== "loading" && !change.url) return;
  const since = Date.now();
  trackTab(tabId, async () => {
    if (!await observeNetwork) return;
    const state = await tabEntries(tabId);
    // A top-level video response may arrive just before the navigation commits.
    const entries = change.url
      ? state.entries.filter(entry => entry.mainFrame && entry.url === change.url)
      : [];
    await SESSION.set({ [tabKey(tabId)]: { since, entries } });
    await badge(tabId, entries.filter(passesMp4SizeRule).length);
  });
});

function observeVideoResponse(details) {
  if (details.tabId < 0 || details.method !== "GET" || ![200, 206].includes(details.statusCode)) return;
  const headers = Object.fromEntries((details.responseHeaders || []).map(header => [header.name.toLowerCase(), header.value]));
  const mime = headers["content-type"];
  if (mime && /^(?:text\/html|application\/(?:json|dash\+xml))/i.test(mime)) return;
  const encoding = headers["content-encoding"]?.toLowerCase();
  const length = details.statusCode === 206
    ? /^bytes \d+-\d+\/(\d+)$/i.exec(headers["content-range"] || "")?.[1]
    : headers["content-length"];
  const bytes = !encoding || encoding === "identity" ? Number(length) : undefined;
  const candidate = mediaCandidate(details.url, {
    mime, bytes, source: "network", responseName: responseFilename(headers["content-disposition"])
  });
  if (!candidate) return;
  const tabId = details.tabId;
  trackTab(tabId, async () => {
    if (!await observeNetwork) return;
    const state = await tabEntries(tabId);
    if (details.timeStamp < state.since) return;
    const prior = state.entries.find(entry => entry.url === candidate.url);
    const [entry] = mergeCandidates(prior ? [prior] : [], [candidate]);
    state.entries = limitMediaCandidates([
      ...state.entries.filter(item => item.url !== entry.url),
      { ...entry, observedAt: details.timeStamp, mainFrame: details.type === "main_frame" }
    ]);
    await SESSION.set({ [tabKey(tabId)]: state });
    await badge(tabId, state.entries.filter(passesMp4SizeRule).length);
  });
}

// Register synchronously so the response that wakes the worker is captured.
chrome.webRequest.onHeadersReceived.addListener(observeVideoResponse, { urls: WEB_ORIGINS }, ["responseHeaders"]);

function recorderContexts() {
  return chrome.runtime.getContexts({ contextTypes: ["OFFSCREEN_DOCUMENT"], documentUrls: [RECORDER_URL] });
}

let recorderStart;
async function startRecorder(tab) {
  if (recorderStart) return recorderStart;
  recorderStart = (async () => {
    if (!(await recorderContexts()).length) {
      await chrome.offscreen.createDocument({
        url: "offscreen.html", reasons: ["USER_MEDIA"],
        justification: "Record the selected browser tab to a local video file."
      });
    }
    const current = await chrome.runtime.sendMessage({ target: "recorder", type: "status" });
    if (current.state !== "idle") return current;
    if (tab.pageUrl) {
      const source = await chrome.tabs.get(tab.id);
      if (webUrl(source.pendingUrl || source.url)?.href !== tab.pageUrl) throw new Error("Recording source changed");
    }
    const streamId = await chrome.tabCapture.getMediaStreamId({ targetTabId: tab.id });
    return chrome.runtime.sendMessage({ target: "recorder", type: "start", streamId, title: tab.title, tabId: tab.id });
  })().finally(() => { recorderStart = null; });
  return recorderStart;
}

chrome.runtime.onMessage.addListener((message, sender, reply) => {
  if (message?.target !== "worker" || sender.id !== chrome.runtime.id ||
      !sender.url?.startsWith(chrome.runtime.getURL(""))) return;
  let result;
  if (message.type === "observed") {
    result = trackTab(message.tabId, async () => (await tabEntries(message.tabId)).entries);
  } else if (message.type === "download-start") {
    result = startDownload(message);
  } else if (message.type === "record-status") {
    result = !chrome.offscreen?.createDocument ? Promise.resolve({ state: "idle" }) : recorderContexts().then(contexts => contexts.length
      ? chrome.runtime.sendMessage({ target: "recorder", type: "status" })
      : { state: "idle" });
  } else if (message.type === "record-start") {
    result = chrome.tabCapture?.getMediaStreamId && chrome.offscreen?.createDocument
      ? startRecorder(message.tab) : Promise.resolve({ error: "recordError" });
  } else {
    return;
  }
  result.then(reply, error => {
    console.warn(error);
    const key = message.type.startsWith("record") ? "recordError"
      : message.type === "download-start" ? "downloadError" : "genericError";
    reply({ error: key });
  });
  return true;
});
