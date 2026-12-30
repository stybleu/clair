@fragment
def f(q: vec2, k: uniform[demi]) -> vec4 {
    return vec4(q * k, 0.0, 1.0)
}
