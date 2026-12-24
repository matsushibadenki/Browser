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

    function filterWatchStream(response) {
        const contentType = response.headers.get("Content-Type")?.split(";")[0].trim().toLowerCase();
        if (contentType !== "application/json" || !response.body)
            return response;

        const decoder = new TextDecoder("utf-8", { fatal: true });
        const encoder = new TextEncoder();
        const maxObjectBytes = 2 * 1024 * 1024;
        let fragments = [];
        let bufferedSize = 0;
        let buffering = false;
        let depth = 0;
        let quoted = false;
        let escaped = false;
        let arrayRoot = false;
        let sawRoot = false;
        let passthrough = false;
        let expectingMemberName = false;
        let memberName = null;
        let mightContainPlayer = false;

        function flushOriginal(controller) {
            for (const fragment of fragments)
                controller.enqueue(fragment);
            fragments = [];
            bufferedSize = 0;
        }

        function enqueuePlayerObject(controller) {
            if (!mightContainPlayer) {
                flushOriginal(controller);
                return;
            }

            let bytes = fragments[0];
            if (fragments.length > 1) {
                bytes = new Uint8Array(bufferedSize);
                let offset = 0;
                for (const fragment of fragments) {
                    bytes.set(fragment, offset);
                    offset += fragment.byteLength;
                }
            }
            fragments = [];
            bufferedSize = 0;
            let output = bytes;
            try {
                const object = parse(decoder.decode(bytes));
                if (filterPlayer(object?.playerResponse ?? object, true))
                    output = encoder.encode(JSON.stringify(object));
            } catch {
                // Let the site's parser see the original bytes on failure.
            }
            controller.enqueue(output);
        }

        const filter = new TransformStream({
            transform(chunk, controller) {
                if (passthrough) {
                    controller.enqueue(chunk);
                    return;
                }

                let start = 0;
                for (let i = 0; i < chunk.length; ++i) {
                    if (buffering && bufferedSize + i - start >= maxObjectBytes) {
                        flushOriginal(controller);
                        controller.enqueue(chunk.subarray(start));
                        passthrough = true;
                        return;
                    }

                    const byte = chunk[i];
                    if (!sawRoot) {
                        if (byte === 0x20 || byte === 0x09 || byte === 0x0A || byte === 0x0D)
                            continue;
                        sawRoot = true;
                        arrayRoot = byte === 0x5B;
                        if (!arrayRoot && byte !== 0x7B) {
                            controller.enqueue(chunk);
                            passthrough = true;
                            return;
                        }
                    }

                    if (quoted) {
                        if (escaped) {
                            escaped = false;
                        } else if (byte === 0x5C) {
                            escaped = true;
                            // An escaped member name could decode to a player key.
                            if (memberName !== null)
                                mightContainPlayer = true;
                            memberName = null;
                        } else if (byte === 0x22) {
                            quoted = false;
                            if (memberName === "playerResponse" || memberName === "playabilityStatus")
                                mightContainPlayer = true;
                            memberName = null;
                        } else if (memberName !== null) {
                            memberName = memberName.length < "playabilityStatus".length
                                ? memberName + String.fromCharCode(byte)
                                : null;
                        }
                        continue;
                    }
                    if (byte === 0x22) {
                        quoted = true;
                        if (expectingMemberName) {
                            if (!mightContainPlayer)
                                memberName = "";
                            expectingMemberName = false;
                        }
                    } else if (byte === 0x7B || byte === 0x5B) {
                        if (byte === 0x7B && depth === (arrayRoot ? 1 : 0)) {
                            if (i > start)
                                controller.enqueue(chunk.subarray(start, i));
                            start = i;
                            buffering = true;
                            expectingMemberName = true;
                            mightContainPlayer = false;
                        }
                        ++depth;
                    } else if (byte === 0x7D || byte === 0x5D) {
                        --depth;
                        if (buffering && depth === (arrayRoot ? 1 : 0)) {
                            const fragment = chunk.subarray(start, i + 1);
                            fragments.push(fragment);
                            bufferedSize += fragment.byteLength;
                            enqueuePlayerObject(controller);
                            buffering = false;
                            expectingMemberName = false;
                            start = i + 1;
                        }
                    } else if (byte === 0x2C && buffering && depth === (arrayRoot ? 2 : 1)) {
                        expectingMemberName = true;
                    }
                }
                if (start < chunk.length) {
                    const fragment = chunk.subarray(start);
                    if (buffering) {
                        fragments.push(fragment);
                        bufferedSize += fragment.byteLength;
                    } else {
                        controller.enqueue(fragment);
                    }
                }
            },
            flush: flushOriginal,
        });

        const headers = new Headers(response.headers);
        headers.delete("Content-Length");
        headers.delete("Content-Encoding");
        const filtered = new Response(response.body.pipeThrough(filter), {
            status: response.status,
            statusText: response.statusText,
            headers,
        });
        return preserveResponseMetadata(filtered, response);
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
