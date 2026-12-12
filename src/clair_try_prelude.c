/*
 * V0.80: try / except / else / finally, and raise.
 *
 * Every runtime error of Clair writes its message on stderr ("Clair runtime error: ...") and calls
 * exit(), as the module web knows already (clair_web_prelude.c).  Here, while a try runs:
 *   - stderr is written into memory (what is not an error is given to the real stderr when the try ends);
 *   - exit() with an error jumps back to the try: the message becomes the error caught, its kind
 *     (ValueError, IndexError, KeyError, ZeroDivisionError...) is read in the message, as Python names them;
 *   - raise ValueError("...") jumps back the same way.
 * Outside a try, everything works as before: the same message, the same exit code.
 *
 * Each try is a ClairTry on the stack of the function, pushed by clair_try_enter (setjmp is called by the
 * code of the try itself).  The C written for a try (codegen_c.c, emit_try) also gives back, when it
 * catches an error, the state of the big numbers (their roots and their frame) and runs the finally on
 * the way out of a return, a break or a continue.
 *
 * Copied right after the #include lines of the C of the program (after the prelude of web), before any
 * runtime code, so that the macros below reach every runtime error.
 */
#include <pthread.h>
#include <ctype.h>
#include <setjmp.h>

typedef struct ClairTry {
    sigjmp_buf env;  /* sigsetjmp(env, 0): no system call to save the signals (bionic setjmp makes one) */
    struct ClairTry *prev;
    size_t mark;                             /* what stderr held, in memory, when the try began */
    void *num_roots, *num_frame;             /* the big numbers, when the try began (bigint, bigfloat) */
} ClairTry;

typedef struct {
    char type[64];                           /* ValueError */
    char message[1024];                      /* invalid literal for int() with base 10: 'abc' */
    long long line;                          /* the line of the raise (0: a runtime error) */
} ClairExc;

static ClairTry *clair_try_top = NULL;
static pthread_t clair_try_thread;
static FILE *clair_try_capture = NULL;       /* stderr while a try runs */
static char *clair_try_text = NULL;
static size_t clair_try_len = 0;
static ClairExc clair_exc_now;               /* the error being raised, then caught */

/* before the macros: the stderr and the exit() of the program (or those of the module web, in a route) */
static FILE *clair_try_outer_stderr(void) { return stderr; }
_Noreturn static void clair_try_outer_exit(int code) { exit(code); }

/* a try runs, on this thread (the threads of a big matrix product keep the usual stderr and exit()) */
static int clair_try_here(void) { return clair_try_top && pthread_equal(pthread_self(), clair_try_thread); }

static FILE *clair_try_errf(void) {
    if (!clair_try_here()) return clair_try_outer_stderr();
    if (!clair_try_capture) {
        clair_try_capture = open_memstream(&clair_try_text, &clair_try_len);
        if (!clair_try_capture) return clair_try_outer_stderr();
    }
    return clair_try_capture;
}

/* what was written on stderr in memory: given to the real stderr (n bytes of it), then forgotten */
static void clair_try_flush(size_t n) {
    if (!clair_try_capture) return;
    fflush(clair_try_capture);
    if (n > clair_try_len) n = clair_try_len;
    FILE *out = clair_try_outer_stderr();
    if (n) { fwrite(clair_try_text, 1, n, out); fflush(out); }
    fclose(clair_try_capture);
    free(clair_try_text);
    clair_try_capture = NULL;
    clair_try_text = NULL;
    clair_try_len = 0;
}

static void clair_try_enter(ClairTry *t) {
    if (!clair_try_top) clair_try_thread = pthread_self();
    t->prev = clair_try_top;
    t->mark = 0;
    if (clair_try_capture) { fflush(clair_try_capture); t->mark = clair_try_len; }
    clair_try_top = t;
}

/* the try ends without error: what it wrote on stderr goes on (to the try around it, or to the real stderr) */
static void clair_try_leave(ClairTry *t) {
    clair_try_top = t->prev;
    if (!clair_try_top) clair_try_flush((size_t)-1);
}

