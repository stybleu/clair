class Carte:
    VALEURS = "23456789TJQKA"
    COULEURS = ("♠", "♥", "♦", "♣")
    NB = 4 * 3 + 1

    def __init__(self, v, c):
        self.v = v
        self.c = c

    def force(self):
        return Carte.VALEURS.index(self.v)

    def __str__(self):
        return self.v + self.COULEURS[self.c]

paquet = [Carte(v, c) for c in range(4) for v in Carte.VALEURS]
print(len(paquet), paquet[0], paquet[-1], paquet[20].force(), Carte.NB)
