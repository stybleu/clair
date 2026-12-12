# Clair V0.79

## Un budget dans le navigateur, écrit en Clair

```text
cd ~/clair/exemples/budget && ../../build/clair budget.cl -o budget && ./budget
termux-open-url http://127.0.0.1:8080/
```

`exemples/budget/` est une appli pour suivre son argent, mois par mois :

- **ajouter** un salaire (ou un autre revenu) ou une dépense : montant (`1500`, `12,50`, `1 200 €`),
  libellé, catégorie (proposées : Logement, Courses, Transport... ou celle qu'on tape), date ;
- **le mois** : revenus, dépenses, ce qui reste, et la part des revenus déjà dépensée (une jauge
  orange à 80 %, rouge au-delà de 100 %) ;
- **les dépenses par catégorie**, la plus grosse d'abord, avec leur part ;
- **les opérations** du mois, les plus récentes d'abord, avec le jour de la semaine ; × supprime ;
- ‹ et › passent au mois d'avant ou d'après ; le solde depuis le début est en bas ;
- **Exporter pour un tableur** : toutes les opérations en CSV (points-virgules et virgules
  décimales, comme l'attendent LibreOffice et Excel en français).

Les opérations sont gardées dans `data/operations`, une ligne par opération. Les montants y sont
en centimes : un nombre entier ne fait jamais d'erreur d'arrondi (`0.1 + 0.2` n'est pas `0.3` avec
des nombres à virgule). `./budget 8081` lance l'appli sur un autre port.

Pour écrire cette appli, il manquait trois choses à Clair. Les voici.

## Les modèles : `{% for a, b, c in nom %}`

Comme avec Jinja (Flask), une boucle peut prendre plusieurs noms. Chaque ligne de la valeur est
alors coupée à ses tabulations :

```text
{% for nom, age in gens %}<li>{{ nom }} a {{ age }} ans</li>{% endfor %}
```

```text
let gens: list[list[string]] = [["Ada", "36"], ["Léo", "7"]]
return web.html(web.page("gens.html", {"gens": web.table(gens)}))
```

- `web.table(lignes)` écrit une `list[list[string]]` comme il faut pour ces boucles : les valeurs
  d'une ligne séparées par des tabulations, une ligne par élément. Une tabulation ou un retour à la
  ligne dans une valeur devient une espace : il ne peut pas couper la ligne en trop.
- `{% for ligne in gens %}` (un seul nom) donne toujours la ligne entière, comme avant.
- Une ligne qui n'a pas le bon nombre de valeurs donne une page 500 qui le dit :
  `template gens.html, line 1: the line 2 of gens has 1 value (cut at its tabs), the {% for %} takes 2`.
- Un nom écrit deux fois (`{% for a, a in x %}`) est refusé.

## `data/` : des lignes en colonnes

```text
web.add_row("operations", [code, date, libelle, str(centimes)])   // ajoute une ligne
for r in web.rows("operations") {                                 // list[list[string]]
    print(r[2])
}
web.save_rows("operations", garde)                                // remplace toutes les lignes
```

| | |
|---|---|
| `web.add_row(nom, valeurs)` | ajoute une ligne à `data/nom` |
| `web.rows(nom)` | les lignes de `data/nom`, chacune coupée à ses tabulations (`[]` s'il n'existe pas) |
| `web.save_rows(nom, lignes)` | remplace tout `data/nom` : pour changer ou enlever une ligne |
| `web.row(valeurs)` | une ligne : les valeurs jointes par des tabulations |
| `web.table(lignes)` | les lignes, pour `{% for a, b in nom %}` |

`web.save_rows` écrit dans un fichier à côté puis le renomme : une coupure au milieu ne laisse
jamais un fichier à moitié écrit.

## `os.strftime` : la date et l'heure

```text
import os

print(os.strftime("%Y-%m-%d"))                     // 2026-12-08
print(os.strftime("%d/%m/%Y %H:%M"))               // 08/12/2026 10:57
print(os.strftime("%A %d %B", t=os.time() - 86400.0))   // hier
```

- Les codes sont ceux de `time.strftime` de Python (et du C) : `%Y %m %d %H %M %S %j %A %B`...
- L'heure est celle du téléphone, avec son fuseau. `os.set_env("TZ", "UTC")` en change.
- Différence avec Python : `t` est un nombre de secondes depuis 1970, comme `os.time()` le donne,
  et non un `struct_time`. Sans `t`, c'est maintenant.
- Les noms des jours et des mois (`%A`, `%B`) sont en anglais ; l'exemple du budget écrit les siens
  en français.

## Tests

- `tests/web/site.cl` (dans `tests/run_web.sh`) : une page avec `{% for nom, age, n in gens %}` et
  une boucle à un nom dedans ; des lignes ajoutées par un formulaire avec une tabulation, un retour à
  la ligne, `<b>` et une valeur vide ; une ligne enlevée avec `web.save_rows` ; une ligne qui n'a pas
  le bon nombre de valeurs et un nom écrit deux fois (pages 500 qui l'expliquent) ; le contenu de
  `data/gens` ; la mémoire du serveur ne grandit toujours pas ;
- `tests/os_module.cl` : `os.strftime` en UTC et en `CET-1`, avec `t=`, et un format vide ;
- `tests/run_budget.sh` : l'appli du budget interrogée comme par le navigateur : un salaire et des
  dépenses ajoutés (`87,45`, `42.5`), des montants refusés (`12,345`), les totaux, la jauge, les
  catégories et leur part, l'ordre des opérations, le jour de la semaine, un autre mois, un mois mal
  écrit, l'échappement de `<b>`, une suppression, l'export CSV ;
- à part, l'appli dans Chrome à la taille d'un téléphone, en clair et en sombre : le formulaire
  rempli et envoyé, une opération supprimée, rien qui dépasse de l'écran.
