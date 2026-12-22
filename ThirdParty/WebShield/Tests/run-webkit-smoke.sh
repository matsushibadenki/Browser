#!/bin/bash
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
resources=${1:-"$root/Extension"}
work=$(mktemp -d -t webshield-smoke)
server_pid=
cleanup() {
  if [[ -n "$server_pid" ]]; then
    kill "$server_pid" 2>/dev/null || true
    wait "$server_pid" 2>/dev/null || true
  fi
  rm -rf "$work"
}
trap cleanup EXIT

node - "$work" <<'JS'
const fs = require("node:fs");
const path = require("node:path");
const crypto = require("node:crypto");
const folder = process.argv[2];
const pair = crypto.generateKeyPairSync("ec", {namedCurve: "prime256v1"});
fs.writeFileSync(path.join(folder, "public.pem"), pair.publicKey.export({type: "spki", format: "pem"}));
for (const version of [1, 2]) {
  const payload = Buffer.from(JSON.stringify({
    format: 1, source: "test-publisher", version,
    ads: version === 1 ? ["127.0.0.1"] : [], trackers: version === 2 ? ["127.0.0.1"] : []
  }));
  const signature = crypto.sign("sha256", payload, {key: pair.privateKey, dsaEncoding: "ieee-p1363"});
  fs.writeFileSync(path.join(folder, `release-${version}.json`), JSON.stringify({
    payload: payload.toString("base64url"), signature: signature.toString("base64url")
  }));
}
JS
swiftc -module-cache-path "$work/modules" "$root/Tests/webkit-smoke.swift" -o "$work/webkit-smoke"
python3 "$root/Tests/site-fixtures.py" > "$work/server.log" 2>&1 &
server_pid=$!
sleep 1
if ! kill -0 "$server_pid" 2>/dev/null; then cat "$work/server.log"; exit 1; fi
if [[ $# -gt 1 ]]; then
  "$work/webkit-smoke" "$resources" "$work" "$2"
else
  "$work/webkit-smoke" "$resources" "$work"
fi
