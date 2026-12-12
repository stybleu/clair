// V0.81 : les f-strings, format() et repr() comme Python ; les textes entre ' '
// Les lignes avant "--- Clair seul" sont comparées à tests/fstrings.py (le même programme en Python).
import json

def carre(x: int) -> int {
    return x * x
}

def ligne(nom: string, qte: int, prix: float) -> string {
    return f"{nom:<12}{qte:>4}{prix:>10.2f} €"
}

def main() {
    let nom = "Ada"
    let age = 36
    let prix = 1234.5
    let ok = true
    let vide = ""

    // les valeurs
    print(f"{nom} a {age} ans")
    print(f"{prix} {ok} {not ok} {vide}|{-7} {0.1 + 0.2} {1e20} {1.5e-7} {100.0}")
    print(f"{age + 4} {carre(age)} {len(nom)} {nom.upper()} {nom[0]} {prix * 2}")
    print(f"{{accolades}} {{{age}}} }}{nom}{{")
    print(f'avec des apostrophes : {nom}, "guillemets"')
    print(f"tab\t{age}\\n")

    // =, !r, !s
    print(f"{age=} {nom=} {prix=} {ok=}")
    print(f"{age = } {age + 1 = }")
    print(f"{nom!r} {nom!s} {nom!r:>8} {age!r}")
    print(f"{'l\'eau'!r} {'dit "oui"'!r}")

    // les entiers
    print(f"[{age:5}] [{age:<5}] [{age:^5}] [{age:05}] [{-age:05}] [{age:+}] [{age: }]")
    print(f"{1234567:,} {1234567:_} {-1234567:,} {1234:010,} {1234:08,}")
    print(f"{age:b} {age:o} {age:x} {age:X} {age:#b} {age:#o} {age:#x} {255:#010x} {65535:_x}")
    print(f"{65:c} {233:c} {8364:c} {age:e} {age:.2f} {age:%} {age:g} {age:n}")
    print(f"[{age:*^9}] [{age:·>6}] [{age:=+8}]")

    // les nombres à virgule
    print(f"{prix:.2f} [{prix:10.1f}] [{prix:<10.1f}] [{prix:^12.3f}] {prix:+.0f} {prix:,.2f}")
    print(f"{prix:e} {prix:.3e} {prix:E} {prix:g} {prix:.3g} {prix:G} {0.000012345:g} {prix:.3} {5.0:.1}")
    print(f"{0.256:%} {0.256:.1%} {-0.0:.1f} {-0.0001:z.2f} {1.0:#.0f} {2.5:.0f} {3.5:.0f}")
    print(f"{1e300 * 10} {-1e300 * 10:.2f} {1e300 * 10:F} [{1234567.891:015,.2f}] {prix:010}")

    // les textes
    print(f"[{nom:10}] [{nom:<10}] [{nom:>10}] [{nom:^10}] [{nom:*^10}] [{nom:.2}] [{nom:>6.1}]")
    print(f"[{'été':>6}] [{'été':^7}] [{'titre':─^15}]")
    print(f"[{nom:05}]")

    // un format calculé
    let largeur = 12
    let chiffres = 3
    print(f"[{prix:{largeur}.{chiffres}f}] [{nom:>{largeur}}] [{age:0{largeur - 6}d}]")

    // les listes, les dictionnaires, les tuples
    let xs = [1, 2, 3]
    let fs = [1.5, 2.0, 0.1]
    let mots = ["a", "l'eau"]
    let grille = [[1, 2], [3]]
    let d = {"x": 1.5, "y": 2.0}
    let t = (1, "deux")
    let u = (3.5, true, "x")
    print(f"{xs} {fs} {mots} {grille} {d} {t} {u}")
    print(f"{xs!r} {t!r} {xs[1:]} {[x * x for x in xs]}")
    print(str(xs) + " " + str(d) + " " + str(t))

    // json : chaque valeur selon son genre
    let v = json.loads("{\"ville\": \"Rennes\", \"temp\": 21.456, \"n\": 3, \"ok\": true, \"rien\": null, \"l\": [1, \"a\"]}")
    print(f"{v['ville']}: {v['temp']:.1f} °C, {v['n']:03d}, {v['ok']}, {v['rien']}, {v['l']}")
    print(f"{v["ville"]!r} {v['ville']:>8} {v['n']:x}")
    print(f"{v}")

    // format() et repr()
    print(format(1234567, ","))
    print(format("ab", ">5") + "|")
    print(format(0.5, ".1%"))
    print(format(255, "#x"))
    print(repr("l'eau") + " " + repr("a\nb") + " " + repr(3) + " " + repr(2.5))
    print(format(prix, f".{chiffres}f"))

    // dans une fonction, une boucle, une liste
    print(ligne("Pommes", 3, 2.5))
    print(ligne("Cerises", 12, 14.95))
    let numeros: list[string] = [f"{i:02d}" for i in range(5)]
    print(str(numeros))
    let total = 0
    for i in range(1000) {
        let s = f"ligne {i:04d} : {i * 1.5:.1f}"
        total = total + len(s)
    }
    print(total)
    let par_nom: dict[string, int] = {}
    for i in range(3) {
        par_nom[f"cle{i}"] = i
    }
    print(str(par_nom))
    print(f"{f'{age}' + 'x'}")

    print("--- Clair seul")
    // une erreur de format calculé : ValueError, attrapée
    let mauvais = "q"
    try {
        print(f"{age:{mauvais}}")
    } except ValueError as e {
        print("ValueError : " + e)
    }
    try {
        print(f"{v['l']:>5}")
    } except TypeError as e {
        print("TypeError : " + e)
    }
    // les autres nombres de Clair
    let grand = bigint(1)
    for i in range(100) {
        grand = grand * 2
    }
    print(f"{grand} [{grand:,}] [{-grand:>40,}]")
    let max64: u64 = u64(0) - u64(1)
    print(f"{max64} {max64:,} {max64:x}")
    let petit: float32 = float32(0.1)
    print(f"{petit} {petit:.3f}")
    let m = 9.81 ± 0.02
    print(f"{m} {m:.3f}")
    // un texte sur deux lignes
    print(f"un
{nom}")
}
