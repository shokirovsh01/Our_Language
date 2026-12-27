#!/usr/bin/env bash
set -euo pipefail
vm=$1
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"$vm" compile stdlib/asyncio.zy -o "$tmp/asyncio.zybc"
"$vm" compile tests/asyncio/main.zy -o "$tmp/main.zybc"
timeout 10 "$vm" run tests/asyncio/main.zy -I stdlib > "$tmp/source"
diff -u tests/asyncio/expected.txt "$tmp/source"
timeout 10 "$vm" exec "$tmp/main.zybc" > "$tmp/bytecode"
diff -u "$tmp/source" "$tmp/bytecode"
