# Clair V0.81

## Les f-strings, comme Python

Un texte qui commence par `f` met des valeurs entre accolades :

```
let nom = "Ada"
let age = 36
print(f"{nom} a {age} ans")              // Ada a 36 ans
print(f"Total : {prix:,.2f} €")          // Total : 1,234.50 €
print(f"{age=} {nom!r}")                 // age=36 'Ada'
```

Tout ce que Python 3.12 accepte entre les accolades marche : une variable, un calcul, un appel,
`d['cle']`, `xs[1:]`, une liste en compréhension, et même une f-string dans une f-string.
Un test compare 41 lignes de f-strings à Python : il écrit exactement la même chose.

### Les formes

| Écrit | Donne |
|---|---|
| `f"{x}"` | `x` écrit comme `str(x)` |
| `f"{x:spec}"` | `x` écrit avec un format (voir plus bas) |
| `f"{x!r}"` | `repr(x)` : un texte avec ses guillemets, `'Ada'` |
| `f"{x!s}"` | `str(x)` |
| `f"{x=}"`, `f"{x = }"` | `x=36` : le texte de l'expression, puis sa valeur |
| `f"{x:{largeur}.{n}f}"` | un format calculé pendant que le programme tourne |
| `f"{{` et `}}"` | une accolade |

### Le format après `:`

C'est le format de Python : `[[remplissage]alignement][signe][z][#][0][largeur][,|_][.précision][type]`.

| Exemple | Donne |
|---|---|
| `f"{3.14159:.2f}"` | `3.14` |
| `f"{1234567.891:,.2f}"` | `1,234,567.89` |
| `f"{0.256:.1%}"` | `25.6%` |
| `f"{1234.5:.3e}"` | `1.234e+03` |
| `f"{36:>5}"`, `f"{36:<5}"`, `f"{36:^5}"` | `   36`, `36   `, ` 36  ` |
| `f"{36:05}"`, `f"{-36:05}"` | `00036`, `-0036` |
| `f"{36:+}"` | `+36` |
| `f"{255:x}"`, `f"{255:#x}"`, `f"{36:08b}"`, `f"{8:o}"` | `ff`, `0xff`, `00100100`, `10` |
| `f"{65:c}"` | `A` |
| `f"{nom:*^11}"` | `****Ada****` |
| `f"{'titre':─^15}"` | `─────titre─────` (n'importe quel caractère pour remplir) |
| `f"{nom:.2}"` | `Ad` (les deux premiers caractères) |

- Une largeur compte les caractères, pas les octets : `f"{'été':>6}"` donne bien trois espaces, puis `été`.
- Les colonnes d'un tableau s'alignent toutes seules :

```
def ligne(nom: string, qte: int, prix: float) -> string {
    return f"{nom:<12}{qte:>4}{prix:>10.2f} €"
}
```
```
Pommes         3      2.50 €
Cerises       12     14.95 €
```

### Ce qui s'écrit

- Les textes, les nombres (`int`, `float`, `float32`, `u8` à `u64`, `i8` à `i32`), les `bool`
  (`True`, `False`).
- Les `bigint` (`f"{x:,}"` groupe leurs chiffres) et les `bigfloat` (une largeur, un alignement).
- Les mesures : `f"{g}"` donne `9.810 ± 0.020`, et `f"{g:.3f}"` marche aussi.
- Les listes, les dictionnaires et les tuples, comme Python : `[1, 2]`, `['a', "l'eau"]`,
  `{'x': 1.5}`, `(1, 'deux')`.
- Les valeurs `json` : selon leur genre. Un nombre prend un format de nombre (`f"{v['temp']:.1f}"`),
  un texte un format de texte.
- Un objet d'une classe ne s'écrit pas tout seul : `f"{p}"` est refusé, avec un message qui
  propose d'écrire ses champs (`{p.nom}`).

### Les erreurs

Un format écrit dans le programme est vérifié à la compilation, avec les mots de Python :

```
semantic error: format ".2d": Precision not allowed in integer format specifier (line 9)
parse error at 9:15: f-string: single '}' is not allowed (write }} for a brace)
```

Un format calculé pendant que le programme tourne est vérifié à ce moment-là. Une erreur donne
`ValueError` (`Invalid format specifier 'q' for object of type 'int'`), qu'un `try` peut attraper.

## `format()`, `repr()` et `str()`

- `format(x, spec)` prend tout le format de Python : `format(1234567, ",")`, `format("ab", ">5")`.
  Le format peut aussi être calculé : `format(prix, f".{n}f")`.
- `repr(x)` est nouveau : `repr("l'eau")` donne `"l'eau"` avec ses guillemets.
- `str(xs)` écrit une liste, un dictionnaire ou un tuple : `str([1.5, 2.0])` donne `[1.5, 2.0]`.

## Les textes entre `'`

`'abc'` est un texte, comme `"abc"`. Ça permet `"l'eau"` et `'il dit "oui"'`, et surtout les clés
d'un dictionnaire dans une f-string : `f"{d['ville']}"`.

## Plus rapide

- Une f-string écrit ses morceaux directement dans un seul texte, sans fabriquer un texte pour
  chaque nombre. Sur `f"ligne {i} : {x:.2f} € pour {n} articles"`, c'est 1,6 fois plus rapide que
  `"ligne " + str(i) + " : " + format(x, ".2f") + ...`, et plus rapide que Python.
- `str(x)` d'un `float` (et `f"{x}"`, `json.dumps`) est 3 fois plus rapide : le plus court nombre
  de chiffres qui redonne `x` est cherché à partir de 15 chiffres au lieu de 1. Le résultat ne
  change pas : il reste celui de `repr()` en Python (vérifié sur 300 000 nombres au hasard, des
  plus petits aux plus grands).

## Clair Studio

Dans une f-string, les expressions entre accolades sont colorées comme le reste du code. Les textes
entre `'` sont colorés aussi. `repr` est proposé par l'autocomplétion.

## Tests

- `tests/fstrings.cl` : toutes les formes ci-dessus. Ses 41 premières lignes sont comparées à
  `tests/fstrings.py`, le même programme en Python, quand Python 3.12 (ou plus récent) est
  installé.
- Six programmes refusés avec leur message (`{}` vide, `}` seule, format faux pour un entier, objet,
  `{` sans `}`, `!a`).
- `format(x, s)` avec un format calculé et `str(liste)`, refusés avant, marchent maintenant :
  leurs deux anciens tests de refus sont remplacés.
