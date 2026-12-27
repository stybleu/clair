def tour(n: int) -> int {
    return tour(n - 1)
}

@fragment
def f(w: vec3) -> vec4 {
    return vec4(tour(3))
}
