import matiere
from matiere import grain

@vertex
def place(p: vec2, zoom: uniform[float], q: out[vec2]) -> vec4 {
    q = p / zoom
    return vec4(p, 0, 1)
}

@fragment
def tache(q: vec2, fond: sampler2D) -> vec4 {
    let v = 0.0
    let taille = 1.0
    for k in range(1, 6) {
        v += matiere.lisse(q * taille) / taille
        taille *= 2
        if k == 4 {
            continue
        }
        while taille > 40 {
            taille -= 8
        }
    }
    let c = texture(fond, q).rgb
    if v > 1 {
        c = vec3(0)
    } elif v < 0.2 {
        c.g = grain(q)
    } else {
        c = c * v
    }
    return vec4(c, 1)
}
