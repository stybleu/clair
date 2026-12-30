# Clair V0.92

Les shaders de Clair se traduisent maintenant aussi en WGSL, la langue de WebGPU, à côté du GLSL de WebGL 2. Un seul fichier `.cl` donne les deux versions, sans rien changer au code Clair :

~~~
clair image.cl --glsl -o shaders_gl.js      pour WebGL 2, comme avant
clair image.cl --wgsl -o shaders_gpu.js     pour WebGPU
clair image.cl --wgsl -o ciel.wgsl          un seul shader
clair image.cl --wgsl -o dossier            un fichier .wgsl par shader
clair image.cl --wgsl --check               cherche les erreurs, sans rien écrire
~~~

`--glsl` donne exactement le même GLSL qu'en V0.91. `demi` (V0.89), les tables de la page lues directement par les fonctions (V0.90) et les tables constantes (V0.91) marchent aussi en WGSL. En WGSL, un `demi` est calculé sur 32 bits : les nombres sur 16 bits de WebGPU (`f16`) ne marchent que sur les appareils qui les ont, et demandent d'écrire chaque mélange de 16 et 32 bits.

## Ce que la page reçoit

`shaders_gpu.js` donne l'objet `shaders_gpu`, avec le code de chaque shader comme pour GLSL (`shaders_gpu.ciel`), et deux choses en plus pour WebGPU.

`shaders_gpu.places` dit où va chaque valeur :

~~~
ciel: { groupe: 1, entrees: { rayon: [0, "vec2"] }, sorties: { couleur: [0, "vec4"] }, octets: 96,
        uniformes: { oeil: [0, "vec3"], regard: [16, "mat3"], soleil: [64, "vec3"], rapport: [76, "float"], marches: [80, "int"] } }
~~~

Un shader qui lit une texture y ajoute par exemple `textures: { carte: [1, 2] }`.

- Un `@vertex` lit le groupe 0 et un `@fragment` le groupe 1. Une même pipeline peut ainsi avoir les deux sans mélanger leurs valeurs.
- Les uniforms d'un shader sont rangés dans un seul tampon, au binding 0. Pour chacun, la table donne l'octet où il commence, son type et, pour un tableau, son nombre d'éléments.
- Chaque texture vient avec son sampler : `[binding de la texture, binding du sampler]`.
- Une valeur qui va du `@vertex` au `@fragment` garde le même `@location` partout dans le fichier.
- Seul ce que le shader emploie est déclaré. `layout: "auto"` de WebGPU laisse de côté le reste, et la table aussi.

`shaders_gpu.remplis("ciel", { soleil: [0, 1, 0], regard: m })` rend les octets du tampon, prêts pour `device.queue.writeBuffer()`. Les valeurs s'écrivent comme pour `gl.uniform*v` : une matrice en colonnes, un tableau à plat. `remplis` ajoute lui-même les trous que WebGPU demande (une `mat3` prend 48 octets, chaque élément d'un tableau 16).

## WebGPU dessine comme WebGL 2

Clair fait en sorte que l'image soit la même point par point :

- Un `@vertex` rend sa place comme en WebGL 2 : z va de -w à w, Clair le ramène de 0 à w.
- L'image est rangée en mémoire comme en WebGL 2, la ligne du bas d'abord. `gl_FragCoord`, `texelFetch` sur une image déjà dessinée, et une image dessinée puis relue donnent donc les mêmes points. La page fait deux choses en échange :
  - retourner le canevas WebGPU : `canvas.style.transform = "scaleY(-1)"` ;
  - dessiner avec `primitive: { frontFace: "cw" }`.

La page de `exemples/atmosphere/` le fait, et compare les deux images : l'écart est de 1/255 au plus.

## `@compute` : des calculs libres sur la carte graphique

~~~
@compute(64)
def double(entree: buffer[float], sortie: buffer[float], facteur: uniform[float]) {
    let i = int(gl_GlobalInvocationID.x)
    if i >= len(entree) {
        return
    }
    sortie[i] = entree[i] * facteur
}
~~~

- `buffer[float]` est un tableau de la carte graphique, de la taille que la page lui donne. On le lit et on l'écrit avec `xs[i]`, `len(xs)` donne sa taille et `for x in xs` le parcourt. Il peut tenir des `float`, `int`, `u32`, `vec2`, `vec4`... Un tampon que le shader ne fait que lire est déclaré `read`.
- Chaque exécution connaît sa place : `gl_GlobalInvocationID`, `gl_LocalInvocationID`, `gl_WorkGroupID`, `gl_NumWorkGroups`, `gl_LocalInvocationIndex`, comme en GLSL.
- `@compute(64)`, `@compute(8, 8)` : la taille d'un groupe (64 par défaut, 256 au plus). La page lance `pass.dispatchWorkgroups(Math.ceil(n / 64))`.
- Le calcul a lieu au groupe 0. `places.double.tampons` donne le binding de chaque tampon, et `places.double.taille_groupe` la taille d'un groupe.

