class Animal:
    def __init__(self, nom, age):
        self.nom = nom
        self.age = age
        self.amis = []

    def ajouter_ami(self, autre):
        self.amis.append(autre)

    def presenter(self):
        noms = ", ".join(a.nom for a in self.amis)
        return f"{self.nom} ({self.age} ans), amis : {noms if noms else 'aucun'}"


class Zoo:
    def __init__(self):
        self.animaux = {}

    def ajouter(self, a):
        self.animaux[a.nom] = a

    def plus_vieux(self):
        return max(self.animaux.values(), key=lambda a: a.age)

    def __len__(self):
        return len(self.animaux)


zoo = Zoo()
for nom, age in [("Rex", 5), ("Tom", 3), ("Lola", 8)]:
    zoo.ajouter(Animal(nom, age))
zoo.animaux["Rex"].ajouter_ami(zoo.animaux["Tom"])
zoo.animaux["Rex"].ajouter_ami(zoo.animaux["Lola"])
for a in zoo.animaux.values():
    print(a.presenter())
print(len(zoo), zoo.plus_vieux().nom)
ages = {n: a.age for n, a in zoo.animaux.items()}
print(ages, sum(ages.values()) / len(ages))
texte = """Le langage Clair ressemble à Python.
Il est compilé en C, donc rapide.
Python reste plus simple pour essayer."""
lignes = texte.split("\n")
print(len(lignes), [len(l.split()) for l in lignes])
freq = {}
for mot in texte.lower().replace(",", "").replace(".", "").split():
    freq[mot] = freq.get(mot, 0) + 1
top = sorted(freq.items(), key=lambda p: (-p[1], p[0]))[:3]
for mot, n in top:
    print(f"{mot:>10} : {n}")
print(texte.count("Python"), texte.find("Clair"), texte.startswith("Le"), "rapide" in texte)
