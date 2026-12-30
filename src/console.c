/*
 * V0.83: the console of Clair, as Python's.
 *
 *     $ clair
 *     >>> let a = 6
 *     >>> a * 7
 *     42
 *
 * Clair is compiled: the console keeps what was typed in a program (the imports, def and Class on top,
 * the rest in main), compiles it again at each entry and runs it.  What the lines typed before print
 * again is not shown: a line ESC [clair:console] (kept for this run only) comes before the new lines,
 * and only what follows it is shown.  The same run gives the same values: random() has a seed of its own
 * for the whole session (CLAIR_GRAINE), what input() was given is given again, and a block that only
 * writes files (no let) is not run again.  An expression alone is shown with repr(), as Python does.
 *
 * clair -c "print(6 * 7)" runs a few lines (separated by new lines) without the console.
 * The program is compiled by this same clair (in another process), with --console: clang -O0, and
 * stdout written line by line, so that what is printed and the errors keep their order.
 */
#define _GNU_SOURCE
#include "console.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define MARQUE "\x1b[clair:console]"

/* ---- a growing text ---- */

typedef struct { char *p; size_t n, cap; } Texte;

static void tx_add(Texte *t, const char *s, size_t n) {
    if (t->n + n + 1 > t->cap) {
        size_t cap = t->cap ? t->cap * 2 : 256;
        while (cap < t->n + n + 1) cap *= 2;
        char *q = realloc(t->p, cap);
        if (!q) { fputs("clair: out of memory\n", stderr); exit(1); }
        t->p = q;
        t->cap = cap;
    }
    memcpy(t->p + t->n, s, n);
    t->n += n;
    t->p[t->n] = '\0';
}
static void tx_puts(Texte *t, const char *s) { tx_add(t, s, strlen(s)); }
static void tx_printf(Texte *t, const char *fmt, ...) {
    char b[1024];
    va_list a;
    va_start(a, fmt);
    int k = vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    if (k > 0) tx_add(t, b, (size_t)k < sizeof(b) ? (size_t)k : sizeof(b) - 1);
}
static char *dup_n(const char *s, size_t n) {
    char *d = malloc(n + 1);
    if (!d) { fputs("clair: out of memory\n", stderr); exit(1); }
    memcpy(d, s, n);
    d[n] = '\0';
    return d;
}
static char *dup_s(const char *s) { return dup_n(s, strlen(s)); }

/* ---- the session ---- */

typedef struct {
    char *texte;        /* as it goes into the program */
    char *nom;          /* def / Class: its name (a new one with the same name takes its place) */
    char *entrees;      /* what input() was given while it ran (lines) */
    int haut;           /* import, def, Class, @..., test: above main */
    int effets;         /* only writes files (no let): not run again */
    char *montre;       /* an expression shown with repr(): itself (:sauver keeps it only when it calls something) */
} Bloc;

static struct {
    Bloc *b;
    size_t n, cap;
    char clair[4096];   /* this clair, to compile */
    char dossier[4096]; /* the files of the session */
    long long graine;
    int tty;            /* the console talks to a person (prompts, line editing) */
} S;

static void ajouter_bloc(Bloc b) {
    if (S.n == S.cap) {
        S.cap = S.cap ? S.cap * 2 : 32;
        Bloc *q = realloc(S.b, S.cap * sizeof(Bloc));
        if (!q) { fputs("clair: out of memory\n", stderr); exit(1); }
        S.b = q;
    }
    S.b[S.n++] = b;
}

static void liberer_bloc(Bloc *b) {
    free(b->montre);
    free(b->texte);
    free(b->nom);
    free(b->entrees);
}

/* the first word of a text, after its spaces */
static int commence_par(const char *s, const char *mot) {
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(mot);
    return strncmp(s, mot, n) == 0 && (s[n] == '\0' || !(isalnum((unsigned char)s[n]) || s[n] == '_'));
}

/* the name after def or Class */
static char *nom_defini(const char *s) {
    while (*s == ' ' || *s == '\t') s++;
    while (*s == '@') {                              /* a decorator, on the line before */
        const char *nl = strchr(s, '\n');
        if (!nl) return NULL;
        s = nl + 1;
        while (*s == ' ' || *s == '\t') s++;
    }
    if (commence_par(s, "def")) s += 3;
    else if (commence_par(s, "Class")) s += 5;
    else return NULL;
    while (*s == ' ') s++;
    const char *d = s;
    while (isalnum((unsigned char)*s) || *s == '_') s++;
    return s > d ? dup_n(d, (size_t)(s - d)) : NULL;
}

/* the variable after let (NULL: not a let) ; *apres: just after the name */
static char *nom_let(const char *s, const char **apres) {
    while (*s == ' ' || *s == '\t') s++;
    if (!commence_par(s, "let")) return NULL;
    s += 3;
    while (*s == ' ') s++;
    const char *d = s;
    while (isalnum((unsigned char)*s) || *s == '_') s++;
    if (s == d) return NULL;
    if (apres) *apres = s;
    return dup_n(d, (size_t)(s - d));
}

static int deja_declaree(const char *nom) {
    for (size_t i = 0; i < S.n; i++) {
        if (S.b[i].haut) continue;
        for (const char *l = S.b[i].texte; l && *l;) {
            char *v = nom_let(l, NULL);
            int meme = v && strcmp(v, nom) == 0;
            free(v);
            if (meme) return 1;
            const char *nl = strchr(l, '\n');
            l = nl ? nl + 1 : NULL;
        }
    }
    return 0;
}

