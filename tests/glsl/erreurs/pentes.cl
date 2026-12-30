// textureGrad veut deux pentes de la taille de la place lue
@fragment
def image(q: vec2, t: uniform[sampler2D]) -> vec4 {
    return textureGrad(t, q, vec3(0.1), vec2(0.1))
}
