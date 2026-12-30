# Clair V0.91 : les tables constantes

Une liste de nombres connue d'avance s'écrit maintenant en haut du fichier, et se lit partout :

```
// Chaque gaz : ce qu'il disperse, et son poids
table GAZ: float = [
    [1.04, 28.0],     // azote
    [0.91, 32.0],     // oxygène
    [2.60, 44.0],     // gaz carbonique
]
table JOURS: int = [31, 28, 31, 30]

def poids(k: int) -> float {
    return GAZ[k][1]
}
```

Avant, il fallait une fonction avec un `if` par valeur, ou remplir la mémoire à chaque appel.

- Le type : `float` ou `int` ; dans un shader, aussi `vec2`, `vec3`, `vec4`.
- Une ligne de valeurs, `A[i]`, ou des rangées de même longueur, `A[i][j]`. `len(A)` donne le nombre de rangées.
- Les valeurs sont des nombres, ou des calculs entre nombres : `7.0 * 2.0`, `1.0 / 4.0`.
- La même table marche dans un programme, dans un calcul pour une page (`--module`) et dans un shader (`--glsl`).
- Dans un module : `import gaz`, puis `gaz.GAZ[0][1]`, ou `from gaz import GAZ`.
- Une table ne change jamais : `A[0] = 2.0` est refusé.
- Un indice écrit en toutes lettres est vérifié à la compilation (`A[9]` sur 4 valeurs : erreur). Un indice calculé qui sort de la table lit la valeur la plus proche : rien d'autre n'est jamais lu.
- Dans un shader, 4 096 valeurs au plus. Au-delà, il faut une texture.

Aussi : une liste accepte une virgule après sa dernière valeur, comme en Python.

## Ce que cela coûte

Rien pendant le calcul : les valeurs sont rangées dans le programme, et la lecture se fait directement en mémoire.

## Vérifier

```
./build/clair tests/tables/tables.cl -o tables && ./tables
./build/clair tests/glsl/constantes.cl --glsl -o constantes.js
```
