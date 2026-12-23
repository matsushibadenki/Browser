const quality = document.querySelector("#audio-output-quality");
const restartNote = document.querySelector("#audio-output-restart");
const unavailableNote = document.querySelector("#audio-output-unavailable");
const soundPanel = document.querySelector("#tab-sound");
const outputStatus = document.querySelector("#audio-output-status");
const deviceName = document.querySelector("#audio-output-device-name");
const sampleRate = document.querySelector("#audio-output-sample-rate");
const bitDepth = document.querySelector("#audio-output-bit-depth");

let supportsHighResolution = false;
let savedHighResolution;
let outputStatusTimer;

function refreshOutputStatus() {
    clearTimeout(outputStatusTimer);
    if (!supportsHighResolution || document.hidden || soundPanel.hidden || soundPanel.classList.contains("search-miss")) {
        return;
    }
    ladybird.sendMessage("loadAudioOutputStatus");
    outputStatusTimer = setTimeout(refreshOutputStatus, 2000);
}

function showOutputStatus(status) {
    const number = new Intl.NumberFormat(document.documentElement.lang, { maximumFractionDigits: 3 });
    const list = new Intl.ListFormat(document.documentElement.lang, { type: "unit" });
    const rates = status.sampleRates?.map(rate => browserText("{0} kHz", number.format(rate / 1000)));
    const depths = status.bitDepths?.map(depth => browserText("{0} bit", number.format(depth)));

    for (const [field, text] of [
        [deviceName, status.deviceName],
        [sampleRate, rates?.length ? list.format(rates) : null],
        [bitDepth, depths?.length ? list.format(depths) : null],
    ]) {
        const value = text || browserText("Unavailable");
        if (field.textContent !== value) {
            field.textContent = value;
        }
    }
    outputStatus.hidden = false;
}

new MutationObserver(refreshOutputStatus).observe(soundPanel, {
    attributes: true,
    attributeFilter: ["class", "hidden"],
});
document.addEventListener("visibilitychange", refreshOutputStatus);

quality.addEventListener("change", () => {
    ladybird.sendMessage("setHighResolutionAudioOutput", quality.value === "high-resolution");
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "audioOutputStatus") {
        showOutputStatus(data);
        return;
    } else if (name === "loadFeatures") {
        supportsHighResolution = !!data.highResolutionAudioOutput;
        restartNote.hidden = !supportsHighResolution;
        unavailableNote.hidden = supportsHighResolution;
        quality.setAttribute("aria-describedby", supportsHighResolution ? restartNote.id : unavailableNote.id);
        refreshOutputStatus();
    } else if (name === "loadSettings" && Object.hasOwn(data, "highResolutionAudioOutput")) {
        savedHighResolution = data.highResolutionAudioOutput;
    } else {
        return;
    }

    quality.disabled = !supportsHighResolution || savedHighResolution === undefined;
    quality.value = supportsHighResolution && savedHighResolution ? "high-resolution" : "system";
});
