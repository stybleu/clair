# Le jumeau en Python de tests/fstrings.cl (jusqu'a "--- Clair seul") : les deux doivent ecrire la meme chose
import json

def carre(x):
    return x * x

def ligne(nom, qte, prix):
    return f"{nom:<12}{qte:>4}{prix:>10.2f} €"

nom = "Ada"
age = 36
prix = 1234.5
ok = True
vide = ""

print(f"{nom} a {age} ans")
print(f"{prix} {ok} {not ok} {vide}|{-7} {0.1 + 0.2} {1e20} {1.5e-7} {100.0}")
print(f"{age + 4} {carre(age)} {len(nom)} {nom.upper()} {nom[0]} {prix * 2}")
print(f"{{accolades}} {{{age}}} }}{nom}{{")
print(f'avec des apostrophes : {nom}, "guillemets"')
print(f"tab\t{age}\\n")

print(f"{age=} {nom=} {prix=} {ok=}")
print(f"{age = } {age + 1 = }")
print(f"{nom!r} {nom!s} {nom!r:>8} {age!r}")
print(f"{'l\'eau'!r} {'dit "oui"'!r}")

print(f"[{age:5}] [{age:<5}] [{age:^5}] [{age:05}] [{-age:05}] [{age:+}] [{age: }]")
print(f"{1234567:,} {1234567:_} {-1234567:,} {1234:010,} {1234:08,}")
print(f"{age:b} {age:o} {age:x} {age:X} {age:#b} {age:#o} {age:#x} {255:#010x} {65535:_x}")
print(f"{65:c} {233:c} {8364:c} {age:e} {age:.2f} {age:%} {age:g} {age:n}")
print(f"[{age:*^9}] [{age:·>6}] [{age:=+8}]")

print(f"{prix:.2f} [{prix:10.1f}] [{prix:<10.1f}] [{prix:^12.3f}] {prix:+.0f} {prix:,.2f}")
print(f"{prix:e} {prix:.3e} {prix:E} {prix:g} {prix:.3g} {prix:G} {0.000012345:g} {prix:.3} {5.0:.1}")
print(f"{0.256:%} {0.256:.1%} {-0.0:.1f} {-0.0001:z.2f} {1.0:#.0f} {2.5:.0f} {3.5:.0f}")
print(f"{1e300 * 10} {-1e300 * 10:.2f} {1e300 * 10:F} [{1234567.891:015,.2f}] {prix:010}")

print(f"[{nom:10}] [{nom:<10}] [{nom:>10}] [{nom:^10}] [{nom:*^10}] [{nom:.2}] [{nom:>6.1}]")
print(f"[{'été':>6}] [{'été':^7}] [{'titre':─^15}]")
print(f"[{nom:05}]")

largeur = 12
chiffres = 3
print(f"[{prix:{largeur}.{chiffres}f}] [{nom:>{largeur}}] [{age:0{largeur - 6}d}]")

xs = [1, 2, 3]
fs = [1.5, 2.0, 0.1]
mots = ["a", "l'eau"]
grille = [[1, 2], [3]]
d = {"x": 1.5, "y": 2.0}
t = (1, "deux")
u = (3.5, True, "x")
print(f"{xs} {fs} {mots} {grille} {d} {t} {u}")
print(f"{xs!r} {t!r} {xs[1:]} {[x * x for x in xs]}")
print(str(xs) + " " + str(d) + " " + str(t))

v = json.loads("{\"ville\": \"Rennes\", \"temp\": 21.456, \"n\": 3, \"ok\": true, \"rien\": null, \"l\": [1, \"a\"]}")
print(f"{v['ville']}: {v['temp']:.1f} °C, {v['n']:03d}, {v['ok']}, {v['rien']}, {v['l']}")
print(f"{v["ville"]!r} {v['ville']:>8} {v['n']:x}")
print(f"{v}")

print(format(1234567, ","))
print(format("ab", ">5") + "|")
print(format(0.5, ".1%"))
print(format(255, "#x"))
print(repr("l'eau") + " " + repr("a\nb") + " " + repr(3) + " " + repr(2.5))
print(format(prix, f".{chiffres}f"))

print(ligne("Pommes", 3, 2.5))
print(ligne("Cerises", 12, 14.95))
numeros = [f"{i:02d}" for i in range(5)]
print(str(numeros))
total = 0
for i in range(1000):
    s = f"ligne {i:04d} : {i * 1.5:.1f}"
    total = total + len(s)
print(total)
par_nom = {}
for i in range(3):
    par_nom[f"cle{i}"] = i
print(str(par_nom))
print(f"{f'{age}' + 'x'}")
