#ifndef CLAIR_CONSOLE_H
#define CLAIR_CONSOLE_H

/* V0.83: `clair` alone opens the console (>>> let a = 6); `clair -c "code"` runs a few lines */
int clair_console(const char *argv0);
int clair_executer_code(const char *argv0, const char *code);
/* V0.84: clair jeu.py: translated into jeu.cl (py2clair), then compiled (-o) or run */
int clair_depuis_python(const char *argv0, int argc, char **argv, int index_py, int avec_sortie);

#endif
