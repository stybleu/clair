# Clair V0.77

Clair a maintenant ses propres modules `json` et `requests`. Ils portent les mêmes noms et s'écrivent comme en Python, mais Python n'a pas besoin d'être installé. Un programme peut ainsi interroger une API web et lire sa réponse en quelques lignes :

```
import requests

def main() {
    let r = requests.get("https://api.exemple.org/meteo", params={"ville": "Lyon"}, timeout=10)
    r.raise_for_status()
    let meteo = r.json()
    print(meteo["temperature"])
    for h in meteo["heures"] {
        print(str(h["heure"]) + " h : " + str(h["t"]))
    }
}
```

Pour ces modules, cette version ajoute aussi deux choses qui servent partout :
- les arguments nommés et les valeurs par défaut : `def f(x: int, n: int = 2)`, puis `f(n=3, x=5)` ;
- `bool(x)`.

## Les arguments nommés et les valeurs par défaut

```
def salue(nom: string, poli: bool = false, fin: string = "!") -> string {
    ...
}

print(salue("Ada"))
print(salue("Léo", fin="."))
print(salue(fin="?", nom="Zoé"))

let r = Rectangle(hauteur=3.0, largeur=1.5)      // les champs, par leur nom
print(r.agrandi(marge=0.5).largeur)              // les méthodes aussi
```

- Cela marche comme en Python pour les fonctions du programme, celles des modules, les méthodes et les constructeurs (avec les noms des champs).
- Les messages d'erreur sont ceux de Python :
  - `got an unexpected keyword argument 'x'` ;
  - `got multiple values for argument 'x'` ;
  - `missing required argument 'x'` ;
  - un argument sans nom placé après un argument nommé est refusé.
- Un paramètre sans valeur par défaut ne peut pas suivre un paramètre qui en a une.
- **Une différence avec Python.** La valeur par défaut est recalculée à chaque appel. En Python, une liste par défaut `def f(xs=[])` est partagée entre les appels, ce qui est un piège classique. En Clair, ce piège n'existe pas.

## Le module json

```
import json

let d = json.loads("{\"nom\": \"Ada\", \"notes\": [12, 15.5], \"ville\": null}")
print(d)                      // {'nom': 'Ada', 'notes': [12, 15.5], 'ville': None}
print(d["notes"][1])          // 15.5
d["pays"] = "France"
d["notes"].append(18)
print(json.dumps(d))          // {"nom": "Ada", "notes": [12, 15.5, 18], "ville": null, "pays": "France"}
print(json.dumps(d, indent=2, sort_keys=true))
print(json.dumps({"liste": [1, 2], "texte": "été"}, ensure_ascii=false))
```

- `json.loads(texte)` lit un texte json. Une erreur arrête le programme avec le message de Python et la ligne du programme. Par exemple : `JSONDecodeError: Expecting ':' delimiter: line 2 column 6 (char 14) (line 6)`.
- `json.dumps(valeur, indent=..., ensure_ascii=..., sort_keys=...)` écrit exactement le texte de Python. Les nombres à virgule sont écrits comme Python les écrit (`0.1`, `1e+16`, `1.5e-05`), et les caractères non ASCII deviennent `é`, sauf avec `ensure_ascii=false`.
- `json.dumps` accepte aussi les valeurs de Clair :
  - les nombres, les textes et les booléens ;
  - les listes, les dictionnaires et les tuples de ces valeurs (`json.dumps(xs)`, `json.dumps({"a": xs})`).
- Pour lire ou écrire un fichier, on utilise `json.loads(read_text("donnees.json"))` et `write_file("donnees.json", json.dumps(d, indent=2))`.

## Une valeur json

Le type `json` désigne une valeur venue d'un texte json : `None`, un booléen, un nombre entier ou à virgule, un texte, une liste ou un dictionnaire. On s'en sert comme d'une valeur de Python :

