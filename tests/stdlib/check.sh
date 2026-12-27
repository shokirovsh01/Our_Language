#!/usr/bin/env bash
set -euo pipefail
root=$PWD
vm=$(realpath "${ZYRON_BIN:-build/native/zyron}")
tmp=$(mktemp -d)
cleanup() {
    for pid in $(jobs -pr); do kill "$pid" 2>/dev/null || true; done
    rm -rf -- "$tmp"
}
trap cleanup EXIT
export G_DEBUG=fatal-criticals ZY_TEST=yes NO_PROXY=127.0.0.1
ldd "$vm" > "$tmp/links"
if grep -Ei 'libpython|not found' "$tmp/links"; then exit 1; fi
PATH= "$vm" run examples/stdlib/demo.zy -I stdlib | grep -Fx '{"results": [9, 4]}'
mkdir "$tmp/run" "$tmp/exec"
for file in stdlib/*.zy; do
    "$vm" compile "$file" -o "$tmp/exec/$(basename "$file")bc"
done
printf '%s\n' caught 'invalid token' 'invalid token' protected unequal 'invalid key' passed > "$tmp/expected"
for mode in run exec; do
    cd "$tmp/$mode"
    web=$((20000 + RANDOM % 8000))
    tcp=$((30000 + RANDOM % 8000))
    printf 'x = 10\n' > demo.zy
    printf 'use zyweb\nzyweb.serve({"/": 42}, %d, 2)\n' "$web" > server.zy
    sed -e "s/TCPPORT/$tcp/g" -e "s/WEBPORT/$web/g" -e "s/MODE/$mode/g" \
        "$root/tests/stdlib/all.zy.in" > main.zy
    suffix=zy
    dirs=(-I "$root/stdlib")
    if [[ $mode == exec ]]; then
        suffix=zybc
        dirs=()
        "$vm" compile server.zy
        "$vm" compile main.zy
    fi
    socat TCP-LISTEN:"$tcp",bind=127.0.0.1,reuseaddr EXEC:/bin/cat &
    echo_pid=$!
    timeout 15 "$vm" "$mode" "server.$suffix" "${dirs[@]}" &
    server=$!
    sleep 0.4
    timeout 20 "$vm" "$mode" "main.$suffix" "${dirs[@]}" > result
    diff -u "$tmp/expected" result
    wait "$server"
    wait "$echo_pid"
    echo "$mode PASS native modules"
done
