#!/bin/bash
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
VENV_PY="/Users/stef/src/ArcaneLantern/a1ii-work/venv/bin/python"
OUT="$ROOT/build/libJit_a1m2_doom_recon.so"

mkdir -p "$ROOT/build"

"$VENV_PY" -m ziglang cc \
    -target aarch64-linux-gnu.2.25 \
    -std=gnu11 -O1 -Wall -Wextra -Werror \
    -fPIC -shared -nostdlib -ffreestanding \
    -fno-stack-protector -fno-builtin -fno-asynchronous-unwind-tables \
    -Wl,-soname,libJit.so -Wl,--no-undefined -Wl,-z,now -g0 -s \
    -Wl,-z,max-page-size=4096 \
    "$HERE/doom_recon.c" -o "$OUT"

SIZE=$(stat -f%z "$OUT" 2>/dev/null || stat -c%s "$OUT")
SHA=$(shasum -a 256 "$OUT" | awk '{print $1}')
echo "Built $OUT"
echo "  size:   $SIZE bytes (limit: 50000 bytes for single USB packet)"
echo "  sha256: $SHA"
if [ "$SIZE" -gt 50000 ]; then
    echo "ERROR: $OUT exceeds 50 KB single-packet limit!" >&2
    exit 1
fi
