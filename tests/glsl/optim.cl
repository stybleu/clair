// Les fonctions doivent rester accessibles sous les deux noms.
@fragment
def premier(q: vec2) -> vec4 {
    let clair_calc_1 = 0.1
    let r = length(q) + length(q)
    let poids = clamp(r, 0.0, 1.0)
    let k = 0.25 if q.x > 0 else 0.75
    return vec4(mix(k, clair_calc_1, poids), r, 0, 1)
}

@fragment
def second(q: vec2) -> vec4 {
    let clair_calc_1 = 0.1
    let r = length(q) + length(q)
    let poids = clamp(r, 0.0, 1.0)
    let k = 0.25 if q.x > 0 else 0.75
    return vec4(mix(k, clair_calc_1, poids), r, 0, 1)
}

def donne(x: out[float]) -> float {
    x = 1.0
    return 0.5
}

@fragment
def prudent(q: vec2, t: sampler2D) -> vec4 {
    let precis: float = clamp(q.x, 0.0, 1.0)
    let modifie = smoothstep(0.0, 1.0, q.y)
    modifie += q.x
    let position = clamp(q.x, 0.0, 1.0)
    let a = 1.0 / q.x if q.x != 0.0 else 0.0
    let b = sqrt(q.y) + sqrt(q.y) if q.y > 0 else 0.0
    let z = donne(modifie) + donne(modifie)
    let c = texture(t, q) if q.x > 0 else vec4(0)
    return c + vec4(mix(a, b, precis), mix(a, b, modifie), z, position)
}
