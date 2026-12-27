// Un module de shaders : importe par module.cl
def grain(p: vec2) -> float {
    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453)
}

def lisse(p: vec2) -> float {
    let i = floor(p)
    let f = fract(p)
    f = f * f * (3 - 2 * f)
    let bas = mix(grain(i), grain(i + vec2(1, 0)), f.x)
    let haut = mix(grain(i + vec2(0, 1)), grain(i + vec2(1, 1)), f.x)
    return mix(bas, haut, f.y)
}
