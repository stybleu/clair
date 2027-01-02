#!/usr/bin/env bash
clear 2>/dev/null || true
set -euo pipefail
cd "$(dirname "$0")/../.."
d=$(mktemp -d "$PWD/build/glsl-opt.XXXXXX")
trap 'rm -rf "$d"' EXIT
source_cl=tests/glsl/optim.cl
./build/clair "$source_cl" --glsl --glsl-opt --glsl-mediump --glsl-report -o "$d/optim.js" 2>"$d/stats"
grep -q 'GLSL shaders=3 unique=2' "$d/stats"
grep -q 'prudent .*branches=3 .*textures=1 shared=0 selects=0 mediump_auto=0' "$d/stats"
grep -q 'premier .*branches=0 .*shared=1 selects=1 mediump_auto=1' "$d/stats"
grep -Fq 'float clair_calc_2 = length(q);' "$d/optim.js"
grep -Fq 'mix(0.75, 0.25, q.x > 0.0)' "$d/optim.js"
grep -Fq 'mediump float poids' "$d/optim.js"
grep -Fq 'sqrt(q.y) + sqrt(q.y)' "$d/optim.js"
grep -Fq 'donne(modifie) + donne(modifie)' "$d/optim.js"
grep -Fq '? texture(t, q)' "$d/optim.js"
[ "$(grep -c '#version' "$d/optim.js")" = 2 ]
./build/clair "$source_cl" --glsl --glsl-opt -o "$d/shaders"
cmp "$d/shaders/premier.frag" "$d/shaders/second.frag"
grep -Fq 'float poids' "$d/shaders/premier.frag"
if grep -q 'mediump' "$d/shaders/premier.frag"; then exit 1; fi
./build/clair "$source_cl" --glsl --glsl-mediump -o "$d/precision.js"
grep -q 'mediump float poids' "$d/precision.js"
[ "$(grep -c '#version' "$d/precision.js")" = 3 ]
for flag in --glsl-opt --glsl-mediump --glsl-report; do
    if ./build/clair "$source_cl" --wgsl "$flag" --check 2>"$d/error"; then exit 1; fi
    grep -q 'require --glsl' "$d/error"
done
{
    echo '@fragment'
    echo 'def lourd(q: vec2, t: sampler2D) -> vec4 {'
    echo '    let c = vec4(0)'
    for ((i=0;i<16;i++)); do echo '    c += texture(t, q)'; done
    echo '    return c'
    echo '}'
} > "$d/lourd.cl"
./build/clair "$d/lourd.cl" --glsl --glsl-report --check 2>"$d/stats"
grep -q 'warning lourd .*textures=16' "$d/stats"
if command -v node >/dev/null; then node tests/glsl/cache.js "$d/optim.js"; fi
echo 'GLSL_095=OK'
