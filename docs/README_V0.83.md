# Clair V0.83

## La console : `clair` tout seul, comme `python`

```
$ clair
Clair (console) : :aide pour l'aide, :quitter ou Ctrl+D pour sortir
>>> let a = 6
>>> a * 7
42
>>> let nom = "Clair"
>>> f"{nom} {a}"
'Clair 6'
>>> def carre(x: int) -> int {
...     return x * x
... }
>>> carre(a)
36
```

- Une expression seule est affichée avec `repr()`, comme Python : `'Clair'`, `5.0`, `True`, `[1, 2, 3]`.
- Un bloc qui n'est pas fermé (`{`, `(`, `[`) continue sur les lignes suivantes (`...`) jusqu'à sa fin.
- `def`, `Class` et `import` vont au-dessus du programme ; un nouveau `def` du même nom remplace l'ancien.
- `let a = 10` quand `a` existe déjà : c'est `a = 10`.
- Une ligne fausse n'est pas gardée, avec l'erreur du compilateur et la ligne tapée :
  `semantic error: undefined variable 'x'`, `Clair runtime error: list index 1 out of bounds for length 1 (ligne 2)`.
- Les flèches déplacent dans la ligne et reprennent les lignes d'avant (gardées dans `~/.clair_historique`).
- `Ctrl+C` arrête un programme qui tourne (une boucle sans fin) ou efface la ligne ; `Ctrl+D` sort.

Les commandes :

```
:aide            l'aide
:montrer         le programme de la session
:sauver nom.cl   l'enregistrer (les expressions seulement affichées n'y sont pas)
:annuler         oublier la dernière entrée
:vider           tout oublier
:quitter         sortir (aussi exit, quit(), Ctrl+D)
```

Une fonction ne voit pas les variables de la console (Clair n'a pas de variables globales) : donne-les-lui
en paramètres.

### Comment ça marche

Clair est compilé : la console garde ce qui a été tapé dans un programme (les `def`, `Class` et `import`
au-dessus, le reste dans `main`), le recompile à chaque entrée (avec `clang -O0`, bien plus rapide) et le
relance. Ce que les lignes d'avant affichent n'est pas montré une deuxième fois. Pour que ça redonne les
mêmes valeurs :

- `random()`, `randint()`... ont une graine fixe pour toute la session (`CLAIR_GRAINE`) ;
- ce que `input()` et `input_int()` ont reçu leur est redonné, sans redemander ;
- un bloc qui ne fait qu'écrire des fichiers (`write_file`, `os.remove`, `web.save`..., sans `let`) n'est pas
  relancé.

Les fichiers de la session vont dans `$TMPDIR/clair_console_<pid>` et sont effacés à la sortie.

## `clair -c "..."`

Lance quelques lignes sans la console :

```
$ clair -c 'print(6 * 7)'
42
```

## Pour taper `clair` au lieu de `~/clair/build/clair`

Dans Termux :

```
ln -sf ~/clair/build/clair $PREFIX/bin/clair
```

## Autres changements

- La console trouve `clair` par son nom (`argv[0]`, puis le `PATH`) : avec le Termux du Play Store,
  `/proc/self/exe` est le `linker64` du système, pas `clair`.
- `input()` et `input_int()` disent à la console quand ils attendent une ligne (seulement avec la variable
  `CLAIR_CONSOLE`) ; `clair x.cl --console` compile avec `-O0` et écrit la sortie ligne par ligne.
