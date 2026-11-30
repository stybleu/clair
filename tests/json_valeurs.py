# V0.77 : le meme programme que tests/json_valeurs.cl, en Python (il donne json_valeurs.expected)
import json


class Ville:
    def __init__(self, nom, infos):
        self.nom = nom
        self.infos = infos


def total(commande):
    s = 0.0
    for ligne in commande["lignes"]:
        s += ligne["prix"] * ligne["quantite"]
    return s


def resume(v):
    return {"nom": v.nom, "habitants": v.infos["habitants"], "grande": v.infos["habitants"] > 100000}


def main():
    texte = "{\"nom\": \"Ada\", \"age\": 36, \"notes\": [12, 15.5, 9], \"adresse\": {\"ville\": \"Lyon\", \"cp\": \"69000\"}, \"tel\": null, \"actif\": true}"
    d = json.loads(texte)
    print(d)
    print(d["nom"])
    print(d["adresse"]["ville"])
    print(d["notes"][-1])
    print(d["tel"])
    print(len(d))
    print(len(d["notes"]))
    print(len(d["nom"]))

    print(d["age"] + 1)
    print(d["age"] / 8)
    print(d["age"] % 5)
    print(-d["age"] % 5)
    print(d["notes"][1] * 2)
    print(d["nom"] + " Lovelace")
    print(d["nom"] * 3)
    print(d["notes"] + [1, 2])
    print(int(d["age"] > 30))
    print(int(d["notes"][0] == 12.0))
    print(int(d["nom"] < "Bob"))
    print(int(d["notes"] == [12, 15.5, 9]))
    print(int(not d["tel"]))
    if d["actif"] and d["age"] >= 18:
        print("majeure et active")
    print(int("ville" in d["adresse"]))
    print(int("pays" not in d["adresse"]))
    print(int(15.5 in d["notes"]))
    print(int("Ad" in d["nom"]))

    print(d.get("pays", "France"))
    print(d.get("pays"))
    print(d["adresse"].get("cp", "?"))
    for k in d.keys():
        print(k)
    for k, v in d["adresse"].items():
        print(k + " -> " + str(v))
    print(len(d.values()))

    d["pays"] = "France"
    d["notes"].append(18)
    d["notes"][0] = 13
    d["adresse"]["cp"] = 69000
    d["age"] += 1
    print(d)

    for n in d["notes"]:
        print(n)
    for c in d["nom"]:
        print(c)
    somme = 0.0
    for n in d["notes"]:
        somme += n
    print(somme)

    age = d["age"]
    nom = d["nom"]
    actif = d["actif"]
    notes = [float(x) for x in d["notes"]]
    print(age * 2)
    print(nom.lower())
    print(1 if actif else 0)
    print(len(notes))
    print(notes[1])
    codes = json.loads("{\"FR\": \"France\", \"BE\": \"Belgique\"}")
    print(codes["BE"])
    print(int(d["notes"][1]))
    print(float(d["age"]) / 2.0)
    print(1 if int("42") == 42 else 0)
    print(int(json.loads("\"  -17 \"")))
    print(float(json.loads("\"2.5e-3\"")))
    print(str(d["adresse"]))
    print(1 if bool(d["tel"]) else 0)

    xs = [3, 1, 2]
    m = {}
    m["a"] = [1.5, 2.25]
    m["b"] = []
    rangs = {}
    rangs[1] = "or"
    rangs[2] = "argent"
    print(json.dumps(xs))
    print(json.dumps(m))
    print(json.dumps(rangs))
    print(json.dumps((1, "deux", 3.5)))
    print(json.dumps({"liste": xs, "texte": "l'été \"chaud\"\n", "vrai": True, "rien": json.loads("null")}))
    print(json.dumps({"liste": xs, "texte": "l'été"}, ensure_ascii=False))
    v = [1, "a", [True, False], {}]
    v[3]["x"] = xs
    print(v)
    vide = {}
    vide["k"] = 1
    print(vide)

    print(json.loads("[0.1, 1e16, 1e15, 1.5e-05, 0.0001, -0.0, 1e300, 123456789.125, 2.0, 1E2]"))
    print(json.dumps(json.loads("[0.1, 1e16, 1e-07, 3.0]")))
    print(json.loads("0.30000000000000004"))
    print(json.loads("[1, 2]")[0] / 3)

    print(json.loads("[\"l'eau\", \"dit \\\"oui\\\"\", \"a\\tb\\nc\", \"\\u00e9\\u20ac\\ud83d\\ude00\", \"l'a dit \\\"x\\\"\"]"))
    print(json.dumps(json.loads("\"\\u00e9\\u20ac\\ud83d\\ude00\\u0001\"")))

    doc = json.loads("{\"b\": [1, {\"z\": [], \"y\": {}}], \"a\": \"x\"}")
    print(json.dumps(doc, indent=4))
    print(json.dumps(doc, indent=0))
    print(json.dumps(doc, sort_keys=True))
    print(json.dumps(doc, indent=2, sort_keys=True))

    c = Ville("Lyon", json.loads("{\"habitants\": 38000, \"dep\": 69}"))
    print(resume(c))
    c.infos["habitants"] = 160000
    print(resume(c)["grande"])
    commande = json.loads("{\"lignes\": [{\"prix\": 2.5, \"quantite\": 4}, {\"prix\": 10, \"quantite\": 1}, {\"prix\": 0.25, \"quantite\": 2}]}")
    print(total(commande))

    grand = []
    for i in range(2000):
        grand.append({"id": i, "carre": i * i, "pair": i % 2 == 0, "nom": "n" + str(i)})
    pairs = 0
    s2 = 0
    for e in grand:
        if e["pair"]:
            pairs += 1
        carre = e["carre"]
        s2 += carre
    print(pairs)
    print(s2)
    print(grand[1999]["nom"])
    relu = json.loads(json.dumps(grand))
    print(int(relu == grand))
    print(len(json.dumps(grand)))
    index = {}
    for i in range(300):
        index["cle" + str(i)] = i
    print(index["cle299"] + index["cle7"])
    print(len(index))


main()
