# Clair V0.90 : les tables des shaders ne sont plus recopiées

Une table donnée par la page (`uniform[vec3[16]]`) et passée à une fonction était **recopiée à chaque appel** : seize couleurs pour chaque point de l'écran. Sur une puce de téléphone, cette copie coûte cher.

```
def lit(l: float, t: vec3[16]) -> vec3 {
    let i = min(int(l * 15.0), 14)
    return mix(t[i], t[i + 1], l * 15.0 - float(i))
}

@fragment
def ciel(q: vec2, jour: uniform[vec3[16]]) -> vec4 {
    return vec4(lit(q.x, jour), 1.0)
}
```

Clair s'en occupe seul, il n'y a rien à changer dans un programme : la fonction lit maintenant directement la table de la page.

- Deux tables différentes données à la même fonction font deux fonctions (`lit` et `lit_v2`) dans le GLSL.
- Une table passée d'une fonction à une autre est suivie jusqu'au bout.
- Si une variable de la fonction porte déjà le nom de la table, Clair garde la copie : le résultat est toujours le même.

## Vérifier

```
./build/clair tests/glsl/tables.cl --glsl -o tables.js
```
