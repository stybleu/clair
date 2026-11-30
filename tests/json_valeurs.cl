// V0.77 : le module json et les valeurs json, lues comme en Python ;
// json_valeurs.expected est la sortie du meme programme en Python (tests/json_valeurs.py,
// ou les booleens de Clair sont ecrits int(...) : Clair ecrit encore 1 et 0).
import json

Class Ville {
    nom: string
    infos: json
}

def total(commande: json) -> float {
    let s = 0.0
    for ligne in commande["lignes"] {
        s += ligne["prix"] * ligne["quantite"]
    }
    return s
}

def resume(v: Ville) -> json {
    return {"nom": v.nom, "habitants": v.infos["habitants"], "grande": v.infos["habitants"] > 100000}
}

def main() {
    // lire un texte json
    let texte = "{\"nom\": \"Ada\", \"age\": 36, \"notes\": [12, 15.5, 9], \"adresse\": {\"ville\": \"Lyon\", \"cp\": \"69000\"}, \"tel\": null, \"actif\": true}"
    let d = json.loads(texte)
    print(d)
    print(d["nom"])
    print(d["adresse"]["ville"])
    print(d["notes"][-1])
    print(d["tel"])
    print(len(d))
    print(len(d["notes"]))
    print(len(d["nom"]))

    // les operations de Python
    print(d["age"] + 1)
    print(d["age"] / 8)
    print(d["age"] % 5)
    print(-d["age"] % 5)
    print(d["notes"][1] * 2)
    print(d["nom"] + " Lovelace")
    print(d["nom"] * 3)
    print(d["notes"] + [1, 2])
    print(d["age"] > 30)
    print(d["notes"][0] == 12.0)
    print(d["nom"] < "Bob")
    print(d["notes"] == [12, 15.5, 9])
    print(not d["tel"])
    if d["actif"] and d["age"] >= 18 {
        print("majeure et active")
    }
    print("ville" in d["adresse"])
    print("pays" not in d["adresse"])
    print(15.5 in d["notes"])
    print("Ad" in d["nom"])

    // get, keys, values, items
    print(d.get("pays", "France"))
    print(d.get("pays"))
    print(d["adresse"].get("cp", "?"))
    for k in d.keys() {
        print(k)
    }
    for k, v in d["adresse"].items() {
        print(k + " -> " + str(v))
    }
    print(len(d.values()))

    // changer la valeur
    d["pays"] = "France"
    d["notes"].append(18)
    d["notes"][0] = 13
    d["adresse"]["cp"] = 69000
    d["age"] += 1
    print(d)

    // les parcours
    for n in d["notes"] {
        print(n)
    }
    for c in d["nom"] {
        print(c)
    }
    let somme = 0.0
    for n in d["notes"] {
        somme += n
    }
    print(somme)

    // vers les types de Clair (verifie a l'execution)
    let age: int = d["age"]
    let nom: string = d["nom"]
    let actif: bool = d["actif"]
    let notes: list[float] = d["notes"]
    print(age * 2)
    print(nom.lower())
    print(actif)
    print(len(notes))
    print(notes[1])
    let codes: dict[string, string] = json.loads("{\"FR\": \"France\", \"BE\": \"Belgique\"}")
    print(codes["BE"])
    print(int(d["notes"][1]))
    print(float(d["age"]) / 2.0)
    print(int("42") == 42)
    print(int(json.loads("\"  -17 \"")))
    print(float(json.loads("\"2.5e-3\"")))
    print(str(d["adresse"]))
    print(bool(d["tel"]))

    // de Clair vers json
    let xs = [3, 1, 2]
    let m: dict[string, list[float]] = {}
    m["a"] = [1.5, 2.25]
    m["b"] = []
    let rangs: dict[int, string] = {}
    rangs[1] = "or"
    rangs[2] = "argent"
    print(json.dumps(xs))
    print(json.dumps(m))
    print(json.dumps(rangs))
    print(json.dumps((1, "deux", 3.5)))
    print(json.dumps({"liste": xs, "texte": "l'été \"chaud\"\n", "vrai": true, "rien": json.loads("null")}))
    print(json.dumps({"liste": xs, "texte": "l'été"}, ensure_ascii=false))
    let v: json = [1, "a", [true, false], {}]
    v[3]["x"] = xs
    print(v)
    let vide: json = {}
    vide["k"] = 1
    print(vide)

    // les nombres a virgule, comme Python les ecrit
    print(json.loads("[0.1, 1e16, 1e15, 1.5e-05, 0.0001, -0.0, 1e300, 123456789.125, 2.0, 1E2]"))
    print(json.dumps(json.loads("[0.1, 1e16, 1e-07, 3.0]")))
    print(json.loads("0.30000000000000004"))
    print(json.loads("[1, 2]")[0] / 3)

    // les textes, comme Python les ecrit
    print(json.loads("[\"l'eau\", \"dit \\\"oui\\\"\", \"a\\tb\\nc\", \"\\u00e9\\u20ac\\ud83d\\ude00\", \"l'a dit \\\"x\\\"\"]"))
    print(json.dumps(json.loads("\"\\u00e9\\u20ac\\ud83d\\ude00\\u0001\"")))

    // indent, sort_keys
    let doc = json.loads("{\"b\": [1, {\"z\": [], \"y\": {}}], \"a\": \"x\"}")
    print(json.dumps(doc, indent=4))
    print(json.dumps(doc, indent=0))
    print(json.dumps(doc, sort_keys=true))
    print(json.dumps(doc, indent=2, sort_keys=true))

    // dans une classe, une fonction
    let c = Ville("Lyon", json.loads("{\"habitants\": 38000, \"dep\": 69}"))
    print(resume(c))
    c.infos["habitants"] = 160000
    print(resume(c)["grande"])
    let commande = json.loads("{\"lignes\": [{\"prix\": 2.5, \"quantite\": 4}, {\"prix\": 10, \"quantite\": 1}, {\"prix\": 0.25, \"quantite\": 2}]}")
    print(total(commande))

    // beaucoup de valeurs, faites dans une boucle
    let grand: json = []
    for i in range(2000) {
        grand.append({"id": i, "carre": i * i, "pair": i % 2 == 0, "nom": "n" + str(i)})
    }
    let pairs = 0
    let s2 = 0
    for e in grand {
        if e["pair"] {
            pairs += 1
        }
        let carre: int = e["carre"]
        s2 += carre
    }
    print(pairs)
    print(s2)
    print(grand[1999]["nom"])
    let relu = json.loads(json.dumps(grand))
    print(relu == grand)
    print(len(json.dumps(grand)))
    let index: json = {}
    for i in range(300) {
        index["cle" + str(i)] = i
    }
    print(index["cle299"] + index["cle7"])
    print(len(index))
}
