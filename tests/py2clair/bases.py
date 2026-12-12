def fib(n):
    if n < 2:
        return n
    return fib(n - 1) + fib(n - 2)

def premiers(n):
    crible = [True] * (n + 1)
    crible[0] = crible[1] = False
    for i in range(2, int(n ** 0.5) + 1):
        if crible[i]:
            for j in range(i * i, n + 1, i):
                crible[j] = False
    return [i for i in range(n + 1) if crible[i]]

total = 0
for k in range(10):
    total += fib(k)
print("somme", total)
p = premiers(50)
print(len(p), p[-1], p[:5])
moyenne = sum(p) / len(p)
print(f"moyenne {moyenne:.3f}", moyenne)
mots = "le chat et le chien et le loup".split()
compte = {}
for m in mots:
    compte[m] = compte.get(m, 0) + 1
print(compte)
print(sorted(compte.items(), key=lambda kv: (-kv[1], kv[0])))
print(-7 // 2, -7 % 3, 7 / 2, 2 ** 10, divmod(17, 5))
x = 3
if x > 2 and x < 10:
    print("ok", x, x * 1.5, True, None is None)
