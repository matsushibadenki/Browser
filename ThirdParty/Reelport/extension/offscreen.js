import { RECORDING_FILE } from "./media.js";

const rootPromise = navigator.storage.getDirectory();
let status = { state: "idle" };
let stream;
let audio;
let recorder;
let writable;
let writeQueue;
let size = 0;
let failure;

const ready = (async () => {
  try {
    const root = await rootPromise;
    const previous = await (await root.getFileHandle(RECORDING_FILE)).getFile();
    if (previous.size) status = { state: "recorded", bytes: previous.size };
  } catch (error) {
    if (error.name !== "NotFoundError") status = { state: "failed", error: "recordError" };
  }
})();

function releaseStream() {
  stream?.getTracks().forEach(track => track.stop());
  stream = null;
  audio?.close().catch(console.warn);
  audio = null;
}

function stop() {
  if (status.state !== "recording" || !recorder) return;
  status = { ...status, state: "finalizing" };
  if (recorder.state !== "inactive") recorder.stop();
}

async function finalize() {
  status = { ...status, state: "finalizing" };
  releaseStream();
  await writeQueue;
  try {
    if (failure || !size) throw failure || new Error("No recorded data");
    await writable.close();
    status = { ...status, state: "recorded", bytes: size };
  } catch (error) {
    console.warn(error);
    await writable.abort().catch(() => {});
    status = { state: "failed", error: "recordError" };
  } finally {
    writable = recorder = null;
  }
}

async function start(message) {
  if (status.state !== "idle") return status;
  status = { state: "starting", title: message.title, tabId: message.tabId };
  try {
    const mandatory = { chromeMediaSource: "tab", chromeMediaSourceId: message.streamId };
    stream = await navigator.mediaDevices.getUserMedia({ audio: { mandatory }, video: { mandatory } });
    if (stream.getAudioTracks().length) {
      audio = new AudioContext();
      audio.createMediaStreamSource(stream).connect(audio.destination);
      audio.resume().catch(console.warn);
    }

    const root = await rootPromise;
    const file = await root.getFileHandle(RECORDING_FILE, { create: true });
    writable = await file.createWritable();
    size = 0;
    failure = null;
    writeQueue = Promise.resolve();
    const mime = ["video/webm;codecs=vp8,opus", "video/webm"]
      .find(type => MediaRecorder.isTypeSupported(type));
    if (!mime) throw new Error("WebM recording is unavailable");
    recorder = new MediaRecorder(stream, { mimeType: mime, videoBitsPerSecond: 5_000_000 });
    recorder.addEventListener("dataavailable", ({ data }) => {
      if (!data.size || failure) return;
      writeQueue = writeQueue.then(async () => {
        if (failure) return;
        await writable.write(data);
        size += data.size;
      }).catch(error => {
        failure = error;
        stop();
      });
    });
    recorder.addEventListener("error", event => {
      failure = event.error || new Error("Recording failed");
      stop();
    });
    recorder.addEventListener("stop", finalize, { once: true });
    stream.getVideoTracks().forEach(track => track.addEventListener("ended", stop, { once: true }));
    if (!stream.getVideoTracks().some(track => track.readyState === "live")) throw new Error("Tab closed");
    recorder.start(1000);
    status = { ...status, state: "recording", startedAt: Date.now() };
    return status;
  } catch (error) {
    releaseStream();
    await writable?.abort().catch(() => {});
    writable = recorder = null;
    status = { state: "idle" };
    throw error;
  }
}

async function discard() {
  if (!["recorded", "failed"].includes(status.state)) return status;
  const previous = status;
  status = { state: "finalizing" };
  try {
    const root = await rootPromise;
    await root.removeEntry(RECORDING_FILE).catch(error => {
      if (error.name !== "NotFoundError") throw error;
    });
    status = { state: "idle" };
  } catch (error) {
    status = previous;
    throw error;
  }
  return status;
}

chrome.runtime.onMessage.addListener((message, sender, reply) => {
  if (message?.target !== "recorder" || sender.id !== chrome.runtime.id ||
      !sender.url?.startsWith(chrome.runtime.getURL(""))) return;
  ready.then(async () => {
    if (message.type === "start" && sender.url === chrome.runtime.getURL("background.js")) return start(message);
    if (message.type === "stop") stop();
    if (message.type === "discard") return discard();
    return status;
  }).then(reply, error => {
    console.warn(error);
    reply({ error: "recordError" });
  });
  return true;
});
