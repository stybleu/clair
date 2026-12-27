from math import pi
// Un shader de sommets, un shader de couleurs, et les fonctions qu'ils partagent (V0.87)

def bruit(p: vec3) -> float {
    return fract(sin(dot(p, vec3(12.9, 78.2, 37.7))) * 43758.5)
}

def lumiere(p: vec3, clair: out[vec3], carte: sampler3D) -> float {
    let s = 0.0
    for i in range(4) {
        s += bruit(p * (i + 1)) / (i + 1)
        if s > 3 {
            break
        }
    }
    clair = texture(carte, p).rgb * 2
    return s % 1.0
}

@vertex
def boule(p: vec2, cam: uniform[mat3], c: uniform[vec3], w: out[vec3]) -> vec4 {
    w = c + vec3(p, 0)
    let v = w * cam
    if gl_VertexID == 7 {
        return vec4(2)
    }
    gl_PointSize = 2 + v.z
    return vec4(v.xy, 0, v.z)
}

@fragment
def disque(w: vec3, lampes: uniform[vec4[8]], nb: uniform[int], carte: sampler3D, detail: out[vec4]) -> vec4 {
    let r = length(w.xy)
    if r > 1 {
        discard()
    }
    let c = vec3(1)
    let g = lumiere(w, c, carte)
    for l in lampes {
        c += l.rgb * l.w
    }
    for k in range(nb - 1, -1, -2) {
        c.xy *= 0.5
    }
    w.x = 3
    let e = c.rgb if g > 0.5 and not (r < 0.2) else vec3(0.2)
    let n = uvec3(3) * 1664525 + 1013904223
    n = n ^ (n >> 16)
    let sample = -(-r) - (g - r) / (2 / g)
    detail = vec4(clamp(e, 0, vec3(1, 2, pi)), min(0, r) + max(n.x, 3))
    return vec4(mix(e, c, 0.5), 1.0 - (r - 0.5) * -g + sample + atan2(w.y, w.x) + int(r) / 2)
}
