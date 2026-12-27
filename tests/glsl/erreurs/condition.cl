@fragment
def f(w: vec3, nb: uniform[int]) -> vec4 {
    let z = 2 if w.x else 3
    return vec4(1)
}