/* the family of the errors, as in Python: except LookupError catches IndexError and KeyError */
static const char *clair_exc_parent(const char *type) {
    static const char *const tree[][2] = {
        { "ZeroDivisionError", "ArithmeticError" }, { "OverflowError", "ArithmeticError" },
        { "FloatingPointError", "ArithmeticError" }, { "IndexError", "LookupError" }, { "KeyError", "LookupError" },
        { "FileNotFoundError", "OSError" }, { "PermissionError", "OSError" }, { "FileExistsError", "OSError" },
        { "IsADirectoryError", "OSError" }, { "NotADirectoryError", "OSError" }, { "TimeoutError", "OSError" },
        { "ConnectionError", "OSError" }, { "UnicodeError", "ValueError" }, { "JSONDecodeError", "ValueError" },
        { "NotImplementedError", "RuntimeError" }, { "RecursionError", "RuntimeError" },
        { "ModuleNotFoundError", "ImportError" },
    };
    if (strcmp(type, "Exception") == 0 || strcmp(type, "BaseException") == 0) return NULL;
    for (size_t i = 0; i < sizeof(tree) / sizeof(tree[0]); i++) if (strcmp(tree[i][0], type) == 0) return tree[i][1];
    return "Exception";
}

/* except name: the error being handled is one, or one of its family */
static int clair_exc_is(const char *name) {
    for (const char *t = clair_exc_now.type; t; t = clair_exc_parent(t)) if (strcmp(t, name) == 0) return 1;
    return 0;
}

/* the kind of a runtime error, read in its message (the messages of Clair are those of Python) */
static const char *clair_exc_kind(const char *m) {
    if (strstr(m, "division by zero") || strstr(m, "modulo by zero")) return "ZeroDivisionError";
    if (strstr(m, "overflow")) return "OverflowError";
    if (strstr(m, "index") && (strstr(m, "out of bounds") || strstr(m, "out of range"))) return "IndexError";
    if (strncmp(m, "dictionary key", 14) == 0 || (strstr(m, "key '") && strstr(m, "not found"))) return "KeyError";
    if (strstr(m, "No such file")) return "FileNotFoundError";
    if (strstr(m, "Permission denied")) return "PermissionError";
    if (strstr(m, "could not read input")) return "EOFError";
    if (strstr(m, "cannot open") || strstr(m, "cannot read") || strstr(m, "cannot write") || strstr(m, "cannot create") ||
        strstr(m, "cannot make the folder") || strstr(m, "cannot serve") || strstr(m, "cannot listen") ||
        strstr(m, "socket"))
        return "OSError";
    if (strstr(m, "out of memory") || strstr(m, "memoire insuffisante") || strstr(m, "too large")) return "MemoryError";
    if (strncmp(m, "assertion failed", 16) == 0) return "AssertionError";
    if (strstr(m, "empty list")) return "IndexError";                 /* choice() from an empty list */
    if (strstr(m, "expected a character")) return "TypeError";
    if (strstr(m, "changed size during iteration")) return "RuntimeError";
    /* a wrong value given to a function: chr(-1), "a,b".index("z"), isqrt(-1), matrix(-1, 2), a port of 70000 */
    if (strstr(m, "invalid literal") || strstr(m, "could not convert") || strstr(m, "argument out of range") ||
        strstr(m, "is empty") || strstr(m, "empty range") || strstr(m, "cannot be zero") || strstr(m, "json") ||
        strstr(m, "not in range") || strstr(m, "substring not found") || strstr(m, "empty separator") ||
        strstr(m, "must be") || strstr(m, "cannot be negative") || strstr(m, "expected a valid") ||
        strstr(m, "invalid") || strstr(m, "modified during sort") || strstr(m, "is not int") ||
        strstr(m, "is not float") || strstr(m, "is a number from") || strstr(m, "need low < high") ||
        strstr(m, "not an address") || strstr(m, "needs "))
        return "ValueError";
    return "RuntimeError";
}

