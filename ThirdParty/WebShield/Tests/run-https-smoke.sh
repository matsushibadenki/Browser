#!/bin/bash
set -euo pipefail

cd "$(dirname "$0")/.."
work=$(mktemp -d -t webshield-https)
trap 'rm -rf "$work"' EXIT

openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 1 \
  -subj /CN=localhost -addext subjectAltName=IP:127.0.0.1 \
  -keyout "$work/key.pem" -out "$work/cert.pem" > "$work/openssl.log" 2>&1 ||
  { cat "$work/openssl.log"; exit 1; }
NODE_EXTRA_CA_CERTS="$work/cert.pem" node - "$work" <<'JS'
const https = require("node:https");
const {readFileSync} = require("node:fs");
const {generateKeyPairSync, sign} = require("node:crypto");
const assert = require("node:assert/strict");
require("./Extension/policy.js");
require("./Extension/filter-packs.js");
require("./Extension/filter-updates.js");

const {privateKey, publicKey} = generateKeyPairSync("ec", {namedCurve: "prime256v1"});
const payload = Buffer.from(JSON.stringify({
  format: 1, source: "test", version: 1, ads: ["ads.example.test"], trackers: []
}));
const body = JSON.stringify({
  payload: payload.toString("base64url"),
  signature: sign("sha256", payload, {key: privateKey, dsaEncoding: "ieee-p1363"}).toString("base64url")
});
const directory = process.argv[2];
const server = https.createServer({
  key: readFileSync(directory + "/key.pem"),
  cert: readFileSync(directory + "/cert.pem")
}, (req, res) => {
  assert.equal(req.headers.cookie, undefined);
  assert.equal(req.headers.referer, undefined);
  switch (req.url) {
    case "/release":
      res.setHeader("Content-Type", "application/json");
      res.end(body);
      break;
    case "/redirect":
      res.writeHead(302, {Location: "/release"}).end();
      break;
    default:
      res.writeHead(503).end();
  }
});

server.listen(0, "127.0.0.1", async () => {
  try {
    const root = `https://127.0.0.1:${server.address().port}`;
    const publisher = await ShieldFilterPacks.register("test", publicKey.export({type: "spki", format: "pem"}));
    const release = await ShieldFilterUpdates.download(root + "/release");
    assert.equal((await ShieldFilterPacks.verify(release, publisher)).payload.version, 1);
    await assert.rejects(ShieldFilterUpdates.download(root + "/redirect"), /feedNetwork/);
    await assert.rejects(ShieldFilterUpdates.download(root + "/offline"), /feedHttp/);
    console.log("PASS: signed release over HTTPS, redirect rejection, HTTP error");
  } catch (error) {
    console.error(error);
    process.exitCode = 1;
  } finally {
    server.close();
  }
});
JS
