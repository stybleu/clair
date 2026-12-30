// V0.92 : l'atmosphère d'une planète vue de l'espace, en Clair, pour WebGL 2 (--glsl) et WebGPU (--wgsl).
// La lumière du soleil est diffusée par l'air (Rayleigh : le bleu du ciel, le rouge du soir) et par la
// brume (Mie : le halo autour du soleil), en marchant le long de chaque rayon. Les distances sont en km.
//     clair atmosphere.cl --glsl -o atmosphere_gl.js
//     clair atmosphere.cl --wgsl -o atmosphere_gpu.js
from math import pi

// les deux distances où le rayon (o, d) entre dans la boule de rayon r et en sort ; (-1, -1) s'il la manque
def coupe(o: vec3, d: vec3, r: float) -> vec2 {
    let b = dot(o, d)
    let h = b * b - dot(o, o) + r * r
    if h < 0 {
        return vec2(-1)
    }
    h = sqrt(h)
    return vec2(-b - h, -b + h)
}

// la densité de l'air (x) et de la brume (y) à la hauteur de p : 8 km et 1,2 km d'échelle
def densite(p: vec3) -> vec2 {
    let h = max(length(p) - 6371, 0)
    return exp(-h / vec2(8, 1.2))
}

// combien d'air et de brume la lumière traverse de p jusqu'au soleil
def vers_soleil(p: vec3, soleil: vec3) -> vec2 {
    let fin = coupe(p, soleil, 6471).y
    let pas = fin / 6
    let s = vec2(0)
    for i in range(6) {
        s += densite(p + soleil * (pas * (i + 0.5)))
    }
    return s * pas
}

// un nombre au hasard pour chaque case de la grille, calculé avec des entiers : le même partout
// (fract(sin(x) * 43758.5) donne d'autres nombres selon la carte graphique, WebGL 2 ou WebGPU)
def hasard(p: vec3) -> float {
    let q = uvec3(ivec3(floor(p)) + 1000)
    let n = q.x * 73856093 ^ q.y * 19349663 ^ q.z * 83492791
    n = (n ^ (n >> 13)) * 1274126177
    n = n ^ (n >> 16)
    return float(n & 65535) / 65535
}

// un bruit doux en 3D : des valeurs au hasard aux coins d'une grille, mélangées
def bruit(p: vec3) -> float {
    let i = floor(p)
    let f = fract(p)
    f = f * f * (3 - 2 * f)
    let a = mix(hasard(i), hasard(i + vec3(1, 0, 0)), f.x)
    let b = mix(hasard(i + vec3(0, 1, 0)), hasard(i + vec3(1, 1, 0)), f.x)
    let c = mix(hasard(i + vec3(0, 0, 1)), hasard(i + vec3(1, 0, 1)), f.x)
    let e = mix(hasard(i + vec3(0, 1, 1)), hasard(i + vec3(1, 1, 1)), f.x)
    return mix(mix(a, b, f.y), mix(c, e, f.y), f.z)
}

// le sol en n (un point de la boule de rayon 1) : des mers, des plaines, des déserts, de la neige aux pôles
def sol(n: vec3) -> vec3 {
    let h = 0.0
    let taille = 2.0
    let poids = 0.5
    for k in range(5) {
        h += bruit(n * taille) * poids
        taille *= 2.1
        poids *= 0.5
    }
    if h < 0.52 {
        return vec3(0.01, 0.025, 0.06) * (0.6 + h)
    }
    let terre = mix(vec3(0.06, 0.13, 0.03), vec3(0.36, 0.26, 0.13), smoothstep(0.55, 0.72, h))
    return mix(terre, vec3(0.9), smoothstep(0.75, 0.9, abs(n.y)))
}

// la lumière qui arrive par le rayon (o, d)
def lumiere(o: vec3, d: vec3, soleil: vec3, marches: int) -> vec3 {
    let air = coupe(o, d, 6471)
    if air.y < 0 {
        return vec3(0)
    }
    let terre = coupe(o, d, 6371)
    let debut = max(air.x, 0)
    let fin = terre.x if terre.x > 0 else air.y
    let pas = (fin - debut) / marches
    let rayleigh = vec3(0.0058, 0.0135, 0.0331)
    let mie = 0.021
    let traverse = vec2(0)
    let r = vec3(0)
    let m = vec3(0)
    for i in range(marches) {
        let p = o + d * (debut + pas * (i + 0.5))
        let rho = densite(p) * pas
        traverse += rho
        let ombre = coupe(p, soleil, 6371)
        if ombre.x > 0 {                                // la planète cache le soleil
            continue
        }
        let s = vers_soleil(p, soleil)
        let passe = exp(-(rayleigh * (traverse.x + s.x) + mie * 1.1 * (traverse.y + s.y)))
        r += passe * rho.x
        m += passe * rho.y
    }
    let mu = dot(d, soleil)
    let g = 0.76
    let phase_r = 3 / (16 * pi) * (1 + mu * mu)
    let phase_m = 3 / (8 * pi) * (1 - g * g) * (1 + mu * mu) / ((2 + g * g) * pow(1 + g * g - 2 * g * mu, 1.5))
    let fort = 16.0                                   // la force du soleil
    let c = fort * (r * rayleigh * phase_r + m * mie * phase_m)
    let devant = exp(-(rayleigh * traverse.x + mie * 1.1 * traverse.y))
    if terre.x > 0 {
        let p = o + d * terre.x
        let n = normalize(p)
        let s = vers_soleil(p, soleil)
        let vu = exp(-(rayleigh * s.x + mie * 1.1 * s.y))
        c += sol(n) * fort / pi * max(dot(n, soleil), 0) * vu * devant
    } elif mu > 0.99995 {
        c += vec3(fort * 3) * devant
    }
    return c
}

@vertex
def ecran(p: vec2, rayon: out[vec2]) -> vec4 {
    rayon = p
    return vec4(p, 0, 1)
}

@fragment
def ciel(rayon: vec2, oeil: uniform[vec3], regard: uniform[mat3], soleil: uniform[vec3], rapport: uniform[float],
         marches: uniform[int]) -> vec4 {
    let d = normalize(regard * vec3(rayon.x * rapport * 0.6, rayon.y * 0.6, -1))
    let c = lumiere(oeil, d, soleil, marches)
    c = 1 - exp(-c)                                   // une pellicule : la lumière forte s'arrondit
    return vec4(pow(c, vec3(1 / 2.2)), 1)
}
