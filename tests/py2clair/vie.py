import random

random.seed(7)
TAILLE = 20

def voisins(g, x, y):
    n = 0
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            if dx == 0 and dy == 0:
                continue
            nx, ny = (x + dx) % TAILLE, (y + dy) % TAILLE
            n += g[ny][nx]
    return n

def etape(g):
    nouvelle = [[0] * TAILLE for _ in range(TAILLE)]
    for y in range(TAILLE):
        for x in range(TAILLE):
            v = voisins(g, x, y)
            if g[y][x] == 1 and v in (2, 3):
                nouvelle[y][x] = 1
            elif g[y][x] == 0 and v == 3:
                nouvelle[y][x] = 1
    return nouvelle

g = [[1 if random.random() < 0.3 else 0 for _ in range(TAILLE)] for _ in range(TAILLE)]
for gen in range(30):
    g = etape(g)
vivants = sum(sum(l) for l in g)
print("vivants:", vivants)
for l in g[:5]:
    print("".join("#" if c else "." for c in l))
des = [random.randint(1, 6) + random.randint(1, 6) for _ in range(1000)]
stats = {s: des.count(s) for s in range(2, 13)}
print(stats)
cartes = [f"{v}{c}" for c in "♠♥" for v in ["A", "R", "D"]]
random.shuffle(cartes)
print(cartes, random.choice(cartes))
print(random.uniform(1, 2), random.gauss(0, 1))