WebGL 2 n'a pas de calcul libre. Avec `--glsl`, Clair refuse donc un `@compute` et le dit avec sa ligne :

~~~
shader error: 'double' is a @compute: WebGL 2 has none, it runs with WebGPU: clair image.cl --wgsl -o shaders.js (line 2)
~~~

## Ce qui ne change pas tout à fait

- WebGPU dessine ses points sur un seul pixel. `gl_PointSize` est gardé mais ne sert à rien, et `gl_PointCoord` vaut `vec2(0.5)`.
- Un `int` qui va du `@vertex` au `@fragment` vient du dernier sommet du triangle en WebGL 2, et du premier en WebGPU. C'est pareil tant qu'il est le même pour tout le triangle.
- `fract(sin(x) * 43758.5)` donne d'autres nombres selon la carte graphique, et entre WebGL 2 et WebGPU sur la même carte. Pour un hasard qui ne bouge pas, il faut des entiers (voir `hasard()` dans `exemples/atmosphere/atmosphere.cl`).
- `texture()` sur une `isampler2D` lit le point le plus proche.

## La page de test

`exemples/atmosphere/` : `atmosphere.cl`, l'atmosphère d'une planète vue de l'espace, avec la diffusion par l'air (Rayleigh) et par la brume (Mie). La page `index.html` la dessine en WebGL 2 et en WebGPU, côte à côte. Pour chacune, elle mesure le temps par image : elle dessine plusieurs images à la suite (8 par défaut), attend une fois que la carte graphique ait fini, puis divise par le nombre d'images. L'attente de la réponse, qui prend plusieurs millisecondes sur Android, se partage ainsi entre elles. Elle donne aussi le minuteur de la carte graphique quand le navigateur en a un. Le bouton « Comparer » compare les deux images point par point.

Sur une tablette Mali-G925 (64 pas, 75 %), les deux images sont les mêmes à 1/255 près. WebGL 2 prend 3,3 ms par image, WebGPU 4,9 ms, dont 4,0 ms de calcul selon son minuteur. Pour un shader seul, WebGPU ne calcule pas plus vite. Son intérêt est ailleurs : il demande moins de travail au processeur pour chaque dessin, et il a `@compute`.

La page charge `atmosphere_gl.js` et `atmosphere_gpu.js`, déjà traduits. Après un changement de `atmosphere.cl`, on les refait (les tests vérifient qu'ils sont à jour) :

~~~sh
cd exemples/atmosphere
../../build/clair atmosphere.cl --glsl -o atmosphere_gl.js
../../build/clair atmosphere.cl --wgsl -o atmosphere_gpu.js
~~~

Ensuite, on ouvre `index.html` dans Chrome. WebGPU demande Chrome 121 ou plus, et Android 12 ou plus sur une tablette.

## Tests

- `tests/wgsl/` : `couleurs.cl`, `module.cl` et `point.cl` de la V0.87, traduits en WGSL sans changement.
- `demi.cl`, `tables.cl` et `constantes.cl` de la V0.89 à la V0.91 se traduisent aussi en WGSL.
- `tout.cl` réunit toutes les textures, les matrices (`inverse`, `mat3(m4)`), `out[...]`, les tableaux d'uniforms, deux `@compute` et `buffer[...]`.
- `remplis.js` vérifie, avec node, que chaque uniform va à sa place.
- Huit messages d'erreur sont vérifiés.
- Vérifié à part dans Chrome : les modules WGSL compilent, chaque shader de `pareil.cl` (avec `demi` et les tables) et l'atmosphère donnent la même image en WebGL 2 et en WebGPU (1/255 d'écart au plus), et le `@compute` rend les bons nombres.

## Aussi

La console (`clair` tout seul) laissait parfois passer « (line N) » après une erreur : le programme écrit l'erreur en deux morceaux, et quand le second arrivait seul, la console ne le reconnaissait plus. Elle attend maintenant la fin de la ligne avant de la montrer.

## Pas encore

- La mémoire partagée d'un groupe (`var<workgroup>`) et les barrières, les additions atomiques.
- Les images que le calcul écrit (textures de stockage).
- Un `buffer[...]` lu par un `@vertex` ou un `@fragment`.
- `demi` en `f16` pour les appareils qui l'ont.
