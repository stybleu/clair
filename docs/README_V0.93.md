# Clair V0.93 : textureGrad

Un shader peut maintenant lire une texture en donnant lui-même ses deux pentes :

~~~
textureGrad(carte, place, dx, dy)
~~~

`dx` et `dy` disent de combien `place` change d'un point de l'écran à son voisin, à droite et en haut. La carte graphique s'en sert pour choisir la bonne finesse de l'image.

## Quand s'en servir

`texture(carte, place)` devine ces pentes toute seule, en comparant `place` avec celle du point voisin. Ça ne marche plus quand deux voisins lisent des endroits qui n'ont rien à voir : une dalle tournée à côté d'une autre, un calcul fait seulement dans un `if`. On voit alors une ligne floue ou des points sur la couture.

On calcule donc les pentes avant, là où tout est encore lisse, puis on les tourne comme la place :

~~~
def sans_couture(t: sampler2D, p: vec2, dx: vec2, dy: vec2) -> vec4 {
    let c = floor(p)
    let k = floor(mod(c.x + 2 * c.y, 4))
    return textureGrad(t, tourne(p - c - 0.5, k) + 0.5, tourne(dx, k), tourne(dy, k))
}
~~~

avec `dFdx(p)` et `dFdy(p)` pour `dx` et `dy`.

## Les textures acceptées

| Texture | place | dx et dy |
|---|---|---|
| `sampler2D` | `vec2` | `vec2` |
| `sampler3D`, `samplerCube` | `vec3` | `vec3` |
| `sampler2DArray` | `vec3` (la couche en dernier) | `vec2` |
| `sampler2DShadow` | `vec3` (la profondeur en dernier) | `vec2`, avec `--glsl` seulement |

Des pentes d'une autre taille sont refusées, avec leur ligne. Comme `textureLod()`, `textureGrad()` marche aussi dans un `@vertex`.

En WGSL (`--wgsl`), `textureGrad()` devient `textureSampleGrad()`.

## Les deux V0.92

Il y a eu deux V0.92 : celle du dépôt, avec `--wgsl` et `@compute`, et celle qui servait à construire Galaxie sans fin, avec `textureGrad`. La V0.93 a les deux. Les autres shaders sortent exactement comme avant.

## Vérifier

~~~
./build/clair tests/glsl/pentes.cl --glsl -o pentes.js
./build/clair tests/glsl/pentes.cl --wgsl -o pentes_gpu.js
~~~
