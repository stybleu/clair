def lire_nombres():
    n = int(input())
    vals = []
    for _ in range(n):
        vals.append(float(input()))
    return vals

vals = lire_nombres()
nom = input("Ton nom ? ")
print("Bonjour", nom)
print(f"moyenne = {sum(vals) / len(vals):.2f}, max = {max(vals)}")
ligne = input().split()
nums = [int(x) for x in ligne]
print(sorted(nums), sum(nums))
