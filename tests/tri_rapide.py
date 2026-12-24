# le meme programme que tests/tri_rapide.cl
from math import inf

def suivant(h):
    return (h * 1103515245 + 12345) % 2147483648

def empreinte(xs):
    h = 7
    for x in xs:
        r = abs(x) % 1000003          # % de Clair : le signe suit x
        h = (h * 31 + (r if x >= 0 else -r) + 1000003) % 1000000007
    return h

def b(v):
    return str(v)

def entiers(n, graine, forme):
    xs, h = [], graine
    for i in range(n):
        h = suivant(h)
        xs.append([h - 1073741824, h % 5, i, n - i, (h - 1073741824) * 4294967296 + h][forme])
    return xs

for n in [0, 1, 2, 3, 7, 8, 9, 17, 64, 127, 128, 129, 1000, 20000]:
    for forme in range(5):
        xs = entiers(n, n + forme, forme)
        a = sorted(xs)
        c = sorted(xs, reverse=True)
        xs.sort()
        print(f"{n} {forme} {empreinte(a)} {empreinte(c)} {b(a == xs)}")
e = [9223372036854775807, -9223372036854775808, 0, -1, 1] * 60
e.sort()
print(f"{e[0]} {e[59]} {e[60]} {e[299]}")
fs, h = [], 5
for i in range(3000):
    h = suivant(h)
    fs.append((float(h) - 1073741824.0) / 1048576.0)
fs += [inf, -inf, 5e-324, -5e-324]
g = sorted(fs)
r = sorted(fs, reverse=True)
print(f"{g[0]} {g[1]} {g[1500]} {g[3002]} {g[3003]}")
print(f"{r[0]} {r[1]} {r[1500]} {r[3002]} {r[3003]}")
print(b(all(g[i] >= g[i - 1] and r[i] <= r[i - 1] for i in range(1, len(g)))))
z = [0.0, -0.0, 1.0, -0.0, 0.0] * 60
print(" ".join(str(v) for v in sorted(z)[0:12]))
print(" ".join(str(v) for v in sorted(z, reverse=True)[60:72]))
mots = []
for i in range(500):
    h = suivant(h)
    mots.append("é" * (h % 3) + str(h % 700))
t = sorted(mots)
print(" ".join(t[0:8]) + " " + t[250] + " " + t[499])
print(" ".join(sorted(mots, reverse=True)[0:5]))
bs = sorted([True, False, True, False, False])
print(f"{b(bs[0])} {b(bs[2])} {b(bs[3])} {b(bs[4])}")
print(-9223372036854775808, 9223372036854775807, 0, -7, 100)
