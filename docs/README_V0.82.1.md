# Clair V0.82.1

## Les fenêtres `gui` dans Clair Studio et dans son appli

En V0.82, un programme `gui` lancé dans Termux devait ouvrir Chrome tout seul. Sur certains téléphones,
rien ne s'ouvrait, et le programme attendait la page sans rien dire. La V0.82.1 donne trois chemins
plus sûrs.

### Dans Clair Studio : la fenêtre s'ouvre dans l'éditeur

Un programme `gui` lancé avec ▶ dans le Studio n'ouvre plus rien lui-même. Il écrit une ligne que le
Studio remplace par sa fenêtre, par-dessus l'éditeur, dans tout l'écran :

- dans Chrome comme dans l'appli Clair Studio ;
- le doigt, la souris et le clavier vont au programme ;
- ✕ ferme la fenêtre : `w.running()` donne `false` et le programme se termine ;
- à la fin du programme, la fenêtre se ferme toute seule et la console reste là ;
- dans la console, un bouton « Fenêtre du programme » la rouvre.

C'est le même mécanisme que les figures de `plot` : le Studio donne `CLAIR_GUI_STUDIO=1` aux programmes
qu'il lance, et ceux-ci écrivent `ESC[clair:gui adresse]`.

### Depuis Termux : dans l'appli Clair Studio, en plein écran

L'appli a une deuxième activité, `Fenetre` : la page du programme en plein écran, sans la barre de
Chrome ni celles d'Android (elles reviennent d'un glissement depuis le bord). Un programme `gui` lancé
dans Termux l'ouvre :

```
am start -n clair.studio/.Fenetre -a android.intent.action.VIEW -d http://127.0.0.1:PORT/CLE/
```

- **Le bouton retour** ferme la fenêtre, et le programme le sait.
- **À la fin du programme,** la fenêtre se ferme seule et Termux revient.
- **L'adresse du Studio** gardée par l'appli ne change pas : la fenêtre est une activité à part.
- **Sans l'appli** (ou avec une ancienne version), c'est Chrome qui s'ouvre, par `termux-open-url`.

L'ouverture se fait maintenant comme `studio.sh` ouvre le Studio : par le `sh` de Termux, une seconde
après le démarrage du serveur.

### Quand rien ne s'ouvre

Le programme ne reste plus muet :

```
gui: the browser could not be opened (code 1)
gui: no page yet: open http://127.0.0.1:41235/3f.../ in Chrome
     (in Termux: long press, More, Select URL)
```

L'adresse se touche dans Termux : appui long, « Plus… », « Sélectionner l'URL ».

## L'appli Clair Studio, version 3 (0.82.1)

- Elle se lance toujours depuis son icône. Elle démarre le serveur du Studio dans Termux toute seule
  (autorisation « Exécuter des commandes dans Termux », demandée une fois), puis l'affiche.
- Elle ajoute l'activité `Fenetre` décrite plus haut.
- `sh ~/clair/tools/studio/android/fabriquer.sh` la reconstruit sur le téléphone et la copie dans
  Téléchargements ; un toucher dessus l'installe par-dessus l'ancienne (même clé de signature).
- Le petit cadre d'Android auquel `aapt2` lie l'appli (`cadre/res/values/cadre.xml`) gagne les attributs
  `taskAffinity` (0x01010012) et `excludeFromRecents` (0x01010017).

## Un clic rapide compte

Un appui et un relâchement dans la même image (un clic de souris très vif, un toucher bref quand le
programme est lent) ne faisaient rien : à la fin de l'image, le bouton n'était plus enfoncé. Le
relâchement est maintenant compté à l'image suivante. `w.button()`, `w.clicked()` et
`w.mouse_pressed()` voient le clic, avec SDL3 comme dans le navigateur.

## Tests

- `tests/run_studio.sh` : un programme `gui` lancé par le Studio annonce sa fenêtre au lieu d'ouvrir un
  navigateur.
- `tests/gui_web.cl` : un clic rapide sur le bouton OK compte.
- Essayé dans Chrome sans écran, à la taille d'un téléphone : la fourmilière lancée depuis le Studio
  s'ouvre par-dessus l'éditeur, le zoom répond, ✕ termine le programme.
- L'activité `Fenetre` est vérifiée contre les signatures d'Android ; elle n'a aucune classe que le `d8`
  de Termux refuse. Elle n'a pas pu tourner ici : l'APK se construit sur le téléphone.
