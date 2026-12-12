# Clair V0.82.2

## Un programme `gui` lancé dans Termux s'ouvre dans Clair Studio

En V0.82.1, un programme `gui` lancé avec ▶ dans le Studio ouvrait déjà sa fenêtre par-dessus l'éditeur.
Maintenant, c'est aussi le cas d'un programme lancé dans Termux pendant que le Studio tourne :

```
./build/fourmis
gui: the window is in Clair Studio (http://127.0.0.1:38099/e38c.../)
```

- La fenêtre s'ouvre dans le Studio, par-dessus l'éditeur, avec « — lancé dans Termux » dans son titre.
- L'appli Clair Studio passe au premier plan ; sans l'appli, c'est la page du Studio dans Chrome.
- ✕ ferme la fenêtre, et le programme se termine comme si on avait fermé sa fenêtre.

### Comment le programme trouve le Studio

Au démarrage, le Studio écrit son port dans `tools/studio/data/port`, à côté de sa clé (`data/jeton`).
Un programme `gui` les lit (`$HOME/clair/tools/studio/data`, ou `CLAIR_STUDIO_DONNEES`) et envoie
l'adresse de sa fenêtre au Studio : `POST /api/fenetre?t=clé`. La page du Studio demande chaque seconde
s'il y a une fenêtre (`/api/fenetre`). Une fenêtre annoncée n'est ouverte qu'une fois, et seulement dans la
minute qui suit.

### Dans l'ordre, où va la fenêtre

| | La fenêtre va |
|---|---|
| lancé avec ▶ dans le Studio | dans le Studio (V0.82.1) |
| lancé dans Termux, le Studio tourne | dans le Studio |
| lancé dans Termux, sans Studio | dans l'appli Clair Studio en plein écran, sinon dans Chrome |
| `CLAIR_GUI_OPEN="commande \"$1\""` | où la commande l'ouvre |

## Tests

- `tests/run_studio.sh` : un programme `gui` lancé hors du Studio lui envoie sa fenêtre. Le Studio la
  donne une fois à sa page, et refuse une annonce sans sa clé.
- Essayé dans Chrome : le Studio ouvert, la fourmilière lancée à côté s'ouvre dans la page du Studio, et
  ✕ la termine.