static void clair_exc_set(ClairExc *e, const char *type, const char *message, long long line) {
    snprintf(e->type, sizeof(e->type), "%s", type ? type : "Exception");
    snprintf(e->message, sizeof(e->message), "%s", message ? message : "");
    e->line = line;
}

/* the error goes to the innermost try (its frame is taken off first), or stops the program */
_Noreturn static void clair_raise_exc(const ClairExc *e) {
    if (e != &clair_exc_now) clair_exc_now = *e;
    if (clair_try_here()) {
        ClairTry *t = clair_try_top;
        clair_try_top = t->prev;
        if (!clair_try_top) clair_try_flush((size_t)-1);
        siglongjmp(t->env, 1);
    }
    FILE *out = clair_try_outer_stderr();
    fprintf(out, "Clair runtime error: %s", clair_exc_now.type);
    if (clair_exc_now.message[0]) fprintf(out, ": %s", clair_exc_now.message);
    if (clair_exc_now.line > 0) fprintf(out, " (line %lld)", clair_exc_now.line);
    fputc('\n', out);
    clair_try_outer_exit(EXIT_FAILURE);
}

/* raise ValueError("...") */
_Noreturn static void clair_raise(const char *type, const char *message, long long line) {
    ClairExc e;
    clair_exc_set(&e, type, message, line);
    clair_raise_exc(&e);
}

/* an except that does not handle the error: it goes on to the try around */
_Noreturn static void clair_reraise(void) { clair_raise_exc(&clair_exc_now); }

/* exit() inside a try: a runtime error becomes the error caught; any other exit (os.exit(3)) stops the program */
_Noreturn static void clair_try_exit(int code) {
    if (code != 0 && clair_try_here() && clair_try_capture) {
        fflush(clair_try_capture);
        size_t from = clair_try_top->mark;
        const char *key = "Clair runtime error";
        char *found = from < clair_try_len ? strstr(clair_try_text + from, key) : NULL;
        if (found) {
            const char *m = found + strlen(key);
            if (m[0] == ':') m++;
            while (*m == ' ') m++;
            char message[1024];
            size_t n = 0;
            while (m[n] && m[n] != '\n' && n < sizeof(message) - 1) { message[n] = m[n]; n++; }
            message[n] = '\0';
            /* " (line 12)" at the end: not part of the message (as str(e) in Python) */
            char *line = strstr(message, " (line ");
            long long at = 0;
            if (line && line[strlen(line) - 1] == ')') { at = atoll(line + 7); *line = '\0'; }
            const char *kind = clair_exc_kind(message);
            /* "JSONDecodeError: Expecting value": the message already says its name, as Python would */
            char named[64];
            size_t k = 0;
            if (message[0] >= 'A' && message[0] <= 'Z') {
                while (k < sizeof(named) - 1 && isalnum((unsigned char)message[k])) { named[k] = message[k]; k++; }
                named[k] = '\0';
                if (message[k] == ':' && message[k + 1] == ' ' && k >= 5 &&
                    (strcmp(named + k - 5, "Error") == 0 || (k >= 9 && strcmp(named + k - 9, "Exception") == 0))) {
                    kind = named;
                    memmove(message, message + k + 2, strlen(message + k + 2) + 1);
                }
            }
            /* what was written before the error stays for the real stderr; the error itself is caught */
            size_t keep = (size_t)(found - clair_try_text);
            char *before = keep ? malloc(keep) : NULL;
            if (before) memcpy(before, clair_try_text, keep);
            fclose(clair_try_capture);
            free(clair_try_text);
            clair_try_capture = NULL;
            clair_try_text = NULL;
            clair_try_len = 0;
            if (before) {
                FILE *c = clair_try_errf();
                fwrite(before, 1, keep, c);
                free(before);
            }
            clair_raise(kind, message, at);
        }
    }
    if (clair_try_capture && pthread_equal(pthread_self(), clair_try_thread)) clair_try_flush((size_t)-1);
    clair_try_outer_exit(code);
}

#undef stderr
#define stderr (clair_try_errf())
#undef exit
#define exit(code) clair_try_exit(code)
