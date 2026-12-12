def tri_rapide(xs):
    if len(xs) <= 1:
        return xs
    pivot = xs[len(xs) // 2]
    gauche = [x for x in xs if x < pivot]
    milieu = [x for x in xs if x == pivot]
    droite = [x for x in xs if x > pivot]
    return tri_rapide(gauche) + milieu + tri_rapide(droite)

def tri_fusion(xs):
    if len(xs) <= 1:
        return xs[:]
    m = len(xs) // 2
    a = tri_fusion(xs[:m])
    b = tri_fusion(xs[m:])
    r = []
    i = j = 0
    while i < len(a) and j < len(b):
        if a[i] <= b[j]:
            r.append(a[i])
            i += 1
        else:
            r.append(b[j])
            j += 1
    r.extend(a[i:])
    r += b[j:]
    return r

def hanoi(n, a, b, c, coups):
    if n == 0:
        return
    hanoi(n - 1, a, c, b, coups)
    coups.append((a, c))
    hanoi(n - 1, b, a, c, coups)

def permutations(xs):
    if len(xs) <= 1:
        return [xs]
    out = []
    for i in range(len(xs)):
        reste = xs[:i] + xs[i + 1:]
        for p in permutations(reste):
            out.append([xs[i]] + p)
    return out

def matmul(a, b):
    n, m, p = len(a), len(b), len(b[0])
    c = [[0] * p for _ in range(n)]
    for i in range(n):
        for k in range(m):
            for j in range(p):
                c[i][j] += a[i][k] * b[k][j]
    return c

donnees = [5, 3, 9, 1, 5, 8, 2, 7]
print(tri_rapide(donnees))
print(tri_fusion(donnees))
coups = []
hanoi(4, "A", "B", "C", coups)
print(len(coups), coups[:3])
print(len(permutations([1, 2, 3, 4])), permutations([1, 2, 3])[3])
print(matmul([[1, 2], [3, 4]], [[5, 6], [7, 8]]))
mots = ["Python", "Clair", "C", "rapide"]
print(sorted(mots, key=len), sorted(mots, key=str.lower), max(mots, key=len))
print([m[0] for m in mots], "".join(m[0] for m in mots), [len(m) for m in mots])
grille = [["." for _ in range(3)] for _ in range(3)]
grille[1][1] = "X"
grille[0][2] = "O"
for ligne in grille:
    print(" ".join(ligne))
