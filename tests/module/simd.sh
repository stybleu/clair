#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
d=$(mktemp -d "$PWD/build/simd.XXXXXX")
trap 'rm -rf "$d"' EXIT
source_cl=tests/module/relief.cl

for ext in js wasm; do
    ./build/clair "$source_cl" --module -o "$d/standard.$ext"
    ./build/clair "$source_cl" --module --simd-auto -o "$d/auto.$ext"
    ./build/clair "$source_cl" --module --simd -o "$d/vector.$ext"
    ./build/clair "$source_cl" --module --no-simd -o "$d/scalar.$ext"
done
cmp "$d/standard.wasm" "$d/scalar.wasm"
cmp "$d/auto.wasm" "$d/scalar.wasm"
if command -v llvm-objdump >/dev/null; then
    llvm-objdump -d "$d/vector.wasm" > "$d/vector.txt"
    grep -q 'f32x4\.mul' "$d/vector.txt"
    grep -q 'f64x2\.mul' "$d/vector.txt"
    llvm-objdump -d "$d/scalar.wasm" > "$d/scalar.txt"
    if grep -Eq 'v128|f32x4|f64x2' "$d/scalar.txt"; then exit 1; fi
fi
reject() {
    if ./build/clair "$source_cl" "$@" -o "$d/bad.js" 2>"$d/error"; then
        echo "Option acceptée à tort $*" >&2
        exit 1
    fi
    grep -q -- '--simd' "$d/error"
}
reject --module --simd --no-simd
reject --module --simd-auto --simd
reject --module --no-simd --simd-auto
reject --simd
reject --simd-auto
reject --no-simd
reject --module --wgsl --no-simd
node tests/module/simd.js "$d" "$@"
