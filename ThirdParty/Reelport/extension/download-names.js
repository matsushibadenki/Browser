export function responseFilename(header) {
  if (!header || header.length > 8192) return undefined;
  const params = new Map();
  const pattern = /;\s*([^\s=;]+)\s*=\s*(?:"((?:[^"\\]|\\.)*)"|([^;]*))/g;
  for (const [, key, quoted, bare] of header.matchAll(pattern)) {
    const value = quoted === undefined ? bare.trim() : quoted.replace(/\\(.)/g, "$1");
    if (!params.has(key.toLowerCase())) params.set(key.toLowerCase(), value);
  }
  let name = params.get("filename");
  const extended = /^(utf-8|iso-8859-1)'[^']*'(.*)$/i.exec(params.get("filename*") || "");
  if (extended && /^(?:%[\da-f]{2}|[\w!#$&+.^\x60|~-])+$/i.test(extended[2])) {
    try {
      name = extended[1].toLowerCase() === "utf-8" ? decodeURIComponent(extended[2])
        : extended[2].replace(/%([\da-f]{2})/gi, (_, value) => String.fromCharCode(Number.parseInt(value, 16)));
    } catch {
      // Keep the plain filename if the extension could not be decoded.
    }
  }
  const leaf = name?.split(/[\\/]/).pop()?.replace(/[\u0000-\u001f\u007f\u202a-\u202e\u2066-\u2069]/g, "").trim();
  return leaf && !/^\.+$/.test(leaf) ? Array.from(leaf).slice(0, 255).join("") : undefined;
}