| écrit | donne |
|---|---|
| `d["cle"]`, `xs[0]`, `xs[-1]` | l'élément, ou l'arrêt du programme avec `KeyError: 'cle'` ou `IndexError`, à la bonne ligne |
| `d["a"]["b"] = 1`, `xs[0] = 2`, `xs.append(3)` | change la valeur |
| `d.get("cle", 0)`, `d.get("cle")` | la valeur, ou la valeur par défaut, ou `None` |
| `d.keys()`, `d.values()`, `d.items()` | les clés (une `list[string]`), les valeurs, les paires |
| `for x in v` | les éléments d'une liste, les clés d'un dictionnaire, les caractères d'un texte |
| `for k, v in d.items()` | les clés et leurs valeurs |
| `"cle" in d`, `x in xs`, `"mot" in texte` | `true` ou `false` |
| `len(v)` | le nombre d'éléments, ou de caractères pour un texte |
| `+ - * / %`, `==`, `<`... | comme Python : `d["age"] + 1`, `"a" * 3`, `xs + [1]` |
| `if v`, `not v`, `v and w` | la vérité de la valeur, comme Python (`0`, `""`, `[]`, `{}` et `None` sont faux) |
| `print(v)`, `str(v)` | comme Python : `{'nom': 'Ada', 'actif': True}` |
| `int(v)`, `float(v)`, `bool(v)` | comme Python : `int("42")`, `float("2.5")`, `int(3.9)` qui donne 3 |
| `d["nom"].upper()` | les méthodes d'un texte, quand la valeur est un texte |

- **Vers les types de Clair.** Une valeur json se range dans une variable typée. La conversion est vérifiée pendant l'exécution :

  ```
  let age: int = d["age"]
  let notes: list[float] = d["notes"]
  let codes: dict[string, string] = json.loads(texte)
  ```

  - Elle se fait vers `int`, `float`, `bool`, `string`, une liste de ces types, ou un `dict[string, ...]` de ces types.
  - Si la valeur n'a pas le bon type, le programme s'arrête à sa ligne. Par exemple : `the json value is a str, not an int (int(x) converts it)`.
  - Dans l'autre sens, `let v: json = [1, "a", true]` ou `d["notes"] = xs` font une valeur json.
- **Comme en Python, les valeurs sont partagées.** Après `let e = d["adresse"]`, `e["cp"] = 1` change aussi `d`.
- **Les opérations suivent Python, pas Clair.**
  - `d["n"] / 2` donne toujours un nombre à virgule, alors que `7 / 2` entre deux `int` de Clair donne 3.
  - `-7 % 3` donne 2.
  - `"a" + d["n"]` arrête le programme comme en Python (`can only concatenate str (not "int") to str`) : on écrit `"a" + str(d["n"])`.
- **La mémoire.** Les valeurs json vivent dans l'arène du programme. Une boucle qui en fabrique sans les garder rend leur mémoire à chaque tour : 300 000 `json.loads` dans une boucle tiennent dans 13 Mo.

## Le module requests

```
import requests

let r = requests.post("https://api.exemple.org/notes", json={"nom": "Ada", "note": 18}, headers={"X-Cle": "abc"})
print(r.status_code)              // 201
print(r.headers["content-type"])  // la casse du nom ne compte pas
let reponse = r.json()
```

- **Les fonctions.** `requests.get`, `post`, `put`, `patch`, `delete`, `head`, et `requests.request("METHODE", url, ...)`.
- **Leurs arguments nommés, comme Python :**
  - `params={"q": "clair web", "page": 2}` s'ajoute à l'adresse (`?q=clair+web&page=2`) ;
  - `data="texte"` envoie un texte, et `data={"nom": "Ada"}` un formulaire ;
  - `json={...}` envoie du json, avec `Content-Type: application/json` ;
  - `headers={"Nom": "valeur"}` ;
  - `timeout=10`, en secondes (sans `timeout`, aucune limite, comme Python) ;
  - `auth=("utilisateur", "mot de passe")` ;
  - `allow_redirects=false`.
