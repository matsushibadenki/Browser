#!/bin/bash
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
resources=${1:-"$root/Extension"}
work=$(mktemp -d -t webshield-catalogue)
server_pid=
cleanup() {
  if [[ -n "$server_pid" ]]; then
    kill "$server_pid" 2>/dev/null || true
    wait "$server_pid" 2>/dev/null || true
  fi
  rm -rf "$work"
}
trap cleanup EXIT

node "$root/Tests/catalogue-candidates.cjs" > "$work/variants.json"
swiftc -module-cache-path "$work/modules" "$root/Tests/catalogue-smoke.swift" -o "$work/catalogue-smoke"
python3 "$root/Tests/catalogue-proxy.py" "$work/port" > "$work/proxy.log" 2>&1 &
server_pid=$!
for _ in {1..20}; do
  if [[ -s "$work/port" ]]; then break; fi
  sleep 0.1
done
if [[ ! -s "$work/port" ]]; then cat "$work/proxy.log"; exit 1; fi
"$work/catalogue-smoke" "$resources" "$work/variants.json" "$(cat "$work/port")" ||
  { tail -80 "$work/proxy.log"; exit 1; }
