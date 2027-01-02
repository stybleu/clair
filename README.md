# Clair

Clair est un langage de programmation expérimental.
Son compilateur est écrit en C et utilise Clang.
Il s'écrit presque comme Python, avec des accolades et `let`, et Clair le traduit en C.

## Un aperçu

```
Class Ville {
    nom: string
    habitants: int
}

def densite(v: Ville, surface: float) {
    return float(v.habitants) / surface
}

def main {
    let villes = [Ville("Lyon", 522000), Ville("Paris", 2103000), Ville("Nice", 342000)]
    for v in sorted(villes, key=lambda v: v.habitants, reverse=true) {
        print(v.nom.upper())                                      // PARIS, LYON, NICE
    }
    print(sum(map(lambda v: v.habitants, villes)))                // 2967000
    let grandes = filter(lambda v: v.habitants > 400000, villes)
    print(", ".join(map(lambda v: v.nom, grandes)))               // Lyon, Paris
    print(int(densite(villes[1], 105.4)))                         // 19952
}
```

Les types sont devinés (`let x = 5`, une fonction sans `-> type` rend le type de ses `return`) et vérifiés
avant de lancer le programme.

## Démarrer avec Clair Studio (Termux, sur Android)

```sh
pkg install -y git
git clone https://github.com/stybleu/clair ~/clair
sh ~/clair/tools/studio/studio.sh
```

La première fois, `studio.sh` installe ce qui manque (clang, cmake, make), compile Clair puis le Studio
(quelques minutes), et ouvre l'éditeur dans le navigateur du téléphone. Les fois suivantes, il s'ouvre
tout de suite, et recompile Clair seul quand ses sources ont changé (après un `git pull`). Tes programmes
sont dans `~/clair_projets`. Le détail : [Clair Studio](docs/README_V0.58.md).

## Clair Studio Android : nouveautés du laboratoire

Des améliorations de l'éditeur sont expérimentées dans
**Clair Studio Labo** sur Android :

- Coloration syntaxique enrichie des classes, méthodes,
  attributs et variables.
- Autocomplétion des membres et méthodes des objets.
- **Aller à la définition** depuis le menu Android,
  accessible par un appui long sur le code.
- Surlignage de la déclaration retrouvée.
- Commandes **Annuler** et **Refaire** distinctes de
  la navigation dans le code.

Un test de navigation sur un programme de 150 lignes
a été effectué dans le laboratoire.

**Statut : expérimental.** Ces fonctions ne sont
pas encore intégrées dans l'application stable.
Le retour à l'emplacement initial reste à fiabiliser.

[Documentation détaillée du laboratoire](docs/README_STUDIO_NAVIGATION_V63.md).

## Fonctionnalités