- **La réponse** donne :
  - `r.status_code`, `r.reason`, `r.ok`, `r.text` et `r.url` (l'adresse finale, après les redirections) ;
  - `r.headers`, dont la casse des noms ne compte pas ;
  - `r.json()` ;
  - `r.raise_for_status()`.
- **Les erreurs** arrêtent le programme, à la ligne de l'appel, avec le nom de l'exception de Python :
  - `requests ConnectionError: Could not resolve host: ...` ;
  - `requests Timeout: ...` ;
  - `requests HTTPError: 404 Client Error: Not Found for url: ...` (après `raise_for_status()`) ;
  - `requests MissingSchema: Invalid URL 'exemple.org': No scheme supplied. Perhaps you meant https://exemple.org?`
- **libcurl.**
  - Le module passe par libcurl, chargée quand le programme fait sa première requête. Un programme qui n'en fait pas n'en a pas besoin.
  - Sous Termux, elle est toujours là, car `pkg` s'en sert. Ailleurs, elle fait partie des paquets habituels.
  - Sans elle, le programme le dit : `requests needs libcurl ...: on Termux, pkg install libcurl`.
  - HTTPS est géré par libcurl et ses certificats.
- **Les réponses compressées** (gzip) sont décompressées, comme avec Python.
- **La classe de la réponse s'appelle `HttpResponse`.** En Python, c'est `requests.Response`. Le nom change parce que le module `web` de Clair a déjà une classe `Response`, et qu'un serveur web peut appeler une API. On écrit rarement ce nom : `let r = requests.get(...)` suffit.

## bool(x)

`bool(x)` donne la vérité de `x`, comme Python : `bool(0)` vaut `false`, `bool("")` vaut `false` et `bool(d["liste"])` vaut `false` si la liste est vide. Avant, `bool` n'était qu'un nom de type.

## Ce qui n'est pas encore là

- **`None` dans le programme.** On le reçoit (`d.get("cle")`, `null` dans le texte) et on l'écrit (`json.loads("null")`). En revanche, `v is None` ne s'écrit pas encore : on utilise `not v` ou `str(v) == "None"`. `None` arrive avec la V0.80.
- **Attraper une erreur.** `try`/`except` arrive avec la V0.80. Jusque-là, une erreur arrête le programme à sa ligne.
- **Les valeurs json dans les listes de Clair.** `list[json]` et `dict[string, json]` ne s'écrivent pas encore : une valeur json qui est une liste fait l'affaire (`let xs: json = []`, puis `xs.append(...)`).
- **Les tranches.** `xs[1:3]` ne marche pas sur une valeur json.
- **Les très grands entiers.** Un calcul json qui dépasse 64 bits arrête le programme, alors que Python continue. Un tel entier écrit dans le texte est lu comme un nombre à virgule.
- **Les paires de `d.items()`.** Ce sont des listes `[k, v]`. En Python ce sont des tuples, ce qui ne change quelque chose que si on les affiche.
- **Ce que requests n'a pas encore :**
  - `r.content` (les octets) ;
  - l'envoi de fichiers (`files=`) ;
  - les sessions (`requests.Session()`) et les cookies gardés d'une requête à l'autre ;
  - `timeout=(connexion, lecture)`.

  `r.text` est la réponse telle qu'elle est arrivée, lue en UTF-8.

## Comment c'est fait

- **`src/parser.c`** : `def f(x: int = 2)`, et `bool(x)`.
- **`src/semantic.c`** :
  - Un appel reçoit ses arguments à leur place. Une valeur par défaut est recopiée dans l'appel, avec la ligne de l'appel : `json.loads` et `requests.get` donnent ainsi la ligne du programme dans leurs erreurs.
  - Le type `json` : `d[k]` devient `@js_get`, `d[k] = x` devient `@js_set`, `a + b` devient `@js_bin+`...
  - Une valeur de Clair attendue en json devient `@js_of`. Une valeur json attendue dans un type de Clair devient `@js_to`, vérifiée pendant l'exécution.
- **`src/clair_json_rt.c`** : les valeurs json dans l'arène, `json.loads` avec les messages de Python, `json.dumps`, et l'écriture des nombres et des textes comme Python.
- **`src/codegen_c.c`** : les fonctions `clair_js_of_<n>` et `clair_js_to_<n>`, écrites une fois par type de liste, de dictionnaire ou de tuple.
- **`src/clair_json.cl` et `src/clair_requests.cl`** : les deux modules, écrits en Clair.
- **`src/clair_requests_rt.c`** : la partie C de requests. libcurl est chargée avec `dlopen` et seules ses quelques fonctions utiles sont déclarées.

## Tests

- **`arguments_nommes.cl`** : valeurs par défaut, arguments nommés, méthodes et constructeurs.
- **`json_valeurs.cl`** couvre :
  - la lecture, l'écriture, `indent` et `sort_keys` ;
  - les nombres et les textes écrits comme Python ;
  - les opérations, les conversions et les parcours ;
  - une classe avec un champ json ;
  - 2 000 objets faits dans une boucle, puis relus.
- Ces deux tests sont comparés à la sortie du même programme en Python. Ils sont aussi compilés avec AddressSanitizer et UndefinedBehaviorSanitizer : aucune erreur de mémoire. Valgrind, dans mon bac à sable, ne voit aucune fuite.
- **`requests_client.cl`** interroge un serveur écrit avec le module `web` de Clair (`tests/requests/serveur.cl`). Sa sortie est comparée à celle du même programme en Python avec la vraie bibliothèque requests, et elle est identique, message de `raise_for_status()` compris. Sans libcurl, ce test est sauté.
- **Les erreurs à la bonne ligne** :
  - une clé qui manque ;
  - un texte qui n'est pas du json ;
  - une valeur du mauvais type ;
  - une connexion impossible ;
  - libcurl absente.
- **Quatre refus**, chacun avec son message : un argument manquant, une méthode inconnue, une clé à virgule, un objet de classe en json.
