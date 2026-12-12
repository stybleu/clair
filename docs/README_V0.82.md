# Clair V0.82

## La fenêtre `gui` dans Chrome, sans X11

Le module `gui` (une fenêtre comme pygame, depuis la V0.66) s'affichait par SDL3 et l'appli
Termux:X11. Dans Termux, il s'affiche maintenant **dans Chrome**, sans rien à installer :

```
import gui

def main() -> int {
    let w: Window = gui.open("Balle", 0, 0)
    while w.running() {
        w.clear(gui.color("noir"))
        w.circle(w.mouse_x(), w.mouse_y(), 20.0, gui.color("jaune"))
        w.present()
    }
    return 0
}
```

`gui.open()` ouvre une page de Chrome (par `termux-open-url`). Le programme lui envoie ce qu'il
dessine à chaque `w.present()`, et la page lui renvoie ce que font le doigt, la souris et le clavier.
Les programmes `gui` d'avant marchent sans changer une ligne, la fenêtre de `nbody` aussi.

- **`gui.open("titre", 0, 0)`** prend toute la page. Le premier toucher passe Chrome en plein écran,
  et la taille suit quand on tourne le téléphone (événement `resize`, `w.width()`, `w.height()`).
- **`gui.open("titre", 800, 600)`** garde sa taille. La page l'agrandit au mieux, net sur l'écran du
  téléphone, et le doigt est remis dans les coordonnées de la fenêtre.
- **Le doigt** est la souris (bouton 1). `w.button()`, `w.clicked()`, `w.mouse_x()` marchent comme avant.
- **Le clavier :** sur un téléphone, le bouton ⌨ en haut à droite ouvre le clavier ; les lettres
  arrivent en événements `text`. Avec un clavier branché, `w.key_down("gauche")` etc. marchent aussi.
- **Les images :** `gui.image()` lit maintenant PNG, JPEG, GIF, BMP et WebP. La page les charge une fois.
- **`w.pixel()` et `w.screenshot()`** marchent : la page renvoie les pixels demandés.
- **Fermer l'onglet** ferme la fenêtre : `w.running()` donne `false` deux secondes plus tard. Si la
  page revient (rechargée), elle reprend où le programme en est.
- **Quand on revient dans Termux,** Chrome n'est plus à l'écran : le programme attend, et repart
  quand on retourne dans Chrome.
- **À la fin du programme**, la page affiche « Le programme est terminé ».

### Choisir où va la fenêtre

| | La fenêtre va |
|---|---|
| Termux sans `DISPLAY` (par défaut) | dans Chrome |
| `CLAIR_GUI=x11` (ou `sdl`) | dans Termux:X11 par SDL3, comme avant |
| `CLAIR_GUI=navigateur` | dans le navigateur, partout |
| un ordinateur | SDL3 s'il y a un écran, sinon le navigateur |

`CLAIR_GUI_OPEN="commande \"$1\""` choisit comment ouvrir la page ; `$1` est son adresse. Vide, rien
ne s'ouvre et le programme écrit l'adresse. `CLAIR_GUI_PORT=8765` fixe le port, sinon il est pris au
hasard. La page n'écoute que le téléphone lui-même (127.0.0.1), et son adresse contient une clé tirée
au hasard.

### Comment ça marche

Le module `gui` appelait une quarantaine de fonctions de SDL3. En V0.82, elles ont une deuxième
version qui écrit des commandes courtes : effacer, une couleur, des rectangles, des lignes, des
triangles, une image, une grille. Le reste du module n'a pas changé. La page
(`src/clair_gui_page.html`) dessine ces commandes sur un `canvas`.

Le programme ne calcule l'image suivante que lorsque la page a dessiné la précédente : il va au
rythme de l'écran, 60 images par seconde, sans prendre de retard.

## `w.field()` : une grille de valeurs, d'un coup

```
w.field(valeurs, nx, ny, x, y, largeur, hauteur, couleur)
```

`valeurs` contient `nx * ny` nombres, ligne après ligne. Chacun va de 0 à 1 et dit combien la couleur
couvre sa case. La grille est dessinée dans le rectangle `x, y, largeur, hauteur`. Dans Chrome, c'est
une seule image adoucie, même pour 40 000 cases. On s'en sert pour les phéromones, la chaleur ou une
densité, et plusieurs grilles de couleurs différentes se superposent.

## `elif`

Comme en Python :

```
if x < 0 {
    print("négatif")
} elif x == 0 {
    print("zéro")
} else {
    print("positif")
}
```

## L'exemple : une fourmilière

`exemples/fourmis/fourmis.cl` : des fourmis autonomes trouvent la nourriture et tracent leurs chemins
avec des phéromones.

```
./build/clair exemples/fourmis/fourmis.cl -o fourmis && ./fourmis
```

- **La carte** fait 2 400 x 1 600, avec des rochers et 7 tas de nourriture. Glisser le doigt se
  déplace dessus, toucher sans glisser y pose un tas.
- **Chaque fourmi** ne connaît que ce qu'elle sent : trois capteurs de phéromones devant elle, la
  nourriture et le nid quand ils sont proches.
- **Les éclaireuses** (en orange) explorent et suivent peu les traces. **Les ouvrières** suivent les
  traces.
- **Deux phéromones :** « vers le nid » (en bleu) est déposée en partant, « vers la nourriture » (en
  vert) est déposée en revenant chargée. Une fourmi en dépose moins à mesure qu'elle s'éloigne de son
  départ. Les traces s'évaporent et s'étalent : un chemin utilisé se renforce, un chemin abandonné
  s'efface.
- **Les ressources :** chaque tas a un stock qui s'épuise. Une ouvrière porte au plus 3 unités, une
  éclaireuse 1. Le nid compte ce qui est rapporté.
- **La vie :** une fourmi s'use dehors ; au nid, elle mange une unité. Le nid fait naître une fourmi
  pour 10 unités (jusqu'à 300), et une fourmi épuisée meurt. Tous les 1 500 pas, un tas de nourriture pousse ailleurs ; sans nourriture, la colonie s'éteint.
- **Les boutons :** zoom −/+, pause, vitesse (×1 à ×16), afficher ou cacher les traces.

La simulation ne coûte presque rien : 3 000 pas de 160 fourmis, avec deux grilles de 38 400 cases qui
s'évaporent et s'étalent, prennent 0,7 seconde de calcul. Chrome donne le rythme.

## Tests

- `tests/gui_web.cl` avec `tests/gui_web_client.c`, un petit programme en C qui joue le rôle de la page
  (sur le téléphone, sans Chrome) : taille de la page, clic sur un bouton, touche espace, texte tapé,
  page tournée, pixels lus, copies PNG et BMP relues puis envoyées à la page.
- La fourmilière, jouée par le même client : 400 images, un toucher sur la vitesse, un tas posé, un
  glissement.
- Sur un ordinateur où Chrome et Playwright sont installés (`tests/gui_navigateur.js`), le test de la
  fenêtre de la V0.66 tourne dans un vrai Chrome. Il donne exactement les mêmes pixels, clics, touches,
  copies et images qu'avec SDL3.
