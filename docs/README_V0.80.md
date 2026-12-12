# Clair V0.80

## Attraper les erreurs : `try`, `except`, `else`, `finally`, `raise`

Jusqu'ici, une erreur arrêtait le programme : `int("abc")`, `xs[10]`, `1 / 0`, un fichier qui manque.
Maintenant, on peut l'attraper et continuer, comme en Python. Les blocs ont leurs accolades, comme
partout en Clair.

```
def lire(s: string) -> int {
    try {
        return int(s)
    } except ValueError {
        return -1
    }
}
```

### Les formes

```
try {
    let v = int(texte)
    print(100 / v)
} except ValueError as e {
    print("pas un nombre : " + e)
} except (ZeroDivisionError, OverflowError) {
    print("calcul impossible")
} except {
    print("une autre erreur")
} else {
    print("aucune erreur")
} finally {
    print("toujours")
}
```

- `except Nom` attrape une erreur et ses enfants (voir la famille plus bas).
- `except (A, B)` attrape l'une ou l'autre.
- `as e` donne le message de l'erreur, un `string` (ce qu'afficherait `str(e)` en Python).
- `except` seul attrape tout, comme `except Exception`.
- `else` passe quand le `try` est allé au bout sans erreur.
- `finally` passe toujours : après le `try`, après un `except`, avant un `return`, un `break` ou un
  `continue` qui sort du `try`, et avant qu'une erreur non attrapée continue sa route.
- Un `try` peut n'avoir qu'un `finally`.

Les `except` passent dans l'ordre : le premier qui convient est le seul lancé. Une erreur
qu'aucun `except` n'attrape sort du `try` (après son `finally`) vers le `try` du dessus, ou vers la
fonction qui a appelé, jusqu'à `main`. Sans aucun `try` pour elle, le programme s'arrête comme avant,
avec le même message.

### `raise`

```
if montant < 0 {
    raise ValueError("montant négatif : " + str(montant))
}
```

- `raise Nom("message")` lance une erreur. Le message est un `string` (`str(x)` pour un nombre).
- `raise Nom` lance une erreur sans message.
- `raise` seul, dans un `except`, relance la même erreur, plus loin.
- Ses propres erreurs : tout nom qui commence par une majuscule et finit par `Error` ou
  `Exception` (`SoldeError`, `ImportPDFError`). Elles sont enfants de `Exception`.

Une erreur lancée et jamais attrapée affiche, comme les autres :

```
Clair runtime error: SoldeError: le solde est faux (line 91)
```

et le programme s'arrête avec le code 1.

### Les noms des erreurs de Clair

Chaque erreur de Clair et de ses modules a son nom, celui que Python donnerait :

| Erreur | Exemple |
|---|---|
| `ValueError` | `int("abc")`, `float("x1")`, `max([])`, `chr(-1)`, `"abc".index("z")` |
| `IndexError` | `xs[10]`, `m[64][0]`, `s[99]`, `choice([])` |
| `KeyError` | `d["absente"]` |
| `ZeroDivisionError` | `1 / 0`, `5 % 0` |
| `OverflowError` | un `int128` qui déborde |
| `TypeError` | `ord("ab")`, `v["a"]` sur une liste `json` |
| `FileNotFoundError`, `PermissionError`, `OSError` | `read_text("/nulle/part.txt")` |
| `JSONDecodeError` | `json.loads("{oops")` |
| `AssertionError` | `assert(1 == 2)` |
| `EOFError` | `input_int()` quand l'entrée est finie |
| `MemoryError` | plus de mémoire |
| `RuntimeError` | les autres |

### La famille des erreurs

Un `except` attrape aussi les enfants de son erreur, comme en Python :

- `Exception` : toutes ;
- `ArithmeticError` : `ZeroDivisionError`, `OverflowError`, `FloatingPointError` ;
- `LookupError` : `IndexError`, `KeyError` ;
- `OSError` : `FileNotFoundError`, `PermissionError`, `FileExistsError`, `IsADirectoryError`,
  `TimeoutError`, `ConnectionError`... ;
- `ValueError` : `UnicodeError`, `JSONDecodeError` ;
- `RuntimeError` : `NotImplementedError`, `RecursionError`.

### Dans le module `web`

Un `try` marche dans une route. Une erreur qui n'est pas attrapée donne toujours la page 500, après
les `finally` ; le serveur continue de répondre aux autres requêtes.

```
@web.route("/essai/<texte>")
def essai(texte: string) -> string {
    try {
        return "nombre " + str(int(texte) * 2)
    } except ValueError as e {
        return "pas un nombre : " + e
    }
}
```

### Ce qui n'est pas une erreur

- `os.exit(3)` dans un `try` arrête le programme avec le code 3 : ce n'est pas une erreur.
- `pdf.text` et `pdf.pages` ne lancent pas d'erreur pour un fichier illisible : ils rendent `""`
  ou `[]`, et `pdf.error()` dit pourquoi (comme en V0.79.1).
- Une erreur sur un autre cœur (dans un calcul que Clair partage entre les cœurs) arrête le
  programme, comme avant.

### Ce que ça coûte

Un programme sans `try` donne exactement le même C qu'avant : même vitesse, même taille.

Entrer dans un `try` coûte quelques nanosecondes (`sigsetjmp` sans sauver les signaux, donc sans
appel système, même sur Android). Mieux vaut le mettre autour d'une boucle que dedans quand la
boucle tourne des millions de fois. Les variables changées dans le `try` gardent leur valeur dans
l'`except` ; les grands nombres (`bigint`) et la mémoire des boucles sont remis en ordre.

## `None` pour les valeurs `json`

Une valeur `json` peut être `null`. En Clair, c'est `None`, comme en Python :

```
let p = json.loads(texte)
if p.get("ville") is None {
    print("pas de ville")
}
if p["age"] is not None {
    print(p["age"])
}
let rien = None                       // une valeur json
print(json.dumps({"a": None}))        // {"a": null}
```

- `x is None` et `x is not None` marchent sur une valeur `json`.
- Un `int`, un `float`, un `string`, une liste ou un objet ont toujours une valeur en Clair :
  `let x: int = None` et `x is None` sur un `int` sont refusés à la compilation, avec un message qui
  le dit.
- `is` ne sert qu'avec `None` (`==` compare deux valeurs).

## Clair Studio

`try`, `except`, `finally`, `raise`, `is` et `None` sont colorés et proposés par l'autocomplétion.

## Tests

- `tests/try_except.cl` : les erreurs de Clair attrapées avec leur famille, `as e`, `else`,
  `finally` avec `return`, `break` et `continue`, un `try` dans un `try`, `raise` et `raise` seul,
  une erreur dans un `except`, les grands nombres, une `lambda`, les matrices, les erreurs de `json`,
  `None`, `os.exit` non attrapé, une erreur non attrapée (code 1).
- `tests/web/site.cl` : un `try` dans une route, une erreur non attrapée qui donne la page 500.
- Sept programmes refusés avec leur message (`try` sans `except`, nom d'erreur inconnu, `raise`
  seul hors d'un `except`, message qui n'est pas un `string`, `except` perdu, `is None` sur un
  `int`, `None` dans un `int`).
