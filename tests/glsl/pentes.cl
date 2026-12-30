// V0.93 : textureGrad, une texture lue avec ses deux pentes, là où la carte graphique ne peut pas les deviner

// Une image tournée d'un quart de tour à chaque case : les pentes tournent avec elle, et la couture disparaît
def tourne(v: vec2, k: float) -> vec2 {
    let a = k * 1.5707963
    return vec2(v.x * cos(a) - v.y * sin(a), v.x * sin(a) + v.y * cos(a))
}

def sans_couture(t: sampler2D, p: vec2, dx: vec2, dy: vec2) -> vec4 {
    let c = floor(p)
    let k = floor(mod(c.x + 2 * c.y, 4))
    return textureGrad(t, tourne(p - c - 0.5, k) + 0.5, tourne(dx, k), tourne(dy, k))
}

@fragment
def pentes(q: vec2, dalles: uniform[sampler2D], ciel: uniform[samplerCube], bruit: uniform[sampler3D], couches: uniform[sampler2DArray]) -> vec4 {
    let p = q * 8.0
    let sol = sans_couture(dalles, p, dFdx(p), dFdy(p))
    let d = vec3(q, 1)
    let haut = textureGrad(ciel, d, dFdx(d), dFdy(d))
    let grain = textureGrad(bruit, d, vec3(0), vec3(0.01)).r
    return (sol + haut + textureGrad(couches, vec3(p, 2), dFdx(p), dFdy(p))) * grain
}
