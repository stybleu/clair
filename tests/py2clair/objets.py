from dataclasses import dataclass

@dataclass
class Article:
    nom: str
    prix: float
    quantite: int = 1

    def total(self):
        return self.prix * self.quantite


class Vecteur:
    def __init__(self, x, y):
        self.x = x
        self.y = y

    def __add__(self, autre):
        return Vecteur(self.x + autre.x, self.y + autre.y)

    def __mul__(self, k):
        return Vecteur(self.x * k, self.y * k)

    def __eq__(self, autre):
        return self.x == autre.x and self.y == autre.y

    def __repr__(self):
        return f"Vecteur({self.x}, {self.y})"

    def norme(self):
        return (self.x ** 2 + self.y ** 2) ** 0.5


memo = {}

def fibm(n):
    if n in memo:
        return memo[n]
    r = n if n < 2 else fibm(n - 1) + fibm(n - 2)
    memo[n] = r
    return r

def classer(notes):
    resultat = []
    for nom, note in notes:
        mention = "TB" if note >= 16 else "B" if note >= 14 else "AB" if note >= 12 else "P"
        resultat.append((nom, mention))
    return resultat

panier = [Article("pomme", 0.5, 6), Article("pain", 1.2), Article("lait", 0.99, 2)]
print(sum(a.total() for a in panier))
print(sorted(panier, key=lambda a: a.total())[0].nom)
v = Vecteur(1, 2) + Vecteur(3, 4) * 2
print(v, v == Vecteur(7, 10), v.norme())
print(fibm(80), len(memo))
print(classer([("ana", 17), ("bob", 12.5), ("cid", 9)]))
x = 5
print(0 < x < 10, 1 < x < 3, x if x > 3 else -x)
nom = ""
print(nom or "anonyme", "a" and "b")
for i, c in enumerate("abc", start=1):
    print(i, c, end="; ")
print()
for a, b in zip([1, 2, 3], "xyz"):
    print(a, b, sep="-")
n = 0
while n < 3:
    n += 1
else:
    print("fin while", n)
for k in range(5):
    if k == 10:
        break
else:
    print("pas de break")
try:
    r = 1 / 0
except ZeroDivisionError as e:
    print("division:", e)
finally:
    print("finally")
t = (1, "deux", 3.0)
a, b, c = t
print(a, b, c, t[1], len(t), t)
print(2 ** -1, 7 // -2, -7.5 // 2, 7.5 % -2, 10 / 4, round(2.5), round(3.5), round(2.675, 2))
print(f"{3.14159:8.3f}|{42:<5}|{'x':^5}|{1234567:,}|{0.25:.1%}")
