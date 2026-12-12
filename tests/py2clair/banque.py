class Compte:
    def __init__(self, nom, solde=0.0):
        self.nom = nom
        self.solde = solde
        self.historique = []

    def deposer(self, montant):
        if montant <= 0:
            raise ValueError("montant négatif : " + str(montant))
        self.solde += montant
        self.historique.append(("dépôt", montant))

    def retirer(self, montant):
        if montant > self.solde:
            raise ValueError("solde insuffisant")
        self.solde -= montant
        self.historique.append(("retrait", montant))
        return self.solde

    def __str__(self):
        return f"{self.nom}: {self.solde:.2f} €"


class Point:
    def __init__(self, x, y):
        self.x = x
        self.y = y

    def distance(self, autre):
        return ((self.x - autre.x) ** 2 + (self.y - autre.y) ** 2) ** 0.5


c = Compte("Guy", 100)
c.deposer(50)
print(c.retirer(30))
try:
    c.retirer(1000)
except ValueError as e:
    print("erreur:", e)
try:
    c.deposer(-5)
except ValueError as e:
    print("erreur:", e)
print(c)
print(len(c.historique), c.historique[0][0], c.historique[-1])
pts = [Point(i, i * 2) for i in range(4)]
print(round(pts[0].distance(pts[3]), 4))
print(max(pts, key=lambda p: p.y).x)
total = 0.0
for p in pts:
    total += p.distance(Point(0, 0))
print(f"{total:.5f}")
