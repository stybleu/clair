# Clair V0.82.4

## Clair Studio avec le Termux du Play Store : le raccourci « Clair Studio »

Le Termux du Play Store (versions `googleplay.…`) n'a pas la commande `RUN_COMMAND` : aucune autre appli ne
peut lui demander de lancer une commande, et l'autorisation « Run commands in Termux environment » n'existe pas
sur le téléphone. L'appli Clair Studio ne peut donc pas démarrer le Studio elle-même (avec le Termux de F-Droid
ou de GitHub, elle le peut toujours, voir la V0.82.3).

Ce Termux a, à la place, les raccourcis de Termux:Widget. `studio.sh` crée maintenant le raccourci :

```
~/.shortcuts/Clair Studio              lance studio.sh
~/.shortcuts/icons/Clair Studio.png    l'icône de Clair Studio
```

Pour le mettre sur l'écran d'accueil (une fois) : appui long sur l'écran d'accueil, **Widgets**, **Termux**,
puis choisir **Clair Studio**. Un toucher sur le raccourci ouvre Termux, démarre le Studio (Clair se compile
d'abord s'il a changé) et ouvre l'appli Clair Studio avec la bonne adresse.

Touchée depuis son icône quand le Studio ne tourne pas, l'appli reconnaît ce Termux (la permission
`com.termux.permission.RUN_COMMAND` n'y est pas déclarée) et l'explique, avec un bouton **Ouvrir Termux**.

Autres changements :

- La page « Sans autorisation » (Termux de F-Droid) dit où trouver l'autorisation : Autorisations de l'appli,
  Autorisations, ⋮, Toutes les autorisations, « Run commands in Termux environment ».
- L'appli passe en version 5 (0.82.4).
