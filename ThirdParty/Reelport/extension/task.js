import { RECORDING_FILE, WEB_ORIGINS, filePart, safeFilename, webUrl } from "./media.js";
import { HlsHttpError, preferredAudioTrack, readLocalPlaylist, readPlaylist, readVariant, savePlaylist, segmentCount } from "./hls.js";
import { inBatches, playlistSize } from "./hls-analysis.js";
import { createSourcePanel, sizeLabel } from "./hls-sources-ui.js";
import { fileOutput } from "./file-output.js";
import { alertText, canRecordTab, elapsed, formatBytes, localize, openRecorder, recorderMessage, t, workerMessage } from "./ui.js";

localize();
const q = selector => document.querySelector(selector);
const primary = q("#primary");
const secondary = q("#secondary");
const status = q("#status");
const selector = q("#quality");
const progress = q("#progress");
progress.setAttribute("aria-label", t("progress"));

function button(node, label, action, disabled = false) {
  node.hidden = !label;
  node.textContent = label ? t(label) : "";
  node.onclick = action || null;
  node.disabled = disabled;
}

function title(text) {
  q("#task-title").textContent = t(text);
  document.title = t(text) + " · Reelport";
}

function description(value) {
  q("#filename").textContent = value;
  q("#filename").hidden = !value;
}

async function filePicker(name, ext) {
  const mime = { ts: "video/mp2t", mp4: "video/mp4", webm: "video/webm" }[ext];
  return fileOutput(safeFilename(name, ext), mime, {
    id: "reelport-video",
    startIn: "downloads",
    types: [{ description: ext.toUpperCase(), accept: { [mime]: ["." + ext] } }]
  });
}

const HLS_ERRORS = new Set([
  "hlsInvalid", "hlsUnsupported", "hlsNetwork", "hlsMissingSegment", "hlsNoSegments", "hlsRangeResponse",
  "hlsMp4Unsupported", "hlsMp4SegmentTooLarge", "hlsMp4Failed", "hlsBaseRequired",
  "hlsEncrypted", "hlsSeparateAudioLive", "hlsSeparateAudioFormat", "hlsSeparateAudioTiming", "hlsHtmlResponse",
  "hlsBufferLimit"
]);

function hlsError(error, fallback) {
  return HLS_ERRORS.has(error.message) ? error.message : fallback;
}

