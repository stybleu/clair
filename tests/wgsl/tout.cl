// V0.92 : tout ce qu'un shader de Clair sait écrire, traduit en WGSL (et en GLSL pour les @vertex et @fragment)

def hasard(p: vec2) -> float {
    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453)
}

// gl_FragCoord et gl_FrontFacing lus dans une fonction ordinaire
def trame(k: float) -> float {
    let j = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))))
    return j * k if gl_FrontFacing else 0.5
}

def tourne(m: mat3, v: vec3, sortie_: out[vec3]) -> mat3 {
    let n = inverse(m) * 2
    n = n / 2
    n += mat3(1)
    sortie_ = n * v + mat3(mat4(m)) * v
    let q = mat2(v.xy, 1, 0)
    sortie_.xy += q * vec2(1)
    return transpose(n) - 0.5
}

def compte(p: vec3, n: int) -> int {
    let k = 0
    let i = n
    while i > 0 {
        i -= 1
        if i % 3 == 0 {
            continue
        }
        k += i
        if k > 40 {
            break
        }
    }
    return k
}

@vertex
def sommet(p: vec2, teinte: vec3, decal: uniform[vec2], tailles: uniform[float[4]], relief: sampler2D,
           uv: out[vec2], couleur: out[vec3], numero: out[int]) -> vec4 {
    uv = p * 0.5 + 0.5
    couleur = teinte * tailles[gl_InstanceID % 4]
    numero = gl_VertexID
    let h = textureLod(relief, uv, 0).r
    gl_PointSize = 3
    return vec4(p + decal, h * 0.1, 1)
}

@fragment
def fragment(uv: vec2, couleur: vec3, numero: int, jour: uniform[bool], fort: uniform[bvec2],
             lampes: uniform[vec3[3]], poses: uniform[mat2[2]], matiere: uniform[mat3], niveau: uniform[int],
             plat: sampler2D, ciel: samplerCube, volume: sampler3D, couches: sampler2DArray, ombre: sampler2DShadow,
             etiquettes: isampler2D, comptes: usampler2D, profondeur_: out[vec4]) -> vec4 {
    let c = texture(plat, uv).rgb
    c += texture(ciel, vec3(uv, 1)).rgb * 0.1
    c += texture(volume, vec3(uv, 0.5), 1).rgb * 0.1
    c += texture(couches, vec3(uv, 2)).rgb * 0.1
    let o = texture(ombre, vec3(uv, 0.5)) + textureLod(ombre, vec3(uv, 0.4), 0)
    let e = texelFetch(etiquettes, ivec2(gl_FragCoord.xy), 0).x + texture(etiquettes, uv).y
    let k = texelFetch(comptes, ivec2(3, 4), niveau) & uvec4(255)
    let t3 = textureSize(volume, 0) + textureSize(couches, 0)
    let t2 = textureSize(plat, niveau) - ivec2(1) + textureSize(ciel, 0)
    let cf = texelFetch(couches, ivec3(t2, 1), 0) + texelFetch(volume, t3, 0)
    for l in lampes {
        c += l * 0.1
    }
    for i in range(len(lampes)) {
        c.stp = c.stp * 0.9 + lampes[i].zyx * 0.01
    }
    let m = poses[0] * poses[1] + mat2(2)
    let r = matiere * c
    let tourne_ = vec3(0)
    let a = tourne(matiere, c, tourne_)
    let pas = step(0.5, c) + smoothstep(0, 1, c) * min(c, 0.5) + max(0.25, c) + clamp(c, 0, 1)
    let mo = mod(c, 0.3) + mod(uv.x, 2)
    let b = lessThan(c, vec3(0.5))
    let choix = mix(c, vec3(1), b)
    let tout = all(b) or any(greaterThanEqual(uv, vec2(0.1)))
    let pareil = c == r and uv != vec2(0)
    let bits = uvec3(numero) ^ (uvec3(7) << 2) | (uvec3(k.xyz) & 15)
    let decale = numero << niveau >> 1
    let nombre = dot(uv.x, uv.y) + float(c) + vec2(r.xyz.zyx.xy).y + vec4(r, 1).zyxw.x + float(ivec3(c).x) + float(e) + float(bits.x)
    let x = dot(m * uv, vec2(1)) + o + nombre + float(decale + compte(c, numero))
    let lum = 1.0 if jour else 0.2
    if fort.x and not fort.y {
        lum *= 2
    } elif niveau > 2 {
        discard()
    } else {
        lum = (lum + 1) * 0.5
    }
    gl_FragDepth = gl_FragCoord.z * 0.5
    profondeur_ = vec4(a[0] + choix * float(tout) + float(pareil), x + trame(2) + gl_PointCoord.x)
    return vec4(c * lum + pas * 0.01 + mo * 0.01 + tourne_ * 0.01 + cf.rgb * 0.001, 1)
}

@fragment
def simple(uv: vec2) -> vec4 {
    let p = uv * 2 - 1
    let d = length(p)
    return vec4(vec3(smoothstep(1, 0.98, d)) * hasard(uv), 1)
}

@compute(64)
def double(entree: buffer[float], sortie_: buffer[vec4], facteur: uniform[float], points: buffer[u32]) {
    let i = int(gl_GlobalInvocationID.x)
    if i >= len(entree) {
        return
    }
    sortie_[i] = vec4(entree[i] * facteur, float(gl_LocalInvocationIndex), float(gl_WorkGroupID.x), 1)
    let s: u32 = 0
    for p in points {
        s += p
    }
    sortie_[i].w = float(s)
}

@compute(8, 8)
def image(pixels: buffer[u32], largeur: uniform[int]) {
    let x = gl_GlobalInvocationID.x
    let y = gl_GlobalInvocationID.y
    pixels[int(y) * largeur + int(x)] = x ^ y
}
