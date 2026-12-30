// V0.91 : les tables constantes, écrites une fois en haut du fichier

table TEINTES: vec3 = [
    vec3(1.0, 0.2, 0.1),
    vec3(0.1, 0.4, 1.0),
    vec3(0.5),
]
table POIDS: float = [[0.1, 0.9], [2, -3.5]]
table PAS: int = [1, 2, 4]

def melange(k: int, x: float) -> vec3 {
    return mix(TEINTES[k], TEINTES[k + 1], x) * POIDS[1][k]
}

@fragment
def f(q: vec2, n: uniform[int]) -> vec4 {
    let c = vec3(0.0)
    for k in range(len(TEINTES)) {
        c += TEINTES[k].rgb * POIDS[k][0] * float(PAS[k])
    }
    return vec4(c + melange(n, q.x), 1.0)
}
