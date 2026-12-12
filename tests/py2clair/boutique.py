stock = {"pomme": 10, "poire": 4}
journal = []

def vendre(article, n):
    global stock
    if article not in stock:
        journal.append("inconnu " + article)
        return False
    if stock[article] < n:
        journal.append(f"pas assez de {article}")
        return False
    stock[article] -= n
    journal.append(f"vendu {n} {article}")
    return True

def menu():
    while True:
        ligne = input("> ").strip()
        if ligne == "fin":
            break
        if not ligne:
            continue
        morceaux = ligne.split()
        if morceaux[0] == "vendre" and len(morceaux) == 3:
            ok = vendre(morceaux[1], int(morceaux[2]))
            print("ok" if ok else "non")
        elif morceaux[0] == "stock":
            for k, v in sorted(stock.items()):
                print(f"  {k}: {v}")
        else:
            print("?")

with open("py2clair_notes.txt", "w") as f:
    f.write("ligne un\n")
    f.write("ligne deux\n")
with open("py2clair_notes.txt", "a") as f:
    f.write("ligne trois\n")
with open("py2clair_notes.txt") as f:
    lignes = f.readlines()
print(len(lignes), [l.strip() for l in lignes])
with open("py2clair_notes.txt") as f:
    texte = f.read()
print(texte.count("ligne"))
menu()
print(journal)
print(stock)
