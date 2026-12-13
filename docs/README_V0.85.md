# Clair V0.85

Première étape du « Powder Toy » de Clair : `w.pixels()` dessine une image entière de couleurs d'un seul coup, chaque case en carré net, et un premier essai de sable et d'eau s'en sert (`exemples/sable/sable.cl`).

## `w.pixels()` : une image entière d'un coup

~~~
import gui

def main() {
    let w: Window = gui.open("Grille", 0, 0)
    let img: matrix[u32] = matrix(300, 200)       // 300 lignes, 200 colonnes
    img[10][20] = 0xE6C86E                         // la case x = 20, y = 10, en jaune sable
    while w.running() {
        w.pixels(img, 0.0, 0.0, 800.0, 1200.0)    // la grille remplit ce rectangle
        w.present()
    }
}
~~~

- `img[y][x]` est la couleur de la case `x, y`, écrite `0xRRGGBB` comme en HTML.
- La matrice remplit le rectangle `x, y, largeur, hauteur`. Chaque case devient un carré net, sans flou, même agrandie.
- C'est fait pour ce qui change à chaque image : le sable qui tombe, une image calculée par le programme.
- Un seul appel suffit pour toute la grille. Pour 300 × 200 cases, il remplace 60 000 appels à `w.rect()`.
- Dans le navigateur, c'est une seule commande avec toutes les couleurs. Avec SDL3, la texture de chaque taille de grille est gardée d'une image à l'autre et seulement remplie à nouveau (jusqu'à 8 tailles à la fois).
- Une matrice vide ne dessine rien. Au-delà de 4 096 lignes ou colonnes, le programme s'arrête avec un message.

`w.field()` (V0.82) reste le bon choix pour une grille de valeurs d'une seule couleur, adoucie, comme les phéromones ou la chaleur. `w.pixels()` sert quand chaque case a sa propre couleur.

Une couleur se calcule avec les opérations sur les bits :

~~~
def rgb(r: int, g: int, b: int) -> u32 {
    return u32(r) << 16 | u32(g) << 8 | u32(b)
}
~~~

## Premier essai de sable

~~~sh
./build/clair exemples/sable/sable.cl -o sable && ./sable
~~~

La fenêtre prend tout l'écran. Le doigt verse l'élément choisi avec les boutons du bas :

- **Sable** : il tombe, glisse en biais et fait des tas. Il passe aussi sous l'eau.
- **Eau** : elle tombe, puis coule sur le côté (jusqu'à 3 cases par image), dans un sens qu'elle garde jusqu'à buter. Elle s'étale ainsi vite et finit à plat.
- **Mur** : il ne bouge pas.
- **Gomme** et **Vider**.

En haut à gauche, le nombre d'images par seconde. À la fin, le programme dit combien il reste de cases de sable, d'eau et de mur.

Comment c'est fait :

- La grille est une `matrix[u8]`. Les 4 bits du bas donnent l'élément, le bit 16 le sens où coule l'eau, les 3 bits du haut une nuance qui suit le grain quand il bouge.
- Une table de 256 couleurs, calculée une fois, donne la couleur de chaque valeur de case. L'image `matrix[u32]` se remplit donc avec une simple boucle, puis `w.pixels()` l'affiche.
- Les lignes se parcourent du bas vers le haut : un grain qui tombe arrive dans une ligne déjà traitée et ne bouge pas deux fois dans la même image. Chaque ligne se parcourt dans un sens tiré au hasard, pour que rien ne glisse toujours du même côté.
- Le hasard vient d'un petit générateur xorshift sur un `u32`.

Ses tests vérifient la physique : un grain tombe jusqu'en bas, le sable fait un tas sans rien perdre, l'eau s'étale à plat, le sable coule sous l'eau, un mur l'arrête.

~~~sh
./build/clair --test exemples/sable/sable.cl -o t && ./t
~~~

## La suite

1. ~~Le module graphique~~ : la fenêtre dans Chrome (V0.82) et `w.pixels()` (cette version).
2. La grille avec une table des éléments (état, densité, conductivité…) et le pinceau.
3. La chaleur réaliste : vraies unités, chaleur latente, un pixel = 1 mm.
4. Le moteur de fluides (pression et vitesse, air et liquides).
5. Les liens entre les deux : convection, ébullition sous pression.

## Tests

- `tests/gui_module.cl` dessine une grille de 2 × 2 couleurs et une bande de 1 × 3, puis relit les pixels de l'écran, avec SDL3 et dans Chrome.
- `tests/gui_web.cl` dessine une image de 3 × 2 couleurs à chaque image ; `tests/gui_web_client.c`, qui joue la page, vérifie la première et la dernière couleur reçues.
- `tests/gui_abi.c` vérifie les trois nouvelles constantes de SDL3 (format `XRGB8888`, texture modifiable, agrandissement net).
- `tests/run_tests.sh` lance les tests de `exemples/sable/sable.cl`, puis le sable dans le navigateur : du sable, de l'eau et un mur versés au doigt, les boutons touchés, une image de 103 × 180 cases à chaque image.
