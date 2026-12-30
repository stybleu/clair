// V0.90 : une table donnée par la page n'est plus recopiée à chaque appel

def lit(l: float, t: vec3[4]) -> vec3 {
    let i = min(int(l * 3.0), 2)
    return mix(t[i], t[i + 1], l * 3.0 - float(i))
}

// Passe la table plus loin
def deux(a: float, table: vec3[4], b: float) -> vec3 {
    return lit(a, table) + lit(b, table)
}

// Une variable porte ici le nom d'une table de la page : la copie reste
def cache(t: vec3[4], l: float) -> vec3 {
    let jour = l * 2.0
    return lit(jour, t)
}

@fragment
def ciel(q: vec2, jour: uniform[vec3[4]], nuit: uniform[vec3[4]]) -> vec4 {
    let c = lit(q.x, jour) + lit(q.y, nuit) + deux(q.x, jour, q.y) + cache(jour, q.x)
    return vec4(c, 1.0)
}
