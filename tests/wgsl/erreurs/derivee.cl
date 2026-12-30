def pente(x: float) -> float {
    return dFdx(x)
}

@vertex
def v(p: vec2) -> vec4 {
    return vec4(p, pente(p.x), 1)
}
