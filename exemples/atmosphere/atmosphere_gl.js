/* Written by Clair from atmosphere.cl: change that file, not this one. */
const atmosphere_gl = {
  ecran: `#version 300 es
precision highp float;
precision highp int;

in vec2 p;
out vec2 rayon;

void main() {
    rayon = p;
    gl_Position = vec4(p, 0.0, 1.0);
}
`,
  ciel: `#version 300 es
precision highp float;
precision highp int;

out vec4 couleur;
in vec2 rayon;
uniform vec3 oeil;
uniform mat3 regard;
uniform vec3 soleil;
uniform float rapport;
uniform int marches;

vec2 coupe(vec3 o, vec3 d, float r) {
    float b = dot(o, d);
    float h = b * b - dot(o, o) + r * r;
    if (h < 0.0) {
        return vec2(-1.0);
    }
    h = sqrt(h);
    return vec2(-b - h, -b + h);
}

vec2 densite(vec3 p) {
    float h = max(length(p) - 6371.0, 0.0);
    return exp(-h / vec2(8.0, 1.2));
}

vec2 vers_soleil(vec3 p, vec3 soleil) {
    float fin = coupe(p, soleil, 6471.0).y;
    float pas = fin / 6.0;
    vec2 s = vec2(0.0);
    for (int i = 0; i < 6; i++) {
        s += densite(p + soleil * (pas * (float(i) + 0.5)));
    }
    return s * pas;
}

float hasard(vec3 p) {
    uvec3 q = uvec3(ivec3(floor(p)) + 1000);
    uint n = q.x * 73856093u ^ q.y * 19349663u ^ q.z * 83492791u;
    n = (n ^ n >> 13u) * 1274126177u;
    n = n ^ n >> 16u;
    return float(n & 65535u) / 65535.0;
}

float bruit(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = mix(hasard(i), hasard(i + vec3(1.0, 0.0, 0.0)), f.x);
    float b = mix(hasard(i + vec3(0.0, 1.0, 0.0)), hasard(i + vec3(1.0, 1.0, 0.0)), f.x);
    float c = mix(hasard(i + vec3(0.0, 0.0, 1.0)), hasard(i + vec3(1.0, 0.0, 1.0)), f.x);
    float e = mix(hasard(i + vec3(0.0, 1.0, 1.0)), hasard(i + vec3(1.0, 1.0, 1.0)), f.x);
    return mix(mix(a, b, f.y), mix(c, e, f.y), f.z);
}

vec3 sol(vec3 n) {
    float h = 0.0;
    float taille = 2.0;
    float poids = 0.5;
    for (int k = 0; k < 5; k++) {
        h += bruit(n * taille) * poids;
        taille *= 2.1;
        poids *= 0.5;
    }
    if (h < 0.52) {
        return vec3(0.01, 0.025, 0.06) * (0.6 + h);
    }
    vec3 terre = mix(vec3(0.06, 0.13, 0.03), vec3(0.36, 0.26, 0.13), smoothstep(0.55, 0.72, h));
    return mix(terre, vec3(0.9), smoothstep(0.75, 0.9, abs(n.y)));
}

vec3 lumiere(vec3 o, vec3 d, vec3 soleil, int marches) {
    vec2 air = coupe(o, d, 6471.0);
    if (air.y < 0.0) {
        return vec3(0.0);
    }
    vec2 terre = coupe(o, d, 6371.0);
    float debut = max(air.x, 0.0);
    float fin = terre.x > 0.0 ? terre.x : air.y;
    float pas = (fin - debut) / float(marches);
    vec3 rayleigh = vec3(0.0058, 0.0135, 0.0331);
    float mie = 0.021;
    vec2 traverse = vec2(0.0);
    vec3 r = vec3(0.0);
    vec3 m = vec3(0.0);
    for (int i = 0; i < marches; i++) {
        vec3 p = o + d * (debut + pas * (float(i) + 0.5));
        vec2 rho = densite(p) * pas;
        traverse += rho;
        vec2 ombre = coupe(p, soleil, 6371.0);
        if (ombre.x > 0.0) {
            continue;
        }
        vec2 s = vers_soleil(p, soleil);
        vec3 passe = exp(-(rayleigh * (traverse.x + s.x) + mie * 1.1 * (traverse.y + s.y)));
        r += passe * rho.x;
        m += passe * rho.y;
    }
    float mu = dot(d, soleil);
    float g = 0.76;
    float phase_r = 3.0 / (16.0 * 3.141592653589793) * (1.0 + mu * mu);
    float phase_m = 3.0 / (8.0 * 3.141592653589793) * (1.0 - g * g) * (1.0 + mu * mu) / ((2.0 + g * g) * pow(1.0 + g * g - 2.0 * g * mu, 1.5));
    float fort = 16.0;
    vec3 c = fort * (r * rayleigh * phase_r + m * mie * phase_m);
    vec3 devant = exp(-(rayleigh * traverse.x + mie * 1.1 * traverse.y));
    if (terre.x > 0.0) {
        vec3 p = o + d * terre.x;
        vec3 n = normalize(p);
        vec2 s = vers_soleil(p, soleil);
        vec3 vu = exp(-(rayleigh * s.x + mie * 1.1 * s.y));
        c += sol(n) * fort / 3.141592653589793 * max(dot(n, soleil), 0.0) * vu * devant;
    } else if (mu > 0.99995) {
        c += vec3(fort * 3.0) * devant;
    }
    return c;
}

void main() {
    vec3 d = normalize(regard * vec3(rayon.x * rapport * 0.6, rayon.y * 0.6, -1.0));
    vec3 c = lumiere(oeil, d, soleil, marches);
    c = 1.0 - exp(-c);
    couleur = vec4(pow(c, vec3(1.0 / 2.2)), 1.0);
}
`,
};
