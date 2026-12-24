// SPDX-License-Identifier: BSD-2-Clause
// Bundled WebShield filter. This runs in the top-level page's main world.
(() => {
    "use strict";

    // Desktop search adds two more font stylesheets while it lays out results.
    // Only warm the CSS after the page has loaded its own Roboto sheet. Preloads
    // use the normal CSP and filter checks and do not apply styles or load fonts.
    if (location.hostname === "www.youtube.com" && location.pathname === "/results") {
        document.addEventListener("DOMContentLoaded", () => {
            if (location.pathname !== "/results" || navigator.connection?.saveData || !document.head)
                return;
            const provider = "https://fonts.googleapis.com/";
            const links = [...document.head.querySelectorAll("link[href]")];
            if (!links.some(link => link.relList.contains("stylesheet") && link.sheet && !link.disabled
                && link.href.startsWith(provider + "css2?family=Roboto:") && link.crossOrigin === null))
                return;
            for (const family of ["Roboto:300italic,400italic,500italic,700italic", "Roboto+Mono:400"]) {
                const href = provider + "css?family=" + family;
                if (links.some(link => link.href === href))
                    continue;
                const hint = document.createElement("link");
                hint.rel = "preload";
                hint.as = "style";
                hint.href = href;
                hint.fetchPriority = "low";
                document.head.appendChild(hint);
            }
        }, { once: true });
    }

    // Keep errors, age gates, consent and all media, DRM and caption data intact.
    // Remove only client-side schedules on a playable, identifiable video.
    function filterPlayer(player, stripHeartbeat = false) {
        if (player?.playabilityStatus?.status !== "OK" || typeof player.videoDetails?.videoId !== "string"
            || !player.videoDetails.videoId || !player.streamingData)
            return false;
        let changed = false;
        for (const field of ["adPlacements", "adSlots", "playerAds"]) {
            const entry = Object.getOwnPropertyDescriptor(player, field);
            if (entry?.configurable && Array.isArray(entry.value)) {
                delete player[field];
                changed = true;
            }
        }
        if (stripHeartbeat && changed)
            delete player.adBreakHeartbeatParams;
        return changed;
    }

    function filterResponse(value) {
        // A change to the page's response shape must never prevent playback.
        try {
            if (Array.isArray(value)) {
                for (const entry of value)
                    filterPlayer(entry?.playerResponse);
            } else {
                filterPlayer(value);
                filterPlayer(value?.playerResponse);
            }
        } catch {}
        return value;
    }

    // The first watch page assigns an object literal. Subsequent navigations
    // can reuse the document and load a new player via the JSON API.
    if (!Object.hasOwn(window, "ytInitialPlayerResponse")) {
        let initial;
        Object.defineProperty(window, "ytInitialPlayerResponse", {
            configurable: true,
            enumerable: true,
            get() { return initial; },
            set(value) { initial = filterResponse(value); },
        });
    }

    const parse = JSON.parse;
    JSON.parse = function parsePlayerJSON(text, reviver) {
        const value = Reflect.apply(parse, this, arguments);
        if (typeof reviver === "function" || !value || typeof value !== "object")
            return value;
        // Most JSON on a search page is unrelated to playback. Avoid scanning
        // large strings or walking result lists for every parse.
        if (!Object.hasOwn(value, "playabilityStatus") && !Object.hasOwn(value, "playerResponse")
            && !(Array.isArray(value) && typeof text === "string" && text.includes('"playerResponse"')))
            return value;
        return filterResponse(value);
    };

    const readJSON = Response.prototype.json;
    Response.prototype.json = function json() {
        const result = Reflect.apply(readJSON, this, arguments);
        if (!this.url.startsWith(location.origin + "/youtubei/v1/"))
            return result;
        return result.then(filterResponse);
    };

    // Search-to-watch navigations consume get_watch through Response.body.
    // Filter the player data before those stream readers see the ad schedule.
    const cloneResponse = Response.prototype.clone;
    function preserveResponseMetadata(filtered, original) {
        for (const key of ["url", "type", "redirected"])
            Object.defineProperty(filtered, key, { value: original[key], configurable: true });
        Object.defineProperty(filtered, "clone", {
            configurable: true,
            writable: true,
            value: function clone() {
                return preserveResponseMetadata(Reflect.apply(cloneResponse, this, []), this);
            },
        });
        return filtered;
    }

    async function filterWatchStream(response) {
        const contentType = response.headers.get("Content-Type")?.split(";")[0].trim().toLowerCase();
        if (contentType !== "application/json")
            return response;

        let reader;
        try {
            reader = Reflect.apply(cloneResponse, response, []).body.getReader();
            const decoder = new TextDecoder("utf-8", { fatal: true });
            const maxBytes = 2 * 1024 * 1024;
            let size = 0;
            let text = "";
            for (;;) {
                const { done, value } = await reader.read();
                if (done)
                    break;
                size += value.byteLength;
                if (size > maxBytes) {
                    // The original tee branch still belongs to the page.
                    reader.cancel().catch(() => {});
                    return response;
                }
                text += decoder.decode(value, { stream: true });
            }
            const payload = parse(text + decoder.decode());
            let modified = false;
            for (const entry of Array.isArray(payload) ? payload : [payload]) {
                if (filterPlayer(entry?.playerResponse ?? entry, true))
                    modified = true;
            }
            if (!modified)
                return response;

            const headers = new Headers(response.headers);
            headers.delete("Content-Length");
            headers.delete("Content-Encoding");
            const filtered = new Response(JSON.stringify(payload), {
                status: response.status,
                statusText: response.statusText,
                headers,
            });
            preserveResponseMetadata(filtered, response);
            response.body.cancel().catch(() => {});
            return filtered;
        } catch {
            return response;
        } finally {
            reader?.releaseLock();
        }
    }

    const fetch = window.fetch;
    const watchEndpoint = location.origin + "/youtubei/v1/get_watch";
    window.fetch = function fetchWithWatchFiltering(input) {
        const result = Reflect.apply(fetch, this, arguments);
        // Avoid adding an extra promise to unrelated fetches.
        const url = typeof input === "string" ? input : input instanceof Request ? input.url : input instanceof URL ? input.href : "";
        if (!url.includes("/youtubei/v1/get_watch"))
            return result;
        return result.then(response => {
            if (!response.ok || response.url.split("?")[0] !== watchEndpoint)
                return response;
            return filterWatchStream(response);
        });
    };

    // XHR with responseType="json" parses the body internally, so the page's
    // JSON.parse hook never sees it. Use the native getter first to keep XHR's
    // timing, exceptions and cached response object.
    const xhrPrototype = XMLHttpRequest.prototype;
    const xhrResponse = Object.getOwnPropertyDescriptor(xhrPrototype, "response");
    const playerEndpoint = location.origin + "/youtubei/v1/player";
    Object.defineProperty(xhrPrototype, "response", {
        ...xhrResponse,
        get() {
            const value = Reflect.apply(xhrResponse.get, this, []);
            if (!value || typeof value !== "object" || this.responseType !== "json" || this.readyState !== XMLHttpRequest.DONE)
                return value;
            const url = this.responseURL;
            if (url === playerEndpoint || url.startsWith(playerEndpoint + "?"))
                return filterResponse(value);
            return value;
        },
    });
})();
