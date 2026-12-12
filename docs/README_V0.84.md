# Clair V0.84

## Python traduit en Clair : `clair jeu.py`

```
$ clair jeu.py               traduit jeu.py en jeu.cl, le compile et le lance (comme python3 jeu.py)
$ clair jeu.py -o jeu        traduit et compile seulement : ./jeu ensuite
$ python3 ~/clair/tools/py2clair/py2clair.py jeu.py      traduit seulement (jeu.cl)
```

Le programme Clair affiche exactement ce qu'afficherait Python, mais il est compilé en C : sur
`tests/py2clair/vitesse.py` en taille réelle (fib(30), un crible jusqu'à 2 millions, Collatz,
un dictionnaire de 300 000 mots), Python met 2,7 s et Clair 0,08 s, soit **35 fois plus vite**.

`jeu.cl` reste à côté de `jeu.py` : c'est du Clair qu'on peut lire, changer, et compiler comme
les autres programmes.

```python
def collatz(limite):
    meilleur, longueur = 1, 1
    for n in range(1, limite):
        x, k = n, 1
        while x != 1:
            x = x // 2 if x % 2 == 0 else 3 * x + 1
            k += 1
        if k > longueur:
            meilleur, longueur = n, k
    return meilleur, longueur
```

devient

```
def collatz(limite: int) -> tuple[int, int] {
    let meilleur, longueur = 1, 1
    for n in range(1, limite) {
        let x, k = n, 1
        while x != 1 {
            if (x % 2) == 0 {
                x = py_fdiv(x, 2)
            } else {
                x = ((3 * x) + 1)
            }
            k += 1
        }
        if k > longueur {
            meilleur, longueur = n, k
        }
    }
    return (meilleur, longueur)
}
```

### Comment py2clair trouve les types

Python ne les écrit pas ; Clair en a besoin. `py2clair` (écrit en Python, avec le module `ast`)
parcourt tout le programme jusqu'à ce que rien ne change :

- une variable prend les types de tout ce qu'on y met (un `int` et un `float` donnent un `float`) ;
- un paramètre, ceux de tous les appels de la fonction ; ce qu'elle rend, ceux de ses `return` ;
- une liste vide `[]` prend le type de ce qu'on y ajoute plus loin (`append`, `insert`, `xs[i] = ...`),
  même dans une autre fonction (une liste donnée à une fonction qui la remplit) ;
- un champ, ceux de tous ses `self.x = ...`.

Un nom qui sert à deux variables qui ne se croisent pas (`ligne = input()` puis `ligne = int(ligne)`)
devient deux variables (`ligne`, `ligne_2`), comme un compilateur les sépare.

### Ce qui est traduit

- fonctions (valeurs par défaut, arguments nommés, récursion), `if __name__ == "__main__"`, `main()` ;
- `int`, `float`, `bool`, `str` ; listes, dictionnaires, tuples, ensembles (`set` : un dictionnaire de Clair) ;
- `//` et `%` de Python (arrondis vers le bas, aussi pour les nombres négatifs), `**`, `/` toujours à virgule,
  `ZeroDivisionError` avec le message de Python ;
- `print(a, b, sep=..., end=...)`, f-strings (avec leur format), `"%d %.2f" % (...)`, `"{} {:>5}".format(...)` ;
- `x if c else y`, `a or b` sur des valeurs, `0 < x < 10`, `x in (1, 2)`, `not liste` ;
- compréhensions de listes, d'ensembles, de dictionnaires (aussi à plusieurs `for`), générateurs dans
  `sum`, `any`, `all`, `min`, `max`, `join` ;
- `len`, `range`, `enumerate` (`start=`), `zip`, `sorted`, `reversed`, `min`, `max` (`key=`, `default=`),
  `sum`, `abs`, `round` (comme Python : `round(2.5) == 2`), `divmod`, `pow`, `map`, `filter`, `list`, `dict`,
  `set`, `chr`, `ord`, `hex`, `bin`, `int(texte, 16)`, `isinstance`, `input` ;
