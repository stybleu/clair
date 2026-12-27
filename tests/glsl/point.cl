// V0.88 : gl_FragCoord lu dans une fonction ordinaire
def grain(k: float) -> float {
    return fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * k)
}

def trame() -> float {
    return grain(43758.5) if gl_FrontFacing else 0.5
}

@fragment
def f(q: vec2) -> vec4 {
    return vec4(q * trame(), 0, 1)
}
