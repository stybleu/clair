# Clair V0.97 — Éviter les calculs inutiles dans un shader

Avec `--glsl-opt`, Clair peut attendre de savoir si un fragment sera visible avant de calculer sa couleur. Le programme indique lui-même la condition de sortie.

```clair
@fragment
def masque(p: vec2, t: sampler2D) -> vec4 {
    let col = textureLod(t, p, 0.0)
    if p.x < 0.0 {
        return vec4(0.0)
    }
    return col
}
```

Dans le GLSL produit, la lecture de la texture vient après le test sur `p.x`. La branche qui renvoie du noir transparent peut ainsi éviter la lecture. Le gain dépend du pilote et des fragments voisins exécutés ensemble.

## Vérifier le résultat

Depuis le dépôt, avec Clair compilé, lance les commandes suivantes.

```sh
clear
./build/clair tests/glsl/visibilite.cl --glsl --glsl-opt --glsl-report -o build/visibilite
cat build/visibilite/masque.frag
bash tests/glsl/optim.sh
```

Le rapport donne deux compteurs par shader.

- `deferred` compte les déclarations déplacées après un `if` sans `else` se terminant par `return`, `discard()`, `break` ou `continue`.
- `unused` compte les déclarations sans effet dont la valeur ne sert plus. Clair vérifie quand même leur type et leurs noms.

Clair considère au plus les huit instructions suivantes dans le même bloc. Il peut franchir des déclarations indépendantes. Il conserve les affectations, les appels aux fonctions de l’utilisateur, les dérivées et les lectures de texture à niveau implicite à leur place. Les lectures avec `textureLod` et `texelFetch` sont admissibles si leurs arguments sont simples et sans effet.

La précision reste celle du programme sauf si tu demandes aussi `--glsl-mediump`. Le générateur évite également de nommer la sortie du fragment `couleur` si la fonction utilise déjà ce nom. Les deux optimisations de déclarations restent réservées à `--glsl-opt`.
