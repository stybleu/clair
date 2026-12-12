class Tache:
    def __init__(self, titre, priorite):
        self.titre = titre
        self.priorite = priorite
        self.faite = False

    def __lt__(self, autre):
        return self.priorite < autre.priorite

    def __repr__(self):
        return f"Tache({self.titre!r}, {self.priorite})"


taches = [Tache("courses", 2), Tache("code", 1), Tache("sport", 3)]
taches[0].faite = True
restantes = [t for t in taches if not t.faite]
print(restantes)
print(sorted(taches, key=lambda t: t.priorite))
print(taches[1] < taches[2], min(taches, key=lambda t: t.priorite).titre)
print(str(taches[0]), repr(taches[1]))
print({t.titre: t.priorite for t in taches})
