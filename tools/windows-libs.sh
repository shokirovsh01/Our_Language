#!/usr/bin/env bash
set -eu
bin=zyron-vscode/bin
mkdir -p "$bin" "$bin/share/glib-2.0/schemas" "$bin/lib/gio/modules"
cp build/native/zyron.exe "$bin/"
cp /ucrt64/share/glib-2.0/schemas/gschemas.compiled "$bin/share/glib-2.0/schemas/"
cp /ucrt64/lib/gio/modules/*tls*.dll "$bin/lib/gio/modules/"
declare -A seen
deps() {
  local file
  while read -r file; do
    if [[ -f "/ucrt64/bin/$file" && -z "${seen[$file]:-}" ]]; then
      seen[$file]=1
      cp "/ucrt64/bin/$file" "$bin/"
      deps "$bin/$file"
    fi
  done < <(objdump -p "$1" | awk '/DLL Name:/ {print $3}' | tr -d '\r')
}
for dll in "$bin/zyron.exe" "$bin"/lib/gio/modules/*.dll; do deps "$dll"; done
if [[ -f /ucrt64/etc/ssl/certs/ca-bundle.crt ]]; then
  cp /ucrt64/etc/ssl/certs/ca-bundle.crt "$bin/ca-bundle.crt"
fi
"$bin/zyron.exe" --help
