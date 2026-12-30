// V0.89 : demi, demi2, demi3, demi4 : des nombres sur 16 bits, plus rapides sur beaucoup de telephones
def adoucis(c: demi3, k: demi) -> demi3 {
    return c * c * (3.0 - 2.0 * c) * k
}

@fragment
def f(q: vec2, t: sampler2D) -> vec4 {
    let v: demi = 0.0
    let g: demi3 = demi3(0.0)
    for i in range(4) {
        let x: demi4 = texture(t, q * float(i + 1))
        v += x.r * 0.25
        g += adoucis(x.gba, 0.25)
    }
    let precis = v
    return vec4(g * precis, 1.0)
}