- les méthodes des textes, des listes (`pop`, `insert`, `remove`, `index`, `count`, `extend`, `reverse`,
  `sort(key=, reverse=)`, `copy`), des dictionnaires (`get`, `pop`, `setdefault`, `update`, `items`...),
  des ensembles (`add`, `discard`, `|`, `&`, `-`, `issubset`...) ;
- les classes : `__init__`, méthodes, `@staticmethod`, constantes de classe, `@dataclass`, `__str__`,
  `__repr__`, `__eq__`, `__lt__`, `__add__`, `__len__`, `__getitem__`, `__contains__`... ;
- les erreurs : `try`, `except ... as e`, `else`, `finally`, `raise`, `assert`, ses propres erreurs
  (`class SoldeError(Exception): pass`) ;
- `global` : les variables du programme qu'une fonction lit ou change (constantes : des fonctions ;
  les autres : les champs d'un objet `g`, donné aux fonctions qui en ont besoin) ;
- `math`, `random` (les mêmes tirages que Python pour la même graine), `time.time()`, `sys.exit()`,
  `collections` (`defaultdict`, `Counter` et `most_common`, `deque`), `heapq` ;
- `with open(...) as f` : `f.read()`, `f.readlines()`, `f.write()` (modes `r`, `w`, `a`).

### Ce qui n'est pas traduit (py2clair le dit, avec la ligne)

```
$ clair trouve.py
py2clair: trouve.py:3 : meilleur = None n'est pas traduit : en Clair une variable a toujours une valeur (un nombre, un texte, une liste...)
    meilleur = None
```

- `None` comme valeur (Clair n'en a pas pour un nombre, un texte ou un objet), une fonction qui peut
  finir sans `return` alors qu'elle rend une valeur ailleurs ;
- les générateurs (`yield`), `async`, `match`, `:=`, `*args`, `**kwargs`, `lambda` gardée dans une variable ;
- l'héritage de classes (sauf les erreurs à soi), les fonctions et classes définies dans une fonction ;
- un dictionnaire ou une liste qui mélange les types (`{"nom": "Ana", "notes": [15, 12]}`) :
  écris une classe (`@dataclass`) ;
- les modules autres que `math`, `random`, `time`, `sys`, `collections`, `heapq`, `dataclasses`, `typing`.

### Les différences qui restent

- Les entiers de Clair ont 64 bits : au-delà de 9 223 372 036 854 775 807, Python continue et Clair
  fait le tour (`2 ** 100` écrit dans le programme est refusé).
- Une variable (ou un paramètre, un champ) qui reçoit tantôt un `int`, tantôt un `float` est un `float` :
  là où Python afficherait `120`, Clair affiche `120.0`.
- Un ensemble de nombres se parcourt dans l'ordre croissant (c'est l'ordre de Python pour les petits
  nombres, pas toujours pour les grands).
- `print(..., file=sys.stderr)` écrit sur la sortie normale.

## Dans Clair lui-même

Le traducteur a demandé quelques ajouts à Clair, utiles partout :

- `xs.pop()`, `xs.pop(i)`, `xs.insert(i, v)`, `xs.clear()`, `del xs[i]` sur les listes ;
- `d.pop(k)`, `d.pop(k, défaut)`, `d.clear()`, `del d[k]` sur les dictionnaires ;
- les erreurs de Python : `pop from empty list`, `pop index out of range` (`IndexError`), une clé
  absente (`KeyError`) ;
- `str()` d'un `dict[int, ...]` écrit ses clés comme des nombres (`{3: 't'}`, et non `{'3': 't'}`),
  et les tuples rangés dans une liste ou un dictionnaire gardent leurs parenthèses (`[(1, 'z')]`).

## Les tests

`tests/py2clair/` : 16 programmes Python (algorithmes de tri, BFS et Dijkstra, jeu de la vie, banque,
cartes, menus lus au clavier, fichiers...) traduits, compilés et lancés par `tests/run_tests.sh`,
qui compare leur sortie à celle de `python3` ; `tests/py2clair/erreurs/` vérifie les messages de ce
qui n'est pas traduit.
