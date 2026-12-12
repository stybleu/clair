def cesar(texte, decalage=3):
    resultat = ""
    for c in texte:
        if c.isalpha() and c.isascii():
            base = ord("A") if c.isupper() else ord("a")
            resultat += chr((ord(c) - base + decalage) % 26 + base)
        else:
            resultat += c
    return resultat

def recherche_binaire(xs, cible):
    bas, haut = 0, len(xs) - 1
    while bas <= haut:
        milieu = (bas + haut) // 2
        if xs[milieu] == cible:
            return milieu
        elif xs[milieu] < cible:
            bas = milieu + 1
        else:
            haut = milieu - 1
    return -1

def facteurs(n):
    f = []
    d = 2
    while d * d <= n:
        while n % d == 0:
            f.append(d)
            n //= d
        d += 1
    if n > 1:
        f.append(n)
    return f

def sous_ensembles(xs):
    if not xs:
        return [[]]
    reste = sous_ensembles(xs[1:])
    return reste + [[xs[0]] + s for s in reste]

def chemins(n, m):
    dp = [[1] * m for _ in range(n)]
    for i in range(1, n):
        for j in range(1, m):
            dp[i][j] = dp[i - 1][j] + dp[i][j - 1]
    return dp[n - 1][m - 1]

def est_palindrome(s):
    propre = [c.lower() for c in s if c.isalnum()]
    return propre == propre[::-1]

eleves = [("Ana", [15, 12, 18]), ("Bob", [9, 11, 10]), ("Cid", [14, 16, 13])]
print(cesar("Bonjour, le Monde !"), cesar(cesar("abc xyz"), -3), cesar("Zut", decalage=1))
xs = list(range(0, 100, 7))
print(recherche_binaire(xs, 49), recherche_binaire(xs, 50))
print(facteurs(360), facteurs(97), facteurs(1001))
print(len(sous_ensembles([1, 2, 3, 4])), sous_ensembles([1, 2]))
print(chemins(10, 10))
print(est_palindrome("Esope reste ici et se repose"), est_palindrome("Clair"))
for nom, notes in eleves:
    moy = sum(notes) / len(notes)
    print(f"{nom:<5} {moy:5.2f} {'admis' if moy >= 10 else 'refusé'}")
print("Celsius  Fahrenheit")
for c in range(-10, 41, 10):
    print(f"{c:>7}  {c * 9 / 5 + 32:>10.1f}")
compte = [0] * 26
for c in "hello world".replace(" ", ""):
    compte[ord(c) - ord("a")] += 1
print([(chr(i + 97), n) for i, n in enumerate(compte) if n > 0])
