// V0.77 : les valeurs par defaut et les arguments nommes, comme Python ;
// arguments_nommes.expected est la sortie du meme programme en Python (tests/arguments_nommes.py).
Class Rectangle {
    largeur: float
    hauteur: float

    def agrandi(fois: float = 2.0, marge: float = 0.0) -> Rectangle {
        return Rectangle(self.largeur * fois + marge, self.hauteur * fois + marge)
    }
}

def salue(nom: string, poli: bool = false, fin: string = "!") -> string {
    if poli {
        return "Bonjour " + nom + fin
    }
    return "Salut " + nom + fin
}

def puissance(x: int, n: int = 2) -> int {
    let r = 1
    for i in range(n) {
        r *= x
    }
    return r
}

def ajoute(xs: list[int], x: int, fois: int = 1) -> list[int] {
    // la valeur par defaut est refaite a chaque appel (Python garde la meme liste)
    for i in range(fois) {
        xs.append(x)
    }
    return xs
}

def coupe(texte: string, sep: string = " ", garde_vides: bool = false) -> list[string] {
    let r: list[string] = []
    for m in texte.split(sep) {
        if garde_vides or len(m) > 0 {
            r.append(m)
        }
    }
    return r
}

def main() {
    print(salue("Ada"))
    print(salue("Ada", true))
    print(salue("Léo", fin="."))
    print(salue(fin="?", nom="Zoé"))
    print(salue("Max", poli=true, fin=" !"))
    print(puissance(3))
    print(puissance(2, 10))
    print(puissance(n=3, x=5))
    let xs = ajoute([1], 7, fois=3)
    print(len(xs))
    print(xs[3])
    print(len(coupe("a  b c")))
    print(len(coupe("a  b c", garde_vides=true)))
    print(len(coupe("a,b,,c", sep=",")))
    let r = Rectangle(hauteur=3.25, largeur=1.5)
    print(r.largeur)
    let g = r.agrandi()
    print(g.hauteur)
    print(r.agrandi(marge=0.5).largeur)
    print(r.agrandi(3.0, marge=0.5).hauteur)
    print(r.agrandi(fois=0.5).largeur)
}
