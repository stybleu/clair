meilleur = None
for x in [3, 1, 2]:
    if meilleur is None or x > meilleur:
        meilleur = x
print(meilleur)
