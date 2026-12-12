import math

def mandelbrot(w, h, iters):
    rows = []
    for j in range(h):
        row = ""
        for i in range(w):
            c = complex_like(i, j, w, h)
            x, y = 0.0, 0.0
            n = 0
            while x * x + y * y < 4 and n < iters:
                x, y = x * x - y * y + c[0], 2 * x * y + c[1]
                n += 1
            row += "#" if n == iters else "."
        rows.append(row)
    return rows

def complex_like(i, j, w, h):
    return (-2.0 + 3.0 * i / w, -1.0 + 2.0 * j / h)

def nbody(steps):
    pos = [[0.0, 0.0], [1.0, 0.0], [0.0, 1.5]]
    vel = [[0.0, 0.0], [0.0, 1.0], [-0.8, 0.0]]
    mass = [10.0, 0.1, 0.2]
    dt = 0.001
    for _ in range(steps):
        for i in range(3):
            ax = ay = 0.0
            for j in range(3):
                if i != j:
                    dx = pos[j][0] - pos[i][0]
                    dy = pos[j][1] - pos[i][1]
                    d = math.sqrt(dx * dx + dy * dy) + 0.01
                    ax += mass[j] * dx / d ** 3
                    ay += mass[j] * dy / d ** 3
            vel[i][0] += ax * dt
            vel[i][1] += ay * dt
        for i in range(3):
            pos[i][0] += vel[i][0] * dt
            pos[i][1] += vel[i][1] * dt
    return pos

for r in mandelbrot(40, 12, 30):
    print(r)
p = nbody(2000)
print([[round(c, 6) for c in q] for q in p])
