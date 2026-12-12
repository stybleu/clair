SEUIL = 10
historique = []
NOMS = ("lun", "mar", "mer")

def enregistrer(x):
    historique.append(x)
    return len(historique)

def fib_iter(n):
    a, b = 0, 1
    for _ in range(n):
        a, b = b, a + b
    return a

def stats(xs):
    if not xs:
        return 0.0, 0.0
    m = sum(xs) / len(xs)
    v = sum((x - m) ** 2 for x in xs) / len(xs)
    return m, v ** 0.5

def main():
    nums = list(map(int, "3 1 4 1 5 9 2 6".split()))
    print(" ".join(map(str, nums)))
    print(sorted(set(nums)), {x % 3 for x in nums})
    q, r = divmod(47, 5)
    print(q, r, fib_iter(50))
    x = y = 0
    x += 2
    print(x, y)
    for i in range(len(nums) - 1, -1, -1):
        if nums[i] > SEUIL:
            print("grand")
    paires = [(n, i) for i, n in enumerate(nums)]
    paires.sort(key=lambda t: t[0])
    print(paires[:3])
    d = {"a": 3, "b": 7, "c": 5}
    print(max(d, key=d.get), sorted(d), [k for k in sorted(d, reverse=True)])
    m, s = stats([2.0, 4.0, 4.0, 4.0, 5.0, 5.0, 7.0, 9.0])
    print(m, s, stats([]))
    for k in range(3):
        enregistrer(k * k)
    print(historique, NOMS[1], len(NOMS))
    grille = [[1, 2], [3, 4]]
    copie = [ligne[:] for ligne in grille]
    copie[0][0] = 99
    print(grille, copie)
    n = 0
    while True:
        n += 1
        if n * n > 50:
            break
    print(n)
    try:
        v = int("12a")
    except ValueError:
        v = -1
    else:
        v += 100
    print(v)
    assert v == -1, "v devrait valoir -1"
    print(isinstance(v, int), isinstance(v, str), abs(-2.5), round(-2.5), round(7.0 / 3, 3))
    texte = "l'été est là"
    print(texte.upper(), len(texte), texte[2:5], texte.title())
    print("ligne1\nligne2\ttab \"guillemets\" \\ fin")

if __name__ == "__main__":
    main()
