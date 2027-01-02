# Clair V0.95 — Optimisations GLSL pour WebGL 2

Avec `--glsl` seul, les fichiers restent identiques à ceux de Clair 0.94.
Les options suivantes concernent uniquement GLSL ES 3.00. Elles se combinent entre elles.

```sh
clear
./build/clair image.cl --glsl --glsl-report --check
./build/clair image.cl --glsl --glsl-opt -o image.js
./build/clair image.cl --glsl --glsl-opt --glsl-mediump --glsl-report -o mobile.js
```

## Examiner les shaders avant de les envoyer à WebGL

`--glsl-report` écrit sur la sortie d'erreur une ligne par shader, avec les fonctions qu'il utilise.
`--check` permet d'obtenir le rapport sans créer de fichier. Les compteurs décrivent le code produit.

| Champ | Mesure |
| --- | --- |
| `bytes` | Taille du code GLSL en octets |
| `branches` | Nombre de `if` et de sélections `?:` |
| `loops` | Boucles `for` et `while` |
| `textures` | Appels à `texture`, `textureLod`, `textureGrad` et `texelFetch` |
| `shared` | Calculs mis dans une variable commune |
| `selects` | Choix simples traduits avec un `mix` booléen |
| `mediump_auto` | Variables dont la précision a été réduite automatiquement |

Le mot `warning` apparaît à partir de 16 384 octets, 32 branches, 8 boucles ou 16 lectures de texture. Ces seuils servent à repérer les shaders à examiner. Un appel dans une boucle compte une fois, même si la boucle fait cent tours. Seules des mesures sur l'appareil permettent de connaître le coût réel.

## Partager les calculs et simplifier les choix

`--glsl-opt` peut calculer une seule fois `length(p)` dans `length(p) + length(p)`.
Clair introduit au plus une variable locale par déclaration, affectation simple ou retour.
Il reste dans la même expression et exclut notamment les conditions, les appels aux fonctions de l'utilisateur, les textures et les dérivées.

Pour une expression telle que `0.25 if q.x > 0 else 0.75`, Clair peut produire `mix(0.75, 0.25, q.x > 0.0)`.
Le dernier argument est booléen. La sélection conserve la valeur choisie sans interpolation.
Les deux valeurs sont évaluées. Les divisions, lectures de texture et autres calculs complexes dans une branche gardent donc leur condition. Le pilote reste libre de choisir les instructions.

## Réutiliser les shaders

Avec `--glsl-opt` et une sortie JavaScript, les sources identiques sont écrites une seule fois dans chaque fichier.
Tous les noms restent accessibles, dans le même ordre. Pour réutiliser aussi les objets WebGL, remplace la création et la compilation de chaque shader par un appel à la fonction non énumérable `compileGL`. Ce nom est réservé dans ce mode.

```js
const sommet = image.compileGL(gl, gl.VERTEX_SHADER, image.sommet)
const couleur = image.compileGL(gl, gl.FRAGMENT_SHADER, image.couleur)
const programme = gl.createProgram()
gl.attachShader(programme, sommet)
gl.attachShader(programme, couleur)
gl.linkProgram(programme)
```

Utilise la même fonction pour tous les programmes, même si les sources proviennent de plusieurs fichiers.
Le cache distingue le contexte, le type et le texte du shader. Il ne consulte pas le pilote pour attendre la fin d'une compilation. Vérifie la liaison et les journaux comme d'habitude.
Le cache possède les shaders. Ne les modifie pas et ne les supprime pas individuellement.
Appelle `image.compileGL.clear(gl)` quand tu as fini de créer les programmes ou avant de réessayer après une erreur. Les programmes déjà liés restent utilisables. Une perte de contexte invalide les entrées. Après restauration, recrée les programmes.

## Précision sur téléphone

`--glsl-mediump` est indépendant de `--glsl-opt`. Il vise les variables locales scalaires des fragments et de leurs fonctions, sans type explicite, initialisées par `smoothstep` ou `clamp(x, 0.0, 1.0)`, jamais modifiées et utilisées uniquement comme poids de `mix`. Les entrées, les sorties et les variables des sommets conservent leur précision.
Pour conserver un poids en haute précision, écris `let poids: float = ...`. Les types `demi` restent disponibles.

Une précision réduite peut modifier des pixels. Compare les images et les temps sur les téléphones visés avant de l'activer. Un GPU peut déjà optimiser un calcul ou traiter `mediump` et `highp` de la même façon.

## Vérification

```sh
clear
bash tests/glsl/optim.sh
```

Avec Node.js disponible, le test vérifie aussi la séparation des contextes, la libération du cache et la perte de contexte.
