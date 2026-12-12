# Clair V0.82.3

## L'appli Clair Studio lance le Studio toute seule

Touchée depuis son icône, l'appli Clair Studio demande à Termux de lancer `sh ~/clair/tools/studio/studio.sh`
quand le Studio ne tourne pas (permission « exécuter des commandes dans Termux », demandée une fois).
Termux n'accepte ces commandes que si `~/.termux/termux.properties` contient :

```
allow-external-apps = true
```

Sans cette ligne, Termux refusait, et le Studio ne démarrait pas.

- `studio.sh` ajoute maintenant cette ligne tout seul (une fois), puis recharge les réglages de Termux
  (`termux-reload-settings`). Il suffit donc de lancer le Studio une fois depuis Termux.
- L'appli fait d'abord un essai rapide (`echo` en arrière-plan) avant d'ouvrir la session « Clair Studio »
  dans Termux : elle sait tout de suite si Termux accepte ses commandes.
- Si Termux refuse, la page de l'appli le dit en français, avec la commande à coller dans Termux,
  un bouton **Copier la commande** et un bouton **Ouvrir Termux**. Revenue dans l'appli, elle réessaie toute seule.
- Si Termux ne répond pas du tout (15 s), même page : ouvrir Termux une fois suffit souvent.
- Pendant le démarrage, un bouton **Ouvrir Termux** montre la session (la première fois, Clair se compile :
  quelques minutes).

La commande à coller une fois dans Termux, si besoin :

```
clear; mkdir -p ~/.termux && echo "allow-external-apps = true" >> ~/.termux/termux.properties && termux-reload-settings && echo OK
```

L'appli passe en version 4 (0.82.3) : la reconstruire avec `sh ~/clair/tools/studio/android/fabriquer.sh`
et l'installer par-dessus l'ancienne (même clé de signature).
