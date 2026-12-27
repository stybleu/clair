// V0.88 : des calculs en Clair pour une page web (clair calculs.cl --module -o calculs.js)

// La pression de l'air a h kilometres d'altitude
@export
def pression(h: float) -> float {
    return 1.013 * exp(-h / 8.4)
}

@export
def quotient(a: int, b: int) -> int {
    return a / b
}

@export
def pair(n: int) -> bool {
    return n % 2 == 0
}

// Un calcul sur des nombres que la page a ranges dans la memoire
@export
absolue def moyenne(xs: ptr[float], n: int) -> float {
    let s = 0.0
    for i in range(n) {
        s += xs[i]
    }
    return s / float(n) if n > 0 else 0.0
}

@export
absolue def carres(n: int, but: ptr[float32]) {
    for i in range(n) {
        but[i] = float32(i * i)
    }
}

// Des listes, des textes et des messages : le module a sa memoire
@export
def bavarde(n: int) -> int {
    let xs = [1]
    for i in range(n) {
        xs.append(i * 2)
    }
    print("somme " + str(sum(xs)))
    print(1.0 / 3.0)
    print(f"{2.5:.2f} et {1e-9}")
    return len(xs)
}

@export
def hors(i: int) -> int {
    let xs = [1, 2, 3]
    return xs[i]
}

def cachee() -> int {
    return 1
}
