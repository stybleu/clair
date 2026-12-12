# Clair V0.79.2

## Le budget suit le compte, mois après mois

`exemples/budget/` ne s'arrête plus à chaque mois : l'argent qui reste d'un mois passe au suivant,
le solde peut partir de celui de la banque, et une page fait le bilan de l'année.

### Le report d'un mois sur l'autre

Sous les revenus, les dépenses et le reste du mois, une carte donne le solde du compte :

- au début du mois (ce que les mois d'avant ont laissé) ;
- à la fin du mois.

Sans solde réel, c'est la somme des opérations depuis la première (« Report de novembre »).
Avec un solde réel, c'est le compte lui-même (« Début de décembre »).

### Le solde réel du compte

Deux façons de le donner :

- **À la main.** Le lien « Donner le vrai solde du compte » ouvre la page `/compte`. On y écrit le
  solde affiché par la banque et le jour (`-50` pour un découvert). Les opérations des jours
  suivants s'y ajoutent. Celles d'avant en sont retirées, pour remonter les mois passés.
- **Par le relevé.** L'import lit `SOLDE PRÉCÉDENT` (ou `ANCIEN SOLDE`, `SOLDE AU`, `REPORT`) et
  le propose comme point de départ. La case est cochée quand aucun solde n'est encore donné. Un
  découvert (colonne Débit, signe moins, `DÉBITEUR`) devient un solde négatif.

Le solde est gardé dans `data/compte`, avec son jour. C'est le solde du matin de ce jour, avant ses
opérations.

### Le contrôle avec la banque

- **Avant d'enregistrer.** Quand un solde est déjà donné, la page de l'import compare le solde du
  début du relevé avec celui du budget : « Ton budget dit la même chose ce jour-là », ou l'écart.
- **Après avoir enregistré.** L'appli lit `NOUVEAU SOLDE` (ou `SOLDE FINAL`) et le compare au
  solde du budget ce soir-là : « Le solde du 31 déc. 2026 est celui du relevé », ou « écart de
  15,99 € : une opération manque peut-être, ou n'a pas été cochée ».

Un « solde à reporter » en bas de page, suivi d'autres opérations, n'est pas pris pour le solde
de la fin.

### Le bilan de l'année

`/bilan` (lien en bas de chaque mois et de chaque page) :

- revenus, dépenses et épargne de l'année, avec la part des revenus mise de côté ;
- un graphique des revenus et des dépenses de chaque mois (toucher un mois l'ouvre) ;
- la courbe du solde du compte en fin de mois, du 1er janvier au dernier mois ;
- un tableau : revenus, dépenses, reste et solde de fin de chaque mois ;
- les dépenses par catégorie, avec leur moyenne par mois ;
- ‹ et › pour passer d'une année à l'autre.

Le graphique et la courbe sont faits par Clair, en CSS et en SVG, sans JavaScript ni bibliothèque.

### Le reste

- Les dates du formulaire sont vérifiées jour par jour : le 31 avril et le 29 février 2027 sont
  refusés.

## Tests

`tests/run_budget.sh` ajoute ces vérifications :

- l'import propose le solde du relevé et le garde ;
- un écart de 26,51 € est trouvé (une ligne décochée, une dépense en double tapée à la main) ;
- le début et la fin de décembre, puis de novembre, remontés depuis le solde ;
- un second import du même relevé, d'accord avec la banque ;
- le bilan : totaux, épargne négative, une ligne du tableau par mois, solde du 1er janvier,
  courbe, catégories, une année vide, une année mal écrite ;
- la page `/compte` : solde actuel, montant refusé, un découvert, puis plus de solde.

À part, les pages dans Chrome à la taille d'un téléphone, en clair et en sombre : rien ne dépasse
de l'écran, aucune erreur JavaScript.
