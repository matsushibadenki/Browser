"use strict";

// Two heads of light reveal the logomark from one crossing, following the loop in opposite directions.
// The logomark itself is a vector image behind a vector mask, so it stays sharp at any zoom. Its glow is drawn in the
// logomark's own colors at each point of the curve.
{
    // The stretch of a strand that passes below another, in points to either side of the crossing.
    const UNDER_REACH = 5;
    // A glow on a light page can't be darker than the strand it lights, or it reads as a shadow.
    const MINIMUM_GLOW_LUMINANCE = 140;

    const POINT_COUNT = 360;
    const HALF = POINT_COUNT / 2;

    // Everything below is in units of DRAWING_DURATION_MS, as the time since the heads left the center.
    const DRAWING_DURATION_MS = 1000;
    const SETTLE_DURATION = 1.5;
    const PULSE_START = 0.8;
    const END_TIME = PULSE_START + SETTLE_DURATION;
    const ENTRY_DURATION = 0.04;
    const GLOW_TAIL = 0.12;
    const CORE_TAIL = 0.056;
    const CORE_LEAD = 0.02;

    const REST_GLOW = 0.2;
    const PULSE_GLOW = 0.35;
    const PULSE_PEAK = 0.15;
    const PULSE_DECAY = 0.2;

    const REVEAL_WIDTH = 1.06;
    const PATCH_REACH = 6;
    const MAX_CANVAS_SCALE = 8;
    const SVG_NAMESPACE = "http://www.w3.org/2000/svg";

    const mark = document.querySelector("#logomark");
    const revealed = mark.querySelector(".revealed");
    const revealPaths = [...mark.querySelectorAll(".reveal path")];
    const crossings = mark.querySelector(".crossings");
    const glowCanvas = mark.querySelector(".glow");
    const coreCanvas = mark.querySelector(".core");

    const markWidth = mark.clientWidth;
    const padding = (glowCanvas.clientWidth - markWidth) / 2;
    const canvasWidth = glowCanvas.clientWidth;
    const canvasHeight = glowCanvas.clientHeight;

    const glow = glowCanvas.getContext("2d");
    const core = coreCanvas.getContext("2d");

    function sizeCanvases() {
        const scale = Math.min(devicePixelRatio * (visualViewport?.scale ?? 1), MAX_CANVAS_SCALE);
        for (const context of [glow, core]) {
            context.canvas.width = canvasWidth * scale;
            context.canvas.height = canvasHeight * scale;
            context.scale(scale, scale);
        }
    }

    function channelsOf(color) {
        const hex = color.length === 4 ? [...color.slice(1)].map(digit => digit + digit).join("") : color.slice(1);
        return [0, 2, 4].map(index => parseInt(hex.slice(index, index + 2), 16));
    }

    const cssColor = channels => `rgb(${channels.map(Math.round).join(" ")})`;
    const whitened = (channels, amount) => channels.map(channel => channel + (255 - channel) * amount);

    function lightened(channels, minimumLuminance) {
        const luminance = 0.2126 * channels[0] + 0.7152 * channels[1] + 0.0722 * channels[2];
        if (luminance >= minimumLuminance) return channels;
        return whitened(channels, (minimumLuminance - luminance) / (255 - luminance));
    }

    const wrapped = index => ((index % POINT_COUNT) + POINT_COUNT) % POINT_COUNT;

    function colorAt(gradient, point) {
        const [x1, y1, x2, y2] = ["x1", "y1", "x2", "y2"].map(name => parseFloat(gradient.getAttribute(name)));
        const { x, y } = point;
        const along = ((x - x1) * (x2 - x1) + (y - y1) * (y2 - y1)) / ((x2 - x1) ** 2 + (y2 - y1) ** 2);
        const stops = [...gradient.querySelectorAll("stop")].map(stop => ({
            offset: parseFloat(stop.getAttribute("offset")),
            channels: channelsOf(stop.getAttribute("stop-color")),
        }));
        const next = stops.findIndex(stop => stop.offset >= along);
        if (next <= 0) return stops.at(next).channels;
        const [from, to] = [stops[next - 1], stops[next]];
        const amount = (along - from.offset) / (to.offset - from.offset);
        return from.channels.map((channel, index) => channel + (to.channels[index] - channel) * amount);
    }

    function loadTrace(name) {
        const artwork = mark.querySelector(name === "bright" ? ".for-dark-scheme" : ".for-light-scheme");
        const frame = mark.querySelector(":scope > svg").getScreenCTM();
        const screen = artwork.getScreenCTM();
        if (!frame || !screen) return null;
        const toMark = frame.inverse().multiply(screen);

        // The SVG stacks the strands at each crossing. Trace them in order along the ribbon.
        const segments = [...artwork.querySelectorAll("path[data-order]")]
            .sort((a, b) => a.getAttribute("data-order") - b.getAttribute("data-order"))
            .map(path => ({
                path,
                length: path.getTotalLength(),
                gradient: document.querySelector(path.getAttribute("stroke").slice(4, -1)),
            }));
        const length = segments.reduce((sum, segment) => sum + segment.length, 0);
        if (!length) return null;

        const points = [];
        const colors = [];
        let start = 0;
        let segment = 0;
        for (let index = 0; index < POINT_COUNT; index++) {
            const distance = (index / POINT_COUNT) * length;
            while (distance > start + segments[segment].length) {
                start += segments[segment].length;
                segment++;
            }
            const { path, gradient } = segments[segment];
            const point = path.getPointAtLength(distance - start);
            points.push(toMark.transformPoint(point));
            colors.push(colorAt(gradient, point));
        }

        // Each of the three equal lobes starts underneath another pass of the ribbon.
        // Find the nearest point on the other pass, excluding the local run of the curve.
        const under = [];
        const lobe = POINT_COUNT / 3;
        for (let below = 0; below < POINT_COUNT; below += lobe) {
            let over;
            let nearest = Infinity;
            const { x, y } = points[below];
            for (let offset = lobe; offset <= 2 * lobe; offset++) {
                const index = wrapped(below + offset);
                const distance = Math.hypot(points[index].x - x, points[index].y - y);
                if (distance < nearest) {
                    nearest = distance;
                    over = index;
                }
            }
            under.push({ below, over });
        }

        return {
            strandWidth: parseFloat(getComputedStyle(segments[0].path).strokeWidth) * toMark.a,
            glowStrength: name === "bright" ? 0.95 : 0.7,
            glowComposite: name === "bright" ? "lighter" : "source-over",
            x: points.map(point => point.x),
            y: points.map(point => point.y),
            colors: colors.map(cssColor),
            glowColors: colors.map(color =>
                cssColor(name === "bright" ? color : lightened(color, MINIMUM_GLOW_LUMINANCE))
            ),
            coreColors: colors.map(color => cssColor(whitened(color, name === "bright" ? 0.75 : 0.5))),
            under,
        };
    }

    // Start halfway along the loop and meet at its first crossing.
    const HEADS = [distance => HALF + distance, distance => HALF - distance];

    const distanceTo = index => Math.abs(index - HALF);

    const eased = time => time * time * time * (time * (6 * time - 15) + 10);

    const arrivalTimes = new Float64Array(HALF + 1);
    for (let distance = 0, time = 0; distance <= HALF; distance++) {
        while (time < 1 && eased(time) * HALF < distance) time += 0.0005;
        arrivalTimes[distance] = Math.min(time, 1);
    }

    const darkScheme = matchMedia("(prefers-color-scheme: dark)");
    const reducedMotion = matchMedia("(prefers-reduced-motion: reduce)");

    let trace;
    let headLengths;
    let isUnder;
    let patches;
    let animationFrame = 0;
    let wasRevealing = true;

    // The length of the curve up to each distance from the starting point, for each head.
    function measureHeads() {
        return HEADS.map(head => {
            const lengths = new Float64Array(HALF + 1);
            for (let distance = 1; distance <= HALF; distance++) {
                const [from, to] = [wrapped(head(distance - 1)), wrapped(head(distance))];
                lengths[distance] =
                    lengths[distance - 1] + Math.hypot(trace.x[to] - trace.x[from], trace.y[to] - trace.y[from]);
            }
            return lengths;
        });
    }

    function polyline(indices) {
        return "M" + indices.map(index => `${trace.x[index]} ${trace.y[index]}`).join("L");
    }

    function indicesAlong(head) {
        return Array.from({ length: HALF + 1 }, (_, distance) => wrapped(head(distance)));
    }

    function createPatchGradient(id, first, last) {
        const gradient = document.createElementNS(SVG_NAMESPACE, "linearGradient");
        gradient.id = id;
        gradient.setAttribute("gradientUnits", "userSpaceOnUse");
        gradient.setAttribute("x1", trace.x[first]);
        gradient.setAttribute("y1", trace.y[first]);
        gradient.setAttribute("x2", trace.x[last]);
        gradient.setAttribute("y2", trace.y[last]);
        for (const [offset, index] of [
            [0, first],
            [1, last],
        ]) {
            const stop = document.createElementNS(SVG_NAMESPACE, "stop");
            stop.setAttribute("offset", offset);
            stop.setAttribute("stop-color", trace.colors[index]);
            gradient.append(stop);
        }
        return gradient;
    }

    // Where the under strand is revealed before the strand that passes over it, the mask would show a piece of that
    // strand ahead of its head. A patch with the under strand's gradient covers it until that head arrives.
    function createPatches() {
        crossings.replaceChildren();
        const patches = [];
        for (const { below, over } of trace.under) {
            const overDistance = distanceTo(over);
            if (overDistance <= distanceTo(below)) continue;

            const path = document.createElementNS(SVG_NAMESPACE, "path");
            const indices = Array.from({ length: PATCH_REACH * 2 + 1 }, (_, offset) =>
                wrapped(below - PATCH_REACH + offset)
            );
            path.setAttribute("d", polyline(indices));
            const gradientId = `logomark-patch-${patches.length}`;
            crossings.append(createPatchGradient(gradientId, indices[0], indices.at(-1)));
            path.setAttribute("stroke", `url(#${gradientId})`);
            path.setAttribute("stroke-width", trace.strandWidth * REVEAL_WIDTH);
            crossings.append(path);
            patches.push({ path, overDistance: overDistance - PATCH_REACH });
        }
        return patches;
    }

    function useTrace(name) {
        trace = loadTrace(name);
        // Without a trace, the logomark shows as it is.
        if (!trace) {
            revealed.removeAttribute("mask");
            crossings.style.display = "none";
            return;
        }
        headLengths = measureHeads();
        patches = createPatches();
        isUnder = new Array(POINT_COUNT).fill(false);
        for (const { below } of trace.under) {
            for (let offset = -UNDER_REACH; offset <= UNDER_REACH; offset++) isUnder[wrapped(below + offset)] = true;
        }
        revealPaths.forEach((path, index) => {
            path.setAttribute("d", polyline(indicesAlong(HEADS[index])));
            path.setAttribute("stroke-width", trace.strandWidth * REVEAL_WIDTH);
        });
    }

    function lengthAt(lengths, distance) {
        const whole = Math.min(Math.floor(distance), HALF - 1);
        return lengths[whole] + (lengths[whole + 1] - lengths[whole]) * (distance - whole);
    }

    function updateReveal(distance) {
        const isRevealing = distance < HALF;
        if (isRevealing !== wasRevealing) {
            wasRevealing = isRevealing;
            if (isRevealing) revealed.setAttribute("mask", "url(#logomark-reveal)");
            else revealed.removeAttribute("mask");
            crossings.style.display = isRevealing ? "" : "none";
        }
        if (!isRevealing) return;

        revealPaths.forEach((path, index) => {
            const length = lengthAt(headLengths[index], distance);
            path.setAttribute("stroke-dasharray", `${length} ${headLengths[index][HALF] * 2}`);
            // A dash of no length still shows its round caps.
            path.style.visibility = length > 0 ? "" : "hidden";
        });
        for (const { path, overDistance } of patches) path.style.display = distance < overDistance ? "" : "none";
    }

    function strokeStretch(context, from, to) {
        const [start, end] = [wrapped(from), wrapped(to)];
        context.beginPath();
        context.moveTo(trace.x[start] + padding, trace.y[start] + padding);
        context.lineTo(trace.x[end] + padding, trace.y[end] + padding);
        context.stroke();
    }

    function drawLight(time, distance) {
        const sincePulse = Math.max(0, time - PULSE_START) / SETTLE_DURATION;
        const pulse =
            PULSE_GLOW *
            (sincePulse < PULSE_PEAK ? sincePulse / PULSE_PEAK : Math.exp(-(sincePulse - PULSE_PEAK) / PULSE_DECAY));
        const entry = Math.min(1, time / ENTRY_DURATION);
        // Canvas ignores a negative globalAlpha, and rounding can push the fade's end just below zero.
        const fade =
            sincePulse <= PULSE_PEAK
                ? 1
                : Math.max(0, 1 - eased(Math.min(1, (sincePulse - PULSE_PEAK) / (1 - PULSE_PEAK))));

        glow.clearRect(0, 0, canvasWidth, canvasHeight);
        core.clearRect(0, 0, canvasWidth, canvasHeight);
        glow.globalCompositeOperation = trace.glowComposite;
        glow.lineWidth = trace.strandWidth * 1.5;
        core.lineWidth = trace.strandWidth * 0.62;

        for (let stretch = 0; stretch < Math.floor(distance); stretch++) {
            const age = time - arrivalTimes[stretch];
            const glowLevel = REST_GLOW + pulse + (1 - REST_GLOW) * Math.exp(-age / GLOW_TAIL);
            const coreLevel = Math.exp(-age / CORE_TAIL) * Math.min(1, age / CORE_LEAD + 0.25);

            glow.globalAlpha = Math.min(1, glowLevel) * trace.glowStrength * entry * fade;
            core.globalAlpha = coreLevel * 0.9 * entry;

            for (const head of HEADS) {
                const index = wrapped(head(stretch));
                glow.strokeStyle = trace.glowColors[index];
                strokeStretch(glow, head(stretch), head(stretch + 1));

                if (coreLevel >= 0.02 && !isUnder[index]) {
                    core.strokeStyle = trace.coreColors[index];
                    strokeStretch(core, head(stretch), head(stretch + 1));
                }
            }
        }
    }

    let currentTime = END_TIME;

    function render(time) {
        if (!trace) return;
        currentTime = time;
        const distance = eased(Math.min(time, 1)) * HALF;
        updateReveal(distance);
        drawLight(time, distance);
    }

    function showFinished() {
        cancelAnimationFrame(animationFrame);
        render(END_TIME);
    }

    // The clock starts at the timestamp of the second frame.
    function play() {
        if (reducedMotion.matches) {
            showFinished();
            return;
        }
        cancelAnimationFrame(animationFrame);
        render(0);
        let start;
        const step = now => {
            start ??= now;
            const time = Math.min((now - start) / DRAWING_DURATION_MS, END_TIME);
            render(time);
            if (time < END_TIME) animationFrame = requestAnimationFrame(step);
        };
        animationFrame = requestAnimationFrame(() => {
            animationFrame = requestAnimationFrame(step);
        });
    }

    function playOnceShown() {
        render(0);
        if (document.readyState !== "complete") {
            addEventListener("load", playOnceShown, { once: true });
            return;
        }
        if (document.visibilityState !== "visible") {
            document.addEventListener("visibilitychange", playOnceShown, { once: true });
            return;
        }
        play();
    }

    function handleResize() {
        sizeCanvases();
        render(currentTime);
    }

    addEventListener("resize", handleResize);
    visualViewport?.addEventListener("resize", handleResize);

    darkScheme.addEventListener("change", () => {
        useTrace(darkScheme.matches ? "bright" : "dark");
        showFinished();
    });

    reducedMotion.addEventListener("change", () => {
        if (reducedMotion.matches) showFinished();
    });

    mark.addEventListener("click", play);

    sizeCanvases();
    useTrace(darkScheme.matches ? "bright" : "dark");
    if (reducedMotion.matches) showFinished();
    else playOnceShown();
}