async function hlsTask(id) {
  const manual = id === "analyze";
  title(manual ? "hlsAnalyze" : "hlsTitle");
  const key = "hls:" + id;
  const job = !manual && /^[0-9a-f-]{36}$/.test(id) && (await chrome.storage.session.get(key))[key];
  if (!manual && (!job || !webUrl(job.url))) {
    alertText(status, t("taskExpired"), "error");
    return;
  }
  if (job) await chrome.storage.session.remove(key);
  let name = "video";
  const input = q("#hls-input");
  const importButton = q("#hls-load");
  const compare = q("#compare-sizes");
  const recordSource = q("#record-source");
  const recordSourceStatus = q("#record-source-status");
  const credentialOrigins = new Set();
  const sourcePanel = createSourcePanel(q("#hls-sources"), credentialOrigins);
  const formatField = q("#format-field");
  const audioField = q("#audio-field");
  const audioSelector = q("#audio");
  const outputSelector = q("#format");
  outputSelector.title = t("hlsOutputFormatInfo");
  let playlist;
  let variants = [];
  let preferredAudio;
  let loading;
  let comparison;
  let saving = false;
  const variantSizes = new Map();
  const loadRemote = (url, signal) => readPlaylist(url, signal, credentialOrigins);

  function clearRecordingOffer() {
    button(recordSource);
    alertText(recordSourceStatus, "");
  }

  async function originalTab() {
    const tab = await chrome.tabs.get(job.tabId).catch(() => null);
    const current = webUrl(tab?.pendingUrl || tab?.url);
    return current?.href === job.pageUrl ? tab : null;
  }

  function offerRecording() {
    if (!canRecordTab || !Number.isInteger(job?.tabId) || !job.pageUrl) return;
    const sourceLabel = job.pageTitle || new URL(job.pageUrl).hostname;
    recordSource.title = t("hlsRecordSourceInfo", sourceLabel);
    recordSource.setAttribute("aria-label", recordSource.title);
    button(recordSource, "hlsRecordSource", async () => {
      recordSource.disabled = true;
      const source = await originalTab();
      if (!source) {
        alertText(recordSourceStatus, t("hlsRecordingSourceGone"), "error");
        return;
      }
      try {
        const result = await workerMessage("record-start", {
          tab: { id: source.id, title: source.title, pageUrl: job.pageUrl }
        });
        if (result?.error || !result?.state) throw new Error("Could not capture source tab");
        if (result.tabId !== source.id) {
          alertText(recordSourceStatus, t("hlsRecordingBusy"), "error");
          return;
        }
        await openRecorder();
      } catch {
        alertText(recordSourceStatus, t("hlsRecordingOpenSource"), "error");
        recordSource.removeAttribute("aria-label");
        recordSource.removeAttribute("title");
        button(recordSource, "hlsOpenSource", async () => {
          try {
            const current = await originalTab();
            if (!current) throw new Error("Source changed");
            await chrome.tabs.update(current.id, { active: true });
            await chrome.windows.update(current.windowId, { focused: true });
          } catch {
            alertText(recordSourceStatus, t("hlsRecordingSourceGone"), "error");
          }
        });
        return;
      } finally {
        recordSource.disabled = false;
      }
    });
  }

  function showHlsError(error, fallback) {
    let message;
    if (error instanceof HlsHttpError) {
      const key = [404, 410].includes(error.status) ? "hlsStaleUrl" : "hlsHttpError";
      message = t(key, [String(error.status), error.origin]);
    } else if (error.message === "hlsHtmlResponse" && error.origin) {
      message = t("hlsLoginPage", error.origin);
    } else {
      message = t(hlsError(error, fallback));
    }
    alertText(status, message, "error");
    const reason = hlsError(error, fallback);
    if (error instanceof HlsHttpError ||
        ["hlsNetwork", "hlsHtmlResponse", "hlsMissingSegment", "hlsRangeResponse",
          "hlsUnsupported", "hlsSeparateAudioLive", "hlsSeparateAudioFormat", "hlsSeparateAudioTiming",
          "hlsMp4Unsupported"].includes(reason)) offerRecording();
  }

  function offerSignedInRetry(error, retry) {
    if (!error?.origin || credentialOrigins.has(error.origin) ||
        !((error instanceof HlsHttpError && error.accessDenied) || error.message === "hlsHtmlResponse")) return false;
    button(primary, "hlsRetrySignedIn", () => {
      credentialOrigins.add(error.origin);
      retry();
    });
    return true;
  }

  function setName(fileName) {
    name = fileName.replace(/\.m3u8$/i, "");
    description(fileName);
  }

  function variantLabel(variant, index) {
    const quality = [variant.height && variant.height + "p",
      variant.bandwidth && (variant.bandwidth / 1e6).toLocaleString(document.documentElement.lang,
        { maximumFractionDigits: 2 }) + " Mb/s"].filter(Boolean).join(" · ") || t("variant", String(index + 1));
    const size = variantSizes.get(index);
    return size ? quality + " · " + sizeLabel(size) : quality;
  }

  function showAudioTracks(index) {
    const variant = variants[index];
    const tracks = variant?.audioTracks || [];
    audioField.hidden = !tracks.length;
    audioSelector.replaceChildren(...tracks.map((track, position) => {
      const label = [track.name, track.language, track.default && t("hlsAudioDefault")].filter(Boolean).join(" · ");
      return new Option(label, String(position));
    }));
    if (tracks.length) audioSelector.selectedIndex = tracks.indexOf(preferredAudioTrack(variant, preferredAudio));
  }

  function loadVariant(index, signal, load = loadRemote) {
    const variant = variants[index];
    return readVariant(variant, preferredAudioTrack(variant, preferredAudio), load, signal);
  }

  function outputFormat() {
    return !playlist.audio && playlist.ext === "ts" ? outputSelector.value : "mp4";
  }

  function showReady() {
    clearRecordingOffer();
    const format = outputFormat().toUpperCase();
    if (playlist.snapshot) {
      alertText(status, t("hlsSnapshot", [String(playlist.segments.length), format]));
      button(primary, "saveFile", save);
    } else if (playlist.ended) {
      alertText(status, t("hlsReady", [String(segmentCount(playlist)), format]));
      button(primary, "saveFile", save);
    } else {
      q("#mode").textContent = "HLS · " + t("hlsLiveBadge");
      alertText(status, t("hlsLiveReady", format));
      button(primary, "hlsSaveLive", save);
    }
  }

  async function firstReadableVariant(signal) {
    const requests = new Map();
    const load = url => {
      if (!requests.has(url)) requests.set(url, loadRemote(url, signal));
      return requests.get(url);
    };
    let failure;
    let failedIndex = 0;
    for (const index of variants.keys()) {
      try {
        const media = await loadVariant(index, signal, load);
        signal.throwIfAborted();
        selector.selectedIndex = index;
        showAudioTracks(index);
        return media;
      } catch (error) {
        signal.throwIfAborted();
        // Prefer a failure that can be retried with the user's existing site login.
        if (!failure || error.accessDenied && !failure.accessDenied) {
          failure = error;
          failedIndex = index;
        }
      }
    }
    selector.selectedIndex = failedIndex;
    showAudioTracks(failedIndex);
    throw failure || new Error("hlsUnsupported");
  }

  async function choose(load, index = null) {
    loading?.abort();
    comparison?.abort();
    comparison = null;
    const pending = new AbortController();
    loading = pending;
    playlist = null;
    sourcePanel.set(null);
    if (index === null) {
      variants = [];
      variantSizes.clear();
      sourcePanel.clearMeasurements();
      q("#quality-field").hidden = true;
    }
    showAudioTracks(index);
    button(compare);
    formatField.hidden = true;
    clearRecordingOffer();
    q("#mode").textContent = "HLS";
    q("#progress-wrap").hidden = true;
    button(primary);
    alertText(status, t("loadingPlaylist"));
    try {
      let result = await load(pending.signal);
      if (pending.signal.aborted) return;
      if (result.variants) {
        if (index !== null) throw new Error("hlsUnsupported");
        variants = result.variants;
        selector.replaceChildren(...variants.map((variant, index) => {
          const option = document.createElement("option");
          option.value = String(index);
          option.textContent = variantLabel(variant, index);
          return option;
        }));
        q("#quality-field").hidden = false;
        result = await firstReadableVariant(pending.signal);
      }
      if (pending.signal.aborted) return;
      if (result.variants) throw new Error("hlsUnsupported");
      playlist = result;
      formatField.hidden = playlist.ext !== "ts" || Boolean(playlist.audio);
      showReady();
      if (variants.length > 1 && result.ended) button(compare, "hlsSelectLargest", selectLargest);
      const selectedIndex = Number(selector.value);
      const bandwidth = variants[selectedIndex]?.bandwidth || 0;
      sourcePanel.set(result, name, bandwidth, size => {
        if (!variants[selectedIndex]) return;
        variantSizes.set(selectedIndex, size);
        selector.options[selectedIndex].textContent = variantLabel(variants[selectedIndex], selectedIndex);
      });
    } catch (error) {
      if (pending.signal.aborted) return;
      showHlsError(error, "hlsNetwork");
      const retry = () => choose(load, index);
      if (!offerSignedInRetry(error, retry) &&
          (error instanceof HlsHttpError || error.origin || hlsError(error, "hlsNetwork") === "hlsNetwork")) {
        button(primary, "retry", retry);
      }
      if (variants.length > 1) button(compare, "hlsSelectLargest", selectLargest);
    }
  }

  async function selectLargest() {
    const chosen = playlist;
    if (variants.length < 2 || (chosen && !chosen.ended) || saving || comparison) return;
    const pending = new AbortController();
    comparison = pending;
    const selectedIndex = Number(selector.value);
    selector.disabled = audioSelector.disabled = primary.disabled = outputSelector.disabled = importButton.disabled = true;
    button(compare, "cancel", () => pending.abort());
    const inspected = new Map();
    const load = url => {
      if (!inspected.has(url)) inspected.set(url, loadRemote(url, pending.signal));
      return inspected.get(url);
    };
    try {
      alertText(status, t("hlsAnalyzingSizes", ["0", String(variants.length)]));
      const candidates = await inBatches(variants, pending.signal, async (variant, index) => {
        try {
          const media = chosen && index === selectedIndex ? chosen : await loadVariant(index, pending.signal, load);
          if (!media.ended) return null;
          const known = variantSizes.get(index);
          return { media, index, size: known && !known.estimated ? known : playlistSize(media, variant.bandwidth) };
        } catch {
          return null;
        }
      }, (done, total) => alertText(status, t("hlsAnalyzingSizes", [String(done), String(total)])));
      const comparable = candidates.filter(candidate => candidate?.size);
      for (const { index, size } of comparable) {
        variantSizes.set(index, size);
        selector.options[index].textContent = variantLabel(variants[index], index);
      }
      const largest = comparable.sort((a, b) => b.size.bytes - a.size.bytes)[0];
      if (!largest) {
        alertText(status, t("hlsNoSizeComparison"));
        return;
      }
      if (!chosen || selectedIndex !== largest.index) {
        selector.value = String(largest.index);
        // Use the playlist that was just read for the comparison.
        comparison = null;
        await choose(() => largest.media, largest.index);
      } else {
        showReady();
      }
    } catch (error) {
      if (pending.signal.aborted && playlist) showReady();
      else if (pending.signal.aborted) alertText(status, t("hlsNoSizeComparison"));
      else alertText(status, t("hlsNetwork"), "error");
    } finally {
      selector.disabled = audioSelector.disabled = primary.disabled = outputSelector.disabled = importButton.disabled = false;
      if (comparison === pending) {
        comparison = null;
        button(compare, "hlsSelectLargest", selectLargest);
      }
    }
  }

  async function save() {
    if (!playlist || primary.disabled || saving || comparison) return;
    const chosen = playlist;
    const format = outputFormat();
    const live = !chosen.ended;
    saving = true;
    clearRecordingOffer();
    primary.disabled = selector.disabled = audioSelector.disabled = outputSelector.disabled = importButton.disabled = compare.disabled = true;
    const operation = new AbortController();
    const stop = live ? new AbortController() : null;
    let failure;
    try {
      const handle = await filePicker(name, format);
      q("#progress-wrap").hidden = false;
      if (live) {
        progress.removeAttribute("value");
        alertText(status, t("hlsLiveSaving"));
        button(primary, "hlsStopAndSave", () => {
          primary.disabled = true;
          alertText(status, t("hlsLiveFinishing"));
          stop.abort();
        });
      } else {
        progress.max = segmentCount(chosen);
        progress.value = 0;
        alertText(status, t("saving"));
      }
      q("#progress-detail").textContent = "";
      button(secondary, "cancel", () => {
        primary.disabled = true;
        secondary.disabled = true;
        operation.abort();
      });
      const result = await savePlaylist(chosen, handle, operation.signal, (done, total, bytes) => {
        if (total !== null) progress.value = done;
        q("#progress-detail").textContent = total === null
          ? t("hlsLiveProgress", [String(done), formatBytes(bytes)])
          : done + " / " + total + " · " + formatBytes(bytes);
      }, { stopSignal: stop?.signal, format, credentialOrigins });
      if (live) {
        progress.max = 1;
        progress.value = 1;
      }
      alertText(status, t(result.partial ? "hlsPartialSaved" : "fileSaved", handle.name), result.partial ? "" : "success");
    } catch (error) {
      if (error.name === "AbortError") alertText(status, t("saveCanceled"));
      else {
        failure = error;
        console.warn(error);
        showHlsError(error, "saveError");
      }
      q("#progress-wrap").hidden = true;
    } finally {
      saving = false;
      selector.disabled = audioSelector.disabled = outputSelector.disabled = importButton.disabled = compare.disabled = false;
      if (!offerSignedInRetry(failure, save)) button(primary, live ? "hlsSaveLive" : "saveFile", save);
      button(secondary);
    }
  }

  selector.addEventListener("change", () => {
    const index = Number(selector.value);
    choose(signal => loadVariant(index, signal), index);
  });
  audioSelector.addEventListener("change", () => {
    const index = Number(selector.value);
    preferredAudio = variants[index].audioTracks[audioSelector.selectedIndex];
    variantSizes.clear();
    variants.forEach((_, position) => { selector.options[position].textContent = variantLabel(variants[position], position); });
    choose(signal => loadVariant(index, signal), index);
  });
  outputSelector.addEventListener("change", () => {
    if (!playlist) return;
    q("#progress-wrap").hidden = true;
    showReady();
  });
  async function loadWithAccess(load) {
    if (await chrome.permissions.contains({ origins: WEB_ORIGINS })) {
      await choose(load);
      return;
    }
    alertText(status, t("hlsPermissionHint"));
    button(primary, "allowAndLoad", async () => {
      primary.disabled = true;
      try {
        if (await chrome.permissions.request({ origins: WEB_ORIGINS })) await choose(load);
        else alertText(status, t("hlsPermissionHint"));
      } catch (error) {
        console.warn(error);
        alertText(status, t("hlsNetwork"), "error");
      } finally {
        primary.disabled = false;
      }
    });
  }

  if (manual) {
    input.hidden = false;
    input.addEventListener("submit", event => {
      event.preventDefault();
      if (saving || comparison) return;
      const file = q("#hls-file").files[0];
      const value = q("#hls-url").value.trim();
      const url = value && webUrl(value);
      if ((value && !url) || (!file && !url)) {
        alertText(status, t("hlsInputMissing"), "error");
        return;
      }
      credentialOrigins.clear();
      preferredAudio = undefined;
      setName(file ? file.name : filePart(url) || "video");
      const load = file ? () => readLocalPlaylist(file, url?.href) : signal => loadRemote(url.href, signal);
      loadWithAccess(load).catch(() => alertText(status, t("genericError"), "error"));
    });
  } else {
    setName(job.name);
    await loadWithAccess(signal => loadRemote(job.url, signal));
  }
}