- Calculs pour une page web : `@export` et `clair calculs.cl --module -o calculs.js`, sans écrire de C ni de script ; `a if c else b` partout ([documentation](docs/README_V0.88.md))
- Le [SIMD WebAssembly](docs/README_V0.94.md) est disponible sur demande avec `--module --simd`.
- [Optimisations pour WebGL 2](docs/README_V0.95.md) avec `--glsl-opt`, `--glsl-mediump` et `--glsl-report`.
- [Calculs multicœurs pour les pages web](docs/README_V0.96.md) avec `--module --workers`.
- [Calculs évités dans les shaders](docs/README_V0.97.md) et compteurs `deferred` et `unused`.
- Images sur la carte graphique : des shaders écrits en Clair, traduits en GLSL pour WebGL 2, avec leurs erreurs dites avant ([documentation](docs/README_V0.87.md)) ; le même fichier en WGSL pour WebGPU, et `@compute` pour des calculs libres sur la carte graphique ([documentation](docs/README_V0.92.md))
- Squelettes comme Python : `pass`, `def main { }`, parenthèses et `-> type` facultatifs, `return` seul, `else if` ([documentation](docs/README_V0.72.md))
- Types devinés comme Python : `let x = 5`, `let p = Point(1.0, 2.0)`, `let xs = [1.0, 2.5]`, et le type rendu par une fonction sans `-> type`, même récursive, mutuelle ou méthode ; `let` reste nécessaire pour créer une variable ([documentation](docs/README_V0.73.md))
- Textes comptés en caractères (`len`, `s[i]`, tranches, `for c in s`) et méthodes de `str` de Python : `lower`, `upper`, `title`, `split`, `join`, `strip`, `find`, `replace`, `startswith`, `isalpha`, `center`…, résultats identiques à ceux de Python, accents et Unicode compris ([documentation](docs/README_V0.72.md))
- Listes d'objets (`list[Point]`, un arbre `Class Noeud { enfants: list[Noeud] }`), listes de listes à toute profondeur (`grille[i][j] = v`, `grille[i].append(v)`), dictionnaires à clés entières (`dict[int, string]`) et de toutes valeurs (`dict[string, list[int]]`, `dict[string, Ville]`) ([documentation](docs/README_V0.74.md))
- Fonctions comme valeurs : `integrer(carre, 0.0, 1.0)` avec le type `def(float) -> float`, `lambda`, fonctions qui rendent des fonctions, listes, dictionnaires et champs de fonctions ; `sorted`, `sort`, `min`, `max`, `sum`, `map`, `filter` avec `key=` et `reverse=`, tri stable comme Python ([documentation](docs/README_V0.75.md))
- Tuples comme Python : `(a, b)`, `return x, y`, `let a, b = f()`, `a, b = b, a`, `for k, v in d.items()`, comparaison et tri (`key=lambda p: (p.nom, p.age)`), clés de dictionnaire `memo[(i, j)]`, `zip`, `d.get(k, 0)`, `s.partition(sep)` ; les textes se comparent avec `<` ([documentation](docs/README_V0.76.md))
- Arguments nommés et valeurs par défaut : `def f(x: int, n: int = 2)`, `f(n=3, x=5)` ; modules `json` (`json.loads`, `json.dumps` avec `indent=`, une valeur `json` lue comme en Python : `d["cle"]`, `for`, `in`, `.get()`) et `requests` (`requests.get(url, params=..., headers=..., timeout=...)`, `post(json=...)`, `r.status_code`, `r.json()`), sans Python installé ([documentation](docs/README_V0.77.md))
- Erreurs attrapées comme en Python : `try { } except ValueError as e { } else { } finally { }`, `except (KeyError, IndexError)`, `raise ValueError("...")`, `raise` seul, ses propres erreurs (`SoldeError`) ; toutes les erreurs de Clair et de ses modules ont leur nom (`int("abc")` donne `ValueError`, `xs[10]` `IndexError`, `1 / 0` `ZeroDivisionError`) ; `None` et `is None` pour les valeurs `json` ([documentation](docs/README_V0.80.md))
- Types int, float, bool et string ; `float32` comme en IA (NumPy), deux fois moins de mémoire et 4 nombres par instruction NEON
- Entiers machine `u8`, `u16`, `u32`, `u64`, `i8`, `i16`, `i32` (`i64` = `int`) qui font le tour comme en C et NumPy ; opérations sur les bits `& | ^ ~ << >>` ; nombres `0xFF`, `0b1010`, `0o755`, `1_000_000`
- Grands entiers exacts `int128`, `int256`, `int512`, `int1024` (jusqu'à 308 chiffres) et sans signe `uint128` .. `uint1024`, avec `abs`, `min`, `max`, `pow` exacts ; dépassements détectés
- `str(x)` et `format(x, ".9f")` comme en Python
- f-strings comme Python : `f"{nom} a {age} ans"`, `f"{prix:,.2f} €"`, `f"{x=}"`, `f"{s!r}"`, `f"{nom:<12}{qte:>4}"`, format calculé `f"{x:{largeur}.2f}"` ; tout le format de Python dans `format()`, `repr()`, `str(liste)` ; textes entre `'` ([documentation](docs/README_V0.81.md))
- Fichiers CSV de nombres (`load_csv`, `save_csv`), lignes de texte (`read_lines`, `split`, `strip`), `int("42")` et `float("2.5")` comme en Python
- Entrée et sortie comme en Python : `input()`, `read_lines()`, `read_text()`, `read_bytes()` (l'entrée ou un fichier), `write(s)` sans aller à la ligne, `write(octets)`, `write_file` ; octets `list[u8]` avec `encode`, `decode`, `ord`, `chr`
- Listes toutes faites : `[0] * n`, `[1, 2] * 3`, comme en Python
- Unités vérifiées à la compilation : `float[m]`, `float[m/s^2]`, `9.81[m/s^2]` ; `m + s` est refusé avant de lancer le programme, et le C reste le même (aucun coût) ; les constantes de `phys` et `astro` ont leur unité
- Mesures avec incertitude : `9.81 ± 0.02` (ou `+/-`), `measure[m/s^2]` ; Clair propage l'incertitude dans tout le calcul (corrélations comprises : `x - x` vaut `0 ± 0`), et les constantes de `phys` gardent leur incertitude de CODATA 2022
- Chaque erreur de compilation dit sa ligne (et son fichier dans un module) : `semantic error: undefined variable 'y' (line 5)`
- `import math as m`, `from astro import GM_mars`, `import orbite` (un fichier `orbite.cl`) comme en Python ; modules `math`, `phys` (constantes CODATA 2022) et `astro` (UAI, éphéméride DE440) rangés dans le compilateur, sans coût à l'exécution
- Nombres aléatoires `seed`, `random`, `randint`, `uniform`, `gauss`, `shuffle`, `choice` : mêmes tirages que Python pour la même graine
- Fonctions mathématiques (`sqrt`, `exp`, `log`, `tanh`, `pow`, `abs`, `min`, `max`…), conversions `int()` et `float()`, opérateur `%`, notation `1e-3`
- Fonctions, conditions et boucles, dont `for v in liste`, `for i, v in enumerate(liste)` et `for k in dico` comme en Python
- `xs[-1]`, `x in xs`, `x not in xs`, listes en compréhension `[x * x for x in xs if x > 0]`
- `x += v`, `-=`, `*=`, `/=`, `%=` ; tranches `xs[a:b:pas]` sur les listes et les chaînes, avec les règles de Python
- Listes et dictionnaires typés ; les dictionnaires gardent l'ordre des clés et les trouvent d'un coup (table de hachage dès 8 clés)
- Matrices `matrix[float]`, `matrix[int]`, `matrix[u8]`... : `m[i][j]`, `rows(m)`, `cols(m)`, un seul bloc mémoire comme en C
- Classes et objets, avec méthodes (`self`)
- Boucles sans fuite : les textes et les objets fabriqués pendant un tour de boucle sont rendus à la fin du tour quand rien ne les garde (lire un gros fichier ligne par ligne, compter des mots) ; les dictionnaires copient leurs clés
- Fonctions sans fuite : une liste faite par une fonction et utilisée tout de suite (`somme(paire(i))`, `paire(i)[1]`, `for v in carres(n)`, `x in voisins(k)`) est rendue à la mémoire dès la fin de l'instruction
- Classes rapides : une classe dont les champs ne changent jamais devient une structure du C, copiée comme un nombre ; un objet qui ne sort pas de sa fonction est rangé sur la pile ; aucune mémoire prise dans les boucles
- Écriture directe dans les champs : `self.w[i][j] = x`, `self.items.append(x)`
- Exemple complet : réseau de neurones entraîné sur XOR (`tests/xor_training.cl`)
- Appels de fonctions et de méthodes en instruction, mutation chaînée (`team.leader.age = 40`)
- Boucles rapides (`for` et `while`) : bornes vérifiées une fois avant la boucle, puis code vectorisable par Clang ; aussi les boucles triangulaires, à deux bouts, et les indices qui montent et descendent (piles, retours en arrière)
- Doubles boucles (produit de matrices) vérifiées une seule fois avant la boucle extérieure
- Produit de matrices reconnu et calculé en blocs : plus rapide que la triple boucle en C, résultat identique au bit près
- Couche dense (matrice × vecteur) calculée 8 lignes à la fois : environ 2 fois plus rapide, résultat identique au bit près
- Grands produits de matrices et grandes couches denses (activation comprise) sur tous les cœurs, en `float` et en `float32`, même résultat quel que soit le nombre de cœurs (`CLAIR_THREADS=1` pour un seul)
- Option `--sans-verif` pour les longs calculs déjà testés : aucune vérification de bornes
- Blocs `absolue { }` : la mémoire comme en C (`ptr[float32]`, `p[i]`, `p + k`, `address(xs)`, `alloc(n, 64)` aligné, `copy`, `fill`, `free`, `bytes`), sans aucune vérification, et `absolue def`
- Listes et matrices rendues pendant le programme quand plus rien ne les utilise (fin de bloc, `break`, `return`, remplacement)
- Jeux de tests des langages (n-body, spectral-norm, fannkuch-redux, pidigits, fasta, reverse-complement, nqueen, matmul de PLB2) comparés au C dans le rapport
- C généré lisible, proche du C écrit à la main
- Optimisations de listes sur la pile
- Optimisations SIMD ARM64 NEON
- Optimisation DCE (`--dce`) : suppression des fonctions, méthodes, classes et de certaines variables inutilisées ([documentation](docs/README_DCE.md))
- Différentiation automatique (--ad) : dérivées et gradients, compatible --dce.
- Division entière contrôlée
- Serveur web intégré (`import web`), aussi simple que Flask : routes `@web.route("/bonjour/<nom>")` vérifiées à la compilation, modèles de pages (`extends`, `if`, `for`), formulaires, cookies, fichiers de `static/`, pages PHP, données gardées dans `data/`, erreurs 500 sans arrêter le serveur ([documentation](docs/README_V0.55.md), exemple `exemples/web/`) ; sessions signées, mots de passe hachés comme Werkzeug, protection CSRF et DNS rebinding automatiques ([documentation](docs/README_V0.57.md))
- Clair Studio (`sh ~/clair/tools/studio/studio.sh`) : un IDE dans le navigateur du téléphone, écrit en Clair : éditeur avec couleurs et retrait automatique, ▶ compile et lance, erreurs sur leur ligne, programmes qui demandent une entrée, ■ arrête, fichiers, le C généré ([documentation](docs/README_V0.58.md)) ; erreurs soulignées pendant qu'on tape, autocomplétion selon l'endroit (modules, champs et méthodes, types, variables visibles), bouton 🧪 des tests, pas de recompilation d'un programme inchangé, gros fichiers fluides ([documentation](docs/README_V0.59.md)) ; Git intégré : changements et différences, versions, historique, revenir à une version, envoyer sur GitHub et récupérer, lignes modifiées dans la marge ([documentation](docs/README_V0.60.md)) ; thème clair ou sombre au choix, taille du texte, explorateur de fichiers avec sous-dossiers ([documentation](docs/README_V0.62.md)) ; bouton Copier de la console ([documentation](docs/README_V0.64.md)) ; la barre des touches et l'autocomplétion restent au-dessus du clavier ([documentation](docs/README_V0.64.1.md)) ; console rapide pour les programmes qui écrivent beaucoup ([documentation](docs/README_V0.71.2.md)) ; le texte sélectionné surligné partout, comme VS Code ([documentation](docs/README_V0.71.3.md)) ; rechercher et remplacer ([documentation](docs/README_V0.71.4.md)) ; modules proposés après `import` ([documentation](docs/README_V0.71.5.md)) ; une application Android, sans les menus du navigateur ([documentation](docs/README_V0.71.6.md))
- Tests dans le programme : `test "nom" { assert_equal(carre(3), 9) }`, `clair --test prog.cl -o tests` lance chaque test à part (un test qui plante ou ne finit pas n'arrête pas les autres), `clair prog.cl --check` trouve les erreurs sans compiler ([documentation](docs/README_V0.59.md))
- Exemples météo (`exemples/meteo/`) : l'effet papillon du modèle de Lorenz, la chaleur emportée par le vent sur une grille (animation), et un réseau de neurones qui apprend à prévoir la pluie sur six ans de météo d'Open-Meteo, mesuré sur une année qu'il n'a jamais vue ([documentation](docs/README_V0.63.md)) ; quinze ans, Paris et Rennes à l'ouest, la direction du vent, un seuil de probabilité choisi ([documentation](docs/README_V0.64.md))
- Module `gui` (`import gui`), comme pygame : une fenêtre où l'on dessine en temps réel (formes, texte avec accents, images, grilles de valeurs), le doigt, la souris, le clavier, des boutons ; dans Termux, la fenêtre s'affiche dans Chrome, sans rien installer ([documentation](docs/README_V0.66.md), [dans Chrome](docs/README_V0.82.md)) ; exemple : une fourmilière (`exemples/fourmis`) ; une image entière de couleurs d'un coup avec `w.pixels()`, et un premier essai de sable et d'eau (`exemples/sable/`) ([documentation](docs/README_V0.85.md))
- Module `nbody` (`import nbody`) : la gravité de Newton entre N corps (planètes, étoiles, galaxies), calculée en C (saute-mouton ou Yoshida d'ordre 4, collisions), et `s.show()` les montre bouger en temps réel avec leurs traces, zoom, pause, vitesse, corps suivi ([documentation](docs/README_V0.66.md)) ; IAS15, l'intégrateur d'ordre 15 de REBOUND à pas choisi seul (vérifié contre REBOUND), les éléments orbitaux, le système solaire en un appel (`nbody.solar_system()`) ([documentation](docs/README_V0.68.md)) ; WHFast pour des millions d'années, sauver et reprendre une simulation au dernier chiffre ([documentation](docs/README_V0.69.md)) ; l'arbre de Barnes et Hut sur tous les cœurs pour des milliers d'étoiles, les sphères de Plummer ([documentation](docs/README_V0.70.md)) ; fenêtre fluide avec le calcul dans un fil à part, cœurs rapides et lents bien employés ([documentation](docs/README_V0.70.1.md)) ; MERCURIUS, l'intégrateur hybride de REBOUND : WHFast loin, IAS15 dans les rencontres proches (vérifié contre REBOUND) ([documentation](docs/README_V0.71.md)) ; la relativité générale du Soleil (`s.c`), vérifiée sur Mercure et contre REBOUNDx ([documentation](docs/README_V0.71.1.md))
- Module `plot` (`import plot`), comme matplotlib : courbes, points, barres, histogrammes, formes et textes, carte en couleurs d'un champ, isolignes, flèches de vent, animations ; en SVG, affichées dans la console de Clair Studio ou écrites dans `plot_1.svg` ([documentation](docs/README_V0.61.md), exemples `exemples/plot/`)
- Module `os` : lancer un programme et lire sa sortie pendant qu'il tourne (`os.run`, `os.start`), fichiers et dossiers (`os.listdir`, `os.mkdir`, `os.copy_file`...), chemins, arguments de la ligne de commande, environnement, temps, `os.strftime("%d/%m/%Y")` ([documentation](docs/README_V0.56.md), exemple `exemples/os/lancer.cl` : le bouton ▶ d'un IDE)
- Module `pdf` (`import pdf`) : le texte d'un PDF, ses lignes et ses colonnes gardées comme `pdftotext -layout`, sans rien installer (Flate, LZW, ASCII85, polices Type0, Type1, TrueType et Type3, PDF chiffrés sans mot de passe) ([documentation](docs/README_V0.79.1.md))
- Exemple `exemples/budget/` : un budget dans le navigateur du téléphone (salaire et dépenses, mois, catégories, export pour un tableur), avec `{% for a, b, c in nom %}` dans les modèles et `web.add_row` / `web.rows` pour `data/` ([documentation](docs/README_V0.79.md)) ; il importe un relevé de compte en PDF ([documentation](docs/README_V0.79.1.md)) ; il suit le solde du compte de mois en mois et fait le bilan de l'année ([documentation](docs/README_V0.79.2.md))

- Grands nombres dynamiques `bigint` et `bigfloat` (exacts, sans limite de taille), mélangés aux `int` comme en Python (`num * k + acc`), avec leurs fonctions mathématiques (`sqrt`, `sin`, `exp`, `log`, `pi(1000)`, `isqrt`, `gcd`...), mémoire rendue pendant le programme, même dans les fonctions et les méthodes

## Compilation sous Termux

Installer Clang, CMake et Make.

```sh
cmake -S . -B build
cmake --build build -j2
```

## Utilisation

```sh
./build/clair hello.cl -o hello
./hello
```

Pour un long calcul déjà testé, `--sans-verif` enlève les vérifications de bornes (un indice faux
n'est alors plus détecté) :

```sh
./build/clair calcul.cl -o calcul --sans-verif
```

Les grands produits de matrices et les grandes couches denses utilisent tous les cœurs. Pour en
choisir le nombre :

```sh
CLAIR_THREADS=1 ./calcul
```

Les calculs à virgule donnent le même résultat partout, comme en Python. `--fma` laisse Clang
fusionner `a * b + c` (un peu plus rapide sur ARM, dernier chiffre parfois différent).

## Rapport du code machine

```sh
bash tools/rapport_code_machine.sh
```

Compare treize programmes types avec leur version écrite à la main en C : vectorisation de la boucle chaude des deux côtés, temps et écart en %. Clair et C tournent sur le même cœur, le plus rapide, et le temps médian de 5 lancements est gardé. Un second tableau donne le gain des programmes de matrices sur tous les cœurs.

## Tests

```sh
bash tests/run_tests.sh
```

Correctif du 8 novembre 2026 : les nombres flottants écrits dans le code sont lus
en entier, même au-delà de 399 caractères. Auparavant, un nombre très long pouvait
perdre son exposant et donner une valeur fausse sans erreur. Le test
`tests/float_long_literal.cl` couvre les exposants, les séparateurs `_`, `float32`
et les unités physiques. Cela ne change pas la précision des types flottants.

## Statut

Clair est en développement.
SIMD V4 est encore expérimental.
Les validations principales sont réalisées sous Termux ARM64.
Le test SIMD V4 (assembleur NEON) est ignoré automatiquement hors ARM64.

## Documentation
- [Navigation Clair Studio Labo V6.3](docs/README_STUDIO_NAVIGATION_V63.md) : aller à la définition, surlignage et menu contextuel Android (expérimental).
- [Différentiation automatique](docs/README_AD_V4_25.md) : option --ad.
- [Optimisation DCE](docs/README_DCE.md) : option --dce.

- [Clair V0.82.2](docs/README_V0.82.2.md) : un programme `gui` lancé dans Termux s'ouvre dans Clair Studio quand il tourne (par-dessus l'éditeur, l'appli passe au premier plan)
- [Clair V0.82.3](docs/README_V0.82.3.md) : l'appli Clair Studio lance le Studio toute seule (`studio.sh` autorise Termux à recevoir ses commandes, page claire avec la commande à copier si Termux refuse)
- [Clair V0.82.4](docs/README_V0.82.4.md) : avec le Termux du Play Store (sans `RUN_COMMAND`), le raccourci « Clair Studio » de Termux (créé par `studio.sh`) lance le Studio et ouvre l'appli
- [Clair V0.83](docs/README_V0.83.md) : la console, comme `python` : `clair` tout seul, puis `>>> let a = 6`, `>>> a * 7` → `42` ; et `clair -c "print(6 * 7)"`
- [Clair V0.84](docs/README_V0.84.md) : Python traduit en Clair : `clair jeu.py` traduit (jeu.cl), compile et lance un programme Python, avec la même sortie, 35 fois plus vite ; `pop`, `insert`, `clear`, `del` sur les listes et les dictionnaires
- [Clair V0.88](docs/README_V0.88.md) : des calculs en Clair dans une page web (`@export`, `clair calculs.cl --module -o calculs.js`), `a if c else b` dans tous les programmes
- [Clair V0.89](docs/README_V0.89.md) : `demi`, `demi2`, `demi3`, `demi4` dans les shaders, des nombres sur 16 bits, plus rapides sur beaucoup de téléphones
- [Clair V0.90](docs/README_V0.90.md) : les tables données à un shader (`uniform[vec3[16]]`) ne sont plus recopiées à chaque appel de fonction
- [Clair V0.91](docs/README_V0.91.md) : les tables constantes, `table POIDS: float = [0.5, 1.0]`, dans les programmes, les pages et les shaders
- [Clair V0.92](docs/README_V0.92.md) : les shaders en WGSL pour WebGPU, à côté de GLSL, sans changer le code Clair (`clair image.cl --wgsl -o shaders.js`) ; `@compute` et `buffer[float]` ; une page qui dessine la même atmosphère en WebGL 2 et en WebGPU (`exemples/atmosphere/`)
- [Clair V0.93](docs/README_V0.93.md) : `textureGrad(carte, place, dx, dy)`, pour lire une texture avec ses propres pentes, en GLSL et en WGSL ; les deux V0.92 réunies
- [Clair V0.94](docs/README_V0.94.md) ajoute les options `--simd`, `--no-simd` et `--simd-auto` aux modules WebAssembly. Le mode classique reste le choix par défaut.
- [Clair V0.95](docs/README_V0.95.md) ajoute les optimisations GLSL facultatives, un cache de shaders WebGL 2, la précision adaptée aux poids de mélange et un rapport de complexité.
- [Clair V0.96](docs/README_V0.96.md) ajoute `--module --workers` pour répartir les tâches entre des Web Workers et ajuster leur nombre sans interrompre les calculs en cours.
- [Clair V0.97](docs/README_V0.97.md) reporte certains calculs après une sortie anticipée du shader et supprime des déclarations inutilisées avec `--glsl-opt`.
- [Clair V0.87](docs/README_V0.87.md) : des shaders écrits en Clair, traduits en GLSL pour la carte graphique (`@fragment`, `@vertex`, `vec3`, `clair image.cl --glsl -o shaders.js`)
- [Clair V0.86](docs/README_V0.86.md) : `sort()` et `sorted()` jusqu'à 16 fois plus rapides sur les listes de nombres (tri par octets), `str(n)` plus rapide
- [Clair V0.85](docs/README_V0.85.md) : `w.pixels()` dessine une image entière de couleurs d'un coup (`matrix[u32]`, `0xRRGGBB`, chaque case un carré net), dans Chrome comme avec SDL3 ; premier essai de sable et d'eau, l'étape 1 du « Powder Toy » de Clair (`exemples/sable/sable.cl`)
- [Clair V0.82.1](docs/README_V0.82.1.md) : les fenêtres `gui` s'ouvrent dans Clair Studio (par-dessus l'éditeur) et, depuis Termux, dans l'appli Clair Studio en plein écran (activité `Fenetre`), sinon Chrome ; le programme dit quand rien ne s'est ouvert ; un clic rapide compte
- [Clair V0.82](docs/README_V0.82.md) : la fenêtre du module `gui` dans Chrome, sans X11 ni SDL3 (les programmes d'avant sans changement, la fenêtre de `nbody` aussi) ; `w.field()` dessine une grille de valeurs d'un coup ; `elif` ; l'exemple d'une fourmilière (fourmis autonomes, éclaireuses et ouvrières, phéromones, ressources, grande carte)
- [Clair V0.81](docs/README_V0.81.md) : les f-strings comme Python (`f"{x:.2f}"`, `{x=}`, `!r`, format calculé, listes, dictionnaires, tuples et `json` écrits comme Python), tout le format de Python dans `format()`, `repr()`, `str(liste)`, textes entre `'` ; `str(x)` d'un `float` 3 fois plus rapide
- [Clair V0.80](docs/README_V0.80.md) : `try` / `except` / `else` / `finally` et `raise` comme en Python, sur toutes les erreurs de Clair (avec leur famille : `LookupError` attrape `IndexError` et `KeyError`), dans les routes du module `web` aussi ; `None` et `is None` pour les valeurs `json`
- [Clair V0.79.2](docs/README_V0.79.2.md) : le budget suit le compte mois après mois : report d'un mois sur l'autre, solde réel (à la main ou lu sur le relevé), contrôle avec le solde de la banque, bilan de l'année (graphique, courbe du solde, catégories)
- [Clair V0.79.1](docs/README_V0.79.1.md) : le module `pdf` (`pdf.pages`, `pdf.text`, `pdf.lines`), sans rien installer : lignes et colonnes gardées, Flate, LZW, ASCII85, polices Type0, Type1, TrueType et Type3, PDF chiffrés sans mot de passe (RC4, AES-128, AES-256) ; le budget importe un relevé de compte en PDF
- [Clair V0.79](docs/README_V0.79.md) : un budget dans le navigateur, écrit en Clair (`exemples/budget/` : salaire et dépenses, mois, catégories, export pour un tableur) ; dans les modèles, `{% for a, b, c in nom %}` comme Jinja ; `web.add_row`, `web.rows`, `web.save_rows`, `web.table` ; `os.strftime` comme Python
- [Clair V0.77](docs/README_V0.77.md) : les modules `json` et `requests` comme en Python, sans Python installé (une API web en quelques lignes) ; les arguments nommés et les valeurs par défaut (`def f(x: int, n: int = 2)`, `f(n=3)`) ; `bool(x)`
- [Clair V0.76](docs/README_V0.76.md) : les tuples comme Python (`return x, y`, `let a, b = f()`, `a, b = b, a`, `for k, v in d.items()`, tri par `(nom, âge)`, clés `memo[(i, j)]`), `d.get()`, `d.items()`, `zip`, `partition` ; les textes se comparent avec `<`
- [Clair V0.75](docs/README_V0.75.md) : les fonctions comme valeurs (`def(float) -> float`), `lambda`, `sorted`, `sort`, `min`, `max`, `sum`, `map`, `filter` avec `key=` et `reverse=`, comme Python ; correctif de la mémoire des boucles (listes d'objets rangées plus loin)
- [Clair V0.74](docs/README_V0.74.md) : listes d'objets, listes de listes, dictionnaires à clés entières et de toutes valeurs, comme Python
- [Clair V0.73](docs/README_V0.73.md) : les types devinés comme Python : `let x = 5`, et le type rendu par une fonction sans `-> type` (récursive, mutuelle, méthodes)
- [Clair V0.72](docs/README_V0.72.md) : squelettes comme Python (`pass`, `def main { }`, `else if`…) ; les textes comptés en caractères et leurs méthodes (`lower`, `split`, `join`, `find`, `replace`, `isalpha`…), identiques à Python
- [Clair V0.71.8](docs/README_V0.71.8.md) : l'appli Clair Studio est liée à un petit cadre d'Android construit sur le téléphone (l'`aapt2` de Termux ne lit pas les ressources d'Android 16)
- [Clair V0.71.7](docs/README_V0.71.7.md) : l'appli Clair Studio se construit sur le téléphone (le `d8` de Termux plantait sur un attribut que Java 21 ajoute aux classes anonymes ; `pm` est refusé sur Android 16, l'appli donne elle-même sa version)
- [Clair V0.71.6](docs/README_V0.71.6.md) : Clair Studio en application Android, avec son icône : le Studio sans le navigateur (le menu de sélection ne garde que Couper, Copier, Coller, Tout sélectionner), construite et installée par `studio.sh`
- [Clair V0.71.5](docs/README_V0.71.5.md) : l'autocomplétion de Clair Studio propose les modules après `import` (ceux de Clair et les fichiers du dossier), ce qu'ils contiennent après `from … import`, et les constantes de `phys` et `astro`
- [Clair V0.71.4](docs/README_V0.71.4.md) : Clair Studio recherche et remplace, comme VS Code (🔍, Ctrl+F, Ctrl+H ; majuscules, mot entier, expressions régulières avec $1 ; Tout se défait en une fois)
- [Clair V0.71.3](docs/README_V0.71.3.md) : dans Clair Studio, le texte sélectionné est surligné partout où il revient, comme dans VS Code
- [Clair V0.71.2](docs/README_V0.71.2.md) : la console de Clair Studio suit les programmes qui écrivent beaucoup (100 000 lignes : 0,6 s au lieu de 18 s), Copier garde tout
- [Clair V0.71.1](docs/README_V0.71.1.md) : `nbody` compte la relativité générale du Soleil (`s.c`, avec IAS15) : Mercure tourne de 43" par siècle (Einstein), comme REBOUNDx
- [Clair V0.71](docs/README_V0.71.md) : `nbody` avec MERCURIUS, l'intégrateur hybride de REBOUND (vérifié contre REBOUND et IAS15) ; WHFast plus rapide
- [Clair V0.70.1](docs/README_V0.70.1.md) : la fenêtre de `nbody` ne rame plus (calcul dans un fil à part, travail partagé selon la vitesse des cœurs, dessin groupé)
- [Clair V0.70](docs/README_V0.70.md) : `nbody` avec l'arbre de Barnes et Hut sur tous les cœurs (vérifié contre REBOUND), les sphères de Plummer ; le journal des mises à jour sur GitHub
- [Clair V0.69](docs/README_V0.69.md) : `nbody` avec WHFast (Wisdom-Holman, vérifié contre REBOUND et en 80 bits), `s.save()` et `nbody.load()`
- [Clair V0.68](docs/README_V0.68.md) : `nbody` avec IAS15 (comme REBOUND, vérifié contre lui), les éléments orbitaux et le système solaire
- [Clair V0.66](docs/README_V0.66.md) : les modules `gui` (une fenêtre comme pygame) et `nbody` (la gravité de Newton entre N corps, en temps réel)
- [Clair V0.64.1](docs/README_V0.64.1.md) : Clair Studio : la barre des touches et l'autocomplétion restent au-dessus du clavier, quel que soit le navigateur
- [Clair V0.64](docs/README_V0.64.md) : `pluie.cl` avec Paris et Rennes, quinze ans, la direction du vent, un seuil choisi ; les dictionnaires ont une table de hachage ; bouton Copier dans la console de Clair Studio
- [Clair V0.63](docs/README_V0.63.md) : exemples météo (Lorenz, chaleur et vent, réseau de neurones qui prévoit la pluie) ; `plot.crange`
- [Clair V0.62](docs/README_V0.62.md) : Clair Studio : thème au choix, taille du texte, explorateur de fichiers avec sous-dossiers ; le module web accepte `<path:nom>` comme Flask
- [Clair V0.61](docs/README_V0.61.md) : le module `plot` : courbes, barres, histogrammes, dessins, cartes en couleurs, isolignes, flèches, animations, affichés dans Clair Studio
- [Clair V0.60](docs/README_V0.60.md) : Git dans Clair Studio : changements, versions, historique, revenir en arrière, GitHub, la marge des lignes modifiées
- [Clair V0.59](docs/README_V0.59.md) : les tests dans le programme (`test "nom" { }`, `assert`, `assert_equal`, `clair --test`), `clair --check`, et dans Clair Studio les erreurs pendant qu'on tape, l'autocomplétion, le bouton des tests et le cache de compilation
- [Clair V0.58](docs/README_V0.58.md) : Clair Studio, un IDE dans le navigateur du téléphone, écrit en Clair (modules `web` et `os`)
- [Clair V0.57](docs/README_V0.57.md) : le module web protégé comme Flask : sessions signées (HMAC-SHA256), mots de passe (PBKDF2, format Werkzeug), CSRF et DNS rebinding bloqués sans rien écrire
- [Clair V0.56](docs/README_V0.56.md) : le module `os` : lancer des programmes et lire leur sortie, fichiers, dossiers, chemins, arguments, temps
- [Clair V0.55](docs/README_V0.55.md) : un serveur web aussi simple que Flask : `@web.route`, modèles de pages, formulaires, cookies, `static/`, PHP, `data/`
- [Clair V0.54](docs/README_V0.54.md) : une boucle ne garde plus ses textes : la mémoire d'un tour est rendue à la fin du tour ; les dictionnaires copient leurs clés
- [Clair V0.53](docs/README_V0.53.md) : mesures avec incertitude (`9.81 ± 0.02`, `measure[m]`), propagée dans tout le calcul ; les constantes de `phys` avec leur incertitude CODATA 2022
- [Clair V0.52](docs/README_V0.52.md) : les listes faites par les fonctions et utilisées tout de suite sont rendues à la mémoire : une boucle ne grandit plus
- [Clair V0.51](docs/README_V0.51.md) : classes valeur (structures du C) et objets sur la pile : aussi rapide que le C, plus de mémoire prise dans les boucles
- [Clair V0.50](docs/README_V0.50.md) : calculs certifiés avec certfloat, certsqrt(), certdigits() et mémoire améliorée
- [Clair V0.49](docs/README_V0.49.md) : chaque erreur de compilation dit sa ligne, et son fichier dans un module
- [Clair V0.48](docs/README_V0.48.md) : unités vérifiées à la compilation (`float[m/s]`, `9.81[m/s^2]`, `N`, `J`, `W`...), sans coût à l'exécution
- [Clair V0.47](docs/README_V0.47.md) : `import`, `from ... import`, `as`, modules en fichiers `.cl`, modules `math`, `phys`, `astro` ; `cbrt`, `erf`, `gamma`, `degrees`...
- [Clair V0.46](docs/README_V0.46.md) : `input()`, `read_text`, `read_bytes`, `write`, `write_file`, octets (`encode`, `decode`, `ord`, `chr`), `[0] * n`, jeux fasta et reverse-complement
- [Clair V0.45](docs/README_V0.45.md) : `sqrt`, `exp`, `log`, `sin`, `cos`, `atan2`, `pow`, `pi(chiffres)`... pour les `bigfloat`, `isqrt`, `gcd`, `pow(b, e, m)` pour les `bigint`, comparés à mpmath
- [Clair V0.44](docs/README_V0.44.md) : indices qui montent et descendent prouvés une fois (nqueen), `bigint` avec `int` comme en Python, grands nombres plus rapides
- [Clair V0.43](docs/README_V0.43.md) : jeux de tests des langages (Benchmarks Game, PLB2) dans le rapport, `str()`, `format()`, `bigint(k)`, boucles triangulaires et à deux bouts vérifiées une fois
- [Clair V0.42](docs/README_V0.42.md) : mémoire des `bigint` et `bigfloat` rendue dans toutes les fonctions, `clair` depuis n'importe quel dossier, `let x = x + 1` dans un bloc
- [Clair V0.41](docs/README_V0.41.md) : blocs `absolue { }`, `ptr[T]`, `address`, `alloc` aligné, `copy`, `fill`, `free`, `bytes`, `absolue def`
- [Clair V0.40](docs/README_V0.40.md) : grands entiers dynamiques, flottants decimaux precis (experimental)
- [Clair V0.39](docs/README_V0.39.md) : `xs[-1]`, `x in xs`, listes en compréhension `[x * x for x in xs if ...]`, `for k in dico`
- [Clair V0.38](docs/README_V0.38.md) : fichiers CSV (`load_csv`, `save_csv`), `read_lines`, `split`, `strip`, `int()` et `float()` de chaînes, `\t` et `\n` dans les chaînes
- [Clair V0.37](docs/README_V0.37.md) : nombres aléatoires (`seed`, `random`, `randint`, `uniform`, `gauss`, `shuffle`, `choice`), mêmes tirages que Python ; couches denses 8 lignes à la fois
- [Clair V0.36](docs/README_V0.36.md) : produits de matrices et couches denses `float32` en blocs, sur tous les cœurs
- [Clair V0.35](docs/README_V0.35.md) : entiers machine `u8` .. `u64` et `i8` .. `i32`, opérations sur les bits, nombres en hexadécimal, binaire et octal
- [Clair V0.34](docs/README_V0.34.md) : `float32`, listes et matrices `float32`, résultats identiques à NumPy
- [Clair V0.33](docs/README_V0.33.md) : `+=` et ses cousins, `enumerate`, tranches `xs[a:b:pas]`
- [Clair V0.32](docs/README_V0.32.md) : entiers sans signe `uint128` .. `uint1024`, `abs`, `min`, `max`, `pow` exacts sur les grands entiers
- [Clair V0.31](docs/README_V0.31.md) : toute la couche dense sur tous les cœurs (sigmoïde comprise), partage plus léger
- [Clair V0.30](docs/README_V0.30.md) : grands produits de matrices et couches denses sur tous les cœurs
- [Clair V0.29](docs/README_V0.29.md) : boucles alignées, même vitesse quelle que soit la place du code
- [Clair V0.28](docs/README_V0.28.md) : mémoire rendue pendant le programme, rapport plus long
- [Clair V0.27](docs/README_V0.27.md) : couche dense calculée 4 lignes à la fois, calculs à virgule identiques partout
- [Clair V0.26](docs/README_V0.26.md) : grands entiers int128 à int1024, nombres trop grands pour int refusés
- [Clair V0.25](docs/README_V0.25.md) : produit de matrices en blocs, rapport en temps médian
- [Clair V0.24](docs/README_V0.24.md) : `for v in liste`, rapport mesuré sur un seul cœur
- [Clair V0.23](docs/README_V0.23.md) : doubles boucles vérifiées une seule fois, option `--sans-verif`
- [Clair V0.22](docs/README_V0.22.md) : boucles `while` rapides, rapport du code machine plus fiable
- [Clair V0.21](docs/README_V0.21.md) : matrices à largeur fixe vectorisées (apprentissage XOR)
- [Clair V0.20](docs/README_V0.20.md) : écriture dans les champs, boucles rapides sur `self.w`, apprentissage de XOR
- [Clair V0.19](docs/README_V0.19.md) : matrices, couche dense d'un réseau de neurones
- [Clair V0.18](docs/README_V0.18.md) : fonctions mathématiques, conversions, `%`, notation scientifique
- [Clair V0.17](docs/README_V0.17.md) : boucles rapides, C lisible, rapport du code machine
- [Clair V0.16](docs/README_V0.16.md) : méthodes, appels en instruction, mutation chaînée
- [Clair V0.14](docs/README_V0.14.md) : classes (documentation historique)

## Version V0.50

- [Documentation V0.50](docs/README_V0.50.md)
- [Rapport d'audit V0.50](docs/AUDIT_V0.50.md)


## Diagnostics

Clair dispose de diagnostics enrichis.

[Diagnostics V1.9](docs/DIAGNOSTICS_V1.9.md)
