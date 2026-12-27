@fragment
def f(w: vec3, nb: uniform[int]) -> vec4 {
    let r = w + mat3(1.0)
    return vec4(1)
}