function recordingTask() {
  title("recordingTitle");
  q("#mode").textContent = "WEBM";
  q("#task-mark").className = "media-mark record-mark";
  q("#task-mark").firstElementChild.className = "record-dot";
  let working = false;
  let savedName = "";
  let current = { state: "idle" };
  let pollVersion = 0;

  function render() {
    if (working) return;
    description(current.title || "");
    button(primary);
    button(secondary);
    switch (current.state) {
      case "starting":
      case "finalizing":
        alertText(status, t(current.state === "starting" ? "recordStarting" : "recordFinalizing"));
        break;
      case "recording":
        alertText(status, t("recordInProgress", elapsed(current.startedAt)));
        button(primary, "stop", () => control("stop"));
        break;
      case "recorded":
        alertText(status, t("recordReady", formatBytes(current.bytes)));
        button(primary, "saveFile", saveRecording);
        button(secondary, "discard", () => {
          if (confirm(t("confirmDiscard"))) control("discard");
        });
        break;
      case "failed":
        alertText(status, t("recordError"), "error");
        button(secondary, "clear", () => control("discard"));
        break;
      default:
        alertText(status, savedName ? t("fileSaved", savedName) : t("recordIdle"), savedName ? "success" : "");
    }
  }

  async function control(type) {
    working = true;
    primary.disabled = secondary.disabled = true;
    try {
      const result = await recorderMessage(type);
      if (result.error) throw new Error(result.error);
      current = result;
      working = false;
      render();
    } catch (error) {
      console.warn(error);
      working = false;
      render();
      alertText(status, t("recordError"), "error");
    }
  }

  async function saveRecording() {
    if (working || current.state !== "recorded") return;
    working = true;
    primary.disabled = secondary.disabled = true;
    try {
      const handle = await filePicker(current.title || t("recordingTitle"), "webm");
      alertText(status, t("saving"));
      const root = await navigator.storage.getDirectory();
      const source = await root.getFileHandle(RECORDING_FILE);
      await (await source.getFile()).stream().pipeTo(await handle.createWritable());
      savedName = handle.name;
      await control("discard");
    } catch (error) {
      working = false;
      render();
      if (error.name !== "AbortError") {
        console.warn(error);
        alertText(status, t("saveError"), "error");
      }
    }
  }

  async function poll() {
    if (working) return;
    const version = ++pollVersion;
    try {
      const next = await workerMessage("record-status");
      if (working || version !== pollVersion) return;
      if (next?.state) {
        const changed = next.state !== current.state || next.startedAt !== current.startedAt;
        current = next;
        if (changed) render();
        else if (current.state === "recording") {
          const label = t("recordInProgress", elapsed(current.startedAt));
          if (label !== status.textContent) alertText(status, label);
        }
      }
    } catch (error) {
      console.warn(error);
    }
  }
  render();
  poll();
  setInterval(poll, 800);
}

try {
  const id = location.hash.slice(1);
  if (id === "recording") recordingTask();
  else await hlsTask(id);
} catch (error) {
  console.warn(error);
  alertText(status, t("genericError"), "error");
}
