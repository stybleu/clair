def grain() -> float {
    return fract(gl_FragCoord.x)
}

@vertex
def place(p: vec2) -> vec4 {
    return vec4(p * grain(), 0, 1)
}
