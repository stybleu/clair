/* Written by Clair from atmosphere.cl: change that file, not this one. */
const atmosphere_gpu = {
  ecran: `struct Sortie {
    @builtin(position) position: vec4f,
    @location(0) rayon: vec2f,
};

// WebGPU draws as WebGL 2 does: the page turns the image over, and z goes from 0 to w
fn clair_webgpu(p: vec4f) -> vec4f {
    return vec4f(p.x, -p.y, (p.z + p.w) * 0.5, p.w);
}

@vertex
fn ecran(@location(0) p: vec2f) -> Sortie {
    var sortie: Sortie;
    sortie.rayon = p;
    sortie.position = clair_webgpu(vec4f(p, 0.0, 1.0));
    return sortie;
}
`,
  ciel: `diagnostic(off, derivative_uniformity);

struct Uniformes {
    oeil: vec3f,
    regard: mat3x3f,
    soleil: vec3f,
    rapport: f32,
    marches: i32,
};

@group(1) @binding(0) var<uniform> uni: Uniformes;

fn coupe(o: vec3f, d: vec3f, r: f32) -> vec2f {
    let b = dot(o, d);
    var h = b * b - dot(o, o) + r * r;
    if (h < 0.0) {
        return vec2f(-1.0);
    }
    h = sqrt(h);
    return vec2f(-b - h, -b + h);
}

fn densite(p: vec3f) -> vec2f {
    let h = max(length(p) - 6371.0, 0.0);
    return exp(-h / vec2f(8.0, 1.2));
}

fn vers_soleil(p: vec3f, soleil: vec3f) -> vec2f {
    let fin = coupe(p, soleil, 6471.0).y;
    let pas = fin / 6.0;
    var s = vec2f(0.0);
    for (var i = 0; i < 6; i++) {
        s += densite(p + soleil * (pas * (f32(i) + 0.5)));
    }
    return s * pas;
}

fn hasard(p: vec3f) -> f32 {
    let q = vec3u(vec3i(floor(p)) + 1000);
    var n = (q.x * 73856093u) ^ (q.y * 19349663u) ^ (q.z * 83492791u);
    n = (n ^ (n >> 13u)) * 1274126177u;
    n = n ^ (n >> 16u);
    return f32(n & 65535u) / 65535.0;
}

fn bruit(p: vec3f) -> f32 {
    let i = floor(p);
    var f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    let a = mix(hasard(i), hasard(i + vec3f(1.0, 0.0, 0.0)), f.x);
    let b = mix(hasard(i + vec3f(0.0, 1.0, 0.0)), hasard(i + vec3f(1.0, 1.0, 0.0)), f.x);
    let c = mix(hasard(i + vec3f(0.0, 0.0, 1.0)), hasard(i + vec3f(1.0, 0.0, 1.0)), f.x);
    let e = mix(hasard(i + vec3f(0.0, 1.0, 1.0)), hasard(i + vec3f(1.0, 1.0, 1.0)), f.x);
    return mix(mix(a, b, f.y), mix(c, e, f.y), f.z);
}

fn sol(n: vec3f) -> vec3f {
    var h = 0.0;
    var taille = 2.0;
    var poids = 0.5;
    for (var k = 0; k < 5; k++) {
        h += bruit(n * taille) * poids;
        taille *= 2.1;
        poids *= 0.5;
    }
    if (h < 0.52) {
        return vec3f(0.01, 0.025, 0.06) * (0.6 + h);
    }
    let terre = mix(vec3f(0.06, 0.13, 0.03), vec3f(0.36, 0.26, 0.13), smoothstep(0.55, 0.72, h));
    return mix(terre, vec3f(0.9), smoothstep(0.75, 0.9, abs(n.y)));
}

fn lumiere(o: vec3f, d: vec3f, soleil: vec3f, marches: i32) -> vec3f {
    let air = coupe(o, d, 6471.0);
    if (air.y < 0.0) {
        return vec3f(0.0);
    }
    let terre = coupe(o, d, 6371.0);
    let debut = max(air.x, 0.0);
    let fin = select(air.y, terre.x, terre.x > 0.0);
    let pas = (fin - debut) / f32(marches);
    let rayleigh = vec3f(0.0058, 0.0135, 0.0331);
    let mie = 0.021;
    var traverse = vec2f(0.0);
    var r = vec3f(0.0);
    var m = vec3f(0.0);
    for (var i = 0; i < marches; i++) {
        let p = o + d * (debut + pas * (f32(i) + 0.5));
        let rho = densite(p) * pas;
        traverse += rho;
        let ombre = coupe(p, soleil, 6371.0);
        if (ombre.x > 0.0) {
            continue;
        }
        let s = vers_soleil(p, soleil);
        let passe = exp(-(rayleigh * (traverse.x + s.x) + mie * 1.1 * (traverse.y + s.y)));
        r += passe * rho.x;
        m += passe * rho.y;
    }
    let mu = dot(d, soleil);
    let g = 0.76;
    let phase_r = 3.0 / (16.0 * 3.141592653589793) * (1.0 + mu * mu);
    let phase_m = 3.0 / (8.0 * 3.141592653589793) * (1.0 - g * g) * (1.0 + mu * mu) / ((2.0 + g * g) * pow(1.0 + g * g - 2.0 * g * mu, 1.5));
    let fort = 16.0;
    var c = fort * (r * rayleigh * phase_r + m * mie * phase_m);
    let devant = exp(-(rayleigh * traverse.x + mie * 1.1 * traverse.y));
    if (terre.x > 0.0) {
        let p = o + d * terre.x;
        let n = normalize(p);
        let s = vers_soleil(p, soleil);
        let vu = exp(-(rayleigh * s.x + mie * 1.1 * s.y));
        c += sol(n) * fort / 3.141592653589793 * max(dot(n, soleil), 0.0) * vu * devant;
    } else if (mu > 0.99995) {
        c += vec3f(fort * 3.0) * devant;
    }
    return c;
}

@fragment
fn ciel(@location(0) rayon: vec2f) -> @location(0) vec4f {
    let d = normalize(uni.regard * vec3f(rayon.x * uni.rapport * 0.6, rayon.y * 0.6, -1.0));
    var c = lumiere(uni.oeil, d, uni.soleil, uni.marches);
    c = 1.0 - exp(-c);
    return vec4f(pow(c, vec3f(1.0 / 2.2)), 1.0);
}
`,
};

