def fib(n):
    return n if n < 2 else fib(n - 1) + fib(n - 2)

def premiers(n):
    crible = [True] * (n + 1)
    crible[0] = crible[1] = False
    for i in range(2, int(n ** 0.5) + 1):
        if crible[i]:
            for j in range(i * i, n + 1, i):
                crible[j] = False
    return sum(1 for i in range(n + 1) if crible[i])

def collatz(limite):
    meilleur, longueur = 1, 1
    for n in range(1, limite):
        x, k = n, 1
        while x != 1:
            x = x // 2 if x % 2 == 0 else 3 * x + 1
            k += 1
        if k > longueur:
            meilleur, longueur = n, k
    return meilleur, longueur

def mots(n):
    d = {}
    for i in range(n):
        m = "m" + str(i % 1000)
        d[m] = d.get(m, 0) + 1
    return len(d), d["m7"]

print(fib(25))
print(premiers(200000))
print(collatz(30000))
print(mots(30000))
