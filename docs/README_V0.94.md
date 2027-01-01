# Clair V0.94 — SIMD pour les calculs des pages web

Par défaut, Clair compile une seule version classique, pour les sorties JavaScript et WebAssembly.
Pour essayer le SIMD, compile les deux versions séparément et mesure le temps du calcul sur les appareils visés.
Certaines boucles gagnent en vitesse, d'autres ralentissent même si le navigateur prend en charge le SIMD.

```sh
clear
./build/clair calculs.cl --module -o classique.js
./build/clair calculs.cl --module --simd -o vectoriel.js
```

Pour laisser le navigateur choisir, utilise le mode automatique.

```sh
clear
./build/clair calculs.cl --module --simd-auto -o calculs.js
```

Dans ce mode, Clair compile deux versions du programme. Au chargement, le navigateur vérifie s'il sait exécuter une instruction SIMD WebAssembly et choisit la version adaptée. Si les deux fichiers WebAssembly sont identiques, Clair garde seulement la version classique.

```js
console.log(calculs.simd)
const m = await calculs.ouvre()
```

`calculs.simd` indique si la version compilée avec SIMD a été choisie. Cette valeur ne dit pas quelles boucles ont été accélérées. Un Web Worker peut toujours recevoir uniquement `calculs.wasm` et le texte de `calculs.ouvre`.

## Taille du fichier et compatibilité

Le mode automatique demande deux compilations et peut presque doubler la place prise par le code WebAssembly dans le fichier JavaScript. Le navigateur décode et exécute seulement la version choisie.

| Options | Sortie `.js` | Sortie `.wasm` seule |
| --- | --- | --- |
| `--module` | Classique seule | Classique |
| `--module --simd-auto` | Choix automatique | Classique |
| `--module --simd` | SIMD seul | SIMD seul |
| `--module --no-simd` | Classique seule | Classique |

Un fichier `.wasm` seul ne contient aucun code JavaScript pour choisir entre deux versions. Avec `--simd`, un navigateur qui ne comprend pas les instructions émises ne pourra pas ouvrir le module.

## Exemple de relief

Dans [relief.cl](../tests/module/relief.cl), chaque hauteur est calculée indépendamment de ses voisines.

```clair
@export
absolue def relief(hauteurs: ptr[float32], sortie: ptr[float32], n: int, gain: float32) {
    for i in range(n) {
        let h = hauteurs[i]
        sortie[i] = gain * h * h * (3.0 - 2.0 * h)
    }
}
```

Clang peut grouper quatre `float32` ou deux `float` dans une instruction de 128 bits. Il traite aussi les derniers points quand la taille ne tombe pas juste. Les deux versions gardent les mêmes règles d'arrondi et les mêmes vérifications. En mode `absolue`, chaque zone doit contenir au moins `n` valeurs du bon type.

Une boucle qui utilise le résultat du point précédent peut rester séquentielle. Les programmes natifs et les shaders GLSL et WGSL gardent leur compilation habituelle.

## Mesurer sous Termux

Avec Clair compilé, Clang, LLD et Node.js disponibles, lance cette commande depuis le dépôt.

```sh
clear
bash tests/module/simd.sh --bench
```

Le test compare les résultats à une référence en simple et double précision. Il vérifie le repli sans SIMD, les bords des tableaux et le chargement à partir des deux éléments fournis à un Worker. Si `llvm-objdump` est installé, il vérifie aussi la présence des instructions `f32x4.mul` et `f64x2.mul`.

Le chronométrage porte sur le lissage de 512 × 512 hauteurs en mémoire sous Node.js. Le temps de génération d'une planète complète et la fluidité de l'affichage se mesurent séparément dans le jeu.