/* where the text is outside "..." '...' and comments: *ouvert counts ( [ { not closed; 0: a ; or = at top level */
static void parcourir(const char *s, int *ouvert, int *egal) {
    int prof = 0, eg = 0;
    char q = 0;
    for (const char *p = s; *p; p++) {
        if (q) {
            if (*p == '\\' && p[1]) { p++; continue; }
            if (*p == q) q = 0;
            continue;
        }
        if (*p == '"' || *p == '\'') { q = *p; continue; }
        if (p[0] == '/' && p[1] == '/') { while (*p && *p != '\n') p++; if (!*p) break; continue; }
        if (*p == '(' || *p == '[' || *p == '{') prof++;
        else if (*p == ')' || *p == ']' || *p == '}') prof--;
        else if (*p == '=' && prof == 0) {
            char a = p > s ? p[-1] : 0, b = p[1];
            if (b == '=') { p++; continue; }                 /* == */
            if (a == '=' || a == '!' || a == '<' || a == '>') continue;   /* !=, <=, >= */
            eg = 1;                                          /* =, +=, -=... */
        }
    }
    if (ouvert) *ouvert = prof;
    if (egal) *egal = eg;
}

/* an expression alone, shown with repr() as Python shows it */
static int est_expression(const char *s) {
    while (*s == ' ' || *s == '\t') s++;
    if (!*s || strchr(s, '\n')) return 0;
    static const char *const mots[] = { "let", "if", "elif", "else", "for", "while", "return", "break", "continue",
                                        "def", "Class", "import", "try", "except", "finally", "raise", "pass", "test",
                                        "print", "assert", "assert_equal", "del", NULL };
    for (int i = 0; mots[i]; i++) if (commence_par(s, mots[i])) return 0;
    int egal = 0;
    parcourir(s, NULL, &egal);
    return !egal;
}

/* ---- writing and running the program ---- */

static void ecrire_programme(Texte *t, const char *nouveau, int nouveau_haut, int marque, int pour_sauver) {
    for (size_t i = 0; i < S.n; i++) if (S.b[i].haut) { tx_puts(t, S.b[i].texte); tx_puts(t, "\n\n"); }
    if (nouveau && nouveau_haut) { tx_puts(t, nouveau); tx_puts(t, "\n\n"); }
    tx_puts(t, "def main() -> int {\n");
    for (size_t i = 0; i < S.n; i++) {
        if (S.b[i].haut || (S.b[i].effets && !pour_sauver)) continue;
        const char *texte = S.b[i].texte;
        if (pour_sauver && S.b[i].montre) {                 /* a = 7 * 6 was only shown: not in the program */
            if (!strchr(S.b[i].montre, '(')) continue;
            texte = S.b[i].montre;
        }
        for (const char *l = texte; *l;) {
            const char *nl = strchr(l, '\n');
            size_t k = nl ? (size_t)(nl - l) : strlen(l);
            tx_puts(t, "    ");
            tx_add(t, l, k);
            tx_puts(t, "\n");
            l += k + (nl ? 1 : 0);
        }
    }
    if (marque) tx_puts(t, "    print(\"\\x1b[clair:console]\")\n");
    if (nouveau && !nouveau_haut) {
        for (const char *l = nouveau; *l;) {
            const char *nl = strchr(l, '\n');
            size_t k = nl ? (size_t)(nl - l) : strlen(l);
            tx_puts(t, "    ");
            tx_add(t, l, k);
            tx_puts(t, "\n");
            l += k + (nl ? 1 : 0);
        }
    }
    tx_puts(t, "    return 0\n}\n");
}

static int ecrire_fichier(const char *chemin, const char *texte) {
    FILE *f = fopen(chemin, "w");
    if (!f) return 0;
    fputs(texte, f);
    return fclose(f) == 0;
}

/* the first lines of the errors of the compiler, without its excerpts of code and line numbers */
static void montrer_erreurs(const char *texte, int premiere_ligne, int lignes) {
    int montrees = 0;
    for (const char *l = texte; *l && montrees < 4;) {
        const char *nl = strchr(l, '\n');
        size_t k = nl ? (size_t)(nl - l) : strlen(l);
        char ligne[1024];
        snprintf(ligne, sizeof(ligne), "%.*s", (int)(k < 1000 ? k : 1000), l);
        l += k + (nl ? 1 : 0);
        const char *p = ligne;
        while (*p == ' ') p++;
        int extrait = isdigit((unsigned char)*p) || *p == '|' || *p == '^';
        if (extrait || !*p || strstr(ligne, "clang failed") || strncmp(ligne, "note:", 5) == 0) continue;
        /* (line N) and at N:M: the line of what was typed */
        char *m = strstr(ligne, "(line ");
        if (m) {
            int n = atoi(m + 6);
            char *f = strchr(m, ')');
            if (f) {
                char reste[512];
                snprintf(reste, sizeof(reste), "%s", f + 1);
                if (n >= premiere_ligne && n < premiere_ligne + lignes && lignes > 1) sprintf(m, "(ligne %d)%s", n - premiere_ligne + 1, reste);
                else { if (m > ligne && m[-1] == ' ') m--; sprintf(m, "%s", reste); }
            }
        }
        m = strstr(ligne, " at ");
        if (m && isdigit((unsigned char)m[4])) {
            int n = atoi(m + 4);
            char *c = strchr(m + 4, ':');
            if (c && n >= premiere_ligne && n < premiere_ligne + lignes) {
                char reste[512];
                snprintf(reste, sizeof(reste), "%s", c);
                sprintf(m, " (ligne %d)%s", n - premiere_ligne + 1, strchr(reste, ' ') ? strchr(reste, ' ') : ":");
            }
        }
        if (montrees > 0 && strstr(ligne, "error")) break;      /* the first error: the next ones follow from it */
        fprintf(stderr, "%s\n", ligne);
        montrees++;
    }
}

/* the line of main where the new lines start */
static int ligne_du_nouveau(void) {
    Texte t = { 0 };
    ecrire_programme(&t, NULL, 0, 1, 0);
    int n = 1;
    for (size_t i = 0; i + 1 < t.n; i++) if (t.p[i] == '\n') n++;
    free(t.p);
    return n - 1;            /* the line of "return 0" is where the new lines go */
}