/*
 * WebGPU: for each shader, its @group ; the @location of what comes in (entrees) and goes out (sorties) ;
 * its uniforms in one buffer at @binding(0): [byte, type, number of elements] ; its textures: [binding of
 * the texture, of its sampler] ; its buffers: [binding, type, access].  atmosphere_gpu.remplis("shader", { name: value })
 * gives the bytes of the uniforms for device.queue.writeBuffer(), the values written as for gl.uniform*v.
 * The page turns the canvas over (transform: scaleY(-1)) and draws with frontFace: "cw", as WebGL 2 does.
 */
Object.defineProperty(atmosphere_gpu, "places", { value: {
  ecran: { groupe: 0, entrees: { p: [0, "vec2"] }, sorties: { rayon: [0, "vec2"] } },
  ciel: { groupe: 1, entrees: { rayon: [0, "vec2"] }, sorties: { couleur: [0, "vec4"] }, octets: 96, uniformes: { oeil: [0, "vec3"], regard: [16, "mat3"], soleil: [64, "vec3"], rapport: [76, "float"], marches: [80, "int"] } },
} });
Object.defineProperty(atmosphere_gpu, "remplis", {
  value: function (nom, valeurs) {
    const p = this.places[nom];
    if (!p) throw new Error("remplis : pas de shader " + nom);
    const octets = new ArrayBuffer(p.octets || 16), f = new Float32Array(octets), i = new Int32Array(octets), u = new Uint32Array(octets);
    for (const k in valeurs) {
      const d = p.uniformes && p.uniformes[k];
      if (!d) throw new Error(nom + " : pas d'uniform " + k);
      const [place, type, nombre] = d, v = valeurs[k], liste = typeof v === "object" ? v : [v];
      const vue = type[0] === "i" ? i : type[0] === "u" || type[0] === "b" ? u : f;
      const n = type === "u32" || !/\d$/.test(type) ? 1 : +type[type.length - 1];
      const matrice = type.startsWith("mat"), colonne = n === 2 ? 2 : 4, pas = matrice ? n * colonne : 4;
      let j = 0;
      for (let e = 0; e < (nombre || 1); e++)
        for (let c = 0; c < (matrice ? n : 1); c++)
          for (let r = 0; r < n; r++) vue[place / 4 + e * pas + c * colonne + r] = +liste[j++];
    }
    return octets;
  }
});
