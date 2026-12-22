export const t = (key, args) => chrome.i18n.getMessage(key, args);
export const canRecordTab = Boolean(chrome.tabCapture?.getMediaStreamId && chrome.offscreen?.createDocument);

const locale = chrome.i18n.getUILanguage();

export function localize() {
  document.documentElement.lang = locale;
  for (const node of document.querySelectorAll("[data-i18n]")) node.textContent = t(node.dataset.i18n);
  for (const node of document.querySelectorAll("[data-tooltip]")) {
    const text = t(node.dataset.tooltip);
    node.setAttribute("title", text);
    node.setAttribute("aria-label", text);
  }
}

export function formatByteCount(bytes) {
  return new Intl.NumberFormat(locale).format(bytes) + " B";
}

export function formatBytes(bytes, precision = 1) {
  let unit = 0;
  const units = ["B", "KB", "MB", "GB", "TB"];
  while (bytes >= 1000 && unit < units.length - 1) {
    bytes /= 1000;
    unit++;
  }
  return new Intl.NumberFormat(locale, { maximumFractionDigits: unit ? precision : 0 }).format(bytes) + " " + units[unit];
}

export function alertText(node, text, tone = "") {
  node.textContent = text;
  node.hidden = !text;
  node.dataset.tone = tone;
}

export const workerMessage = (type, data = {}) => chrome.runtime.sendMessage({ target: "worker", type, ...data });
export const recorderMessage = type => chrome.runtime.sendMessage({ target: "recorder", type });

export async function openRecorder() {
  const url = chrome.runtime.getURL("task.html#recording");
  const existing = (await chrome.runtime.getContexts({ contextTypes: ["TAB"], documentUrls: [url] }))
    .find(context => context.tabId >= 0);
  if (existing) {
    await chrome.tabs.update(existing.tabId, { active: true });
    await chrome.windows.update(existing.windowId, { focused: true });
  } else {
    await chrome.tabs.create({ url, active: true });
  }
}
export const elapsed = startedAt => {
  const seconds = Math.max(0, Math.floor((Date.now() - startedAt) / 1000));
  const parts = [Math.floor(seconds / 60), seconds % 60];
  return parts.map(value => String(value).padStart(2, "0")).join(":");
};
