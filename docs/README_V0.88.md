# Clair V0.88

Trois outils qui manquaient en écrivant un jeu en Clair.

## 1. Des calculs en Clair dans une page web, en une commande

```
@export
def pression(h: float) -> float {
    return 1.013 * exp(-h / 8.4)
}
```

```
clair calculs.cl --module -o calculs.js
```

Dans la page :

```
<script src="calculs.js"></script>
<script type="module">
  const m = await calculs.ouvre();
  console.log(m.pression(8.4));          // 0.3727
</script>
```

Avant, il fallait écrire du C à la main pour chaque fonction, plus un script de compilation. Maintenant
`@export` suffit : le fichier `.js` contient tout (le calcul est du WebAssembly), et il marche aussi dans node.
`-o calculs.wasm` donne le module seul.

Une page donne et reçoit des nombres (`int`, `float`, `bool`...) et des adresses (`ptr[float]`). Pour un tableau :

```
@export
absolue def moyenne(xs: ptr[float], n: int) -> float { ... }
```

```
const x = m.zone(4);                     // 4 nombres dans la mémoire du module
x.vue().set([1, 2, 3, 10]);
m.moyenne(x, 4);                         // 4
x.rends();                               // rend la mémoire
```

`m.zone(n, Float32Array)` pour des `float32`. À l'intérieur, le programme se sert des listes, des textes et des
classes comme d'habitude. `print` écrit dans la console de la page, et une erreur donne sa ligne :
`list index 7 out of bounds for length 3 (line 52)`.

`ouvre({ memoire, ecris, stop })` est facultatif : une mémoire partagée avec la page, où vont les textes de
`print`, et quoi faire si le calcul s'arrête.

Il faut `clang` et `lld` (Termux : `pkg install clang lld`).

## 2. `a if c else b` dans tous les programmes

```
let signe = 1 if x > 0 else -1
print("pair" if n % 2 == 0 else "impair")
```

Comme en Python : un seul des deux côtés est calculé, et ils s'enchaînent (`a if c else b if d else e`). Marche
avec les nombres, les textes, les `bool` et les adresses. Deux côtés de types différents, ou d'unités
différentes, sont refusés avec leur ligne.

## 3. Shaders : `gl_FragCoord` partout

Une fonction ordinaire appelée par un `@fragment` lit `gl_FragCoord` elle-même, sans qu'on le lui passe.

## Pas encore

- `a if c else b` entre deux listes, dictionnaires ou objets
- un texte ou une liste donnés directement par la page (il faut une zone de nombres)
- dans un module : les fichiers, les fenêtres, les threads, `input`
