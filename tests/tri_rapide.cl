// V0.86 : le tri par octets des listes de nombres (128 et plus), et le tri direct des autres ;
// tri_rapide.expected est la sortie du meme programme en Python (tests/tri_rapide.py).
import math

def suivant(h: int) -> int {
    return (h * 1103515245 + 12345) % 2147483648
}

def empreinte(xs: list[int]) -> int {
    let h = 7
    for x in xs {
        h = (h * 31 + x % 1000003 + 1000003) % 1000000007
    }
    return h
}

def entiers(n: int, graine: int, forme: int) -> list[int] {
    let xs: list[int] = []
    let h = graine
    for i in range(n) {
        h = suivant(h)
        if forme == 0 {
            xs.append(h - 1073741824)
        } else if forme == 1 {
            xs.append(h % 5)
        } else if forme == 2 {
            xs.append(i)
        } else if forme == 3 {
            xs.append(n - i)
        } else {
            xs.append((h - 1073741824) * 4294967296 + h)
        }
    }
    return xs
}

def main {
    // les tailles autour du passage d'un tri a l'autre, dans les deux sens
    for n in [0, 1, 2, 3, 7, 8, 9, 17, 64, 127, 128, 129, 1000, 20000] {
        for forme in range(5) {
            let xs = entiers(n, n + forme, forme)
            let a = sorted(xs)
            let b = sorted(xs, reverse=true)
            xs.sort()
            print(f"{n} {forme} {empreinte(a)} {empreinte(b)} {empreinte(a) == empreinte(xs)}")
        }
    }
    // les extremes
    let e: list[int] = [9223372036854775807, -9223372036854775807 - 1, 0, -1, 1] * 60
    e.sort()
    print(f"{e[0]} {e[59]} {e[60]} {e[299]}")
    // nombres a virgule : negatifs, infinis, tout petits
    let fs: list[float] = []
    let h = 5
    for i in range(3000) {
        h = suivant(h)
        fs.append((float(h) - 1073741824.0) / 1048576.0)
    }
    fs.append(math.inf)
    fs.append(-math.inf)
    fs.append(5e-324)
    fs.append(-5e-324)
    let g = sorted(fs)
    let r = sorted(fs, reverse=true)
    print(f"{g[0]} {g[1]} {g[1500]} {g[3002]} {g[3003]}")
    print(f"{r[0]} {r[1]} {r[1500]} {r[3002]} {r[3003]}")
    let ordre = true
    for i in range(1, len(g)) {
        if g[i] < g[i - 1] or r[i] > r[i - 1] {
            ordre = false
        }
    }
    print(f"{ordre}")
    // -0.0 et 0.0 sont egaux : ils gardent leur ordre
    let z: list[float] = [0.0, -0.0, 1.0, -0.0, 0.0] * 60
    let croissant = sorted(z)
    let decroissant = sorted(z, reverse=true)
    print(" ".join([str(v) for v in croissant[0:12]]))
    print(" ".join([str(v) for v in decroissant[60:72]]))
    // textes et booleens
    let mots: list[string] = []
    for i in range(500) {
        h = suivant(h)
        mots.append("é" * (h % 3) + str(h % 700))
    }
    let tries = sorted(mots)
    print(" ".join(tries[0:8]) + " " + tries[250] + " " + tries[499])
    print(" ".join(sorted(mots, reverse=true)[0:5]))
    let bs = sorted([true, false, true, false, false])
    print(f"{bs[0]} {bs[2]} {bs[3]} {bs[4]}")
    // str() des entiers
    print(str(-9223372036854775807 - 1) + " " + str(9223372036854775807) + " " + str(0) + " " + str(-7) + " " + str(100))
}
