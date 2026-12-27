// V0.88 : a if c else b, comme en Python, dans tous les programmes
def signe(x: float) -> int {
    return 1 if x > 0 else -1 if x < 0 else 0
}

def bavard(n: int) -> int {
    print(f"calcul {n}")
    return n * 10
}

def lit(xs: list[int], i: int) -> int {
    return xs[i] if i < len(xs) else -1
}

def main() -> int {
    print(f"{signe(3.5)} {signe(-2.0)} {signe(0.0)}")
    let a = 7
    let b = 2.5
    let m = a if a > 3 else b
    print(m)
    // un seul des deux cotes est calcule
    print(bavard(1) if a == 7 else bavard(2))
    // jamais hors de la liste
    let xs = [4, 5, 6]
    let s = 0
    for i in range(6) {
        s += xs[i] if i < len(xs) else 100
    }
    print(f"{s} {lit(xs, 1)} {lit(xs, 9)}")
    // des textes, meme fabriques sur place
    let mot = "pair" if a % 2 == 0 else "impair"
    print(mot)
    for i in range(3) {
        let t = "n" + str(i) if i != 1 else "un"
        print(t)
        print(len(t + "!" if i > 0 else ""))
    }
    let k: float32 = 0.5
    let f: float32 = k if a > 10 else 0.25
    let o: u8 = 200 if a > 3 else 10
    print(f)
    print(o)
    print(sum([x if x > 4 else 0 for x in xs]))
    print(len([x for x in xs if x > 4]))
    let ok = a > 3 if b > 9 else false
    print(ok)
    print((1 if ok else 2) + 3)
    print(-(a if ok else 4))
    print(max(a if b > 1 else 0, 5))
    print(f"{'oui' if a > 1 else 'non'}")
    return 0
}
