(() => {
  "use strict";

  const alarmName = "webShieldFilterUpdate";
  const interval = 24 * 60 * 60 * 1000;

  function feedURL(input) {
    if (typeof input !== "string" || input.length > 2048) return "";
    try {
      const url = new URL(input.trim());
      return url.protocol === "https:" && !url.username && !url.password && !url.href.includes("#") ? url.href : "";
    } catch {
      return "";
    }
  }

  async function download(url) {
    const address = feedURL(url);
    if (!address || address !== url) throw new Error("invalidFeed");
    const signal = AbortSignal.timeout(12000);
    const maxBytes = globalThis.ShieldFilterPacks.maxBytes;
    let size = 0;
    const chunks = [];
    try {
      const response = await fetch(url, {
        credentials: "omit", referrerPolicy: "no-referrer", redirect: "error", cache: "no-store", signal
      });
      if (!response.ok) {
        response.body?.cancel().catch(() => {});
        throw new Error("feedHttp");
      }
      if (response.redirected || response.url !== url || !response.body) throw new Error("feedNetwork");
      if (Number(response.headers.get("Content-Length")) > maxBytes) {
        response.body.cancel().catch(() => {});
        throw new Error("invalidPack");
      }
      const reader = response.body.getReader();
      while (true) {
        const {done, value} = await reader.read();
        if (done) break;
        size += value.byteLength;
        if (size > maxBytes) {
          reader.cancel().catch(() => {});
          throw new Error("invalidPack");
        }
        chunks.push(value);
      }
    } catch (error) {
      if (signal.aborted) throw new Error("feedTimeout");
      if (["feedHttp", "invalidPack"].includes(error.message)) throw error;
      throw new Error("feedNetwork");
    }
    const bytes = new Uint8Array(size);
    let offset = 0;
    for (const chunk of chunks) {
      bytes.set(chunk, offset);
      offset += chunk.byteLength;
    }
    try {
      return new TextDecoder("utf-8", {fatal: true}).decode(bytes);
    } catch {
      throw new Error("invalidPack");
    }
  }

  globalThis.ShieldFilterUpdates = {alarmName, interval, feedURL, download};
})();
