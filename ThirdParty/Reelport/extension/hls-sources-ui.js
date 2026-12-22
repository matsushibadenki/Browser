import { filePart, safeFilename } from "./media.js";
import { inBatches, largestSources, playlistSize, sourceEntries, sourceLength, sourceManifest } from "./hls-analysis.js";
import { fileOutput } from "./file-output.js";
import { alertText, formatBytes, t } from "./ui.js";

const PAGE_SIZE = 12;

export function sizeLabel(size) {
  if (!size) return t("unknownSize");
  const bytes = formatBytes(size.bytes, 2);
  return size.estimated ? t("hlsEstimate", bytes) : bytes;
}

export function createSourcePanel(panel, credentialOrigins) {
  const query = selector => panel.querySelector(selector);
  const measure = query("#measure-sources");
  const exportButton = query("#export-sources");
  const more = query("#more-sources");
  const note = query("#source-note");
  const list = query("#source-list");
  let selected;
  let entries = [];
  let visibleRows;
  let measuring;
  const measurements = new Map();

  function sourceRow({ url, bytes, count }) {
    const row = document.createElement("li");
    row.className = "source-row";
    const name = document.createElement("span");
    name.className = "source-name";
    name.title = url;
    const parsed = new URL(url);
    name.textContent = filePart(parsed) || parsed.hostname;
    const size = document.createElement("span");
    size.className = "source-size";
    size.textContent = sizeLabel(bytes === undefined ? null : { bytes });
    if (count > 1) size.textContent += " · ×" + count;
    const copy = document.createElement("button");
    copy.className = "icon-button";
    copy.title = t("hlsCopySource");
    copy.setAttribute("aria-label", copy.title + " · " + name.textContent);
    const icon = document.createElement("i");
    icon.className = "glyph copy-icon";
    icon.setAttribute("aria-hidden", "true");
    copy.append(icon);
    copy.addEventListener("click", async () => {
      try {
        await navigator.clipboard.writeText(url);
        alertText(note, t("hlsSourceCopied"), "success");
      } catch {
        alertText(note, t("genericError"), "error");
      }
    });
    row.append(name, size, copy);
    return row;
  }

  function render() {
    if (!selected) return;
    entries = sourceEntries(selected.playlist, measurements);
    const sources = largestSources(entries);
    const { playlist, bandwidth } = selected;
    const size = playlistSize(playlist, playlist.ended && !playlist.snapshot ? bandwidth : 0, entries);
    query("#source-total").textContent = size
      ? t("hlsSourceTotal", sizeLabel(size))
      : t("hlsSourceCount", String(sources.length));
    list.replaceChildren(...sources.slice(0, visibleRows).map(sourceRow));
    more.hidden = visibleRows >= sources.length;
    measure.hidden = !entries.some(row => row.bytes === undefined);
    exportButton.disabled = !entries.length;
    if (playlist.ended && !playlist.snapshot && size) selected.onSize(size);
  }

  function set(playlist, name, bandwidth, onSize) {
    measuring?.abort();
    measuring = null;
    selected = playlist ? { playlist, name, bandwidth, onSize } : null;
    entries = [];
    visibleRows = PAGE_SIZE;
    panel.hidden = !selected;
    measure.textContent = t("hlsMeasure");
    alertText(note, "");
    if (selected) render();
    else list.replaceChildren();
  }

  more.addEventListener("click", () => {
    visibleRows += PAGE_SIZE;
    render();
  });
  measure.addEventListener("click", async () => {
    if (measuring) {
      measuring.abort();
      return;
    }
    const pending = new AbortController();
    measuring = pending;
    measure.textContent = t("cancel");
    const urls = [...new Set(entries.filter(row => row.bytes === undefined).map(row => row.url))];
    try {
      const results = await inBatches(urls, pending.signal, url => sourceLength(url, pending.signal, credentialOrigins), (done, total) => {
        alertText(note, t("hlsAnalyzingSizes", [String(done), String(total)]));
      });
      urls.forEach((url, index) => {
        if (results[index] !== undefined) measurements.set(url, results[index]);
      });
      render();
      alertText(note, entries.some(row => row.bytes === undefined) ? t("hlsSomeUnknown") : "");
    } catch (error) {
      if (measuring === pending) alertText(note, pending.signal.aborted ? "" : t("hlsNetwork"));
    } finally {
      if (measuring === pending) {
        measuring = null;
        measure.textContent = t("hlsMeasure");
      }
    }
  });
  exportButton.addEventListener("click", async () => {
    if (!selected || !entries.length) return;
    const content = sourceManifest(entries);
    try {
      const filename = safeFilename(selected.name + "-sources", "tsv");
      const handle = await fileOutput(filename, "text/tab-separated-values", {
        id: "reelport-hls-sources",
        types: [{ description: "TSV", accept: { "text/tab-separated-values": [".tsv"] } }]
      });
      const output = await handle.createWritable();
      try {
        await output.write(content);
        await output.close();
      } catch (error) {
        await output.abort().catch(() => {});
        throw error;
      }
      alertText(note, t("fileSaved", handle.name), "success");
    } catch (error) {
      if (error.name !== "AbortError") alertText(note, t("saveError"), "error");
    }
  });
  return { set, clearMeasurements: () => measurements.clear() };
}
