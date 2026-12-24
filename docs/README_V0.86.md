# Clair V0.86

## Trier des nombres, plus vite

`xs.sort()` et `sorted(xs)` sans `key=` déplacent maintenant les valeurs elles-mêmes. Avant, Clair
triait la liste des positions et allait relire chaque valeur ailleurs en mémoire à chaque comparaison.

- 128 nombres et plus : tri par octets, du plus bas au plus haut, sans aucune comparaison. Un octet
  identique partout est sauté. Pour `int`, `float`, `float32` et les entiers machine.
- moins de 128 : petits paquets de 8 triés par insertion, puis fusionnés.
- textes : la même fusion, directement sur les textes.
- liste déjà triée : une seule lecture.

Le résultat est celui de Python : `-0.0` et `0.0`, égaux, gardent leur ordre, `reverse=` aussi. Avec
`key=`, rien ne change.

Mesures sur un PC (x86-64), meilleur de 5 passages, en ms :

| | Python 3.13 | V0.85 | V0.86 |
|---|---|---|---|
| 200 000 listes de 10 `int` | 25,6 | 36,3 | 11,2 |
| 8 000 listes de 300 `int` | 54,5 | 70,3 | 12,9 |
| 2 millions de `int` | 679 | 538 | 32,8 |
| 500 000 `float` | 76,4 | 92,4 | 8,9 |
| 200 000 textes | 42,8 | 80,1 | 45,3 |

## Aussi

- `str(n)` d'un entier écrit ses chiffres lui-même, sans passer par `snprintf`.
- Mémoire pleine pendant un tri avec `key=` : l'erreur s'affiche. Le test était écrit
  `!ix && tmp` au lieu de `!(ix && tmp)`, et le programme pouvait planter.

Test : `tests/tri_rapide.cl`, comparé à `tests/tri_rapide.py`.
