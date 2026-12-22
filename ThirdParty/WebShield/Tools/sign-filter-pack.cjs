const {readFileSync} = require("node:fs");
const {createPrivateKey, sign} = require("node:crypto");
require("../Extension/policy.js");
require("../Extension/filter-packs.js");

try {
  const [input, keyFile] = process.argv.slice(2);
  if (!input || !keyFile) throw new Error("Usage: node Tools/sign-filter-pack.cjs payload.json private.pem");
  const document = readFileSync(input);
  const payload = JSON.parse(new TextDecoder("utf-8", {fatal: true}).decode(document));
  ShieldFilterPacks.validatePayload(payload);
  const key = createPrivateKey(readFileSync(keyFile));
  if (key.asymmetricKeyType !== "ec" || key.asymmetricKeyDetails?.namedCurve !== "prime256v1") {
    throw new Error("Use a P-256 EC private key.");
  }
  const release = {
    payload: document.toString("base64url"),
    signature: sign("sha256", document, {key, dsaEncoding: "ieee-p1363"}).toString("base64url")
  };
  const encoded = JSON.stringify(release) + "\n";
  if (Buffer.byteLength(encoded) > ShieldFilterPacks.maxBytes) throw new Error("Update exceeds the extension's file size limit.");
  process.stdout.write(encoded);
} catch (error) {
  process.stderr.write(`Could not sign filter update. ${error.message}\n`);
  process.exitCode = 1;
}
