def touche(x: out[float]) -> float {
    x = 0.75
    return x
}

@fragment
def masque(p: vec2, t: sampler2D) -> vec4 {
    let absent = textureLod(t, p, 3.0)
    let poids = length(p) + length(p)
    let col = textureLod(t, p, 0.0)
    if p.x < 0.0 {
        return vec4(0.0)
    }
    return col * poids
}

@fragment
def garde(p: vec2, t: sampler2D) -> vec4 {
    let u = p.x
    let effet = touche(u)
    let derivee = fwidth(p.y)
    let niveau = texture(t, p)
    let besoin = sqrt(abs(u))
    if u < 0.0 {
        return vec4(besoin)
    }
    return niveau * derivee
}

@fragment
def change(p: vec2) -> vec4 {
    let u = p.x
    let avant = abs(u)
    if touche(u) < 0.0 {
        return vec4(0.0)
    }
    return vec4(avant)
}

@fragment
def abandon(p: vec2) -> vec4 {
    let couleur = normalize(vec3(p, 1.0))
    if p.y < 0.0 {
        discard()
    }
    return vec4(couleur, 1.0)
}

@fragment
def octaves(p: vec2) -> vec4 {
    let v = 0.0
    for i in range(4) {
        let q = length(p) + float(i)
        if p.x < 0.0 {
            continue
        }
        let z = abs(q)
        if p.y < 0.0 {
            break
        }
        v += z
    }
    return vec4(v)
}
