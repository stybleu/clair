# Essai Clair V0.96 — Calculs indépendants avec Web Workers

L’option expérimentale `--workers` ajoute une fonction `equipe` au module JavaScript généré. La page choisit le nombre de workers et fournit des tâches indépendantes. Les boucles Clair ordinaires gardent leur fonctionnement habituel.

```sh
clear
./build/clair tests/module/calculs.cl --module --workers -o calculs.js
```

Dans une page qui charge `calculs.js`, on peut répartir des séries de calculs de pression entre deux workers.

```js
async function pressions(lots) {
  const groupe = await calculs.equipe(2, function preparer(m) {
    return (altitudes, transferts) => {
      const valeurs = Float64Array.from(altitudes, h => m.pression(h))
      transferts.push(valeurs.buffer)
      return valeurs
    }
  })
  try {
    return await Promise.all(lots.map(lot => groupe.calculer(lot)))
  } finally {
    groupe.fermer()
  }
}
```

## Fonctionnement

- `await calculs.equipe(nombre, preparer, donnees)` crée de 1 à 32 workers. Le navigateur décide de leur répartition sur les cœurs. Garder la même équipe pour plusieurs lots amortit le coût de démarrage.
- Clair compile le module WebAssembly une fois pour les équipes. Chaque worker possède sa mémoire et reçoit sa propre copie de `donnees`. Les adresses de pointeurs restent locales à chaque instance.
- `preparer(m, donnees)` initialise un worker et renvoie la fonction à appeler pour chaque tâche. Elle peut réserver les zones réutilisables avec `m.zone`. L’initialisation et le calcul peuvent être asynchrones.
- Le texte de `preparer` est copié dans le script du worker. Utiliser une fonction autonome écrite par le développeur, sans référence aux variables de la page ou au DOM. La politique de sécurité de la page doit autoriser les workers `blob:`.
- `groupe.calculer(entree)` renvoie une promesse. Chaque worker libre prend la prochaine tâche en attente. L’entrée doit rester inchangée jusqu’à son envoi. `Promise.all` conserve l’ordre des entrées.
- Le second argument de la fonction de calcul est la liste facultative des objets transférables à rendre à la page. Pour un tableau dans la mémoire de Clair, copier les valeurs nécessaires avec `zone.vue().slice()` avant de transférer le tampon de la copie.
- Une exception dans le worker ferme le groupe et rejette les tâches restantes. `groupe.fermer()` permet également d’interrompre les calculs. Le démarrage est limité à 30 secondes. Si les workers sont indisponibles, la page peut continuer avec `await calculs.ouvre()`.

## Adapter le nombre de workers

On peut commencer avec un seul worker. Si des tâches s’accumulent, `await groupe.ajouter(donnees)` en prépare un autre avec la même fonction et renvoie la nouvelle taille. Les calculs en cours continuent. Si la préparation échoue, les workers déjà disponibles restent utilisables. Il faut donner au nouveau worker les mêmes données initiales quand le calcul s’appuie sur une carte commune.

`groupe.limiter(n)` règle le nombre de tâches simultanées entre 1 et `groupe.nombre`. Un worker supplémentaire reste en réserve jusqu’à ce que la page relève la limite. Quand la limite baisse, les tâches en cours se terminent normalement. Les workers sans travail attendent un message. Appeler `groupe.fermer()` pour libérer leur mémoire.

## Mesurer avant de choisir

Comparer les mêmes données et vérifier les résultats avec le calcul direct. Mesurer séparément la préparation de l’équipe, le temps des lots et les pauses d’affichage. Chaque worker supplémentaire augmente la mémoire consommée. Sur mobile, répéter les mesures après quelques minutes pour tenir compte de la chauffe.
