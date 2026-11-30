# V0.77 : le meme programme que tests/arguments_nommes.cl, en Python (il donne arguments_nommes.expected)
class Rectangle:
    def __init__(self, largeur, hauteur):
        self.largeur = largeur
        self.hauteur = hauteur

    def agrandi(self, fois=2.0, marge=0.0):
        return Rectangle(self.largeur * fois + marge, self.hauteur * fois + marge)


def salue(nom, poli=False, fin="!"):
    if poli:
        return "Bonjour " + nom + fin
    return "Salut " + nom + fin


def puissance(x, n=2):
    r = 1
    for i in range(n):
        r *= x
    return r


def ajoute(xs, x, fois=1):
    for i in range(fois):
        xs.append(x)
    return xs


def coupe(texte, sep=" ", garde_vides=False):
    r = []
    for m in texte.split(sep):
        if garde_vides or len(m) > 0:
            r.append(m)
    return r


def main():
    print(salue("Ada"))
    print(salue("Ada", True))
    print(salue("Léo", fin="."))
    print(salue(fin="?", nom="Zoé"))
    print(salue("Max", poli=True, fin=" !"))
    print(puissance(3))
    print(puissance(2, 10))
    print(puissance(n=3, x=5))
    xs = ajoute([1], 7, fois=3)
    print(len(xs))
    print(xs[3])
    print(len(coupe("a  b c")))
    print(len(coupe("a  b c", garde_vides=True)))
    print(len(coupe("a,b,,c", sep=",")))
    r = Rectangle(hauteur=3.25, largeur=1.5)
    print(r.largeur)
    g = r.agrandi()
    print(g.hauteur)
    print(r.agrandi(marge=0.5).largeur)
    print(r.agrandi(3.0, marge=0.5).hauteur)
    print(r.agrandi(fois=0.5).largeur)


main()
