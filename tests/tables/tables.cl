import couleurs
from couleurs import SEUILS as BORNES

// Six familles : trois nombres chacune
table ELAN: float = [
    [11.0, 4.0, 5.0],
    [-31, -14.5, -9.0],
    [24.0, -22.0, 7.0 * 2.0],
    [1.0 / 4.0, 1e-3, 6.02e23],
]
table JOURS: int = [31, 28, 31, 30]

def somme(cl: int) -> float {
    let s: float = 0.0
    for k in range(3) {
        s += ELAN[cl][k]
    }
    return s
}

def cache(ELAN: list[int]) -> int {
    return ELAN[0]
}

@export
absolue def lis(i: int, j: int) -> float {
    return ELAN[i][j] + couleurs.SEUILS[1] + couleurs.palier(2)
}

def main() -> int {
    print(somme(0))
    print(somme(1))
    print(somme(2))
    print(ELAN[3][0])
    print(ELAN[3][1])
    print(ELAN[3][2])
    print(JOURS[1] + JOURS[0])
    print(len(JOURS))
    print(len(ELAN))
    print(couleurs.SEUILS[3])
    print(couleurs.palier(1))
    print(BORNES[2])
    print(cache([7, 8]))
    let n = 99
    print(JOURS[n])
    print(JOURS[0 - n])
    return 0
}
