// V0.92 : la même image en WebGL 2 et en WebGPU, comparée point par point (outil de vérification)

def tache(p: vec2, centre: vec2, r: float) -> float {
    return smoothstep(r, r * 0.8, distance(p, centre))
}

def lumiere(n: vec3, soleil: vec3, reflet: out[float]) -> float {
    reflet = pow(max(dot(reflect(-soleil, n), vec3(0, 0, 1)), 0), 16)
    return max(dot(n, soleil), 0)
}

@vertex
def plein(p: vec2, zoom: uniform[float], uv: out[vec2], ou: out[vec3]) -> vec4 {
    uv = p * 0.5 + 0.5
    ou = vec3(p * zoom, 1 - length(p) * 0.3)
    return vec4(p, 0.5, 1)
}

@fragment
def motif(uv: vec2, ou: vec3, tourne: uniform[mat3], lampes: uniform[vec3[3]], poids: uniform[float[3]],
          inverse_: uniform[bool], marches: uniform[int], damier: sampler2D, grille: sampler2D) -> vec4 {
    let c = vec3(0)
    for i in range(3) {
        c += lampes[i] * poids[i] * tache(uv, vec2(0.2 + 0.3 * i, 0.5), 0.15)
    }
    let n = normalize(tourne * vec3(uv * 2 - 1, 1))
    let reflet = 0.0
    let l = lumiere(n, normalize(vec3(0.3, 0.5, 1)), reflet)
    c += vec3(l * 0.3 + reflet * 0.5)
    let m = inverse(tourne) * tourne
    c.r += abs(m[0][0] - 1) * 10
    let bande = mod(floor(gl_FragCoord.y / 8), 2.0)
    c.g += bande * 0.1
    let bord = 1.0 if gl_FragCoord.x < 6 and gl_FragCoord.y < 12 else 0.0
    c.b += bord
    let t = texture(damier, uv * 2).rgb
    let g = texelFetch(grille, ivec2(int(uv.x * 4), int(uv.y * 4)), 0).r
    c = mix(c, t, 0.25) + vec3(0, g * 0.2, 0)
    let k = marches
    let s = 0
    while k > 0 {
        k -= 1
        s += k % 2
    }
    c.r += float(s) * 0.05
    c = 1 - c if inverse_ else c
    let face = 0.0 if gl_FrontFacing else 1.0
    return vec4(clamp(c + vec3(face) + ou * 0.001, 0, 1), 1)
}

def remplit(a: vec3, b: out[vec3]) {
    b = a.zyx * 0.5
    b.st = b.ts
}

def passe(a: vec3, b: out[vec3]) -> float {
    remplit(a, b)
    return b.x
}

@fragment
def calcul(uv: vec2, ou: vec3, cam: uniform[mat4], poses: uniform[mat2[2]], graine: uniform[u32], decale: uniform[int],
           drapeaux: uniform[bvec3]) -> vec4 {
    let m4 = cam * inverse(cam)
    let m3 = mat3(cam) + 0.25
    let m = mat4(m3) / 2
    m = m - mat4(1) * 0.5
    let q = (poses[0] + poses[1]) / poses[1] + 1 / poses[0]
    let v = vec3(uv, 0.5)
    let r = mod(v * 3, vec3(1.7)) + mod(v, 0.4)
    let s = step(0.5, v) * smoothstep(0.2, 0.8, v) + min(v, 0.3) + max(0.6, v)
    let b = lessThan(v, vec3(0.4))
    let c = mix(v, vec3(1, 0, 0), b)
    let n = uvec3(vec3(uv, 0.5) * 255) ^ (uvec3(graine) << decale)
    let h = (n.x * 747796405 + 2891336453) >> 3
    let k = ivec2(uv * 40) % 3 - 1
    let w = vec3(0)
    let x = passe(v, w)
    let t = vec4(v, 1).zyxw
    let ok = 1.0 if drapeaux.x and (drapeaux.y or not drapeaux.z) else 0.0
    let col = fract(vec3(m4[1][1] + m4[0][1], m3[2][0], m[3][3] + q[1][0] * 0.1))
    col += fract(r + s + c) * 0.2 + vec3(float(h % 256) / 255, float(k.x + k.y) * 0.1, x) * 0.3 + w * 0.1
    col.gb += vec2(t.zw) * 0.05 + vec2(ok, float(determinant(q)) * 0.01)
    return vec4(fract(col), 1)
}

// V0.89 à V0.91 : demi, une table de la page lue par une fonction, des tables constantes
table TEINTES: vec3 = [vec3(1.0, 0.2, 0.1), vec3(0.1, 0.4, 1.0), vec3(0.2, 0.9, 0.3), vec3(0.5)]
table POIDS: float = [[0.25, 0.75], [1.0, -0.5]]

def lit(l: float, t: vec3[4]) -> vec3 {
    let i = min(int(l * 3.0), 2)
    return mix(t[i], t[i + 1], l * 3.0 - float(i))
}

def adoucis(c: demi3, k: demi) -> demi3 {
    return c * c * (3.0 - 2.0 * c) * k
}

@fragment
def tables_(uv: vec2, ou: vec3, jour: uniform[vec3[4]], nuit: uniform[vec3[4]]) -> vec4 {
    let k = int(uv.x * 4)
    let c = mix(lit(uv.y, jour), lit(uv.x, nuit), 0.5) * POIDS[k % 2][1] + TEINTES[k] * POIDS[1][0]
    let d: demi3 = adoucis(clamp(c, 0, 1), 0.9)
    return vec4(fract(d + ou * 0.001), 1)
}
