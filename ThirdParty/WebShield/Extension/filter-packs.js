(() => {
  "use strict";

  const Policy = globalThis.ShieldPolicy;
  const categories = ["ads", "trackers"];
  const maxBytes = 128 * 1024;
  const maxDomains = 256;
  const curve = {name: "ECDSA", namedCurve: "P-256"};
  const algorithm = {name: "ECDSA", hash: "SHA-256"};
  const initial = () => ({source: null, highestVersion: 0, active: null});

  function fail(code = "invalidPack") {
    throw new Error(code);
  }

  function toBase64URL(bytes) {
    let string = "";
    for (const byte of bytes) string += String.fromCharCode(byte);
    return btoa(string).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
  }

  function fromBase64URL(value) {
    if (typeof value !== "string" || !/^[A-Za-z0-9_-]+$/.test(value) || value.length > maxBytes) fail();
    const bytes = Uint8Array.from(atob(value.replace(/-/g, "+").replace(/_/g, "/")), char => char.charCodeAt(0));
    if (toBase64URL(bytes) !== value) fail();
    return bytes;
  }

  function validSource(value) {
    return typeof value === "string" && /^[a-z0-9][a-z0-9.-]{0,63}$/.test(value);
  }

  async function register(id, pem) {
    if (!validSource(id) || typeof pem !== "string" || pem.length > 1000) fail("invalidKey");
    try {
      const parts = /^-----BEGIN PUBLIC KEY-----\s+([A-Za-z0-9+/=\s]+)-----END PUBLIC KEY-----$/.exec(pem.trim());
      if (!parts) fail("invalidKey");
      const bytes = Uint8Array.from(atob(parts[1]), char => char.charCodeAt(0));
      await crypto.subtle.importKey("spki", bytes, curve, false, ["verify"]);
      const fingerprint = Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256", bytes)),
        byte => byte.toString(16).padStart(2, "0")).join("");
      return {id, key: toBase64URL(bytes), fingerprint};
    } catch {
      fail("invalidKey");
    }
  }

  function domainsOverlap(a, b) {
    return Policy.isDomain(a, b) || Policy.isDomain(b, a);
  }

  function validatePayload(payload) {
    if (!payload || payload.format !== 1 || !validSource(payload.source) ||
      !Number.isSafeInteger(payload.version) || payload.version < 1) fail();
    for (const category of categories) {
      if (!Array.isArray(payload[category]) || payload[category].length > maxDomains ||
        payload[category].some(host => typeof host !== "string" || !host.includes(".") || Policy.host(host) !== host)) fail();
    }
    const all = [...payload.ads, ...payload.trackers];
    if (all.length > maxDomains || new Set(all).size !== all.length ||
      payload.ads.some(ad => payload.trackers.some(tracker => domainsOverlap(ad, tracker)))) fail();
    return payload;
  }

  async function verify(text, source) {
    if (!source) fail("sourceRequired");
    if (typeof text !== "string" || new TextEncoder().encode(text).length > maxBytes) fail();
    let envelope, payload, signature, key, bytes;
    try {
      envelope = JSON.parse(text);
      if (!envelope || Object.keys(envelope).length !== 2) fail();
      bytes = fromBase64URL(envelope.payload);
      signature = fromBase64URL(envelope.signature);
      if (signature.length !== 64) fail();
      key = await crypto.subtle.importKey("spki", fromBase64URL(source.key), curve, false, ["verify"]);
      payload = validatePayload(JSON.parse(new TextDecoder("utf-8", {fatal: true}).decode(bytes)));
    } catch {
      fail();
    }
    if (payload.source !== source.id) fail("wrongSource");
    if (!await crypto.subtle.verify(algorithm, key, signature, bytes)) fail("badSignature");
    return {release: JSON.stringify({payload: envelope.payload, signature: envelope.signature}), payload};
  }

  function catalogue(payload) {
    const builtin = Policy.destinations;
    if (!payload) return builtin;
    return Object.fromEntries(categories.map(category => {
      const other = category === "ads" ? "trackers" : "ads";
      const additions = payload[category].filter(host => !Policy.scopedDomains.some(domain => domainsOverlap(host, domain)) &&
        !builtin[category].some(domain => Policy.isDomain(host, domain)) &&
        !builtin[other].some(domain => domainsOverlap(host, domain)));
      return [category, [...builtin[category], ...additions]];
    }));
  }

  globalThis.ShieldFilterPacks = {initial, catalogue, maxBytes, register, validatePayload, verify};
})();
