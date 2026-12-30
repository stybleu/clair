# Clair V0.89 : des nombres demi-précision pour la carte graphique

Dans un shader, `float` et `vec3` tiennent sur 32 bits. Beaucoup de puces de téléphone calculent plus vite sur 16 bits. `demi` le permet :

```
def adoucis(c: demi3, k: demi) -> demi3 {
    return c * c * (3.0 - 2.0 * c) * k
}
```

- `demi`, `demi2`, `demi3`, `demi4` sont un `float`, un `vec2`, un `vec3`, un `vec4` que la puce **peut** garder sur 16 bits (`mediump` en GLSL). Ils se mélangent librement avec les autres.
- Pour quoi : une couleur, un bruit, une force entre 0 et 1, une somme de quelques textures. Environ trois chiffres exacts, jusqu'à 16 000.
- Pas pour : une position, une distance, une adresse dans une texture, un très grand ou très petit nombre.
- `let y = x` donne un nombre sur 32 bits, même si `x` est un `demi` : on ne perd de la précision que là où c'est écrit.
- Ce qui arrive de l'extérieur du shader (`uniform`, entrées, sorties) reste sur 32 bits : `demi` y est refusé, avec un message.
- Sur un ordinateur, la puce calcule souvent sur 32 bits quand même : le résultat est le même, sans gain.

## Vérifier

```
./build/clair tests/glsl/demi.cl --glsl -o demi.js
```