/* compiles; 1 when it worked, the errors in *erreurs */
static int compiler(const char *source, const char *sortie, int verifier, Texte *erreurs) {
    char chemin[4200], journal[4200];
    snprintf(chemin, sizeof(chemin), "%s/session.cl", S.dossier);
    snprintf(journal, sizeof(journal), "%s/erreurs.txt", S.dossier);
    if (!ecrire_fichier(chemin, source)) { tx_puts(erreurs, "clair: cannot write the session\n"); return 0; }
    pid_t p = fork();
    if (p == 0) {
        int f = open(journal, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (f >= 0) { dup2(f, 1); dup2(f, 2); close(f); }
        if (verifier) execl(S.clair, "clair", chemin, "--check", (char *)NULL);
        else execl(S.clair, "clair", chemin, "-o", sortie, "--console", (char *)NULL);
        _exit(127);
    }
    int st = 0;
    if (p < 0 || waitpid(p, &st, 0) < 0) return 0;
    FILE *f = fopen(journal, "r");
    if (f) {
        char b[4096];
        size_t k;
        while ((k = fread(b, 1, sizeof(b), f)) > 0) tx_add(erreurs, b, k);
        fclose(f);
    }
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

static volatile sig_atomic_t interrompu = 0;
static void sur_ctrl_c(int s) { (void)s; interrompu = 1; }

/* one line from the standard input of the console, byte by byte (nothing more is taken from it); 0 at its end */
static int lire_ligne_brute(Texte *t) {
    int lu = 0;
    for (;;) {
        char c;
        ssize_t k = read(0, &c, 1);
        if (k < 0 && errno == EINTR) { if (interrompu) return lu; continue; }
        if (k <= 0) return lu;
        lu = 1;
        tx_add(t, &c, 1);
        if (c == '\n') return 1;
    }
}

#define ENTREE "\x1b[clair:entree]"

/*
 * what the program writes, to the screen; in "Clair runtime error: ... (line N)", N is a line of the program of the
 * session: it becomes the line of what was typed (ligne 2), or goes away (premiere <= 0: a line typed before)
 */
static void montrer_sortie(const char *p, size_t n, int premiere, int lignes) {
    size_t fait = 0;
    for (size_t i = 0; i + 6 <= n; i++) {
        if (memcmp(p + i, "(line ", 6) != 0) continue;
        size_t debut = i;
        while (debut > 0 && p[debut - 1] != '\n') debut--;
        if (debut + 19 > n || memcmp(p + debut, "Clair runtime error", 19) != 0) continue;
        size_t j = i + 6;
        int ligne = 0;
        while (j < n && isdigit((unsigned char)p[j])) ligne = ligne * 10 + (p[j++] - '0');
        if (j >= n || p[j] != ')') continue;
        size_t avant = i > fait && p[i - 1] == ' ' ? i - 1 : i;
        fwrite(p + fait, 1, avant - fait, stdout);
        if (premiere > 0 && lignes > 1 && ligne >= premiere && ligne < premiere + lignes)
            printf(" (ligne %d)", ligne - premiere + 1);
        fait = j + 1;
        i = j;
    }
    fwrite(p + fait, 1, n - fait, stdout);
    fflush(stdout);
}

/*
 * runs the program; shows what comes after the line ESC [clair:console].  input() writes the line
 * ESC [clair:entree] when it waits (CLAIR_CONSOLE): the console gives it the next line the blocks before were
 * given, else a line typed now (kept in *nouvelles).  Its exit code (-1: stopped by Ctrl+C).
 */
static int executer(const char *programme, Texte *nouvelles, int premiere, int lignes) {
    int entree[2], sortie[2];
    if (pipe(entree) != 0 || pipe(sortie) != 0) return 1;
    struct sigaction ign, avant_int;
    memset(&ign, 0, sizeof(ign));
    ign.sa_handler = sur_ctrl_c;
    sigemptyset(&ign.sa_mask);
    interrompu = 0;
    sigaction(SIGINT, &ign, &avant_int);
    pid_t p = fork();
    if (p == 0) {
        signal(SIGINT, SIG_DFL);
        dup2(entree[0], 0);
        dup2(sortie[1], 1);
        dup2(sortie[1], 2);
        close(entree[0]); close(entree[1]); close(sortie[0]); close(sortie[1]);
        char g[32];
        snprintf(g, sizeof(g), "%lld", S.graine);
        setenv("CLAIR_GRAINE", g, 1);
        setenv("CLAIR_CONSOLE", "1", 1);
        execl(programme, "session", (char *)NULL);
        _exit(127);
    }
    close(entree[0]);
    close(sortie[1]);
    signal(SIGPIPE, SIG_IGN);
    /* what input() was given before, line by line */
    Texte rejouer = { 0 };
    for (size_t i = 0; i < S.n; i++)
        if (!S.b[i].haut && !S.b[i].effets && S.b[i].entrees) tx_puts(&rejouer, S.b[i].entrees);
    size_t deja = 0;
    Texte vu = { 0 }, cache = { 0 };
    int apres = 0, entree_ouverte = 1;
    char tampon[4096];
    for (;;) {
        struct pollfd fd = { sortie[0], POLLIN, 0 };
        int n = poll(&fd, 1, 200);
        if (interrompu) { kill(p, SIGINT); interrompu = 0; }
        if (n <= 0) continue;
        ssize_t k = read(sortie[0], tampon, sizeof(tampon));
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        tx_add(&vu, tampon, (size_t)k);
        /* the text up to a line ESC [clair:...] (or up to what could start one) goes out, or into the cache */
        size_t pris = 0;
        for (;;) {
            char *esc = memchr(vu.p + pris, '\x1b', vu.n - pris);
            size_t jusqua = esc ? (size_t)(esc - vu.p) : vu.n;
            /* V0.92: a line goes out whole: "Clair runtime error: ..." and its " (line N)" come in two writes,
               and the second one, read alone, kept its line number */
            if (!esc && apres) while (jusqua > pris && vu.p[jusqua - 1] != '\n') jusqua--;
            if (jusqua > pris) {
                if (apres) montrer_sortie(vu.p + pris, jusqua - pris, premiere, lignes);
                else tx_add(&cache, vu.p + pris, jusqua - pris);
                pris = jusqua;
            }
            if (!esc) break;
            size_t reste = vu.n - pris;
            int marque = reste >= strlen(MARQUE) + 1 && memcmp(esc, MARQUE "\n", strlen(MARQUE) + 1) == 0;
            int demande = reste >= strlen(ENTREE) + 1 && memcmp(esc, ENTREE "\n", strlen(ENTREE) + 1) == 0;
            if (!marque && !demande) {
                int debut = (reste < strlen(MARQUE) + 1 && memcmp(esc, MARQUE "\n", reste) == 0) ||
                            (reste < strlen(ENTREE) + 1 && memcmp(esc, ENTREE "\n", reste) == 0);
                if (debut) break;                                   /* the rest comes with the next read */
                if (apres) { fputc('\x1b', stdout); fflush(stdout); } else tx_add(&cache, "\x1b", 1);
                pris++;
                continue;
            }
            if (marque) {
                apres = 1;
                pris += strlen(MARQUE) + 1;
                continue;
            }
            pris += strlen(ENTREE) + 1;
            if (!entree_ouverte) continue;
            if (deja < rejouer.n) {                                 /* a line given before */
                char *nl = memchr(rejouer.p + deja, '\n', rejouer.n - deja);
                size_t fin = nl ? (size_t)(nl - rejouer.p) + 1 : rejouer.n;
                if (write(entree[1], rejouer.p + deja, fin - deja) < 0) { close(entree[1]); entree_ouverte = 0; }
                deja = fin;
            } else {                                                /* a line typed now */
                Texte ligne = { 0 };
                if (!lire_ligne_brute(&ligne) || interrompu) {
                    close(entree[1]);
                    entree_ouverte = 0;
                } else {
                    if (!S.tty) { fwrite(ligne.p, 1, ligne.n, stdout); fflush(stdout); }   /* as typed */
                    tx_add(nouvelles, ligne.p, ligne.n);
                    if (write(entree[1], ligne.p, ligne.n) < 0) { close(entree[1]); entree_ouverte = 0; }
                }
                free(ligne.p);
            }
        }
        memmove(vu.p, vu.p + pris, vu.n - pris);
        vu.n -= pris;
        vu.p[vu.n] = '\0';
    }
    if (vu.n) {                                                /* the end, without a newline */
        if (apres) montrer_sortie(vu.p, vu.n, premiere, lignes);
        else tx_add(&cache, vu.p, vu.n);
    }
    if (entree_ouverte) close(entree[1]);
    close(sortie[0]);
    int st = 0;
    while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
    sigaction(SIGINT, &avant_int, NULL);
    if (!apres && cache.n) {                                   /* stopped before the new lines: say why */
        const char *e = strstr(cache.p, "Clair runtime error");
        if (e) montrer_sortie(e, strlen(e), 0, 0);
    }
    free(vu.p);
    free(cache.p);
    free(rejouer.p);
    if (WIFSIGNALED(st)) return WTERMSIG(st) == SIGINT ? -1 : 128 + WTERMSIG(st);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

/* ---- one entry ---- */

static int ecrit_seulement(const char *s) {
    static const char *const fonctions[] = { "write_file(", "write_text(", "append_file(", "os.remove(", "os.rename(",
                                             "os.mkdir(", "os.rmdir(", "os.copy(", "os.move(", "web.save(", NULL };
    if (strstr(s, "let ")) return 0;
    for (int i = 0; fonctions[i]; i++) if (strstr(s, fonctions[i])) return 1;
    return 0;
}

static void entree(const char *saisie) {
    char *texte = dup_s(saisie);
    size_t n = strlen(texte);
    while (n > 0 && (texte[n - 1] == '\n' || texte[n - 1] == ' ' || texte[n - 1] == '\r')) texte[--n] = '\0';
    const char *debut = texte;
    while (*debut == ' ' || *debut == '\t') debut++;
    if (!*debut || strncmp(debut, "//", 2) == 0) { free(texte); return; }
    int haut = commence_par(debut, "import") || commence_par(debut, "def") || commence_par(debut, "Class") ||
               *debut == '@' || commence_par(debut, "test");
    Texte erreurs = { 0 }, programme = { 0 };
    char binaire[4200];
    snprintf(binaire, sizeof(binaire), "%s/session", S.dossier);
    if (haut) {
        char *nom = nom_defini(debut);
        /* a def or a Class of the same name: the new one takes the place of the old one */
        ssize_t ancien = -1;
        for (size_t i = 0; nom && i < S.n; i++) if (S.b[i].haut && S.b[i].nom && strcmp(S.b[i].nom, nom) == 0) ancien = (ssize_t)i;
        if (commence_par(debut, "import")) {
            for (size_t i = 0; i < S.n; i++) if (S.b[i].haut && strcmp(S.b[i].texte, debut) == 0) { free(texte); free(nom); return; }
        }
        char *garde = NULL;
        if (ancien >= 0) { garde = S.b[ancien].texte; S.b[ancien].texte = dup_s("// (remplace)"); }
        ecrire_programme(&programme, debut, 1, 0, 0);
        int ok = compiler(programme.p, binaire, 1, &erreurs);
        if (ancien >= 0) { free(S.b[ancien].texte); S.b[ancien].texte = garde; }
        if (!ok) {
            montrer_erreurs(erreurs.p ? erreurs.p : "", 0, 0);
            free(nom);
        } else if (ancien >= 0) {
            free(S.b[ancien].texte);
            S.b[ancien].texte = dup_s(debut);
            free(nom);
        } else {
            ajouter_bloc((Bloc){ dup_s(debut), nom, NULL, 1, 0, NULL });
        }
        free(erreurs.p);
        free(programme.p);
        free(texte);
        return;
    }
    /* let a = 7 when a is there already: a = 7 */
    char *corps = NULL;
    const char *apres = NULL;
    char *v = nom_let(debut, &apres);
    if (v && deja_declaree(v)) {
        while (*apres == ' ') apres++;
        if (*apres == ':') { while (*apres && *apres != '=') apres++; }
        Texte t = { 0 };
        tx_puts(&t, v);
        tx_puts(&t, " ");
        tx_puts(&t, apres);
        corps = t.p;
    } else {
        corps = dup_s(debut);
    }
    free(v);
    /* an expression alone: repr(), as Python shows it; else (no value, an object) the line itself */
    char *essais[2] = { NULL, NULL };
    if (est_expression(corps)) {
        Texte e = { 0 };
        tx_printf(&e, "print(repr(%s))", corps);
        essais[0] = e.p;
    }
    essais[essais[0] ? 1 : 0] = dup_s(corps);
    int premiere = ligne_du_nouveau(), lignes = 1;
    for (const char *p = corps; *p; p++) lignes += *p == '\n';
    int compile = 0;
    char *retenu = NULL;
    Texte premieres = { 0 };          /* the errors of the first try (the expression, when it is one) */
    for (int i = 0; i < 2 && essais[i] && !compile; i++) {
        free(programme.p);
        programme = (Texte){ 0 };
        free(erreurs.p);
        erreurs = (Texte){ 0 };
        ecrire_programme(&programme, essais[i], 0, 1, 0);
        compile = compiler(programme.p, binaire, 0, &erreurs);
        if (compile) retenu = essais[i];
        else if (i == 0) { premieres = erreurs; erreurs = (Texte){ 0 }; }
    }
    if (!compile) {
        montrer_erreurs(premieres.p ? premieres.p : erreurs.p ? erreurs.p : "", premiere, lignes);
    } else {
        Texte nouvelles = { 0 };
        int code = executer(binaire, &nouvelles, premiere, lignes);
        if (code == 0) {
            ajouter_bloc((Bloc){ dup_s(retenu), NULL, nouvelles.p ? nouvelles.p : dup_s(""), 0, ecrit_seulement(retenu),
                                 retenu == essais[0] && essais[1] ? dup_s(corps) : NULL });
            nouvelles.p = NULL;
        } else if (code == -1) {
            fprintf(stderr, "\n(interrompu : ces lignes ne sont pas gardées)\n");
        }
        free(nouvelles.p);
    }
    free(premieres.p);
    free(essais[0]);
    free(essais[1]);
    free(corps);
    free(erreurs.p);
    free(programme.p);
    free(texte);
}

/* ---- reading the lines: an editor of one line (arrows, history), or plain lines ---- */

static struct termios avant;
static int brut = 0;
static Texte historique[500];
static int nb_hist = 0;

static void mode_brut(int oui) {
    if (oui && !brut) {
        struct termios t;
        if (tcgetattr(0, &avant) != 0) return;
        t = avant;
        t.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG | IEXTEN);
        t.c_iflag &= ~(tcflag_t)(IXON | ICRNL);
        t.c_cc[VMIN] = 1;
        t.c_cc[VTIME] = 0;
        if (tcsetattr(0, TCSAFLUSH, &t) == 0) brut = 1;
    } else if (!oui && brut) {
        tcsetattr(0, TCSAFLUSH, &avant);
        brut = 0;
    }
}

static int largeur_terminal(void) {
    struct winsize w;
    if (ioctl(1, TIOCGWINSZ, &w) == 0 && w.ws_col > 0) return w.ws_col;
    return 80;
}

static size_t colonnes(const char *s, size_t n) {
    size_t c = 0;
    for (size_t i = 0; i < n; i++) if (((unsigned char)s[i] & 0xC0) != 0x80) c++;
    return c;
}

/* redraws the prompt and the line, the cursor at pos; *rangee: the row of the cursor (from the prompt) */
static void redessiner(const char *invite, const Texte *l, size_t pos, int *rangee) {
    int w = largeur_terminal();
    size_t pc = colonnes(invite, strlen(invite));
    Texte o = { 0 };
    if (*rangee > 0) tx_printf(&o, "\x1b[%dA", *rangee);
    tx_puts(&o, "\r\x1b[J");
    tx_puts(&o, invite);
    tx_add(&o, l->p ? l->p : "", l->n);
    size_t total = pc + colonnes(l->p ? l->p : "", l->n), cur = pc + colonnes(l->p ? l->p : "", pos);
    if (total > 0 && total % (size_t)w == 0) tx_puts(&o, "\n");      /* the terminal waits at the end of a row */
    int fin = (int)(total / (size_t)w), ici = (int)(cur / (size_t)w);
    if (fin > ici) tx_printf(&o, "\x1b[%dA", fin - ici);
    tx_printf(&o, "\r");
    if (cur % (size_t)w) tx_printf(&o, "\x1b[%dC", (int)(cur % (size_t)w));
    *rangee = ici;
    if (write(1, o.p, o.n) < 0) { /* the terminal went away */ }
    free(o.p);
}

/* one line; NULL at the end (Ctrl+D on an empty line); "" after Ctrl+C */
static char *lire_ligne(const char *invite) {
    if (!S.tty) {
        Texte t = { 0 };
        if (!lire_ligne_brute(&t)) { free(t.p); return NULL; }
        if (t.n && t.p[t.n - 1] == '\n') t.p[--t.n] = '\0';
        return t.p;
    }
    mode_brut(1);
    Texte l = { 0 };
    tx_puts(&l, "");
    size_t pos = 0;
    int rangee = 0, h = nb_hist;
    char *garde = NULL;
    redessiner(invite, &l, pos, &rangee);
    for (;;) {
        unsigned char c;
        if (read(0, &c, 1) != 1) { mode_brut(0); free(l.p); free(garde); return NULL; }
        if (c == '\r' || c == '\n') break;
        if (c == 4 && l.n == 0) { mode_brut(0); if (write(1, "\r\n", 2) < 0) {} free(l.p); free(garde); return NULL; }
        if (c == 3) {                                         /* Ctrl+C: the line is dropped */
            if (write(1, "^C\r\n", 4) < 0) {}
            mode_brut(0);
            free(l.p);
            free(garde);
            return dup_s("");
        }
        if (c == 127 || c == 8) {                             /* one character back */
            if (pos > 0) {
                size_t d = pos - 1;
                while (d > 0 && ((unsigned char)l.p[d] & 0xC0) == 0x80) d--;
                memmove(l.p + d, l.p + pos, l.n - pos + 1);
                l.n -= pos - d;
                pos = d;
            }
        } else if (c == 1) pos = 0;                           /* Ctrl+A */
        else if (c == 5) pos = l.n;                           /* Ctrl+E */
        else if (c == 21) { memmove(l.p, l.p + pos, l.n - pos + 1); l.n -= pos; pos = 0; }   /* Ctrl+U */
        else if (c == 9) { tx_add(&l, "    ", 0); Texte t = { 0 }; tx_add(&t, l.p, pos); tx_puts(&t, "    "); tx_puts(&t, l.p + pos); free(l.p); l = t; pos += 4; }
        else if (c == 27) {                                   /* ESC [ A, B, C, D, H, F, 3~ */
            unsigned char a, b;
            if (read(0, &a, 1) != 1 || read(0, &b, 1) != 1) continue;
            if (a != '[' && a != 'O') continue;
            if (b >= '0' && b <= '9') {
                unsigned char t;
                if (read(0, &t, 1) != 1) continue;
                if (b == '3' && t == '~' && pos < l.n) {
                    size_t e = pos + 1;
                    while (e < l.n && ((unsigned char)l.p[e] & 0xC0) == 0x80) e++;
                    memmove(l.p + pos, l.p + e, l.n - e + 1);
                    l.n -= e - pos;
                } else if ((b == '1' || b == '7') && t == '~') pos = 0;
                else if ((b == '4' || b == '8') && t == '~') pos = l.n;
            } else if (b == 'D' && pos > 0) {
                pos--;
                while (pos > 0 && ((unsigned char)l.p[pos] & 0xC0) == 0x80) pos--;
            } else if (b == 'C' && pos < l.n) {
                pos++;
                while (pos < l.n && ((unsigned char)l.p[pos] & 0xC0) == 0x80) pos++;
            } else if (b == 'H') pos = 0;
            else if (b == 'F') pos = l.n;
            else if ((b == 'A' && h > 0) || (b == 'B' && h < nb_hist)) {   /* the history */
                if (h == nb_hist) { free(garde); garde = dup_s(l.p); }
                h += b == 'A' ? -1 : 1;
                const char *s = h == nb_hist ? (garde ? garde : "") : historique[h].p;
                free(l.p);
                l = (Texte){ 0 };
                tx_puts(&l, s);
                pos = l.n;
            }
        } else if (c >= 32 || c >= 0x80) {
            Texte t = { 0 };
            tx_add(&t, l.p, pos);
            tx_add(&t, (const char *)&c, 1);
            tx_puts(&t, l.p + pos);
            free(l.p);
            l = t;
            pos++;
        }
        redessiner(invite, &l, pos, &rangee);
    }
    pos = l.n;
    redessiner(invite, &l, pos, &rangee);
    if (write(1, "\r\n", 2) < 0) {}
    mode_brut(0);
    free(garde);
    return l.p;
}

static char chemin_historique[4200];

static void garder_historique(const char *ligne) {
    if (!ligne[0] || (nb_hist > 0 && strcmp(historique[nb_hist - 1].p, ligne) == 0)) return;
    if (nb_hist == 500) {
        free(historique[0].p);
        memmove(historique, historique + 1, 499 * sizeof(Texte));
        nb_hist--;
    }
    historique[nb_hist] = (Texte){ 0 };
    tx_puts(&historique[nb_hist++], ligne);
    if (!chemin_historique[0]) return;
    FILE *f = fopen(chemin_historique, "a");
    if (f) { fprintf(f, "%s\n", ligne); fclose(f); }
}

static void lire_historique(void) {
    const char *home = getenv("HOME");
    if (!home) return;
    snprintf(chemin_historique, sizeof(chemin_historique), "%s/.clair_historique", home);
    FILE *f = fopen(chemin_historique, "r");
    if (!f) return;
    char b[4096];
    while (fgets(b, sizeof(b), f)) {
        size_t n = strlen(b);
        if (n && b[n - 1] == '\n') b[--n] = '\0';
        if (!n) continue;
        if (nb_hist == 500) { free(historique[0].p); memmove(historique, historique + 1, 499 * sizeof(Texte)); nb_hist--; }
        historique[nb_hist] = (Texte){ 0 };
        tx_puts(&historique[nb_hist++], b);
    }
    fclose(f);
}

/* ---- the console ---- */

/*
 * this clair: argv[0] (with a /: its path; else found in PATH).  /proc/self/exe only after: with the Termux of
 * the Play Store, programs run through /system/bin/linker64, and /proc/self/exe is the linker.
 */
static void trouver_clair(const char *argv0) {
    S.clair[0] = '\0';
    if (strchr(argv0, '/')) {
        if (!realpath(argv0, S.clair)) snprintf(S.clair, sizeof(S.clair), "%s", argv0);
        return;
    }
    const char *chemins = getenv("PATH");
    while (chemins && *chemins) {
        const char *fin = strchr(chemins, ':');
        size_t n = fin ? (size_t)(fin - chemins) : strlen(chemins);
        char essai[4096];
        snprintf(essai, sizeof(essai), "%.*s/%s", (int)(n < 4000 ? n : 4000), n ? chemins : ".", argv0);
        if (access(essai, X_OK) == 0) {
            if (!realpath(essai, S.clair)) snprintf(S.clair, sizeof(S.clair), "%s", essai);
            return;
        }
        chemins = fin ? fin + 1 : NULL;
    }
    ssize_t k = readlink("/proc/self/exe", S.clair, sizeof(S.clair) - 1);
    if (k > 0 && !strstr(S.clair, "linker")) S.clair[k] = '\0';
    else snprintf(S.clair, sizeof(S.clair), "%s", argv0);
}

static int preparer(const char *argv0) {
    trouver_clair(argv0);
    const char *tmp = getenv("TMPDIR");
    snprintf(S.dossier, sizeof(S.dossier), "%s/clair_console_%d", tmp && tmp[0] ? tmp : "/tmp", (int)getpid());
    if (mkdir(S.dossier, 0700) != 0 && errno != EEXIST) {
        fprintf(stderr, "clair: cannot make %s\n", S.dossier);
        return 0;
    }
    S.graine = (long long)time(NULL) ^ ((long long)getpid() << 16);
    return 1;
}

static void nettoyer(void) {
    char c[4300];
    const char *f[] = { "session.cl", "session", "session.generated.c", "erreurs.txt", NULL };
    for (int i = 0; f[i]; i++) { snprintf(c, sizeof(c), "%s/%s", S.dossier, f[i]); unlink(c); }
    rmdir(S.dossier);
}

static void aide(void) {
    fputs("  let a = 6          une variable ; a * 7 affiche 42 (comme Python)\n"
          "  def, Class, import vont au-dessus du programme ; un def du même nom remplace l'ancien\n"
          "  un bloc { ... } continue sur les lignes suivantes (...) jusqu'à sa }\n"
          "  flèches : se déplacer dans la ligne, reprendre les lignes d'avant\n"
          "  Ctrl+C             arrête le programme (ou efface la ligne)\n"
          "  :montrer           le programme de la session\n"
          "  :sauver nom.cl     l'enregistrer dans un fichier\n"
          "  :annuler           oublier la dernière entrée\n"
          "  :vider             tout oublier\n"
          "  :quitter           (ou Ctrl+D) sortir\n"
          "  Une fonction ne voit pas les variables de la console : donne-les-lui en paramètres.\n", stdout);
}

int clair_console(const char *argv0) {
    if (!preparer(argv0)) return 1;
    S.tty = isatty(0) && isatty(1);
    if (S.tty) {
        lire_historique();
        printf("Clair (console) : :aide pour l'aide, :quitter ou Ctrl+D pour sortir\n");
        fflush(stdout);
    }
    for (;;) {
        char *l = lire_ligne(S.tty ? ">>> " : "");
        if (!l) break;
        Texte saisie = { 0 };
        tx_puts(&saisie, l);
        /* a block not closed goes on on the next lines */
        int ouvert = 0;
        parcourir(saisie.p, &ouvert, NULL);
        while (ouvert > 0) {
            char *suite = lire_ligne(S.tty ? "... " : "");
            if (!suite) break;
            tx_puts(&saisie, "\n");
            tx_puts(&saisie, suite);
            free(suite);
            parcourir(saisie.p, &ouvert, NULL);
        }
        free(l);
        if (S.tty) {
            /* the history keeps the lines one by one */
            for (const char *p = saisie.p; p && *p;) {
                const char *nl = strchr(p, '\n');
                char *ligne = dup_n(p, nl ? (size_t)(nl - p) : strlen(p));
                garder_historique(ligne);
                free(ligne);
                p = nl ? nl + 1 : NULL;
            }
        }
        const char *c = saisie.p;
        while (*c == ' ') c++;
        if (strcmp(c, ":quitter") == 0 || strcmp(c, ":q") == 0 || strcmp(c, "exit") == 0 || strcmp(c, "quit()") == 0 ||
            strcmp(c, "exit()") == 0) { free(saisie.p); break; }
        if (strcmp(c, ":aide") == 0 || strcmp(c, ":help") == 0 || strcmp(c, "help") == 0) aide();
        else if (strcmp(c, ":montrer") == 0) {
            Texte t = { 0 };
            ecrire_programme(&t, NULL, 0, 0, 1);
            fputs(t.p, stdout);
            free(t.p);
        } else if (strncmp(c, ":sauver", 7) == 0) {
            const char *nom = c + 7;
            while (*nom == ' ') nom++;
            if (!*nom) fputs("  :sauver nom.cl\n", stdout);
            else {
                Texte t = { 0 };
                ecrire_programme(&t, NULL, 0, 0, 1);
                if (ecrire_fichier(nom, t.p)) printf("  enregistré : %s\n", nom);
                else printf("  impossible d'écrire %s\n", nom);
                free(t.p);
            }
        } else if (strcmp(c, ":annuler") == 0) {
            if (S.n) { liberer_bloc(&S.b[S.n - 1]); S.n--; fputs("  oublié\n", stdout); }
        } else if (strcmp(c, ":vider") == 0) {
            for (size_t i = 0; i < S.n; i++) liberer_bloc(&S.b[i]);
            S.n = 0;
            fputs("  tout est oublié\n", stdout);
        } else if (c[0] == ':') {
            printf("  %s : inconnu (:aide)\n", c);
        } else {
            entree(saisie.p);
        }
        fflush(stdout);
        free(saisie.p);
    }
    nettoyer();
    return 0;
}

/* clair -c "code": the lines given, without the console */
int clair_executer_code(const char *argv0, const char *code) {
    if (!preparer(argv0)) return 1;
    S.tty = 0;
    Texte haut = { 0 }, corps = { 0 };
    Texte tout = { 0 };
    tx_puts(&tout, code);
    /* each block (until its braces close) goes on top (def, Class, import) or into main */
    const char *p = tout.p;
    while (*p) {
        Texte bloc = { 0 };
        int ouvert = 0;
        do {
            const char *nl = strchr(p, '\n');
            size_t k = nl ? (size_t)(nl - p) : strlen(p);
            if (bloc.n) tx_puts(&bloc, "\n");
            tx_add(&bloc, p, k);
            p += k + (nl ? 1 : 0);
            parcourir(bloc.p, &ouvert, NULL);
        } while (ouvert > 0 && *p);
        const char *d = bloc.p;
        while (*d == ' ' || *d == '\t') d++;
        int en_haut = commence_par(d, "import") || commence_par(d, "def") || commence_par(d, "Class") || *d == '@' ||
                      commence_par(d, "test");
        if (*d) {
            Texte *t = en_haut ? &haut : &corps;
            tx_puts(t, d);
            tx_puts(t, "\n");
        }
        free(bloc.p);
    }
    Texte programme = { 0 };
    if (haut.p) { tx_puts(&programme, haut.p); tx_puts(&programme, "\n"); }
    tx_puts(&programme, "def main() -> int {\n");
    for (const char *l = corps.p ? corps.p : ""; *l;) {
        const char *nl = strchr(l, '\n');
        size_t k = nl ? (size_t)(nl - l) : strlen(l);
        tx_puts(&programme, "    ");
        tx_add(&programme, l, k);
        tx_puts(&programme, "\n");
        l += k + (nl ? 1 : 0);
    }
    tx_puts(&programme, "    return 0\n}\n");
    Texte erreurs = { 0 };
    char binaire[4200];
    snprintf(binaire, sizeof(binaire), "%s/session", S.dossier);
    int code_sortie = 1;
    if (!compiler(programme.p, binaire, 0, &erreurs)) {
        montrer_erreurs(erreurs.p ? erreurs.p : "", 2 + (int)(haut.n ? 1 : 0), 1 << 20);
    } else {
        pid_t pid = fork();
        if (pid == 0) {
            execl(binaire, "clair", (char *)NULL);
            _exit(127);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        code_sortie = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
    }
    free(haut.p);
    free(corps.p);
    free(tout.p);
    free(programme.p);
    free(erreurs.p);
    nettoyer();
    return code_sortie;
}

/*
 * V0.84: clair jeu.py: the Python program is translated into Clair (tools/py2clair/py2clair.py, run by python3),
 * into jeu.cl next to it, then compiled.  With -o, only compiled, as clair jeu.cl -o jeu ; without, compiled in
 * the temporary folder and run at once, as python jeu.py would.
 */
static int lancer_attendre(char *const args[]) {
    pid_t p = fork();
    if (p == 0) {
        execvp(args[0], args);
        if (errno == ENOENT && strcmp(args[0], "python3") == 0)
            fputs("clair: python3 manque pour traduire du Python (dans Termux : pkg install python)\n", stderr);
        else
            fprintf(stderr, "clair: cannot run %s\n", args[0]);
        _exit(127);
    }
    int st = 0;
    if (p < 0) return 1;
    while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

int clair_depuis_python(const char *argv0, int argc, char **argv, int index_py, int avec_sortie) {
    trouver_clair(argv0);
    char traducteur[4400];
    const char *env = getenv("CLAIR_PY2CLAIR");
    if (env && env[0]) snprintf(traducteur, sizeof(traducteur), "%s", env);
    else {
        char dossier[4200];
        snprintf(dossier, sizeof(dossier), "%s", S.clair);
        char *barre = strrchr(dossier, '/');
        if (barre) *barre = '\0';
        else snprintf(dossier, sizeof(dossier), ".");
        snprintf(traducteur, sizeof(traducteur), "%s/../tools/py2clair/py2clair.py", dossier);
        if (access(traducteur, R_OK) != 0) snprintf(traducteur, sizeof(traducteur), "%s/py2clair.py", dossier);
    }
    if (access(traducteur, R_OK) != 0) {
        fprintf(stderr, "clair: le traducteur py2clair.py est introuvable (%s)\n", traducteur);
        return 1;
    }
    const char *py = argv[index_py];
    size_t n = strlen(py);
    char *cl = malloc(n + 2);
    if (!cl) return 1;
    memcpy(cl, py, n - 3);
    strcpy(cl + n - 3, ".cl");
    char *traduire[] = { "python3", traducteur, (char *)py, "-o", cl, NULL };
    int code = lancer_attendre(traduire);
    if (code != 0) { free(cl); return code == 127 ? 1 : code; }
    /* the same arguments, the .cl in place of the .py */
    char **args = calloc((size_t)argc + 4, sizeof(char *));
    if (!args) { free(cl); return 1; }
    int k = 0;
    args[k++] = S.clair;
    for (int i = 1; i < argc; i++) args[k++] = i == index_py ? cl : argv[i];
    char binaire[4300];
    if (!avec_sortie) {
        const char *tmp = getenv("TMPDIR");
        snprintf(binaire, sizeof(binaire), "%s/clair_py_%d", tmp && tmp[0] ? tmp : "/tmp", (int)getpid());
        args[k++] = "-o";
        args[k++] = binaire;
    }
    args[k] = NULL;
    code = lancer_attendre(args);
    if (code == 0 && !avec_sortie) {
        char *lancer[] = { binaire, NULL };
        code = lancer_attendre(lancer);
        unlink(binaire);
        char genere[4400];
        snprintf(genere, sizeof(genere), "%s.generated.c", binaire);
        unlink(genere);
    }
    free(args);
    free(cl);
    return code;
}
