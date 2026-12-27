# Clair V0.87

## Des shaders écrits en Clair

Un shader est un petit programme que la carte graphique lance pour chaque point de l'image. Il s'écrit
d'habitude en GLSL. Il s'écrit maintenant en Clair, et Clair le traduit en GLSL ES 3.00 (WebGL 2).

```
@fragment
def disque(q: vec2, teinte: uniform[vec3], taille: uniform[float]) -> vec4 {
    let r = length(q) / taille
    let bord = smoothstep(1, 0.95, r)
    return vec4(teinte * bord, 1)
}
```

```
clair image.cl --glsl -o shaders.js      un fichier pour la page : const shaders = { disque: `...` }
clair image.cl --glsl -o disque.frag     un seul shader (.frag, .vert ou .glsl)
clair image.cl --glsl -o dossier         un fichier par shader
clair image.cl --glsl --check            cherche les erreurs, sans rien écrire
```

## Les paramètres

| | |
|---|---|
| `q: vec2` | ce qui arrive : du sommet (`@fragment`), ou de la page pour chaque sommet (`@vertex`) |
| `teinte: uniform[vec3]` | donné par la page, le même pour toute l'image |
| `carte: sampler2D` | une texture (`samplerCube`, `sampler3D`...) |
| `lampes: uniform[vec4[16]]` | un tableau ; `for l in lampes { }` le parcourt |
| `w: out[vec3]` | une valeur de plus en sortie |

`@fragment` rend la couleur du point, `@vertex` rend sa place à l'écran (un `vec4`). `gl_FragCoord`,
`gl_PointCoord`, `gl_VertexID` et `gl_PointSize` se lisent ou s'écrivent par leur nom.

Les autres fonctions du fichier, ou d'un module (`import bruit`), s'écrivent comme d'habitude. Chaque shader
n'emporte que celles qu'il appelle, dans l'ordre voulu par GLSL.

## Les types

`float` (32 bits sur la carte graphique), `int`, `u32`, `bool`, `vec2` `vec3` `vec4`, `ivec`, `uvec`, `bvec`,
`mat2` `mat3` `mat4`. Les types des variables sont devinés (`let c = vec3(1)`), et un entier à côté d'un nombre
à virgule devient un nombre à virgule, comme partout en Clair : pas besoin d'écrire `1.0`.

`p.xy`, `c.rgb`, `p.x += 1`, `m[2]`, et les fonctions de GLSL : `mix`, `clamp`, `smoothstep`, `normalize`,
`cross`, `texture`...

Dans un shader, `a if c else b` choisit entre deux valeurs, comme en Python, et `discard()` ne dessine pas le point.

## Les erreurs sont dites avant

Types incompatibles, mauvais arguments, `.w` d'un `vec3`, `uniform` modifié, fonction qui s'appelle
elle-même... avec la ligne du programme Clair :

```
shader error: length() does not take (int, vec3) (line 3)
```

## Pas encore

Listes, textes, classes, `print` et unités n'existent pas dans un shader. `a if c else b` ne marche que là,
pas encore dans un programme ordinaire.

Test : `tests/glsl/couleurs.cl`. Les 36 shaders de « Galaxie sans fin » sont écrits ainsi.
