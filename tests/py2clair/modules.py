import math
import random

LARGEUR = 10
HAUTEUR = 5
G = 9.81

def aire(r):
    return math.pi * r * r

def grille():
    g = []
    for y in range(HAUTEUR):
        ligne = []
        for x in range(LARGEUR):
            ligne.append((x + y) % 3)
        g.append(ligne)
    return g

compteur = 0

def compter():
    global compteur
    compteur += 1
    return compteur

random.seed(42)
tirages = [random.randint(1, 6) for _ in range(10)]
print(tirages, sum(tirages))
print(random.random())
print(round(aire(2), 3), math.floor(2.7), math.ceil(2.1), math.sqrt(16), math.gcd(12, 18))
g = grille()
print(g[2][3], len(g), len(g[0]), sum(sum(l) for l in g))
for _ in range(5):
    compter()
print("compteur", compteur)
print(G * 2, LARGEUR * HAUTEUR)
noms = ["bob", "alice", "eve"]
noms.sort()
print(noms, noms.index("bob"), "eve" in noms)
noms.insert(1, "zed")
noms.remove("alice")
print(noms, noms.pop(), noms)
s = "Bonjour le Monde"
print(s.lower(), s.upper(), s.count("o"), s.replace("o", "0"), s[::-1], s.split(" "))
print(" | ".join(w.capitalize() for w in s.split()))
print("%d articles à %.2f euros (%s)" % (3, 9.5, "promo"))
print("{} + {} = {:>5}".format(2, 3, 5))
print(abs(-3), min(4, 2, 8), max([1, 9, 3]), sorted([3, 1, 2], reverse=True))
print(list(range(5)), list(reversed([1, 2, 3])), [x * x for x in range(6) if x % 2 == 0])
d = {i: i * i for i in range(5)}
print(d, d[3], 4 in d, 7 in d)
print(any(x > 3 for x in [1, 5]), all(x > 0 for x in [1, -1]))
print(hex(255), bin(5), chr(65), ord("a"), int("42") + 1, float("2.5") * 2, str(3) + "!")
