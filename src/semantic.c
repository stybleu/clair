#include "semantic.h"
extern void clair_v19_set_plus_column(size_t);
#include "diagnostics.h"
#include "text_methods.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CLAIR_FMT_PARSE_ONLY   /* V0.81: the format mini-language of Python, checked here (src/clair_fmt_rt.c) */
#include "clair_fmt_rt.c"

/*
 * V0.49: every message says where: " (line 12)", or " (orbite.cl, line 12)"
 * in a module.  The line is that of the expression or statement being checked.
 */
extern void clair_v17_set_suggestion(const char *name);
extern int clair_v17_diag_enabled(void);

static size_t sem_line = 0;
static const char *sem_file = NULL;
static int sem_quiet = 0;          /* V0.73: > 0 while a body is only read to guess its type: nothing is said */

static void report(const char *fmt, ...) {
    if (sem_quiet) return;
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    size_t len = strlen(buf);
    int end = len > 0 && buf[len - 1] == '\n';
    if (end) buf[--len] = '\0';
    fputs(buf, stderr);
    if (!end) return;
    if (sem_line && sem_file) fprintf(stderr, " (%s, line %zu)", sem_file, sem_line);
    else if (sem_line) fprintf(stderr, " (line %zu)", sem_line);
    fputc('\n', stderr);
    clair_diag_show(83, sem_file, sem_line, 1, buf);
}

/* Moteur__bouge, as written: Moteur.bouge */
static const char *shown_name(const char *name) {
    static char buf[2][256];
    static int which = 0;
    const char *sep = name ? strstr(name, "__") : NULL;
    if (!sep || sep == name) return name ? name : "?";
    char *out = buf[which ^= 1];
    snprintf(out, sizeof(buf[0]), "%.*s.%s", (int)(sep - name), name, sep + 2);
    return out;
}

typedef struct {
    char *name;
    const char *type;
    size_t depth;
} VarSymbol;

typedef struct {
    AstNode *program;
    VarSymbol *vars;
    size_t var_count;
    size_t var_capacity;
    size_t depth;
    const char *return_type;
    const char *function_name;   /* V0.72: the function being checked, for the messages */
    const AstNode *void_ok;      /* V0.72: the call of a statement f(), which may give nothing back */
    /* V0.73: guessing what a function without -> type gives back (guess_return_types) */
    struct InferEntry *infer;    /* the functions to guess */
    size_t infer_count;
    int probing;                 /* > 0: a body is read only to see its return values */
    const AstNode *probe_fn;     /* the function read */
    const char *probe_type;      /* what its return statements give, so far */
    int probe_values;            /* a return with a value was seen */
    int probe_blocked;           /* a call to a function not guessed yet */
    int probe_tentative;         /* a call to a function guessed for now only */
    int had_error;
    int absolue;                 /* > 0 inside an absolue block or an absolue def */
    AstNode *absolue_block;      /* the outermost absolue block being checked */
    const char *alloc_type;      /* let p: ptr[float32] = alloc(n): the type alloc() gives */
    int except_depth;            /* V0.80: > 0 inside an except { }: raise alone is allowed there */
} Semantic;

typedef struct InferEntry { AstNode *fn; char *type; int done; } InferEntry;

/* ptr[float32] ... : the element type, or NULL */
static const char *ptr_element(const char *type) {
    static const char *const elements[] = { "int", "float", "float32", "i8", "i16", "i32", "u8", "u16", "u32", "u64", NULL };
    if (!type || strncmp(type, "ptr[", 4) != 0) return NULL;
    for (size_t i = 0; elements[i]; i++) {
        size_t len = strlen(elements[i]);
        if (strncmp(type + 4, elements[i], len) == 0 && strcmp(type + 4 + len, "]") == 0) return elements[i];
    }
    return NULL;
}

static int is_ptr_type(const char *type) { return ptr_element(type) != NULL; }

/* the low-level operations are only written inside absolue { } (or an absolue def) */
static int require_absolue(Semantic *s, const char *what) {
    if (s->absolue > 0) return 1;
    report("semantic error: %s is only allowed inside an absolue { } block\n", what);
    s->had_error = 1;
    return 0;
}

static int set_type(AstNode *node, const char *type) {
    return ast_set_type(node, type, strlen(type));
}

/*
 * Machine integers: int (64 bits, signed), i8 i16 i32, u8 u16 u32 u64.  Their
 * bits, 0 for any other type.  Their arithmetic wraps around like in C.
 */
static int machine_bits(const char *t) {
    if (!t) return 0;
    if (strcmp(t, "int") == 0 || strcmp(t, "u64") == 0) return 64;
    if (strcmp(t, "i8") == 0 || strcmp(t, "u8") == 0) return 8;
    if (strcmp(t, "i16") == 0 || strcmp(t, "u16") == 0) return 16;
    if (strcmp(t, "i32") == 0 || strcmp(t, "u32") == 0) return 32;
    return 0;
}

static int machine_unsigned(const char *t) { return machine_bits(t) && t[0] == 'u'; }

/* i8 .. u64 but not int */
static int is_small_machine(const char *t) { return machine_bits(t) && strcmp(t, "int") != 0; }

/* src converts to dst without losing anything (u8 -> u16, u8 -> i16, i32 -> int) */
static int machine_widens(const char *src, const char *dst) {
    int bs = machine_bits(src), bd = machine_bits(dst);
    if (!bs || !bd) return 0;
    if (strcmp(src, dst) == 0) return 1;
    if (machine_unsigned(src) == machine_unsigned(dst)) return bd > bs;
    return !machine_unsigned(dst) && bd > bs;
}

/* where two machine integers meet: the one the other widens into, or NULL (u32 and i32) */
static const char *machine_meet(const char *left, const char *right) {
    if (machine_widens(left, right)) return right;
    if (machine_widens(right, left)) return left;
    return NULL;
}

/* an index, a size or a range bound: int or a machine integer that fits in it */
static int is_index_type(const char *t) { return machine_widens(t, "int"); }

static int is_numeric(const char *type) {
    return type && (machine_bits(type) || strcmp(type, "float") == 0 || strcmp(type, "float32") == 0);
}

static int is_float_type(const char *type) {
    return type && (strcmp(type, "float") == 0 || strcmp(type, "float32") == 0);
}

static int is_measure(const char *t);                 /* V0.53 */

/*
 * Type of a calculation between two numbers: float (64 bits) wins, then
 * float32, then int.  float32 with an int stays float32 (like NumPy).
 */
static const char *numeric_result(const char *left, const char *right) {
    if (strcmp(left, "float") == 0 || strcmp(right, "float") == 0) return "float";
    if (strcmp(left, "float32") == 0 || strcmp(right, "float32") == 0) {
        /* i8, u8, i16, u16 and int fit with a float32; i32, u32, u64 go to float (like NumPy) */
        const char *other = strcmp(left, "float32") == 0 ? right : left;
        if (strcmp(other, "float32") == 0 || strcmp(other, "int") == 0 || machine_bits(other) <= 16) return "float32";
        return "float";
    }
    return machine_meet(left, right);   /* NULL: u32 with i32, u64 with int... */
}

static void mix_error(Semantic *s, const char *what, const char *left, const char *right) {
    report("semantic error: %s cannot mix %s and %s: convert one of them first, e.g. %s(x)\n",
            what, left, right, machine_bits(left) >= machine_bits(right) && !machine_unsigned(left) ? left : "int");
    s->had_error = 1;
}

/*
 * Big integers: int128 .. int1024 (signed) and uint128 .. uint1024 (0 and
 * above): their bits, 0 for any other type.
 */
static int big_bits(const char *type) {
    if (!type) return 0;
    if (type[0] == 'u') type++;
    if (strcmp(type, "int128") == 0) return 128;
    if (strcmp(type, "int256") == 0) return 256;
    if (strcmp(type, "int512") == 0) return 512;
    if (strcmp(type, "int1024") == 0) return 1024;
    return 0;
}

static int is_big(const char *type) { return big_bits(type) != 0; }

static int is_ubig(const char *type) { return is_big(type) && type[0] == 'u'; }

/* int counts as a 64-bit integer when big integers are mixed */
static int int_bits(const char *type) {
    if (type && strcmp(type, "int") == 0) return 64;
    return big_bits(type);
}

/* what a list can hold, and the matching list types */
static const char *const list_elements[][2] = {
    { "int", "list[int]" }, { "float", "list[float]" }, { "float32", "list[float32]" },
    { "bool", "list[bool]" }, { "string", "list[string]" },
    { "i8", "list[i8]" }, { "i16", "list[i16]" }, { "i32", "list[i32]" },
    { "u8", "list[u8]" }, { "u16", "list[u16]" }, { "u32", "list[u32]" }, { "u64", "list[u64]" },
};

/* V0.74: list[Point], list[list[int]], dict[int,string]...: these type names live as long as the compiler */
static const char *type_intern(const char *text, size_t len) {
    static char **items = NULL;
    static size_t count = 0, capacity = 0;
    for (size_t i = 0; i < count; i++) if (strlen(items[i]) == len && memcmp(items[i], text, len) == 0) return items[i];
    if (count == capacity) {
        size_t cap = capacity ? capacity * 2 : 32;
        char **grown = realloc(items, cap * sizeof(*grown));
        if (!grown) return NULL;
        items = grown;
        capacity = cap;
    }
    char *copy = malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, text, len);
    copy[len] = '\0';
    items[count++] = copy;
    return copy;
}

/* X of prefix[X] (brackets balanced), or NULL */
static const char *bracket_inner(const char *type, const char *prefix, size_t *len) {
    size_t p = strlen(prefix), n = type ? strlen(type) : 0;
    if (n <= p + 1 || strncmp(type, prefix, p) != 0 || type[n - 1] != ']') return NULL;
    int depth = 0;
    for (size_t i = p; i < n - 1; i++) {
        if (type[i] == '[') depth++;
        else if (type[i] == ']' && --depth < 0) return NULL;
    }
    if (depth != 0) return NULL;
    *len = n - 1 - p;
    return type + p;
}

static int is_dict_type(const char *type);
static const char *list_element_type(const char *type);

/* a class name (checked later by is_known_type): letters, digits, _, not a type of Clair itself */
static int class_like(const char *t) {
    static const char *const builtin[] = { "int", "float", "float32", "bool", "string", "bigint", "bigfloat", "certfloat",
                                           "measure", "void", "ptr", "matrix", "list", "dict", "json", NULL };
    if (!t || !((t[0] >= 'a' && t[0] <= 'z') || (t[0] >= 'A' && t[0] <= 'Z') || t[0] == '_')) return 0;
    for (const char *q = t; *q; q++)
        if (!((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9') || *q == '_')) return 0;
    for (size_t i = 0; builtin[i]; i++) if (strcmp(t, builtin[i]) == 0) return 0;
    for (size_t i = 0; i < sizeof(list_elements) / sizeof(list_elements[0]); i++)
        if (strcmp(t, list_elements[i][0]) == 0) return 0;
    if (machine_bits(t) || is_big(t)) return 0;
    return 1;
}

/* V0.74: what a list or a dictionary value can also hold: objects, lists, dictionaries (by reference) */
static int is_fn_type(const char *t);

/* V0.76: tuple[int,string] (kept by value, like a number) */
static int is_tuple_type(const char *t) {
    size_t n = t ? strlen(t) : 0;
    return n > 7 && strncmp(t, "tuple[", 6) == 0 && t[n - 1] == ']';
}

/* its element types (at most max); 0 when t is not one */
static int tuple_parts(const char *t, const char **parts, size_t max, size_t *count) {
    if (!is_tuple_type(t)) return 0;
    const char *inner = t + 6, *end = t + strlen(t) - 1, *start = inner;
    size_t n = 0;
    int depth = 0;
    for (const char *q = inner; q <= end; q++) {
        char c = q < end ? *q : ',';
        if (c == '[' || c == '(') depth++;
        else if (c == ']' || c == ')') depth--;
        else if (c == ',' && depth == 0) {
            if (n >= max || q == start) return 0;
            parts[n++] = type_intern(start, (size_t)(q - start));
            start = q + 1;
        }
    }
    *count = n;
    return n > 0;
}

static const char *tuple_type_make(const char *const *parts, size_t count) {
    char buf[1024];
    size_t used = (size_t)snprintf(buf, sizeof(buf), "tuple[");
    for (size_t i = 0; i < count && used < sizeof(buf); i++)
        used += (size_t)snprintf(buf + used, sizeof(buf) - used, "%s%s", i ? "," : "", parts[i]);
    if (used < sizeof(buf)) used += (size_t)snprintf(buf + used, sizeof(buf) - used, "]");
    return used < sizeof(buf) ? type_intern(buf, used) : NULL;
}

/* a tuple that can be a dictionary key: made of int and bool (grid coordinates, a memo of two arguments) */
static int tuple_key_ok(const char *t) {
    const char *parts[16];
    size_t count;
    if (!tuple_parts(t, parts, 16, &count)) return 0;
    for (size_t i = 0; i < count; i++)
        if (strcmp(parts[i], "int") != 0 && strcmp(parts[i], "bool") != 0 && !tuple_key_ok(parts[i])) return 0;
    return 1;
}

static int is_ref_element(const char *t) {
    return t && (list_element_type(t) != NULL || is_dict_type(t) || class_like(t) || is_fn_type(t) ||   /* V0.75: functions */
                 is_tuple_type(t));                                                                   /* V0.76: tuples */
}

static const char *list_element_type(const char *type) {
    if (!type) return NULL;
    for (size_t i = 0; i < sizeof(list_elements) / sizeof(list_elements[0]); i++) {
        if (strcmp(type, list_elements[i][1]) == 0) return list_elements[i][0];
    }
    size_t len;
    const char *inner = bracket_inner(type, "list[", &len);
    if (!inner) return NULL;
    const char *element = type_intern(inner, len);
    return is_ref_element(element) ? element : NULL;
}

static int is_list_type(const char *type) { return list_element_type(type) != NULL; }

static const char *list_type_for_element(const char *type) {
    if (!type) return NULL;
    for (size_t i = 0; i < sizeof(list_elements) / sizeof(list_elements[0]); i++) {
        if (strcmp(type, list_elements[i][0]) == 0) return list_elements[i][1];
    }
    if (!is_ref_element(type)) return NULL;
    char buf[512];
    int n = snprintf(buf, sizeof(buf), "list[%s]", type);
    return n > 0 && (size_t)n < sizeof(buf) ? type_intern(buf, (size_t)n) : NULL;
}

/* what a matrix can hold: numbers */
static const char *matrix_element_of(const char *type, const char *prefix) {
    static const char *const elements[] = { "float", "float32", "int", "i8", "i16", "i32", "u8", "u16", "u32", "u64", NULL };
    size_t len = strlen(prefix);
    if (!type || strncmp(type, prefix, len) != 0) return NULL;
    for (size_t i = 0; elements[i]; i++) {
        size_t n = strlen(elements[i]);
        if (strncmp(type + len, elements[i], n) == 0 && strcmp(type + len + n, "]") == 0) return elements[i];
    }
    return NULL;
}

static int is_matrix_type(const char *type) { return matrix_element_of(type, "matrix[") != NULL; }

/* m[i] alone is only an intermediate step of m[i][j] */
static int is_matrix_row_type(const char *type) {
    return type && strncmp(type, "matrix_row[", 11) == 0;
}

static const char *matrix_element_type(const char *type) {
    const char *e = matrix_element_of(type, "matrix[");
    return e ? e : matrix_element_of(type, "matrix_row[");
}

/*
 * V0.74: dict[K,V] with K string or int, V int, float, bool, string, or an
 * object, a list or a dictionary (by reference, as in Python).
 */
/* V0.76: the length of the key written in dict[K,V] (K: string, int or a tuple of int), 0 if none */
static size_t dict_key_length(const char *inner, size_t len) {
    if (len > 7 && strncmp(inner, "string,", 7) == 0) return 6;
    if (len > 4 && strncmp(inner, "int,", 4) == 0) return 3;
    if (strncmp(inner, "tuple[", 6) != 0) return 0;
    int depth = 0;
    for (size_t i = 0; i < len; i++) {
        if (inner[i] == '[') depth++;
        else if (inner[i] == ']' && --depth == 0) {
            if (i + 2 >= len || inner[i + 1] != ',') return 0;
            const char *key = type_intern(inner, i + 1);
            return key && tuple_key_ok(key) ? i + 1 : 0;
        }
    }
    return 0;
}

static const char *dict_value_type(const char *type) {
    size_t len;
    const char *inner = bracket_inner(type, "dict[", &len);
    if (!inner) return NULL;
    size_t key = dict_key_length(inner, len);
    if (key) key++;                                                 /* the comma */
    if (!key || len <= key) return NULL;
    const char *value = type_intern(inner + key, len - key);
    if (!value) return NULL;
    if (strcmp(value, "int") == 0 || strcmp(value, "float") == 0 || strcmp(value, "bool") == 0 ||
        strcmp(value, "string") == 0 || is_ref_element(value)) return value;
    return NULL;
}

static int is_dict_type(const char *type) { return dict_value_type(type) != NULL; }

/* the keys of dict[K,V]: string, int, or a tuple of int (V0.76) */
static const char *dict_key_type(const char *type) {
    if (!is_dict_type(type)) return NULL;
    if (strncmp(type + 5, "tuple[", 6) == 0) return type_intern(type + 5, dict_key_length(type + 5, strlen(type) - 6));
    return strncmp(type + 5, "int,", 4) == 0 ? "int" : "string";
}

/* V0.75: def(A,B)->R, the type of a function given as a value (R "void": gives nothing) */
static int is_fn_type(const char *t) { return t && strncmp(t, "def(", 4) == 0; }

/* its parameters (at most max) and what it gives back; 0 when t is not one */
static int fn_type_parts(const char *t, const char **params, size_t max, size_t *count, const char **result) {
    if (!is_fn_type(t)) return 0;
    const char *p = t + 4, *start = p;
    size_t n = 0;
    int depth = 0;
    if (*p == ')') {
        p++;
    } else {
        for (;; p++) {
            char c = *p;
            if (!c) return 0;
            if (c == '[' || c == '(') depth++;
            else if ((c == ']' || c == ')') && depth > 0) depth--;
            else if ((c == ',' || c == ')') && depth == 0) {
                if (n >= max) return 0;
                params[n++] = type_intern(start, (size_t)(p - start));
                start = p + 1;
                if (c == ')') { p++; break; }
            }
        }
    }
    if (strncmp(p, "->", 2) != 0) return 0;
    *count = n;
    *result = type_intern(p + 2, strlen(p + 2));
    return *result != NULL;
}

/* def(float,int)->float written as in a program: def(float, int) -> float (for the messages) */
static const char *shown_type(const char *t) {
    static char buf[4][512];
    static int which = 0;
    if (!t) return "invalid";
    if (strncmp(t, "def(", 4) != 0) return t;
    char *out = buf[which = (which + 1) & 3];
    size_t w = 0;
    for (const char *q = t; *q && w + 5 < sizeof(buf[0]); q++) {
        if (*q == ',') { out[w++] = ','; out[w++] = ' '; }
        else if (q[0] == '-' && q[1] == '>') { memcpy(out + w, " -> ", 4); w += 4; q++; }
        else out[w++] = *q;
    }
    out[w] = '\0';
    return out;
}

static const char *fn_type_make(const char *const *params, size_t count, const char *result) {
    char buf[1024];
    size_t used = (size_t)snprintf(buf, sizeof(buf), "def(");
    for (size_t i = 0; i < count && used < sizeof(buf); i++)
        used += (size_t)snprintf(buf + used, sizeof(buf) - used, "%s%s", i ? "," : "", params[i]);
    if (used < sizeof(buf)) used += (size_t)snprintf(buf + used, sizeof(buf) - used, ")->%s", result);
    return used < sizeof(buf) ? type_intern(buf, used) : NULL;
}

static const char *dict_type_for(const char *key, const char *value) {
    if (!key || !value || (strcmp(key, "string") != 0 && strcmp(key, "int") != 0 && !tuple_key_ok(key))) return NULL;
    char buf[512];
    int n = snprintf(buf, sizeof(buf), "dict[%s,%s]", key, value);
    if (n <= 0 || (size_t)n >= sizeof(buf)) return NULL;
    const char *t = type_intern(buf, (size_t)n);
    return is_dict_type(t) ? t : NULL;
}



/* int -> float, int -> float32, float32 -> float, and float -> float32 (rounded, like NumPy) */
static int assignable(const char *dst, const char *src) {
    if (!dst || !src) return 0;
    if (strcmp(dst, src) == 0) return 1;
    if (machine_widens(src, dst)) return 1;
    return is_float_type(dst) && is_numeric(src);
}

static void error_type(Semantic *s, const char *message) {
    report("semantic error: %s\n", message);
    s->had_error = 1;
}

static const AstNode *find_function(const Semantic *s, const char *name) {
    for (size_t i = 0; i < s->program->child_count; i++) {
        const AstNode *fn = s->program->children[i];
        if (fn->kind == AST_FUNCTION && fn->text && strcmp(fn->text, name) == 0) return fn;
    }
    return NULL;
}

static const AstNode *find_class(const Semantic *s, const char *name) {
    for (size_t i = 0; i < s->program->child_count; i++) {
        const AstNode *cls = s->program->children[i];
        if (cls->kind == AST_CLASS && cls->text && strcmp(cls->text, name) == 0) return cls;
    }
    return NULL;
}

static const AstNode *find_field(const AstNode *cls, const char *name) {
    if (!cls || cls->kind != AST_CLASS) return NULL;
    for (size_t i = 0; i < cls->child_count; i++) {
        const AstNode *field = cls->children[i];
        if (field->kind == AST_FIELD && field->text && strcmp(field->text, name) == 0) return field;
    }
    return NULL;
}

static int is_known_type(const Semantic *s, const char *type) {
    if (!type) return 0;
    if (strcmp(type, "bigint") == 0 || strcmp(type, "bigfloat") == 0 || strcmp(type, "certfloat") == 0) return 1;
    if (strcmp(type, "measure") == 0) return 1;                           /* V0.53 */
    if (strcmp(type, "json") == 0) return 1;                              /* V0.77 */
    if (is_big(type) || machine_bits(type) || is_ptr_type(type)) return 1;
    if (strcmp(type, "int") == 0 || strcmp(type, "float") == 0 || strcmp(type, "float32") == 0 ||
        strcmp(type, "bool") == 0 || strcmp(type, "string") == 0 || is_matrix_type(type)) {
        return 1;
    }
    if (is_list_type(type)) return is_known_type(s, list_element_type(type));          /* V0.74: list[Point] */
    if (is_fn_type(type)) {                                                             /* V0.75: def(float) -> float */
        const char *params[16], *result;
        size_t count;
        if (!fn_type_parts(type, params, 16, &count, &result)) return 0;
        for (size_t i = 0; i < count; i++) if (!is_known_type(s, params[i])) return 0;
        return strcmp(result, "void") == 0 || is_known_type(s, result);
    }
    if (is_tuple_type(type)) {                                                         /* V0.76: tuple[int, string] */
        const char *parts[16];
        size_t count;
        if (!tuple_parts(type, parts, 16, &count)) return 0;
        for (size_t i = 0; i < count; i++) if (strcmp(parts[i], "void") == 0 || !is_known_type(s, parts[i])) return 0;
        return 1;
    }
    if (is_dict_type(type)) return is_known_type(s, dict_value_type(type));
    return find_class(s, type) != NULL;
}

/* V0.76: (1, 2) where a tuple[float, float] is expected; return (1, 2) and return (1.5, 2.0) give tuple[float, float] */
static int tuple_converts(const char *dst, const char *src) {
    const char *a[16], *b[16];
    size_t na, nb;
    if (!tuple_parts(dst, a, 16, &na) || !tuple_parts(src, b, 16, &nb) || na != nb) return 0;
    for (size_t i = 0; i < na; i++) if (!assignable(a[i], b[i]) && !tuple_converts(a[i], b[i])) return 0;
    return 1;
}

/* < and > : numbers, booleans, texts, and tuples of them, element by element */
static int tuple_orderable(const char *t) {
    const char *parts[16];
    size_t count;
    if (!tuple_parts(t, parts, 16, &count)) return 0;
    for (size_t i = 0; i < count; i++) {
        const char *x = parts[i];
        if (!(strcmp(x, "string") == 0 || strcmp(x, "bool") == 0 || (is_numeric(x) && !is_big(x)) ||
              tuple_orderable(x))) return 0;
    }
    return 1;
}

/* == and != : numbers, booleans, texts, and tuples of them */
static int tuple_equality_ok(const char *t) {
    const char *parts[16];
    size_t count;
    if (!tuple_parts(t, parts, 16, &count)) return 0;
    for (size_t i = 0; i < count; i++) {
        const char *x = parts[i];
        if (!(strcmp(x, "string") == 0 || strcmp(x, "bool") == 0 || (is_numeric(x) && !is_big(x)) ||
              tuple_equality_ok(x))) return 0;
    }
    return 1;
}


/* CLAIR_V16_SUGGESTIONS */

/* Distance d'edition, limitee aux identifiants courts. */
static unsigned clair_v16_distance(const char *a, const char *b) {
    size_t na = strlen(a), nb = strlen(b);
    if (na > 48 || nb > 48) return 99;

    unsigned prev[49], curr[49];

    for (size_t j = 0; j <= nb; ++j)
        prev[j] = (unsigned)j;

    for (size_t i = 1; i <= na; ++i) {
        curr[0] = (unsigned)i;

        for (size_t j = 1; j <= nb; ++j) {
            unsigned cost = a[i-1] != b[j-1];
            unsigned del = prev[j] + 1;
            unsigned ins = curr[j-1] + 1;
            unsigned sub = prev[j-1] + cost;

            unsigned v = del < ins ? del : ins;
            curr[j] = v < sub ? v : sub;
        }

        for (size_t j = 0; j <= nb; ++j)
            prev[j] = curr[j];
    }

    return prev[nb];
}

/* Les variables hors portee ont deja quitte s->vars. */
static const char *clair_v16_suggest(
    const Semantic *s, const char *name
) {
    if (!name || !*name) return NULL;

    size_t n = strlen(name);
    if (n < 3 || n > 48) return NULL;

    unsigned limit = n < 5 ? 1 : 2;
    unsigned best_distance = 99;
    const char *best = NULL;
    int ambiguous = 0;

    for (size_t i = s->var_count; i > 0; --i) {
        const char *candidate = s->vars[i-1].name;
        if (!candidate) continue;

        unsigned d = clair_v16_distance(name, candidate);
        if (d == 0 || d > limit) continue;

        if (d < best_distance) {
            best_distance = d;
            best = candidate;
            ambiguous = 0;
        } else if (d == best_distance &&
                   best && strcmp(best, candidate) != 0) {
            ambiguous = 1;
        }
    }

    return ambiguous ? NULL : best;
}

static const char *find_var(const Semantic *s, const char *name) {
    for (size_t i = s->var_count; i > 0; i--) {
        if (strcmp(s->vars[i - 1].name, name) == 0) return s->vars[i - 1].type;
    }
    return NULL;
}

static int add_var(Semantic *s, const char *name, const char *type) {
    for (size_t i = s->var_count; i > 0; i--) {
        const VarSymbol *v = &s->vars[i - 1];
        if (v->depth != s->depth) break;
        if (strcmp(v->name, name) == 0) {
            report("semantic error: variable '%s' is already declared in this scope\n", name);
            s->had_error = 1;
            return 0;
        }
    }

    if (s->var_count == s->var_capacity) {
        size_t cap = s->var_capacity ? s->var_capacity * 2 : 16;
        VarSymbol *vars = realloc(s->vars, cap * sizeof(*vars));
        if (!vars) return 0;
        s->vars = vars;
        s->var_capacity = cap;
    }

    char *copy = malloc(strlen(name) + 1);
    if (!copy) return 0;
    strcpy(copy, name);
    s->vars[s->var_count++] = (VarSymbol){ copy, type, s->depth };
    return 1;
}

static void enter_scope(Semantic *s) { s->depth++; }

static void leave_scope(Semantic *s) {
    while (s->var_count > 0 && s->vars[s->var_count - 1].depth == s->depth) {
        free(s->vars[s->var_count - 1].name);
        s->var_count--;
    }
    if (s->depth > 0) s->depth--;
}

static const char *expr_type(Semantic *s, AstNode *n);
static const char *expr_type_expected(Semantic *s, AstNode *n, const char *expected);
static const char *check_choice(Semantic *s, AstNode *n, const char *expected);
static int is_json(const char *t);                                                          /* V0.77 */
static int js_from_ok(const char *t, int depth);
static int js_to_ok(const char *t, int depth);
static int js_wrap(AstNode *n, const char *name, const char *type);
static const char *check_json_literal(Semantic *s, AstNode *n);
static const char *check_json_binary(Semantic *s, AstNode *n, const char *left, const char *right);

static const char *check_list_literal_as(Semantic *s, AstNode *n, const char *list_type) {
    const char *element_type = list_element_type(list_type);
    if (!element_type) return NULL;

    for (size_t i = 0; i < n->child_count; i++) {
        const char *item = expr_type_expected(s, n->children[i], element_type);
        if (!item || !assignable(element_type, item)) {
            report("semantic error: %s literal expects %s elements, got %s\n",
                    list_type, element_type, item ? item : "invalid");
            s->had_error = 1;
            return NULL;
        }
    }

    set_type(n, list_type);
    return n->type_name;
}

static const char *infer_list_literal(Semantic *s, AstNode *n) {
    if (n->child_count == 0) {
        error_type(s, "empty list literal requires an expected list type");
        return NULL;
    }

    const char *element = expr_type(s, n->children[0]);
    if (!element || !list_type_for_element(element)) {         /* V0.74: [[1, 2], [3]], [p, q] too */
        report("semantic error: unsupported list element type %s\n",
                element ? element : "invalid");
        s->had_error = 1;
        return NULL;
    }

    for (size_t i = 1; i < n->child_count; i++) {
        const char *item = expr_type(s, n->children[i]);
        if (!item) return NULL;

        if (is_numeric(element) && is_numeric(item)) {
            /* [1, 2.5] is a list[float], [b, 300] with b a u8 a list[int] */
            const char *meet = numeric_result(element, item);
            if (!meet) {
                mix_error(s, "a list literal", element, item);
                return NULL;
            }
            element = meet;
            continue;
        }

        if (strcmp(item, element) != 0) {
            report("semantic error: list literal mixes incompatible element types %s and %s\n",
                    element, item);
            s->had_error = 1;
            return NULL;
        }
    }

    const char *list_type = list_type_for_element(element);
    if (!list_type) return NULL;
    set_type(n, list_type);
    return n->type_name;
}

static int key_fits(const char *key_type, const char *actual) {
    if (!actual) return 0;
    if (is_tuple_type(key_type)) return strcmp(actual, key_type) == 0;            /* V0.76: d[(x, y)] */
    return strcmp(key_type, "int") == 0 ? is_index_type(actual) : strcmp(actual, "string") == 0;
}

static const char *check_dict_literal_as(Semantic *s, AstNode *n, const char *dict_type) {
    const char *value_type = dict_value_type(dict_type);
    const char *key_type = dict_key_type(dict_type);
    if (!value_type || (n->child_count % 2) != 0) return NULL;

    for (size_t i = 0; i < n->child_count; i += 2) {
        const char *key = expr_type(s, n->children[i]);
        if (!key_fits(key_type, key)) {
            report("semantic error: dictionary literal keys must be %s, got %s\n", key_type,
                    key ? key : "invalid");
            s->had_error = 1;
            return NULL;
        }

        const char *value = expr_type_expected(s, n->children[i + 1], value_type);
        if (!value || !assignable(value_type, value)) {
            report("semantic error: %s literal expects %s values, got %s\n",
                    dict_type, value_type, value ? value : "invalid");
            s->had_error = 1;
            return NULL;
        }
    }

    set_type(n, dict_type);
    return n->type_name;
}

static const char *infer_dict_literal(Semantic *s, AstNode *n) {
    if (n->child_count == 0) {
        error_type(s, "empty dictionary literal requires an expected dictionary type");
        return NULL;
    }
    if ((n->child_count % 2) != 0) {
        error_type(s, "invalid dictionary literal");
        return NULL;
    }

    const char *first_key = expr_type(s, n->children[0]);
    const char *key_type = first_key && is_index_type(first_key) ? "int" : "string";    /* V0.74: {1: "un"} */
    if (!key_fits(key_type, first_key)) {
        report("semantic error: dictionary literal keys must be string or int, got %s\n",
                first_key ? first_key : "invalid");
        s->had_error = 1;
        return NULL;
    }

    const char *value_type = expr_type(s, n->children[1]);
    if (!value_type || !dict_type_for(key_type, value_type)) {
        report("semantic error: unsupported dictionary value type %s\n",
                value_type ? value_type : "invalid");
        s->had_error = 1;
        return NULL;
    }

    int numeric_float = strcmp(value_type, "float") == 0;
    for (size_t i = 2; i < n->child_count; i += 2) {
        const char *key = expr_type(s, n->children[i]);
        if (!key_fits(key_type, key)) {
            report("semantic error: dictionary literal keys must be %s, got %s\n", key_type,
                    key ? key : "invalid");
            s->had_error = 1;
            return NULL;
        }

        const char *value = expr_type(s, n->children[i + 1]);
        if (!value) return NULL;

        if (is_numeric(value_type) && is_numeric(value)) {
            if (strcmp(value, "float") == 0) numeric_float = 1;
            continue;
        }

        if (strcmp(value, value_type) != 0) {
            if (!sem_quiet) fprintf(stderr,
                    "semantic error: dictionary literal mixes incompatible value types %s and %s\n",
                    value_type, value);
            s->had_error = 1;
            return NULL;
        }
    }

    if (is_numeric(value_type) && numeric_float) value_type = "float";
    const char *dict_type = dict_type_for(key_type, value_type);
    if (!dict_type) return NULL;
    set_type(n, dict_type);
    return n->type_name;
}


/*
 * Built-in math functions and conversions.  A user function with the same
 * name wins (checked by the caller first), as in Python where a def shadows
 * a builtin.  Accepted calls are renamed "@name" so code generation can tell
 * them apart from user functions.
 *
 * Returns 1 when `n` is a valid builtin call, -1 when it is a builtin used
 * wrongly (error already reported), 0 when the name is not a builtin.
 */
static int check_matrix_builtin(Semantic *s, AstNode *n) {
    const char *name = n->text;
    if (strcmp(name, "matrix") == 0) {
        error_type(s, "matrix() needs its type from context, e.g. let m: matrix[float] = matrix(2, 3)");
        return -1;
    }
    if (strcmp(name, "rows") != 0 && strcmp(name, "cols") != 0) return 0;
    if (n->child_count != 1) {
        report("semantic error: %s() expects 1 argument, got %zu\n", name, n->child_count);
        s->had_error = 1;
        return -1;
    }
    const char *t = expr_type(s, n->children[0]);
    if (!t) return -1;
    if (!is_matrix_type(t)) {
        report("semantic error: %s() expects a matrix, got %s\n", name, t);
        s->had_error = 1;
        return -1;
    }
    char *renamed = malloc(strlen(name) + 2);
    if (!renamed) return -1;
    renamed[0] = '@';
    strcpy(renamed + 1, name);
    free(n->text);
    n->text = renamed;
    set_type(n, "int");
    return 1;
}

static int is_int_literal(const AstNode *n);
static const char *type_int_literal(Semantic *s, AstNode *n, const char *type);
static const char *machine_literal(Semantic *s, AstNode *n, const char *type);

/* 0.5 or -0.5 written directly in the program */
static int is_float_literal(const AstNode *n) {
    if (!n) return 0;
    if (n->kind == AST_FLOAT) return 1;
    return n->kind == AST_UNARY && n->text && strcmp(n->text, "-") == 0 && n->child_count == 1 &&
           n->children[0]->kind == AST_FLOAT;
}

/* next to a float32, a number written in the program is a float32 (like a Python number with NumPy) */
static int set_float32_literal(AstNode *n) {
    if (n->kind == AST_UNARY && !set_type(n->children[0], "float32")) return 0;
    return set_type(n, "float32");
}
static const char *big_common_type(Semantic *s, AstNode *n, const char *what, const char *left, const char *right);

/*
 * Random numbers, like Python's random module (same draws for the same seed):
 *   seed(n), random(), randint(a, b), uniform(a, b), gauss(mu, sigma),
 *   shuffle(xs), choice(xs).
 * 1 when n is one of them (renamed @random...), 0 otherwise, -1 on error.
 */
static int check_random_call(Semantic *s, AstNode *n) {
    static const struct { const char *name; size_t args; const char *kind; } calls[] = {
        { "seed", 1, "int" }, { "random", 0, "" }, { "randint", 2, "int" }, { "uniform", 2, "number" },
        { "gauss", 2, "number" }, { "shuffle", 1, "list" }, { "choice", 1, "list" },
    };
    size_t c = 0, count = sizeof(calls) / sizeof(calls[0]);
    while (c < count && strcmp(n->text, calls[c].name) != 0) c++;
    if (c == count) return 0;
    if (n->child_count != calls[c].args) {
        report("semantic error: %s() expects %zu argument(s), got %zu\n", calls[c].name, calls[c].args,
                n->child_count);
        s->had_error = 1;
        return -1;
    }
    const char *result = "float", *element = NULL;
    for (size_t i = 0; i < n->child_count; i++) {
        const char *t = expr_type(s, n->children[i]);
        if (!t) return -1;
        int ok = strcmp(calls[c].kind, "int") == 0 ? is_index_type(t)
               : strcmp(calls[c].kind, "number") == 0 ? is_numeric(t) && !is_big(t)
               : is_list_type(t);
        if (!ok) {
            report("semantic error: argument %zu of %s() expects %s, got %s\n", i + 1, calls[c].name,
                    strcmp(calls[c].kind, "list") == 0 ? "a list" : strcmp(calls[c].kind, "int") == 0 ? "an int"
                                                                                                    : "a number", t);
            s->had_error = 1;
            return -1;
        }
        if (strcmp(calls[c].kind, "list") == 0) element = list_element_type(t);
    }
    if (strcmp(calls[c].name, "seed") == 0 || strcmp(calls[c].name, "randint") == 0 ||
        strcmp(calls[c].name, "shuffle") == 0) result = "int";
    if (strcmp(calls[c].name, "choice") == 0) result = element;
    char *renamed = malloc(strlen(calls[c].name) + 2);
    if (!renamed) return -1;
    renamed[0] = '@';
    strcpy(renamed + 1, calls[c].name);
    free(n->text);
    n->text = renamed;
    return set_type(n, result) ? 1 : -1;
}

/*
 * V0.45 : mathematics of big numbers, the same names as for float:
 *   sqrt exp log log10 log2 sin cos tan asin acos atan sinh cosh tanh (bigfloat -> bigfloat)
 *   atan2(y, x), hypot(x, y), pow(x, y) with a bigfloat (the other: bigfloat, int, float, bigint)
 *   floor, ceil (bigfloat -> bigint), abs, pow(b, k) and pow(b, e, m) of bigint, isqrt, gcd,
 *   pi(digits), int(b), float(b).  Renamed @bn_<name>; 0 when the call is not about big numbers.
 */
static int is_dyn_type(const char *t) { return t && (!strcmp(t, "bigint") || !strcmp(t, "bigfloat")); }
static int to_bigfloat_ok(const char *t) {
    return t && (!strcmp(t, "bigfloat") || !strcmp(t, "bigint") || is_index_type(t) || is_float_type(t));
}
static int check_bignum_call(Semantic *s, AstNode *n) {
    static const char *const unary[] = { "sqrt", "exp", "log", "log10", "log2", "sin", "cos", "tan", "asin", "acos",
                                         "atan", "sinh", "cosh", "tanh", NULL };
    static const char *const others[] = { "floor", "ceil", "abs", "pow", "atan2", "hypot", "isqrt", "gcd", "pi",
                                          "int", "float", NULL };
    const char *name = n->text;
    int is_unary = 0, known = 0;
    for (size_t i = 0; unary[i]; i++) if (!strcmp(name, unary[i])) is_unary = known = 1;
    for (size_t i = 0; others[i]; i++) if (!strcmp(name, others[i])) known = 1;
    if (!known) return 0;
    int own = !strcmp(name, "isqrt") || !strcmp(name, "gcd") || !strcmp(name, "pi");
    if (n->child_count == 0 || n->child_count > 3) {
        if (!own) return 0;
        report("semantic error: %s() expects %s\n", name, !strcmp(name, "gcd") ? "2 arguments" : "1 argument");
        s->had_error = 1;
        return -1;
    }
    const char *t[3] = { NULL, NULL, NULL };
    int any_dyn = 0, any_float = 0, any_bigint = 0;
    for (size_t i = 0; i < n->child_count; i++) {
        t[i] = expr_type(s, n->children[i]);
        if (!t[i]) return -1;
        any_dyn |= is_dyn_type(t[i]);
        any_float |= !strcmp(t[i], "bigfloat");
        any_bigint |= !strcmp(t[i], "bigint");
    }
    if (!any_dyn && !own) return 0;
    const char *result = NULL;
    size_t argc = n->child_count;
    #define BN_FAIL(...) do { report("semantic error: " __VA_ARGS__); s->had_error = 1; return -1; } while (0)
    if (is_unary) {
        if (argc != 1) BN_FAIL("%s() expects 1 argument, got %zu\n", name, argc);
        if (strcmp(t[0], "bigfloat") != 0)
            BN_FAIL("%s() of a %s: convert it first, e.g. %s(bigfloat(x, 50))\n", name, t[0], name);
        result = "bigfloat";
    } else if (!strcmp(name, "floor") || !strcmp(name, "ceil")) {
        if (argc != 1) BN_FAIL("%s() expects 1 argument, got %zu\n", name, argc);
        result = "bigint";
    } else if (!strcmp(name, "abs")) {
        if (argc != 1) BN_FAIL("abs() expects 1 argument, got %zu\n", argc);
        result = t[0];
    } else if (!strcmp(name, "int") || !strcmp(name, "float")) {
        if (argc != 1) BN_FAIL("%s() expects 1 argument, got %zu\n", name, argc);
        result = name[0] == 'i' ? "int" : "float";
    } else if (!strcmp(name, "atan2") || !strcmp(name, "hypot")) {
        if (argc != 2) BN_FAIL("%s() expects 2 arguments, got %zu\n", name, argc);
        if (!any_float || !to_bigfloat_ok(t[0]) || !to_bigfloat_ok(t[1]))
            BN_FAIL("%s() of big numbers needs a bigfloat, got %s(%s, %s)\n", name, name, t[0], t[1]);
        result = "bigfloat";
    } else if (!strcmp(name, "pow")) {
        if (argc == 3) {
            for (size_t i = 0; i < 3; i++)
                if (strcmp(t[i], "bigint") != 0 && !is_index_type(t[i]))
                    BN_FAIL("pow(b, e, m) works on bigint and int, got pow(%s, %s, %s)\n", t[0], t[1], t[2]);
            result = "bigint";
        } else if (argc == 2 && any_float) {
            if (!to_bigfloat_ok(t[0]) || !to_bigfloat_ok(t[1]))
                BN_FAIL("pow() cannot use %s and %s\n", t[0], t[1]);
            result = "bigfloat";
        } else if (argc == 2 && !strcmp(t[0], "bigint") && is_index_type(t[1])) {
            result = "bigint";
        } else BN_FAIL("pow() of a bigint expects pow(bigint, int), got pow(%s, %s)\n", t[0], argc > 1 ? t[1] : "?");
    } else if (!strcmp(name, "isqrt")) {
        if (argc != 1) BN_FAIL("isqrt() expects 1 argument, got %zu\n", argc);
        if (strcmp(t[0], "bigint") != 0 && !is_index_type(t[0])) BN_FAIL("isqrt() expects an int or a bigint, got %s\n", t[0]);
        result = any_bigint ? "bigint" : "int";
    } else if (!strcmp(name, "gcd")) {
        if (argc != 2) BN_FAIL("gcd() expects 2 arguments, got %zu\n", argc);
        for (size_t i = 0; i < 2; i++)
            if (strcmp(t[i], "bigint") != 0 && !is_index_type(t[i])) BN_FAIL("gcd() expects int or bigint, got %s\n", t[i]);
        result = any_bigint ? "bigint" : "int";
    } else if (!strcmp(name, "pi")) {
        if (argc != 1 || !is_index_type(t[0])) BN_FAIL("pi() expects the number of digits, e.g. pi(50)\n");
        result = "bigfloat";
    }
    #undef BN_FAIL
    if (!result) return 0;
    char *renamed = malloc(strlen(name) + 5);
    if (!renamed) return -1;
    strcpy(renamed, "@bn_");
    strcat(renamed, name);
    free(n->text);
    n->text = renamed;
    return set_type(n, result) ? 1 : -1;
}

/*
 * format(x, "spec"): the common part of Python's format mini-language,
 * [width][.precision][f|e|g|d]. 1 when spec is valid for a value of type t.
 */
static int format_spec_ok(const char *spec, const char *t, const char **why) {
    const char *p = spec;
    int width = 0, precision = -1;
    while (*p >= '0' && *p <= '9') { width = width * 10 + (*p - '0'); if (width > 1000) break; p++; }
    if (*p == '.') {
        p++;
        if (*p < '0' || *p > '9') { *why = "a precision needs digits, e.g. \".3f\""; return 0; }
        precision = 0;
        while (*p >= '0' && *p <= '9') { precision = precision * 10 + (*p - '0'); if (precision > 1000) break; p++; }
    }
    char kind = *p ? *p++ : 0;
    if (width > 1000 || precision > 1000) { *why = "width and precision go up to 1000"; return 0; }
    if (*p || (kind && !strchr("fegd", kind))) {
        *why = "write [width][.precision] then f, e, g or d, e.g. \".9f\", \"10.3e\", \"5d\"";
        return 0;
    }
    if (kind == 'd' && !machine_bits(t)) { *why = "'d' writes an integer: use .Nf for a float"; return 0; }
    if (kind == 'd' && precision >= 0) { *why = "'d' has no precision"; return 0; }
    if (!kind && precision >= 0) { *why = "say how to write it: \".3f\", \".3e\" or \".3g\""; return 0; }
    if (!kind && !machine_bits(t) && width) { *why = "say how to write the float: \"10f\", \"10e\" or \"10g\""; return 0; }
    return 1;
}

/*
 * V0.81: f"{x}", f"{x:.2f}", f"{x!r}" (parsed into @fstring by the parser): each value is a text, a
 * number, a bool, a bigint, a bigfloat, a measure or a json value; a list, a dictionary or a tuple is
 * written through json, as Python writes it ([1, 2], {'a': 1}, (1, 'a')).  A format written in the
 * program is checked here; one computed while the program runs is checked then.
 */
static const char *check_fstring(Semantic *s, AstNode *n);

static int fstring_piece_ok(Semantic *s, AstNode *piece) {
    if (piece->kind == AST_STRING) return set_type(piece, "string");
    if (piece->kind != AST_CALL || piece->child_count < 1) return 0;
    AstNode *x = piece->children[0];
    const char *t = expr_type(s, x);
    if (!t) return 0;
    char message[400];
    if (is_list_type(t) || is_dict_type(t) || is_tuple_type(t)) {
        if (!js_from_ok(t, 0)) {
            snprintf(message, sizeof(message), "an f-string cannot write %s: write its parts, e.g. {xs[0]}", shown_type(t));
            error_type(s, message);
            return 0;
        }
        if (is_tuple_type(t)) {                        /* (1, 'a') and not [1, 'a'] */
            char *renamed = malloc(strlen(piece->text) + 3);
            if (!renamed) return 0;
            strcpy(renamed, piece->text);
            strcat(renamed, "_t");
            free(piece->text);
            piece->text = renamed;
        }
        if (!js_wrap(x, "@js_of", "json")) return 0;
        t = "json";
    }
    char kind = strcmp(t, "string") == 0 ? 's' : strcmp(t, "bool") == 0 ? 'i' : is_float_type(t) ? 'f' :
                machine_bits(t) ? 'i' : strcmp(t, "bigint") == 0 ? 'B' : strcmp(t, "bigfloat") == 0 ? 'F' :
                is_measure(t) ? 'm' : is_json(t) ? 'j' : 0;
    if (!kind) {
        if (find_class(s, t)) snprintf(message, sizeof(message), "an f-string cannot write an object %s: write its fields, "
                                       "e.g. {p.nom}", t);
        else snprintf(message, sizeof(message), "an f-string cannot write %s%s", shown_type(t),
                      is_big(t) ? " (bigint(x) can be written)" : "");
        error_type(s, message);
        return 0;
    }
    if (piece->child_count < 2) return 1;
    AstNode *spec = piece->children[1];
    const char *st = expr_type(s, spec);
    if (!st) return 0;
    if (strcmp(st, "string") != 0) {
        error_type(s, "the format after : in an f-string is a text, e.g. f\"{x:.2f}\" or f\"{x:{largeur}}\"");
        return 0;
    }
    if (spec->kind != AST_STRING) {
        if (kind == 'm') {
            error_type(s, "the format of a measure is written in the program, e.g. f\"{g:.3f}\"");
            return 0;
        }
        return 1;
    }
    if (!spec->text[0]) {                              /* f"{x:}" is f"{x}" */
        ast_free(spec);
        piece->child_count = 1;
        return 1;
    }
    const char *why = NULL;
    int text = strncmp(piece->text, "@fval", 5) != 0;  /* !r and !s: the format is the one of a text */
    if (kind == 'm' && !text) {
        if (!format_spec_ok(spec->text, "float", &why)) {
            snprintf(message, sizeof(message), "format \"%s\" of a measure: %s", spec->text, why);
            error_type(s, message);
            return 0;
        }
        return 1;
    }
    ClairFmtSpec f;
    if (clair_fmt_parse(spec->text, &f, &why) && !(kind == 'j' && !text))
        why = clair_fmt_check(&f, text ? 's' : kind);
    if (why) {
        snprintf(message, sizeof(message), "format \"%s\": %s", spec->text, why);
        error_type(s, message);
        return 0;
    }
    return 1;
}

static const char *check_fstring(Semantic *s, AstNode *n) {
    for (size_t i = 0; i < n->child_count; i++) {
        if (!fstring_piece_ok(s, n->children[i])) {
            s->had_error = 1;
            return NULL;
        }
    }
    return set_type(n, "string") ? n->type_name : NULL;
}

/* str(xs), repr(x), format(x, spec): an f-string of one value, f"{x}", f"{x!r}", f"{x:{spec}}" */
static const char *to_fstring(Semantic *s, AstNode *n, const char *piece_name, size_t count) {
    AstNode *piece = ast_new(AST_CALL, piece_name, strlen(piece_name));
    if (!piece) return NULL;
    piece->line = n->line;
    piece->file = n->file;
    for (size_t i = 0; i < count; i++) {
        if (!ast_add_child(piece, n->children[i])) return NULL;
    }
    n->child_count = 0;
    free(n->text);
    n->text = malloc(9);
    if (!n->text) return NULL;
    strcpy(n->text, "@fstring");
    if (!ast_add_child(n, piece)) return NULL;
    return check_fstring(s, n);
}

/*
 * str(x) -> string, like Python (int, float, float32, u8 .. u64, bool, string, bigint, bigfloat)
 * format(x, "spec") -> string, spec written in the program: format(e, ".9f"), format(n, "5d")
 * 1 when n is one of them (renamed @str, @format), 0 otherwise, -1 on error.
 */
static int check_format_call(Semantic *s, AstNode *n) {
    int is_str = strcmp(n->text, "str") == 0, is_format = strcmp(n->text, "format") == 0;
    if (strcmp(n->text, "repr") == 0) {                                  /* V0.81: repr(x), as f"{x!r}" */
        if (n->child_count != 1) {
            report("semantic error: repr() expects 1 argument, got %zu\n", n->child_count);
            s->had_error = 1;
            return -1;
        }
        return to_fstring(s, n, "@frepr", 1) ? 1 : -1;
    }
    if (!is_str && !is_format) return 0;
    size_t want = is_str ? 1 : 2;
    if (n->child_count != want) {
        report("semantic error: %s() expects %zu argument(s), got %zu\n", n->text, want, n->child_count);
        s->had_error = 1;
        return -1;
    }
    const char *t = expr_type(s, n->children[0]);
    if (!t) return -1;
    int number = is_numeric(t) || is_measure(t);                          /* V0.53: str(m), format(m, ".3f") */
    int text = strcmp(t, "string") == 0 || strcmp(t, "bool") == 0 ||
               strcmp(t, "bigint") == 0 || strcmp(t, "bigfloat") == 0;
    /* V0.81: str(xs) of a list, a dictionary, a tuple ([1, 2]) */
    if (is_str && !number && !text && (is_list_type(t) || is_dict_type(t) || is_tuple_type(t)))
        return to_fstring(s, n, "@fval", 1) ? 1 : -1;
    /* V0.81: format(x, spec) is f"{x:{spec}}": all the format of Python, a text, a spec computed */
    if (is_format) {
        const AstNode *spec = n->children[1];
        const char *why = NULL;
        int old = number && spec->kind == AST_STRING && spec->text && !is_big(t) &&
                  format_spec_ok(spec->text, is_measure(t) ? "float" : t, &why);
        if (!old && !(is_measure(t) && spec->kind == AST_STRING)) return to_fstring(s, n, "@fval", 2) ? 1 : -1;
    }
    if (!number && !(is_str && text)) {
        report("semantic error: %s() cannot write %s\n", n->text, t);
        s->had_error = 1;
        return -1;
    }
    if (is_format) {
        const AstNode *spec = n->children[1];
        const char *why = NULL;
        if (spec->kind != AST_STRING || !spec->text) {
            report("semantic error: argument 2 of format() must be written in the program, e.g. format(x, \".3f\")\n");
            s->had_error = 1;
            return -1;
        }
        if (!set_type((AstNode *)spec, "string")) return -1;
        if (!format_spec_ok(spec->text, is_measure(t) ? "float" : t, &why)) {
            report("semantic error: format(x, \"%s\"): %s\n", spec->text, why);
            s->had_error = 1;
            return -1;
        }
    }
    char *renamed = malloc(strlen(n->text) + 2);
    if (!renamed) return -1;
    renamed[0] = '@';
    strcpy(renamed + 1, n->text);
    free(n->text);
    n->text = renamed;
    return set_type(n, "string") ? 1 : -1;
}

/*
 * Files and text:
 *   load_csv(path) -> matrix[float], load_csv(path, "float32" / "int") -> matrix[...]
 *   save_csv(path, m), read_lines(path) -> list[string],
 *   split(s) / split(s, sep) -> list[string], strip(s) -> string.
 * 1 when n is one of them (renamed @load_csv...), 0 otherwise, -1 on error.
 */
/*
 * V0.73: what a call of fn gives.  A function without -> type is guessed first
 * (guess_return_types): while it is not known yet, reading a body that calls it
 * stops there (blocked), or goes on with the guess of the previous round.
 */
static const char *call_result_type(Semantic *s, const AstNode *fn, const AstNode *call) {
    if (!fn->type_name || strcmp(fn->type_name, "@infer") != 0) return fn->type_name;
    if (s->probing) {
        /* V0.74: f(x) alone on its line needs no type (def feuilles(n: Noeud) { ... feuilles(e) }) */
        if (call == s->void_ok) return "void";
        for (size_t i = 0; i < s->infer_count; i++) {
            if (s->infer[i].fn == fn && s->infer[i].type) { s->probe_tentative = 1; return s->infer[i].type; }
        }
        if (fn == s->probe_fn && s->probe_type) { s->probe_tentative = 1; return s->probe_type; }
        s->probe_blocked = 1;
        return NULL;
    }
    report("semantic error: what %s() gives back cannot be guessed, it depends on itself: "
           "write its type, def %s(...) -> type\n", shown_name(fn->text), shown_name(fn->text));
    s->had_error = 1;
    return NULL;
}

/* V0.72: n becomes the call @tx_name of the text runtime (src/clair_text_rt.c), of that type */
static const char *to_text_call(AstNode *n, const char *name, const char *type) {
    char *text = malloc(strlen(name) + 5);
    if (!text) return NULL;
    strcpy(text, "@tx_");
    strcat(text, name);
    free(n->text);
    n->text = text;
    n->kind = AST_CALL;
    return set_type(n, type) ? n->type_name : NULL;
}

/*
 * V0.72: s.lower(), s.split(","), ", ".join(xs)... (children: the text, then the
 * arguments), checked with the table of src/text_methods.h.
 */
static const char *check_text_method(Semantic *s, AstNode *n) {
    const TextMethod *m = text_method(n->text);
    if (!m) {
        report("semantic error: a string has no method '%s'\n", n->text);
        s->had_error = 1;
        return NULL;
    }
    size_t given = n->child_count - 1;
    if ((int)given < m->min || (int)given > m->max) {
        if (m->min == m->max) report("semantic error: %s() expects %d argument(s), got %zu\n", m->name, m->min, given);
        else report("semantic error: %s() expects %d to %d arguments, got %zu\n", m->name, m->min, m->max, given);
        s->had_error = 1;
        return NULL;
    }
    for (size_t i = 0; i < given; i++) {
        const char *expected = m->args[i];
        const char *actual = expr_type_expected(s, n->children[i + 1], expected);
        int ok = actual && (strcmp(expected, "int") == 0 ? is_index_type(actual) : assignable(expected, actual));
        if (!ok) {
            report("semantic error: argument %zu of %s() expects %s, got %s\n", i + 1, m->name, expected,
                   actual ? actual : "invalid");
            s->had_error = 1;
            return NULL;
        }
    }
    return to_text_call(n, m->name, m->result);
}

static int check_text_call(Semantic *s, AstNode *n) {
    static const char *const names[] = { "load_csv", "save_csv", "read_lines", "split", "strip", NULL };
    size_t c = 0;
    while (names[c] && strcmp(n->text, names[c]) != 0) c++;
    if (!names[c]) return 0;
    const char *name = names[c], *result = NULL;
    size_t min = 1, max = 1;
    if (strcmp(name, "load_csv") == 0 || strcmp(name, "split") == 0) max = 2;
    if (strcmp(name, "save_csv") == 0) min = max = 2;
    if (strcmp(name, "read_lines") == 0) min = 0;      /* read_lines(): the standard input (V0.46) */
    if (n->child_count < min || n->child_count > max) {
        if (min == max) report("semantic error: %s() expects %zu argument(s), got %zu\n", name, min, n->child_count);
        else report("semantic error: %s() expects %zu or %zu arguments, got %zu\n", name, min, max, n->child_count);
        s->had_error = 1;
        return -1;
    }
    const char *t0 = n->child_count ? expr_type(s, n->children[0]) : "string";
    if (!t0) return -1;
    if (strcmp(t0, "string") != 0) {
        report("semantic error: argument 1 of %s() expects a string, got %s\n", name, t0);
        s->had_error = 1;
        return -1;
    }
    if (strcmp(name, "load_csv") == 0) {
        result = "matrix[float]";
        if (n->child_count == 2) {
            const AstNode *kind = n->children[1];
            const char *text = kind->kind == AST_STRING ? kind->text : NULL;
            if (text && strcmp(text, "float") == 0) result = "matrix[float]";
            else if (text && strcmp(text, "float32") == 0) result = "matrix[float32]";
            else if (text && strcmp(text, "int") == 0) result = "matrix[int]";
            else {
                report("semantic error: argument 2 of load_csv() must be written \"float\", \"float32\" or \"int\"\n");
                s->had_error = 1;
                return -1;
            }
            if (!expr_type(s, n->children[1])) return -1;
        }
    } else if (strcmp(name, "save_csv") == 0) {
        const char *t1 = expr_type(s, n->children[1]);
        if (!t1) return -1;
        if (strcmp(t1, "matrix[float]") != 0 && strcmp(t1, "matrix[float32]") != 0 && strcmp(t1, "matrix[int]") != 0) {
            report("semantic error: argument 2 of save_csv() expects matrix[float], matrix[float32] or "
                            "matrix[int], got %s\n", t1);
            s->had_error = 1;
            return -1;
        }
        result = "int";
    } else if (strcmp(name, "split") == 0) {
        if (n->child_count == 2) {
            const char *t1 = expr_type(s, n->children[1]);
            if (!t1) return -1;
            if (strcmp(t1, "string") != 0) {
                report("semantic error: argument 2 of split() expects a string, got %s\n", t1);
                s->had_error = 1;
                return -1;
            }
        }
        result = "list[string]";
    } else {
        result = strcmp(name, "read_lines") == 0 ? "list[string]" : "string";
    }
    char *renamed = malloc(strlen(name) + 2);
    if (!renamed) return -1;
    renamed[0] = '@';
    strcpy(renamed + 1, name);
    free(n->text);
    n->text = renamed;
    return set_type(n, result) ? 1 : -1;
}

/*
 * What the modules built into the compiler ask of their C part: web (V0.55,
 * src/clair_web.cl and clair_web_rt.c: the network, static/, data/, templates/,
 * PHP) and os (V0.56, src/clair_os.cl and clair_os_rt.c: programs, files,
 * folders, time).  Only the module itself calls them (__web_... from web.cl,
 * __os_... from os.cl); anywhere else these names are unknown.
 * 1 when n is one of them (renamed @__web_..., @__os_...), 0 otherwise, -1 on error.
 */
static int check_module_call(Semantic *s, AstNode *n) {
    static const struct { const char *name; size_t argc; const char *args[12]; const char *result; } calls[] = {
        { "__web_run", 2, { "int", "string" }, "int" },
        { "__web_text", 1, { "int" }, "string" },
        { "__web_pairs", 1, { "int" }, "dict[string,string]" },
        { "__web_reply", 4, { "int", "string", "string", "string" }, "int" },
        { "__web_static", 1, { "string" }, "int" },
        { "__web_render", 2, { "string", "dict[string,string]" }, "string" },
        { "__web_escape", 1, { "string" }, "string" },
        { "__web_quote", 1, { "string" }, "string" },
        { "__web_json", 1, { "string" }, "string" },
        { "__web_lower", 1, { "string" }, "string" },
        { "__web_is_number", 2, { "string", "int" }, "bool" },
        { "__web_data", 3, { "int", "string", "string" }, "string" },
        { "__web_keep", 2, { "string", "string" }, "int" },
        { "__web_session_cookie", 1, { "dict[string,string]" }, "string" },
        { "__web_hash_password", 1, { "string" }, "string" },
        { "__web_check_password", 2, { "string", "string" }, "bool" },
        { "__web_random", 1, { "int" }, "string" },
        { "__os_args", 0, { NULL }, "list[string]" },
        { "__os_error", 0, { NULL }, "string" },
        { "__os_env", 2, { "string", "string" }, "string" },
        { "__os_set_env", 2, { "string", "string" }, "bool" },
        { "__os_time", 1, { "int" }, "float" },
        { "__os_sleep", 1, { "float" }, "int" },
        { "__os_strftime", 2, { "string", "float" }, "string" },        /* V0.79 */
        { "__os_exit", 1, { "int" }, "int" },
        { "__os_listdir", 1, { "string" }, "list[string]" },
        { "__os_stat", 2, { "string", "int" }, "int" },
        { "__os_mkdir", 1, { "string" }, "bool" },
        { "__os_remove", 1, { "string" }, "bool" },
        { "__os_rename", 2, { "string", "string" }, "bool" },
        { "__os_copy_file", 2, { "string", "string" }, "bool" },
        { "__os_cwd", 0, { NULL }, "string" },
        { "__os_chdir", 1, { "string" }, "bool" },
        { "__os_which", 1, { "string" }, "string" },
        { "__os_path", 2, { "int", "string" }, "string" },
        { "__os_join", 2, { "string", "string" }, "string" },
        { "__os_start", 2, { "list[string]", "bool" }, "int" },
        { "__os_read", 2, { "int", "int" }, "string" },
        { "__os_write", 2, { "int", "string" }, "bool" },
        { "__os_close_input", 1, { "int" }, "bool" },
        { "__os_running", 1, { "int" }, "bool" },
        { "__os_stop", 1, { "int" }, "bool" },
        { "__os_wait", 2, { "int", "float" }, "int" },
        { "__plot_size", 2, { "int", "int" }, "int" },
        { "__plot_set", 2, { "int", "string" }, "int" },
        { "__plot_range", 3, { "int", "float", "float" }, "int" },
        { "__plot_flag", 2, { "int", "int" }, "int" },
        { "__plot_width", 1, { "float" }, "int" },
        { "__plot_series", 3, { "int", "list[float]", "list[float]" }, "int" },
        { "__plot_bars", 2, { "list[string]", "list[float]" }, "int" },
        { "__plot_histogram", 2, { "list[float]", "int" }, "int" },
        { "__plot_shape", 5, { "int", "float", "float", "float", "float" }, "int" },
        { "__plot_text", 3, { "float", "float", "string" }, "int" },
        { "__plot_extent", 4, { "float", "float", "float", "float" }, "int" },
        { "__plot_field", 5, { "int", "list[float]", "int", "int", "int" }, "int" },
        { "__plot_arrows", 4, { "list[float]", "list[float]", "int", "int" }, "int" },
        { "__plot_out", 3, { "int", "string", "float" }, "int" },
        { "__plot_image", 1, { "string" }, "int" },
        { "__gui_open", 3, { "string", "int", "int" }, "int" },
        { "__gui_available", 0, { NULL }, "bool" },
        { "__gui_frame", 0, { NULL }, "bool" },
        { "__gui_event_count", 0, { NULL }, "int" },
        { "__gui_event_text", 2, { "int", "int" }, "string" },
        { "__gui_event_num", 2, { "int", "int" }, "float" },
        { "__gui_key", 2, { "string", "int" }, "bool" },
        { "__gui_mouse", 1, { "int" }, "float" },
        { "__gui_mouse_button", 2, { "int", "int" }, "bool" },
        { "__gui_size", 1, { "int" }, "int" },
        { "__gui_set_color", 4, { "int", "int", "int", "int" }, "int" },
        { "__gui_clear", 0, { NULL }, "int" },
        { "__gui_rect", 5, { "float", "float", "float", "float", "bool" }, "int" },
        { "__gui_line", 4, { "float", "float", "float", "float" }, "int" },
        { "__gui_point", 2, { "float", "float" }, "int" },
        { "__gui_circle", 4, { "float", "float", "float", "bool" }, "int" },
        { "__gui_triangle", 6, { "float", "float", "float", "float", "float", "float" }, "int" },
        { "__gui_polygon", 3, { "list[float]", "list[float]", "int" }, "int" },
        { "__gui_field", 7, { "list[float]", "int", "int", "float", "float", "float", "float" }, "int" },      /* V0.82 */
        { "__gui_pixels", 5, { "matrix[u32]", "float", "float", "float", "float" }, "int" },                  /* V0.85 */
        { "__gui_text", 4, { "string", "float", "float", "float" }, "int" },
        { "__gui_text_width", 2, { "string", "float" }, "float" },
        { "__gui_image_load", 1, { "string" }, "int" },
        { "__gui_image_size", 2, { "int", "int" }, "int" },
        { "__gui_image_draw", 6, { "int", "float", "float", "float", "float", "float" }, "int" },
        { "__gui_present", 0, { NULL }, "int" },
        { "__gui_set_fps", 1, { "int" }, "int" },
        { "__gui_time", 1, { "int" }, "float" },
        { "__gui_title", 1, { "string" }, "int" },
        { "__gui_screenshot", 1, { "string" }, "bool" },
        { "__gui_pixel", 3, { "int", "int", "int" }, "int" },
        { "__gui_button", 5, { "string", "float", "float", "float", "float" }, "bool" },
        { "__gui_color_name", 2, { "string", "int" }, "int" },
        { "__gui_hex", 2, { "string", "int" }, "int" },
        { "__gui_close", 0, { NULL }, "int" },
        { "__nbody_use", 8, { "list[float]", "list[float]", "list[float]", "list[float]", "list[float]", "list[float]", "list[float]", "list[float]" }, "int" },
        { "__nbody_step", 5, { "float", "int", "float", "float", "int" }, "int" },
        { "__nbody_energy", 3, { "float", "float", "int" }, "float" },
        { "__nbody_sum", 1, { "int" }, "float" },
        { "__nbody_center", 0, { NULL }, "int" },
        { "__nbody_tau", 2, { "float", "float" }, "float" },
        { "__nbody_look", 2, { "list[string]", "list[int]" }, "int" },
        { "__nbody_param", 2, { "int", "float" }, "int" },
        { "__nbody_unit", 2, { "int", "string" }, "int" },
        { "__nbody_show", 0, { NULL }, "float" },
        { "__nbody_fail", 1, { "string" }, "int" },
        { "__nbody_ias15", 6, { "float", "float", "float", "int", "float", "float" }, "int" },        /* V0.68 */
        { "__nbody_out", 1, { "int" }, "float" },
        { "__nbody_stat", 1, { "int" }, "float" },
        { "__nbody_anomaly", 2, { "float", "float" }, "float" },
        { "__nbody_orbit", 7, { "float", "float", "float", "float", "float", "float", "float" }, "int" },
        { "__nbody_elements", 3, { "int", "int", "float" }, "int" },
        { "__nbody_save", 5, { "string", "string", "string", "string", "string" }, "int" },         /* V0.69, V0.70 */
        { "__nbody_load", 1, { "string" }, "int" },
        { "__nbody_loaded", 2, { "int", "int" }, "float" },
        { "__nbody_loaded_text", 1, { "int" }, "string" },
        { "__nbody_plummer", 5, { "int", "float", "float", "float", "int" }, "int" },                /* V0.70 */
        { "__nbody_gen", 2, { "int", "int" }, "float" },
        { "__nbody_quantile", 3, { "list[float]", "list[float]", "float" }, "float" },
        { "__nbody_crit", 1, { "list[float]" }, "int" },                                             /* V0.71 */
        { "__json_line", 0, { NULL }, "int" },                                                      /* V0.77 */
        { "__json_loads", 2, { "string", "int" }, "json" },
        { "__json_dumps", 4, { "json", "int", "bool", "bool" }, "string" },
        { "__rq_line", 0, { NULL }, "int" },
        { "__rq_none", 0, { NULL }, "json" },
        { "__rq_json", 2, { "string", "int" }, "json" },
        { "__rq_check", 4, { "int", "string", "string", "int" }, "int" },
        { "__rq_send", 10, { "string", "string", "json", "json", "json", "json", "float", "json", "bool", "int" }, "json" },
        { "__pdf_pages", 1, { "string" }, "list[string]" },                                         /* V0.79.1 */
        { "__pdf_error", 0, { NULL }, "string" },
        { NULL, 0, { NULL }, NULL }
    };
    if (!n->file) return 0;
    int web = strcmp(n->file, "web.cl") == 0 && strncmp(n->text, "__web_", 6) == 0;
    int os = strcmp(n->file, "os.cl") == 0 && strncmp(n->text, "__os_", 5) == 0;
    int plot = strcmp(n->file, "plot.cl") == 0 && strncmp(n->text, "__plot_", 7) == 0;     /* V0.61 */
    int gui = strcmp(n->file, "gui.cl") == 0 && strncmp(n->text, "__gui_", 6) == 0;          /* V0.66 */
    int nbody = strcmp(n->file, "nbody.cl") == 0 && strncmp(n->text, "__nbody_", 8) == 0;    /* V0.66 */
    int json = strcmp(n->file, "json.cl") == 0 && strncmp(n->text, "__json_", 7) == 0;       /* V0.77 */
    int rq = strcmp(n->file, "requests.cl") == 0 && strncmp(n->text, "__rq_", 5) == 0;
    int pdf = strcmp(n->file, "pdf.cl") == 0 && strncmp(n->text, "__pdf_", 6) == 0;        /* V0.79.1 */
    if (!web && !os && !plot && !gui && !nbody && !json && !rq && !pdf) return 0;
    size_t c = 0;
    while (calls[c].name && strcmp(n->text, calls[c].name) != 0) c++;
    if (!calls[c].name) return 0;
    if (n->child_count != calls[c].argc) {
        report("semantic error: %s() expects %zu argument(s), got %zu\n", calls[c].name, calls[c].argc, n->child_count);
        s->had_error = 1;
        return -1;
    }
    for (size_t i = 0; i < n->child_count; i++) {
        const char *want = calls[c].args[i];
        const char *t = expr_type_expected(s, n->children[i], want);
        if (!t) return -1;
        if (!assignable(want, t)) {
            report("semantic error: argument %zu of %s() expects %s, got %s\n", i + 1, calls[c].name, want, t);
            s->had_error = 1;
            return -1;
        }
    }
    char *renamed = malloc(strlen(n->text) + 2);
    if (!renamed) return -1;
    renamed[0] = '@';
    strcpy(renamed + 1, n->text);
    free(n->text);
    n->text = renamed;
    return set_type(n, calls[c].result) ? 1 : -1;
}

/*
 * V0.59: the checks of the tests (test "name" { ... }), and of any function:
 *   assert(cond)  assert(cond, message)    cond a bool, message a string
 *   assert_equal(value, expected)          two ints, floats, strings or bools
 * When the check fails, the program stops: "assertion failed: ... (line N)".
 * assert_equal is renamed @assert_equal_i, _u (u64), _f, _s or _b.
 * 1 when n is one of them, 0 otherwise, -1 on error.
 */
static int check_assert_call(Semantic *s, AstNode *n) {
    int is_assert = strcmp(n->text, "assert") == 0;
    if (!is_assert && strcmp(n->text, "assert_equal") != 0) return 0;
    if (is_assert && (n->child_count < 1 || n->child_count > 2)) {
        report("semantic error: assert() expects a condition, and maybe a message: assert(x > 0) or assert(x > 0, \"x is positive\"), got %zu argument(s)\n", n->child_count);
        s->had_error = 1;
        return -1;
    }
    if (!is_assert && n->child_count != 2) {
        report("semantic error: assert_equal() expects 2 arguments, the value then the value expected: assert_equal(square(3), 9), got %zu\n", n->child_count);
        s->had_error = 1;
        return -1;
    }
    const char *t0 = expr_type(s, n->children[0]);
    if (!t0) return -1;
    const char *variant = NULL;
    if (is_assert) {
        if (strcmp(t0, "bool") != 0) {
            report("semantic error: assert() checks a condition (a bool), got %s: write assert(x == 3), or assert_equal(x, 3)\n", t0);
            s->had_error = 1;
            return -1;
        }
        if (n->child_count == 2) {
            const char *t1 = expr_type(s, n->children[1]);
            if (!t1) return -1;
            if (strcmp(t1, "string") != 0) {
                report("semantic error: the message of assert() is a string, got %s\n", t1);
                s->had_error = 1;
                return -1;
            }
        }
    } else {
        const char *t1 = expr_type_expected(s, n->children[1], t0);
        if (!t1) return -1;
        if (strcmp(t0, "string") == 0 && strcmp(t1, "string") == 0) variant = "s";
        else if (strcmp(t0, "bool") == 0 && strcmp(t1, "bool") == 0) variant = "b";
        else if (machine_bits(t0) && machine_bits(t1))
            variant = strcmp(t0, "u64") == 0 || strcmp(t1, "u64") == 0 ? "u" : "i";
        else if (is_numeric(t0) && is_numeric(t1) && !is_measure(t0) && !is_measure(t1)) variant = "f";
        if (!variant) {
            report("semantic error: assert_equal() compares two ints, floats, strings or bools, got %s and %s\n", t0, t1);
            s->had_error = 1;
            return -1;
        }
    }
    char *renamed = malloc(32);
    if (!renamed) return -1;
    if (is_assert) strcpy(renamed, "@assert");
    else snprintf(renamed, 32, "@assert_equal_%s", variant);
    free(n->text);
    n->text = renamed;
    return set_type(n, "int") ? 1 : -1;
}

/*
 * Standard input and output, files and bytes (V0.46):
 *   input() / input(prompt) -> string          read_text() / read_text(path) -> string
 *   read_bytes() / read_bytes(path) -> list[u8]
 *   write(s), write(b), write(b, n) -> int     write_file(path, s or b) -> int
 *   encode(s) -> list[u8]   decode(b) -> string   ord(s) -> int   chr(n) -> string
 * Without a path, read_text and read_bytes read the standard input.
 * 1 when n is one of them (renamed @input...), 0 otherwise, -1 on error.
 */
static int check_io_call(Semantic *s, AstNode *n) {
    static const struct { const char *name; size_t min, max; const char *result; } calls[] = {
        { "input", 0, 1, "string" }, { "read_text", 0, 1, "string" }, { "read_bytes", 0, 1, "list[u8]" },
        { "write", 1, 2, "int" }, { "write_file", 2, 2, "int" }, { "encode", 1, 1, "list[u8]" },
        { "decode", 1, 1, "string" }, { "ord", 1, 1, "int" }, { "chr", 1, 1, "string" },
        { NULL, 0, 0, NULL }
    };
    size_t c = 0;
    while (calls[c].name && strcmp(n->text, calls[c].name) != 0) c++;
    if (!calls[c].name) return 0;
    const char *name = calls[c].name;
    size_t min = calls[c].min, max = calls[c].max;
    if (n->child_count < min || n->child_count > max) {
        if (min == max) report("semantic error: %s() expects %zu argument(s), got %zu\n", name, min, n->child_count);
        else report("semantic error: %s() expects %zu or %zu arguments, got %zu\n", name, min, max, n->child_count);
        s->had_error = 1;
        return -1;
    }
    for (size_t i = 0; i < n->child_count; i++) {
        /* write([10]), write_file(path, [65, 0] * 3), decode([104, 105]): a list written here is a list[u8] */
        AstNode *arg = n->children[i];
        int bytes_arg = (strcmp(name, "write") == 0 && i == 0) || (strcmp(name, "write_file") == 0 && i == 1) ||
                        strcmp(name, "decode") == 0;
        int literal = arg->kind == AST_LIST || (arg->kind == AST_BINARY && arg->text && strcmp(arg->text, "*") == 0 &&
                      arg->child_count == 2 && (arg->children[0]->kind == AST_LIST || arg->children[1]->kind == AST_LIST));
        const char *t = bytes_arg && literal ? expr_type_expected(s, arg, "list[u8]") : expr_type(s, arg);
        if (!t) return -1;
        const char *want = NULL;      /* what argument i must be */
        int is_text = strcmp(t, "string") == 0, is_bytes = strcmp(t, "list[u8]") == 0;
        if (strcmp(name, "write") == 0) {
            if (i == 0 && !(is_bytes || (is_text && n->child_count == 1)))
                want = n->child_count == 1 ? "a string or a list[u8]" : "a list[u8] (write(b, n) writes its first n bytes)";
            if (i == 1 && !is_index_type(t)) want = "an int";
        } else if (strcmp(name, "write_file") == 0) {
            if (i == 0 && !is_text) want = "a string";
            if (i == 1 && !is_text && !is_bytes) want = "a string or a list[u8]";
        } else if (strcmp(name, "decode") == 0) {
            if (!is_bytes) want = "a list[u8]";
        } else if (strcmp(name, "chr") == 0) {
            if (!is_index_type(t)) want = "an int";
        } else if (!is_text) {
            want = "a string";
        }
        if (want) {
            report("semantic error: argument %zu of %s() expects %s, got %s\n", i + 1, name, want, t);
            s->had_error = 1;
            return -1;
        }
    }
    char *renamed = malloc(strlen(name) + 2);
    if (!renamed) return -1;
    renamed[0] = '@';
    strcpy(renamed + 1, name);
    free(n->text);
    n->text = renamed;
    return set_type(n, calls[c].result) ? 1 : -1;
}

/*
 * [expr for v in xs if cond] becomes a call to a small function written here:
 *
 *   def comprehension_1(captured variables...) -> list[T] {
 *       let @result: list[T] = []          (clair_h_result in C)
 *       for v in xs { if cond { @result.append(expr) } }
 *       return @result
 *   }
 *
 * The variables of the enclosing function that the expression reads are
 * passed as arguments (their value at that moment, like Python).
 */
static int comprehension_count = 0;

static AstNode *new_node(AstKind kind, const char *text, const char *type) {
    AstNode *n = ast_new(kind, text, text ? strlen(text) : 0);
    if (n && type && !ast_set_type(n, type, strlen(type))) { ast_free(n); return NULL; }
    return n;
}

static void collect_captures(Semantic *s, const AstNode *n, const char *var, const char **names, const char **types,
                             size_t *count) {
    if (!n) return;
    /* V0.75: f(x) with f a variable holding a function reads f too */
    int fn_call = n->kind == AST_CALL && n->text && n->text[0] != '@' && is_fn_type(find_var(s, n->text));
    if ((n->kind == AST_IDENTIFIER || fn_call) && n->text && strcmp(n->text, var) != 0) {
        const char *type = find_var(s, n->text);
        size_t k = 0;
        while (k < *count && strcmp(names[k], n->text) != 0) k++;
        if (type && k == *count && *count < 64) {
            names[*count] = n->text;
            types[(*count)++] = type;
        }
    }
    for (size_t i = 0; i < n->child_count; i++) collect_captures(s, n->children[i], var, names, types, count);
}

/* ===== V0.76: tuples ===== */

/*
 * let a, b = v and for a, b in xs (the parser's hidden @tup3n2 and @elt4n2: two
 * names): v, or the elements of xs, must be tuples of that many elements.
 */
static int check_unpacked(Semantic *s, const char *hidden, const char *type, const char *where) {
    const char *n = strrchr(hidden, 'n');
    size_t names = n ? (size_t)strtoul(n + 1, NULL, 10) : 0;
    const char *parts[16];
    size_t count = 0;
    int loop = strncmp(hidden, "@elt", 4) == 0;
    if (strcmp(type, "json") == 0) return 1;                  /* V0.77: for k, v in d.items(): read when it runs */
    if (!tuple_parts(type, parts, 16, &count)) {
        if (loop)
            report("semantic error: for with %zu names: the elements of %s are %s, not tuples "
                   "(for the index, use for i, v in enumerate(xs))\n", names, where, type);
        else report("semantic error: %zu names on the left of =, but the value is not a tuple: it is %s\n", names, type);
        s->had_error = 1;
        return 0;
    }
    if (count != names) {
        report("semantic error: %zu names for a tuple of %zu elements (%s), as in Python they must be as many\n",
               names, count, type);
        s->had_error = 1;
        return 0;
    }
    return 1;
}

/* t[0], t[-1]: the index is a number written in the program (the elements have their own types) */
static const char *check_tuple_index(Semantic *s, AstNode *n, const char *base) {
    const char *parts[16];
    size_t count;
    if (!tuple_parts(base, parts, 16, &count)) return NULL;
    AstNode *ix = n->children[1];
    int negative = 0;
    if (ix->kind == AST_UNARY && ix->text && strcmp(ix->text, "-") == 0 && ix->child_count == 1) {
        negative = 1;
        ix = ix->children[0];
    }
    if (ix->kind != AST_INTEGER || !ix->text) {
        report("semantic error: a tuple is read with a number written in the program, t[0] or t[-1] "
               "(its elements may have different types); got an index computed while running\n");
        s->had_error = 1;
        return NULL;
    }
    long long k = strtoll(ix->text, NULL, 0);
    if (negative) k = -k;
    if (k < 0) k += (long long)count;
    if (k < 0 || k >= (long long)count) {
        report("semantic error: tuple index out of range: a %s has %zu elements\n", base, count);
        s->had_error = 1;
        return NULL;
    }
    char digits[24];
    snprintf(digits, sizeof(digits), "%lld", k);
    AstNode *number = new_node(AST_INTEGER, digits, "int");
    if (!number) return NULL;
    number->line = n->line;
    ast_free(n->children[1]);
    n->children[1] = number;
    free(n->text);
    n->text = malloc(6);
    if (!n->text) return NULL;
    strcpy(n->text, "@tget");
    n->kind = AST_CALL;
    return set_type(n, parts[k]) ? n->type_name : NULL;
}

/* (a, b): the tuple of their types ; expected: where a tuple[float, float] is wanted, (1, 2) is one */
static const char *check_tuple_literal(Semantic *s, AstNode *n, const char *expected) {
    const char *want[16], *parts[16];
    size_t want_count = 0;
    if (n->child_count > 16) {
        error_type(s, "a tuple has at most 16 elements");
        return NULL;
    }
    int typed = expected && tuple_parts(expected, want, 16, &want_count) && want_count == n->child_count;
    for (size_t i = 0; i < n->child_count; i++) {
        const char *t = typed ? expr_type_expected(s, n->children[i], want[i]) : expr_type(s, n->children[i]);
        if (!t) return NULL;
        if (strcmp(t, "void") == 0 || is_matrix_row_type(t)) {
            report("semantic error: element %zu of the tuple gives no value\n", i + 1);
            s->had_error = 1;
            return NULL;
        }
        if (typed && !assignable(want[i], t) && !tuple_converts(want[i], t)) {
            report("semantic error: element %zu of the tuple should be %s, got %s\n", i + 1, want[i], t);
            s->had_error = 1;
            return NULL;
        }
        parts[i] = typed ? want[i] : t;
    }
    const char *type = typed ? expected : tuple_type_make(parts, n->child_count);
    if (!type) {
        error_type(s, "tuple type too long");
        return NULL;
    }
    return set_type(n, type) ? n->type_name : NULL;
}

/* d.keys(), d.values(), d.items(), d.get(k, default) */
static const char *check_dict_method(Semantic *s, AstNode *n, const char *dict, int *handled) {
    *handled = 0;
    const char *name = n->text, *key = dict_key_type(dict), *value = dict_value_type(dict);
    int keys = !strcmp(name, "keys"), values = !strcmp(name, "values"), items = !strcmp(name, "items");
    int get = !strcmp(name, "get");
    if (!keys && !values && !items && !get) return NULL;
    *handled = 1;
    size_t want = get ? 3 : 1;
    if (n->child_count != want) {
        if (get) report("semantic error: get() expects a key and a default value, d.get(k, 0): "
                        "Clair has no None (got %zu argument(s))\n", n->child_count - 1);
        else report("semantic error: %s() expects no argument, got %zu\n", name, n->child_count - 1);
        s->had_error = 1;
        return NULL;
    }
    for (size_t i = 1; i < n->child_count; i++) {
        if (n->children[i]->kind == AST_KWARG) {
            report("semantic error: %s() has no argument %s=\n", name, n->children[i]->text);
            s->had_error = 1;
            return NULL;
        }
    }
    const char *type = NULL, *builtin = NULL;
    if (keys) { builtin = "@dict_keys"; type = list_type_for_element(key); }
    else if (values) { builtin = "@dict_values"; type = list_type_for_element(value); }
    else if (items) {
        const char *kv[2] = { key, value };
        builtin = "@dict_items";
        type = list_type_for_element(tuple_type_make(kv, 2));
    } else {
        builtin = "@dict_get";
        const char *k = expr_type(s, n->children[1]);
        if (!k) return NULL;
        if (!key_fits(key, k)) {
            report("semantic error: dictionary key must be %s, got %s\n", key, k);
            s->had_error = 1;
            return NULL;
        }
        const char *d = expr_type_expected(s, n->children[2], value);
        if (!d || !assignable(value, d)) {
            report("semantic error: the default value of get() must be %s, like the values, got %s\n", value,
                   d ? d : "invalid");
            s->had_error = 1;
            return NULL;
        }
        type = value;
    }
    if (!type) {
        report("semantic error: %s() of a %s is not supported\n", name, dict);
        s->had_error = 1;
        return NULL;
    }
    free(n->text);
    n->text = malloc(strlen(builtin) + 1);
    if (!n->text) return NULL;
    strcpy(n->text, builtin);
    n->kind = AST_CALL;
    return set_type(n, type) ? n->type_name : NULL;
}

/* zip(xs, ys): the list of the tuples (xs[i], ys[i]), as long as the shortest (in Python: list(zip(xs, ys))) */
static const char *check_zip(Semantic *s, AstNode *n) {
    const char *parts[16];
    if (n->child_count < 2 || n->child_count > 16) {
        report("semantic error: zip() expects 2 to 16 lists, got %zu\n", n->child_count);
        s->had_error = 1;
        return NULL;
    }
    for (size_t i = 0; i < n->child_count; i++) {
        if (n->children[i]->kind == AST_KWARG) {
            report("semantic error: zip() has no argument %s=\n", n->children[i]->text);
            s->had_error = 1;
            return NULL;
        }
        const char *t = expr_type(s, n->children[i]);
        if (!t) return NULL;
        parts[i] = list_element_type(t);
        if (!parts[i]) {
            report("semantic error: zip() works on lists, argument %zu is a %s\n", i + 1, t);
            s->had_error = 1;
            return NULL;
        }
    }
    const char *type = list_type_for_element(tuple_type_make(parts, n->child_count));
    if (!type) return NULL;
    free(n->text);
    n->text = malloc(5);
    if (!n->text) return NULL;
    strcpy(n->text, "@zip");
    return set_type(n, type) ? n->type_name : NULL;
}

/* ===== V0.75: functions as values, lambda, sorted, min, max, sum, map, filter ===== */

static int lambda_count = 0;

/* the variables of the enclosing function read in a lambda (its own parameters left out) */
static void collect_lambda_captures(Semantic *s, const AstNode *n, const AstNode *lambda, const char **names,
                                    const char **types, size_t *count) {
    if (!n) return;
    int fn_call = n->kind == AST_CALL && n->text && n->text[0] != '@' && is_fn_type(find_var(s, n->text));
    if ((n->kind == AST_IDENTIFIER || fn_call) && n->text) {
        int own = 0;
        for (size_t i = 0; i + 1 < lambda->child_count; i++) own |= strcmp(lambda->children[i]->text, n->text) == 0;
        const char *type = own ? NULL : find_var(s, n->text);
        size_t k = 0;
        while (k < *count && strcmp(names[k], n->text) != 0) k++;
        if (type && k == *count && *count < 64) {
            names[*count] = n->text;
            types[(*count)++] = type;
        }
    }
    for (size_t i = 0; i < n->child_count; i++) collect_lambda_captures(s, n->children[i], lambda, names, types, count);
}

/*
 * lambda x, y: x + y where a def(float, float) -> float is expected ("?": what it
 * gives is up to the lambda, sorted(key=...)).  It becomes a function of the
 * program, lambda_1(captured variables..., x, y), and here the value
 * @fn:lambda_1(captured variables...): the variables are taken as they are now.
 */
static const char *check_lambda(Semantic *s, AstNode *n, const char *expected) {
    const char *params[16], *result;
    size_t count, given = n->child_count - 1;
    if (!fn_type_parts(expected, params, 16, &count, &result)) return NULL;
    if (count != given) {
        report("semantic error: this lambda takes %zu parameter(s), a function of %zu is expected here (%s)\n",
               given, count, shown_type(expected));
        s->had_error = 1;
        return NULL;
    }
    AstNode *body = n->children[given];
    AstNode *copy = ast_clone(body);                  /* untyped, for the function made from it */
    if (!copy) return NULL;
    enter_scope(s);
    int ok = 1;
    for (size_t i = 0; i < given && ok; i++) ok = add_var(s, n->children[i]->text, params[i]);
    const char *t = NULL;
    /* V0.73: while a body is read only for its return values, a lambda that depends on a
       function not guessed for good yet waits for the real check */
    int tentative = s->probe_tentative, blocked = s->probe_blocked;
    s->probe_tentative = s->probe_blocked = 0;
    const AstNode *void_ok = s->void_ok;
    if (ok) {
        if (strcmp(result, "void") == 0) { s->void_ok = body; t = expr_type(s, body); }
        else if (strcmp(result, "?") == 0) t = expr_type(s, body);
        else t = expr_type_expected(s, body, result);
    }
    s->void_ok = void_ok;                          /* f(lambda x: g(x)) alone on its line */
    int depends = s->probe_tentative || s->probe_blocked;
    s->probe_tentative |= tentative;
    s->probe_blocked |= blocked;
    if (s->probing && depends) {
        s->probe_blocked = 1;
        t = NULL;
    }
    const char *names[64], *types[64];
    size_t captured = 0;
    if (t) collect_lambda_captures(s, copy, n, names, types, &captured);
    leave_scope(s);
    if (!t) { ast_free(copy); return NULL; }
    if (strcmp(result, "?") == 0) {
        if (strcmp(t, "void") == 0) {
            error_type(s, "this lambda gives nothing back: a value is expected here");
            ast_free(copy);
            return NULL;
        }
        result = t;
    } else if (strcmp(result, "void") != 0 && !assignable(result, t)) {
        report("semantic error: this lambda gives back %s, %s is expected here\n", shown_type(t), shown_type(result));
        s->had_error = 1;
        ast_free(copy);
        return NULL;
    }

    char fn_name[64];
    do snprintf(fn_name, sizeof(fn_name), "lambda_%d", ++lambda_count);
    while (find_function(s, fn_name) || find_class(s, fn_name));
    AstNode *fn = new_node(AST_FUNCTION, fn_name, result);
    AstNode *block = new_node(AST_BLOCK, NULL, NULL);
    AstNode *stmt = new_node(strcmp(result, "void") == 0 ? AST_EXPR_STMT : AST_RETURN, NULL, NULL);
    if (!fn || !block || !stmt) { ast_free(fn); ast_free(block); ast_free(stmt); ast_free(copy); return NULL; }
    fn->line = block->line = stmt->line = n->line;
    fn->file = block->file = stmt->file = n->file;
    for (size_t k = 0; k < captured; k++) {
        AstNode *param = new_node(AST_PARAM, names[k], types[k]);
        if (!param || !ast_add_child(fn, param)) return NULL;
    }
    for (size_t i = 0; i < given; i++) {
        AstNode *param = new_node(AST_PARAM, n->children[i]->text, params[i]);
        if (!param || !ast_add_child(fn, param)) return NULL;
    }
    if (!ast_add_child(stmt, copy) || !ast_add_child(block, stmt) || !ast_add_child(fn, block) ||
        !ast_add_child(s->program, fn)) return NULL;     /* checked after the functions already there */

    const char *type = fn_type_make(params, count, result);
    AstNode *args[64];
    for (size_t k = 0; k < captured; k++) {
        args[k] = new_node(AST_IDENTIFIER, names[k], types[k]);
        if (!args[k]) return NULL;
        args[k]->line = n->line;
        args[k]->file = n->file;
    }
    for (size_t i = 0; i < n->child_count; i++) ast_free(n->children[i]);
    n->child_count = 0;
    for (size_t k = 0; k < captured; k++) if (!ast_add_child(n, args[k])) return NULL;
    char *text = malloc(strlen(fn_name) + 5);
    if (!text || !type) { free(text); return NULL; }
    sprintf(text, "@fn:%s", fn_name);
    free(n->text);
    n->text = text;
    n->kind = AST_CALL;
    return set_type(n, type) ? n->type_name : NULL;
}

/* len, str, abs, int, float, sum, min, max given as a function: key=len is lambda x: len(x) */
static int value_builtin(const char *name) {
    static const char *const names[] = { "len", "str", "abs", "int", "float", "sum", "min", "max", NULL };
    for (size_t i = 0; names[i]; i++) if (strcmp(name, names[i]) == 0) return 1;
    return 0;
}

/* str.lower, Point.norme: a method given as a value; how many parameters it takes (self first), 0 if not one */
static int method_value_params(Semantic *s, const AstNode *f) {
    const char *base = f->children[0]->text;
    if (!base || find_var(s, base)) return 0;
    if (strcmp(base, "str") == 0) {
        const TextMethod *m = text_method(f->text);
        return m && m->min == m->max ? 1 + m->min : 0;
    }
    const AstNode *cls = find_class(s, base);
    if (!cls) return 0;
    char mangled[256];
    snprintf(mangled, sizeof(mangled), "%s__%s", cls->text, f->text);
    const AstNode *fn = find_function(s, mangled);
    if (!fn) return 0;
    int count = 0;
    for (size_t i = 0; i < fn->child_count; i++) count += fn->children[i]->kind == AST_PARAM;
    return count;
}

/* the type of f (a variable, or a function given as a value), without changing f */
static const char *fn_value_type(Semantic *s, const AstNode *f) {
    const char *type = find_var(s, f->text);
    if (type) return type;
    const AstNode *named = find_function(s, f->text);
    if (!named || strcmp(f->text, "main") == 0) {
        report("semantic error: undefined variable '%s'\n", f->text);
        s->had_error = 1;
        return NULL;
    }
    const char *params[16];
    size_t count = 0;
    for (size_t i = 0; i < named->child_count && count < 16; i++)
        if (named->children[i]->kind == AST_PARAM) params[count++] = named->children[i]->type_name;
    int tentative = s->probe_tentative;
    s->probe_tentative = 0;
    const char *result = call_result_type(s, named, NULL);
    if (s->probing && s->probe_tentative) {
        s->probe_blocked = 1;
        result = NULL;
    }
    s->probe_tentative |= tentative;
    return result ? fn_type_make(params, count, result) : NULL;
}

static const char *check_fn_value(Semantic *s, AstNode *f, const char *expected) {
    if (f->kind == AST_IDENTIFIER && f->text && value_builtin(f->text) && !find_var(s, f->text) &&
        !find_function(s, f->text)) {
        /* f becomes lambda __x: f(__x) */
        AstNode *param = new_node(AST_PARAM, "__x", NULL), *call = new_node(AST_CALL, f->text, NULL),
                *arg = new_node(AST_IDENTIFIER, "__x", NULL);
        if (!param || !call || !arg || !ast_add_child(call, arg)) { ast_free(param); ast_free(call); ast_free(arg); return NULL; }
        call->line = arg->line = param->line = f->line;
        call->file = arg->file = param->file = f->file;
        if (!ast_add_child(f, param) || !ast_add_child(f, call)) return NULL;
        f->kind = AST_LAMBDA;
        free(f->text);
        f->text = NULL;
    }
    if (f->kind == AST_MEMBER && f->child_count == 1 && f->children[0]->kind == AST_IDENTIFIER &&
        method_value_params(s, f) > 0) {
        /* key=str.lower becomes lambda __a0: __a0.lower(), key=Point.norme lambda __a0: __a0.norme() */
        size_t params = (size_t)method_value_params(s, f);
        AstNode *call = new_node(AST_METHOD_CALL, f->text, NULL);
        if (!call) return NULL;
        call->line = f->line;
        call->file = f->file;
        ast_free(f->children[0]);
        f->child_count = 0;
        for (size_t i = 0; i < params; i++) {
            char name[32];
            snprintf(name, sizeof(name), "__a%zu", i);
            AstNode *param = new_node(AST_PARAM, name, NULL), *arg = new_node(AST_IDENTIFIER, name, NULL);
            if (!param || !arg || !ast_add_child(f, param) || !ast_add_child(call, arg)) {
                ast_free(param); ast_free(arg); ast_free(call);
                return NULL;
            }
            param->line = arg->line = f->line;
            param->file = arg->file = f->file;
        }
        if (!ast_add_child(f, call)) { ast_free(call); return NULL; }
        f->kind = AST_LAMBDA;
        free(f->text);
        f->text = NULL;
    }
    if (f->kind == AST_LAMBDA) return check_lambda(s, f, expected);
    const char *t = f->kind == AST_IDENTIFIER ? fn_value_type(s, f) : expr_type(s, f);
    if (!t) return NULL;
    const char *want[16], *have[16], *want_result, *have_result;
    size_t want_count, have_count;
    int fits = fn_type_parts(expected, want, 16, &want_count, &want_result) &&
               fn_type_parts(t, have, 16, &have_count, &have_result) && want_count == have_count;
    int same = fits;
    for (size_t i = 0; fits && i < want_count; i++) {
        same &= strcmp(want[i], have[i]) == 0;
        fits &= assignable(have[i], want[i]);          /* what is given can be passed to it */
    }
    if (fits) {
        if (strcmp(want_result, "?") == 0) fits = strcmp(have_result, "void") != 0;
        else if (strcmp(want_result, "void") == 0) same &= strcmp(have_result, "void") == 0;
        else { same &= strcmp(want_result, have_result) == 0; fits = assignable(want_result, have_result); }
    }
    if (!fits) {
        if (!is_fn_type(t)) report("semantic error: a function %s is expected here, got %s (a value, not a function)\n",
                                   shown_type(expected), shown_type(t));
        else report("semantic error: a function %s is expected here, got %s\n", shown_type(expected), shown_type(t));
        s->had_error = 1;
        return NULL;
    }
    if (same || f->kind != AST_IDENTIFIER) {
        if (f->kind == AST_IDENTIFIER) return expr_type(s, f);      /* carre: @fn:carre */
        if (!same) {
            report("semantic error: a function %s is expected here, got %s: write lambda x: ... around it\n",
                   shown_type(expected), shown_type(t));
            s->had_error = 1;
            return NULL;
        }
        return t;
    }
    /* sorted(entiers, key=carre) with carre(x: float): lambda __a0: carre(__a0) converts */
    AstNode *call = new_node(AST_CALL, f->text, NULL);
    if (!call) return NULL;
    call->line = f->line;
    call->file = f->file;
    for (size_t i = 0; i < want_count; i++) {
        char name[32];
        snprintf(name, sizeof(name), "__a%zu", i);
        AstNode *param = new_node(AST_PARAM, name, NULL), *arg = new_node(AST_IDENTIFIER, name, NULL);
        if (!param || !arg || !ast_add_child(f, param) || !ast_add_child(call, arg)) {
            ast_free(param); ast_free(arg); ast_free(call);
            return NULL;
        }
        param->line = arg->line = f->line;
        param->file = arg->file = f->file;
    }
    if (!ast_add_child(f, call)) { ast_free(call); return NULL; }
    f->kind = AST_LAMBDA;
    free(f->text);
    f->text = NULL;
    return check_lambda(s, f, expected);
}

/*
 * A call of a function given as a value: n has the children [callee, args...] and
 * becomes @fncall(callee, args...).  shown: how the callee is named in the messages.
 */
static const char *check_value_call(Semantic *s, AstNode *n, const char *ftype, const char *shown) {
    const char *params[16], *result;
    size_t count;
    if (!fn_type_parts(ftype, params, 16, &count, &result)) {
        report("semantic error: %s is a %s, not a function: it cannot be called\n", shown, shown_type(ftype));
        s->had_error = 1;
        return NULL;
    }
    size_t given = n->child_count - 1;
    for (size_t i = 1; i < n->child_count; i++) {
        if (n->children[i]->kind == AST_KWARG) {
            report("semantic error: %s is a %s: named arguments (%s=) cannot be given to it\n", shown,
                   shown_type(ftype), n->children[i]->text);
            s->had_error = 1;
            return NULL;
        }
    }
    if (given != count) {
        report("semantic error: %s is a %s: it takes %zu argument(s), got %zu\n", shown, shown_type(ftype), count, given);
        s->had_error = 1;
        return NULL;
    }
    for (size_t i = 0; i < count; i++) {
        const char *a = expr_type_expected(s, n->children[i + 1], params[i]);
        if (!a || !assignable(params[i], a)) {
            report("semantic error: argument %zu of %s expects %s, got %s\n", i + 1, shown, shown_type(params[i]),
                   a ? shown_type(a) : "invalid");
            s->had_error = 1;
            return NULL;
        }
    }
    free(n->text);
    n->text = malloc(8);
    if (!n->text) return NULL;
    strcpy(n->text, "@fncall");
    n->kind = AST_CALL;
    return set_type(n, result) ? n->type_name : NULL;
}

/* f(x) where f is a variable holding a function: @fncall(f, x) */
static const char *check_fn_call(Semantic *s, AstNode *n, const char *ftype) {
    AstNode *callee = new_node(AST_IDENTIFIER, n->text, ftype);
    if (!callee || !ast_add_child(n, callee)) { ast_free(callee); return NULL; }
    for (size_t i = n->child_count - 1; i > 0; i--) n->children[i] = n->children[i - 1];
    n->children[0] = callee;
    callee->line = n->line;
    callee->file = n->file;
    return check_value_call(s, n, ftype, callee->text);
}

/* numbers, texts and booleans can be sorted, min and max compare them */
static int orderable(const char *t) {
    return t && (strcmp(t, "string") == 0 || strcmp(t, "bool") == 0 || (is_numeric(t) && !is_big(t)) ||
                 tuple_orderable(t));                     /* V0.76: key=lambda p: (p.nom, p.age) */
}

static int to_builtin(AstNode *n, const char *name, AstNode *const *children, size_t count, const char *type) {
    n->child_count = 0;
    for (size_t i = 0; i < count; i++) if (!ast_add_child(n, children[i])) return 0;
    char *text = malloc(strlen(name) + 1);
    if (!text) return 0;
    strcpy(text, name);
    free(n->text);
    n->text = text;
    n->kind = AST_CALL;
    return set_type(n, type);
}

/*
 * V0.84: xs.pop(), xs.pop(i), xs.clear(), xs.@rotate(i) (the end of xs.insert(i, v), see the parser) ;
 * d.pop(k), d.pop(k, default), d.clear() ; del xs[i] and del d[k] come here as pop.  NULL with *handled 0:
 * not one of them.
 */
static const char *check_v084_method(Semantic *s, AstNode *n, const char *receiver, int *handled) {
    const char *name = n->text;
    int list = is_list_type(receiver), dict = is_dict_type(receiver);
    int pop = !strcmp(name, "pop"), clear = !strcmp(name, "clear"), rotate = !strcmp(name, "@rotate");
    *handled = 0;
    if (!(list && (pop || clear || rotate)) && !(dict && (pop || clear))) return NULL;
    *handled = 1;
    size_t argc = n->child_count - 1;
    for (size_t i = 1; i < n->child_count; i++) {
        if (n->children[i]->kind == AST_KWARG) {
            report("semantic error: %s() has no argument %s=\n", name, n->children[i]->text);
            s->had_error = 1;
            return NULL;
        }
    }
    AstNode *kids[3] = { n->children[0], argc > 0 ? n->children[1] : NULL, argc > 1 ? n->children[2] : NULL };
    if (clear) {
        if (argc != 0) {
            report("semantic error: clear() expects no argument, got %zu\n", argc);
            s->had_error = 1;
            return NULL;
        }
        return to_builtin(n, list ? "@list_clear" : "@dict_clear", kids, 1, "void") ? n->type_name : NULL;
    }
    if (list) {
        if (argc > 1) {
            report("semantic error: %s() expects at most one index, got %zu arguments\n", rotate ? "insert" : "pop", argc);
            s->had_error = 1;
            return NULL;
        }
        const char *element = list_element_type(receiver);
        if (!element) {
            report("semantic error: pop() of a %s is not supported\n", receiver);
            s->had_error = 1;
            return NULL;
        }
        if (argc == 1) {
            const char *it = expr_type(s, kids[1]);
            if (!it) return NULL;
            if (strcmp(it, "int") != 0 && !machine_bits(it)) {
                report("semantic error: the index of %s() must be an int, got %s\n", rotate ? "insert" : "pop", shown_type(it));
                s->had_error = 1;
                return NULL;
            }
        } else {
            kids[1] = ast_new(AST_INTEGER, "-1", 2);                 /* pop(): the last one */
            if (!kids[1] || !set_type(kids[1], "int")) return NULL;
        }
        return to_builtin(n, rotate ? "@list_rotate" : "@list_pop", kids, 2, rotate ? "void" : element) ? n->type_name : NULL;
    }
    /* d.pop(k), d.pop(k, default) */
    const char *key = dict_key_type(receiver), *value = dict_value_type(receiver);
    if (argc != 1 && argc != 2) {
        report("semantic error: pop() of a dictionary expects a key, and maybe a default value, got %zu arguments\n", argc);
        s->had_error = 1;
        return NULL;
    }
    const char *k = expr_type(s, kids[1]);
    if (!k) return NULL;
    if (!key_fits(key, k)) {
        report("semantic error: dictionary key must be %s, got %s\n", key, k);
        s->had_error = 1;
        return NULL;
    }
    if (argc == 2) {
        const char *d = expr_type_expected(s, kids[2], value);
        if (!d || !assignable(value, d)) {
            report("semantic error: the default value of pop() must be %s, like the values, got %s\n", value,
                   d ? d : "invalid");
            s->had_error = 1;
            return NULL;
        }
    }
    return to_builtin(n, argc == 2 ? "@dict_pop2" : "@dict_pop", kids, argc + 1, value) ? n->type_name : NULL;
}

/*
 * sorted(xs, key=f, reverse=true), xs.sort(...), min(xs, key=f), max(xs), sum(xs),
 * map(f, xs), filter(f, xs): as in Python (map and filter give lists).  Return NULL
 * with *handled 0 when the call is not one of them (min(a, b) of two numbers).
 */
static const char *check_list_call(Semantic *s, AstNode *n, int is_method, int *handled) {
    const char *name = n->text;
    *handled = 0;
    int sorted = !strcmp(name, "sorted"), sort = is_method && !strcmp(name, "sort");
    int is_min = !strcmp(name, "min"), is_max = !strcmp(name, "max"), sum = !strcmp(name, "sum");
    int map = !strcmp(name, "map"), filter = !strcmp(name, "filter");
    if (is_method ? !sort : (!(sorted || is_min || is_max || sum || map || filter) || find_function(s, name))) return NULL;
    AstNode *pos[4] = { 0 }, *key = NULL, *reverse = NULL;
    size_t npos = 0;
    for (size_t i = 0; i < n->child_count; i++) {
        AstNode *c = n->children[i];
        if (c->kind == AST_KWARG) {
            if (strcmp(c->text, "key") == 0 && (sorted || sort || is_min || is_max) && !key) key = c;
            else if (strcmp(c->text, "reverse") == 0 && (sorted || sort) && !reverse) reverse = c;
            else {
                *handled = 1;
                report("semantic error: %s() has no argument %s=\n", name, c->text);
                s->had_error = 1;
                return NULL;
            }
        } else if (npos < 4) {
            pos[npos++] = c;
        } else {
            npos++;
        }
    }
    if ((is_min || is_max) && npos != 1 && !key) return NULL;          /* min(a, b): the numbers */
    *handled = 1;
    size_t want = sort ? 1 : (map || filter) ? 2 : 1;                     /* sort: the receiver */
    if (npos != want) {
        report("semantic error: %s() expects %s, got %zu argument(s) without a name\n", name,
               map || filter ? "a function and a list" : sort ? "nothing but key= and reverse=" : "one list", sort ? npos - 1 : npos);
        s->had_error = 1;
        return NULL;
    }
    AstNode *list = map || filter ? pos[1] : pos[0];
    const char *lt = expr_type(s, list);
    if (!lt) return NULL;
    if (is_dict_type(lt) && !sort) {
        /* sorted(d), max(d, key=...): its keys, as in Python */
        AstNode *keys = new_node(AST_CALL, "@dict_keys", list_type_for_element(dict_key_type(lt)));
        if (!keys) return NULL;
        keys->line = list->line;
        keys->file = list->file;
        size_t k = 0;
        while (k < n->child_count && n->children[k] != list) k++;
        if (k == n->child_count || !ast_add_child(keys, list)) { ast_free(keys); return NULL; }
        n->children[k] = keys;
        list = keys;
        lt = keys->type_name;
    }
    const char *element = list_element_type(lt);
    if (!element) {
        report("semantic error: %s() works on a list, got %s\n", name, lt);
        s->had_error = 1;
        return NULL;
    }
    if (sum) {
        if (!is_numeric(element) && strcmp(element, "bool") != 0) {
            report("semantic error: sum() adds numbers, got %s\n", lt);
            s->had_error = 1;
            return NULL;
        }
        const char *type = is_float_type(element) ? "float" : "int";
        AstNode *kids[1] = { list };
        return to_builtin(n, "@sum", kids, 1, type) ? n->type_name : NULL;
    }
    if (map || filter) {
        const char *ps[1] = { element };
        const char *ft = check_fn_value(s, pos[0], fn_type_make(ps, 1, filter ? "bool" : "?"));
        if (!ft) return NULL;
        const char *fp[16], *fr;
        size_t fc;
        fn_type_parts(ft, fp, 16, &fc, &fr);
        const char *result = filter ? lt : list_type_for_element(fr);
        if (!result) {
            report("semantic error: map() makes a list of what the function gives, and there is no list of %s\n", fr);
            s->had_error = 1;
            return NULL;
        }
        AstNode *kids[2] = { pos[0], list };
        return to_builtin(n, map ? "@map" : "@filter", kids, 2, result) ? n->type_name : NULL;
    }
    /* sorted, sort, min, max: by the element, or by key(element) */
    AstNode *key_fn = key ? key->children[0] : NULL;
    if (key_fn) {
        const char *ps[1] = { element };
        const char *ft = check_fn_value(s, key_fn, fn_type_make(ps, 1, "?"));
        if (!ft) return NULL;
        const char *fp[16], *fr;
        size_t fc;
        fn_type_parts(ft, fp, 16, &fc, &fr);
        if (!orderable(fr)) {
            report("semantic error: the key of %s() must give a number, a text, a bool or a tuple of them, got %s\n", name, fr);
            s->had_error = 1;
            return NULL;
        }
    } else if (!orderable(element)) {
        report("semantic error: %s() compares numbers, texts, booleans or tuples of them; a list of %s needs key= "
               "(key=lambda p: p.x)\n", name, element);
        s->had_error = 1;
        return NULL;
    }
    AstNode *rev = reverse ? reverse->children[0] : new_node(AST_BOOL, "false", NULL);
    if (!rev) return NULL;
    if (reverse) {
        const char *rt = expr_type(s, rev);
        if (!rt || strcmp(rt, "bool") != 0) {
            report("semantic error: reverse= expects a bool, got %s\n", rt ? rt : "invalid");
            s->had_error = 1;
            return NULL;
        }
    } else if (!expr_type(s, rev)) {
        return NULL;
    }
    const char *type = sorted ? lt : sort ? "void" : element;
    AstNode *kids[3];
    size_t k = 0;
    kids[k++] = list;
    if (sorted || sort) kids[k++] = rev;
    else ast_free(rev);
    if (key_fn) kids[k++] = key_fn;
    if (key) { key->child_count = 0; ast_free(key); }
    if (reverse) { reverse->child_count = 0; ast_free(reverse); }
    const char *builtin = sorted ? "@sorted" : sort ? "@sort" : is_min ? "@minl" : "@maxl";
    return to_builtin(n, builtin, kids, k, type) ? n->type_name : NULL;
}

static const char *check_comprehension(Semantic *s, AstNode *n) {
    if (n->child_count < 3 || n->child_count > 4) return NULL;
    const char *var = n->children[0]->text;
    AstNode *expr = n->children[1], *iter = n->children[2], *cond = n->child_count == 4 ? n->children[3] : NULL;
    int is_range = iter->kind == AST_CALL && iter->text && strcmp(iter->text, "range") == 0 && !find_function(s, "range");
    /* untyped copies for the function, the originals only give the types here */
    AstNode *body_expr = ast_clone(expr), *body_iter = ast_clone(iter), *body_cond = cond ? ast_clone(cond) : NULL;
    if (!body_expr || !body_iter || (cond && !body_cond)) return NULL;

    const char *element = "int";
    if (is_range) {
        if (iter->child_count < 1 || iter->child_count > 3) {
            error_type(s, "range() expects 1 to 3 arguments");
            return NULL;
        }
        for (size_t i = 0; i < iter->child_count; i++) {
            const char *t = expr_type(s, iter->children[i]);
            if (!t) return NULL;
            if (!is_index_type(t)) {
                report("semantic error: range() expects int bounds, got %s\n", t);
                s->had_error = 1;
                return NULL;
            }
        }
    } else {
        const char *t = expr_type(s, iter);
        if (!t) return NULL;
        element = is_dict_type(t) ? dict_key_type(t) : list_element_type(t);
        if (!element) {
            report("semantic error: [... for %s in ...] needs a list, a dictionary or range(), got %s\n", var, t);
            s->had_error = 1;
            return NULL;
        }
    }
    enter_scope(s);
    const char *et = add_var(s, var, element) ? expr_type(s, expr) : NULL;
    const char *ct = et && cond ? expr_type(s, cond) : "bool";
    leave_scope(s);
    if (!et || !ct) return NULL;
    if (strcmp(ct, "bool") != 0) {
        report("semantic error: the condition of [... if ...] must be a bool, got %s\n", ct);
        s->had_error = 1;
        return NULL;
    }
    const char *list_type = list_type_for_element(et);         /* V0.74: [[x, x * x] for x in xs] too */
    if (!list_type) {
        report("semantic error: [... for ...] makes a list of numbers, bool, strings, objects, lists or dictionaries, got %s\n", et);
        s->had_error = 1;
        return NULL;
    }

    /* the variables read inside, other than v */
    const char *names[64], *types[64];
    size_t count = 0;
    collect_captures(s, body_expr, var, names, types, &count);
    collect_captures(s, body_iter, "", names, types, &count);
    if (body_cond) collect_captures(s, body_cond, var, names, types, &count);

    char fn_name[64];
    do snprintf(fn_name, sizeof(fn_name), "comprehension_%d", ++comprehension_count);
    while (find_function(s, fn_name) || find_class(s, fn_name));
    AstNode *fn = new_node(AST_FUNCTION, fn_name, list_type);
    AstNode *body = new_node(AST_BLOCK, NULL, NULL);
    AstNode *let = new_node(AST_LET, "@result", list_type);
    AstNode *empty = new_node(AST_LIST, NULL, NULL);
    AstNode *loop = new_node(is_range ? AST_FOR : AST_FOR_EACH, var, NULL);
    AstNode *loop_body = new_node(AST_BLOCK, NULL, NULL);
    AstNode *append = new_node(AST_LIST_APPEND, "@result", NULL);
    AstNode *ret = new_node(AST_RETURN, NULL, NULL);
    AstNode *result = new_node(AST_IDENTIFIER, "@result", NULL);
    if (!fn || !body || !let || !empty || !loop || !loop_body || !append || !ret || !result) return NULL;
    for (size_t k = 0; k < count; k++) {
        AstNode *param = new_node(AST_PARAM, names[k], types[k]);
        if (!param || !ast_add_child(fn, param)) return NULL;
    }
    ast_add_child(let, empty);
    ast_add_child(append, body_expr);
    if (body_cond) {
        AstNode *test = new_node(AST_IF, NULL, NULL), *then = new_node(AST_BLOCK, NULL, NULL);
        if (!test || !then) return NULL;
        ast_add_child(test, body_cond);
        ast_add_child(then, append);
        ast_add_child(test, then);
        ast_add_child(loop_body, test);
    } else {
        ast_add_child(loop_body, append);
    }
    if (is_range) {
        for (size_t i = 0; i < body_iter->child_count; i++) {
            ast_add_child(loop, body_iter->children[i]);
            body_iter->children[i] = NULL;
        }
        body_iter->child_count = 0;
        ast_free(body_iter);
    } else {
        ast_add_child(loop, body_iter);
    }
    ast_add_child(loop, loop_body);
    ast_add_child(ret, result);
    ast_add_child(body, let);
    ast_add_child(body, loop);
    ast_add_child(body, ret);
    ast_add_child(fn, body);
    if (!ast_add_child(s->program, fn)) return NULL;        /* checked after the functions already there */

    /* the expression becomes comprehension_1(captured variables...) */
    for (size_t i = 0; i < n->child_count; i++) ast_free(n->children[i]);
    n->child_count = 0;
    free(n->text);
    n->text = malloc(strlen(fn_name) + 1);
    if (!n->text) return NULL;
    strcpy(n->text, fn_name);
    for (size_t k = 0; k < count; k++) {
        AstNode *arg = new_node(AST_IDENTIFIER, names[k], NULL);
        if (!arg || !ast_add_child(n, arg)) return NULL;
    }
    return expr_type(s, n);
}

/* p = address(xs) in the absolue block: xs.append() there would move what p points to */
static int block_takes_address(const AstNode *n, const char *list) {
    if (!n) return 0;
    if (n->kind == AST_CALL && n->text && (strcmp(n->text, "address") == 0 || strcmp(n->text, "@address") == 0) &&
        n->child_count == 1 && n->children[0]->kind == AST_IDENTIFIER && strcmp(n->children[0]->text, list) == 0) return 1;
    for (size_t i = 0; i < n->child_count; i++) {
        if (block_takes_address(n->children[i], list)) return 1;
    }
    return 0;
}

/*
 * Inside absolue { }:
 *   address(xs) -> ptr[T] (the data of a list or a matrix, no copy)
 *   alloc(n), alloc(n, alignment) -> ptr[T] (T from `let p: ptr[T] = ...`), free(p)
 *   copy(dst, src, n), fill(p, value, n), bytes(p) -> ptr[u8]
 */
static int check_absolue_call(Semantic *s, AstNode *n) {
    static const char *const names[] = { "address", "alloc", "free", "copy", "fill", "bytes", NULL };
    size_t c = 0;
    while (names[c] && strcmp(n->text, names[c]) != 0) c++;
    if (!names[c]) return 0;
    const char *name = names[c], *result = "int";
    char what[32];
    snprintf(what, sizeof(what), "%s()", name);
    if (!require_absolue(s, what)) return -1;
    size_t min = 1, max = 1;
    if (strcmp(name, "alloc") == 0) max = 2;
    if (strcmp(name, "copy") == 0 || strcmp(name, "fill") == 0) min = max = 3;
    if (n->child_count < min || n->child_count > max) {
        report("semantic error: %s() expects %zu%s argument(s), got %zu\n", name, min, max > min ? " or 2" : "",
                n->child_count);
        s->had_error = 1;
        return -1;
    }
    const char *t0 = strcmp(name, "fill") == 0 || strcmp(name, "copy") == 0 || strcmp(name, "free") == 0 ||
                     strcmp(name, "bytes") == 0 || strcmp(name, "address") == 0 ? expr_type(s, n->children[0]) : NULL;
    if (strcmp(name, "address") == 0) {
        if (!t0) return -1;
        const char *element = list_element_type(t0);
        if (!element && is_matrix_type(t0)) element = matrix_element_type(t0);
        if (!element || strcmp(element, "bool") == 0 || strcmp(element, "string") == 0) {
            report("semantic error: address() expects a list or a matrix of numbers, got %s\n", t0);
            s->had_error = 1;
            return -1;
        }
        static char type[32];
        snprintf(type, sizeof(type), "ptr[%s]", element);
        result = type;
    } else if (strcmp(name, "alloc") == 0) {
        if (!s->alloc_type) {
            error_type(s, "alloc() needs its type: write let p: ptr[float32] = alloc(n)");
            return -1;
        }
        result = s->alloc_type;
        for (size_t i = 0; i < n->child_count; i++) {
            const char *t = expr_type(s, n->children[i]);
            if (!t) return -1;
            if (!is_index_type(t)) {
                report("semantic error: argument %zu of alloc() expects an int, got %s\n", i + 1, t);
                s->had_error = 1;
                return -1;
            }
        }
    } else {
        if (!t0) return -1;
        if (!is_ptr_type(t0)) {
            report("semantic error: argument 1 of %s() expects a ptr, got %s\n", name, t0);
            s->had_error = 1;
            return -1;
        }
        if (strcmp(name, "bytes") == 0) result = "ptr[u8]";
        if (strcmp(name, "copy") == 0) {
            const char *t1 = expr_type(s, n->children[1]), *t2 = t1 ? expr_type(s, n->children[2]) : NULL;
            if (!t1 || !t2) return -1;
            if (strcmp(t0, t1) != 0 || !is_index_type(t2)) {
                report("semantic error: copy() expects copy(%s, %s, int), got copy(%s, %s, %s)\n", t0, t0, t0, t1, t2);
                s->had_error = 1;
                return -1;
            }
        }
        if (strcmp(name, "fill") == 0) {
            const char *element = ptr_element(t0);
            const char *t1 = expr_type_expected(s, n->children[1], element);
            const char *t2 = t1 ? expr_type(s, n->children[2]) : NULL;
            if (!t1 || !t2) return -1;
            if (!assignable(element, t1) || !is_index_type(t2)) {
                report("semantic error: fill() expects fill(%s, %s, int), got fill(%s, %s, %s)\n", t0, element, t0, t1, t2);
                s->had_error = 1;
                return -1;
            }
        }
    }
    char *renamed = malloc(strlen(name) + 2);
    if (!renamed) return -1;
    renamed[0] = '@';
    strcpy(renamed + 1, name);
    free(n->text);
    n->text = renamed;
    return set_type(n, result) ? 1 : -1;
}

/* ------------------------------------------------------------------ */
/* V0.53: measures, 9.81 ± 0.02                                        */
/* ------------------------------------------------------------------ */

static int is_measure(const char *t) { return t && strcmp(t, "measure") == 0; }

/* the functions of numbers that also work on a measure (the uncertainty follows) */
static int measure_math(const char *name, size_t argc) {
    static const char *const unary[] = {
        "sqrt", "cbrt", "exp", "exp2", "expm1", "log", "log10", "log2", "log1p", "sin", "cos", "tan",
        "asin", "acos", "atan", "sinh", "cosh", "tanh", "asinh", "acosh", "atanh", "abs", "degrees", "radians", NULL
    };
    static const char *const binary[] = { "pow", "atan2", "hypot", NULL };
    const char *const *list = argc == 1 ? unary : argc == 2 ? binary : NULL;
    for (size_t i = 0; list && list[i]; i++) if (strcmp(list[i], name) == 0) return 1;
    return 0;
}

/*
 * A float computed only from numbers and constants of phys known to ± (phys.G * 2.0,
 * sqrt(phys.G)): where a measure is expected, it is computed as a measure, so that
 * the constants bring their uncertainty.  A float variable has none.
 */
static int carries_uncertainty(const AstNode *n) {
    if (!n) return 0;
    if (n->kind == AST_FLOAT) return n->measure_src != NULL;
    if (!n->type_name || strcmp(n->type_name, "float") != 0) return 0;
    if (n->kind == AST_BINARY && n->text && n->child_count == 2 && n->text[0] && !n->text[1] &&
        strchr("+-*/", n->text[0]))
        return carries_uncertainty(n->children[0]) || carries_uncertainty(n->children[1]);
    if (n->kind == AST_UNARY && n->text && strcmp(n->text, "-") == 0 && n->child_count == 1)
        return carries_uncertainty(n->children[0]);
    if (n->kind == AST_CALL && n->text && n->text[0] == '@' && measure_math(n->text + 1, n->child_count)) {
        for (size_t i = 0; i < n->child_count; i++) if (carries_uncertainty(n->children[i])) return 1;
    }
    return 0;
}

/* n (a number) becomes @to_measure(n): exactly that value, no uncertainty */
static int wrap_measure(AstNode *n) {
    AstNode *inner = malloc(sizeof(*inner));
    char *name = malloc(sizeof("@to_measure"));
    if (!inner || !name) { free(inner); free(name); return 0; }
    *inner = *n;
    memset(n, 0, sizeof(*n));
    n->kind = AST_CALL;
    n->line = inner->line;
    n->file = inner->file;
    strcpy(name, "@to_measure");
    n->text = name;
    if (!ast_add_child(n, inner)) return 0;
    return set_type(n, "measure");
}

static int retype_measure(AstNode *n);

/* a number used where a measure is expected */
static int to_measure(AstNode *n) {
    if (is_measure(n->type_name)) return 1;
    if (carries_uncertainty(n)) return retype_measure(n);
    return wrap_measure(n);
}

static int retype_measure(AstNode *n) {
    if (n->kind != AST_FLOAT) {
        for (size_t i = 0; i < n->child_count; i++) {
            if (!to_measure(n->children[i])) return 0;
        }
    }
    return set_type(n, "measure");
}

/* measure(v, u), measure(x), value(m), uncertainty(m) */
static int check_measure_call(Semantic *s, AstNode *n) {
    const char *name = n->text;
    int is_new = strcmp(name, "measure") == 0, is_value = strcmp(name, "value") == 0;
    int is_unc = strcmp(name, "uncertainty") == 0;
    if (!is_new && !is_value && !is_unc) return 0;
    size_t want = is_new && n->child_count == 2 ? 2 : 1;
    if (n->child_count != want) {
        report("semantic error: %s() expects %s, got %zu argument(s)\n", name,
               is_new ? "measure(value, uncertainty) or measure(x)" : "1 argument (a measure)", n->child_count);
        s->had_error = 1;
        return -1;
    }
    const char *a = expr_type(s, n->children[0]);
    const char *b = want == 2 ? expr_type(s, n->children[1]) : NULL;
    if (!a || (want == 2 && !b)) return -1;
    if (is_new && want == 2) {
        if (!is_numeric(a) || !is_numeric(b)) {
            report("semantic error: measure(value, uncertainty) expects two numbers, got %s and %s\n", a, b);
            s->had_error = 1;
            return -1;
        }
    } else if (is_new) {
        if (!is_measure(a) && !is_numeric(a)) {
            report("semantic error: measure(x) expects a number or a measure, got %s\n", a);
            s->had_error = 1;
            return -1;
        }
        if (!to_measure(n->children[0])) return -1;
    } else if (!is_measure(a)) {
        report("semantic error: %s() expects a measure (value ± uncertainty), got %s\n", name, a);
        s->had_error = 1;
        return -1;
    }
    char *renamed = malloc(strlen(name) + 2);
    if (!renamed) return -1;
    renamed[0] = '@';
    strcpy(renamed + 1, name);
    free(n->text);
    n->text = renamed;
    return set_type(n, is_new ? "measure" : "float") ? 1 : -1;
}

static int check_builtin_call(Semantic *s, AstNode *n) {
    static const char *const float_unary[] = {
        "sqrt", "exp", "log", "log10", "log2", "sin", "cos", "tan", "asin", "acos", "atan",
        "sinh", "cosh", "tanh", "floor", "ceil",
        /* V0.47, as in Python's math module */
        "asinh", "acosh", "atanh", "cbrt", "exp2", "expm1", "log1p", "erf", "erfc", "gamma", "lgamma",
        "trunc", "degrees", "radians", NULL
    };
    static const char *const float_binary[] = { "pow", "atan2", "hypot", "fmod", "copysign", NULL };

    const char *name = n->text;

    /* int128(x) ... int1024(x): from int or another big integer, checked when narrowing */
    if (is_big(name)) {
        if (n->child_count != 1) {
            report("semantic error: %s() expects 1 argument(s), got %zu\n", name, n->child_count);
            s->had_error = 1;
            return -1;
        }
        AstNode *arg = n->children[0];
        const char *t = is_int_literal(arg) ? type_int_literal(s, arg, name) : expr_type(s, arg);
        if (!t) return -1;
        if (!int_bits(t)) {
            report("semantic error: argument 1 of %s() expects an integer, got %s\n", name, t);
            s->had_error = 1;
            return -1;
        }
        char *type = malloc(strlen(name) + 1);
        char *renamed = malloc(sizeof("@convert"));
        if (!type || !renamed) { free(type); free(renamed); return -1; }
        strcpy(type, name);
        strcpy(renamed, "@convert");
        free(n->text);
        n->text = renamed;
        int ok = set_type(n, type);
        free(type);
        return ok ? 1 : -1;
    }

    size_t want = 0;
    int kind = 0; /* 1 float unary, 2 float binary, 3 abs, 4 min/max, 5 int(), 6 float(), 7 float32() */
    for (size_t i = 0; float_unary[i]; i++) if (strcmp(name, float_unary[i]) == 0) { kind = 1; want = 1; }
    for (size_t i = 0; float_binary[i]; i++) if (strcmp(name, float_binary[i]) == 0) { kind = 2; want = 2; }
    if (strcmp(name, "abs") == 0) { kind = 3; want = 1; }
    if (strcmp(name, "min") == 0 || strcmp(name, "max") == 0) { kind = 4; want = 2; }
    if (strcmp(name, "int") == 0) { kind = 5; want = 1; }
    if (strcmp(name, "float") == 0) { kind = 6; want = 1; }
    if (strcmp(name, "float32") == 0) { kind = 7; want = 1; }
    if (strcmp(name, "i64") == 0) { kind = 5; want = 1; }                 /* i64 is int */
    if (is_small_machine(name)) { kind = 8; want = 1; }                 /* u8(x): keeps the low bits, like C */
    if (!kind) return 0;

    if (n->child_count != want) {
        report("semantic error: %s() expects %zu argument(s), got %zu\n", name, want, n->child_count);
        s->had_error = 1;
        return -1;
    }

    /* abs, min, max and pow of big integers: exact, in the big type */
    int big_math = kind == 3 || kind == 4 || (kind == 2 && strcmp(name, "pow") == 0);
    int any_big = 0;
    const char *args[2] = { NULL, NULL };
    if (kind == 4 && is_int_literal(n->children[0]) != is_int_literal(n->children[1])) {
        /* max(x, 0) or min(x, 10^30): the number takes the big type of x */
        size_t lit = is_int_literal(n->children[0]) ? 0 : 1;
        args[1 - lit] = expr_type(s, n->children[1 - lit]);
        if (!args[1 - lit]) return -1;
        args[lit] = is_big(args[1 - lit]) ? type_int_literal(s, n->children[lit], args[1 - lit])
                                          : expr_type(s, n->children[lit]);
        if (!args[lit]) return -1;
    }
    int any_measure = 0;
    for (size_t i = 0; i < want; i++) {
        if (!args[i]) args[i] = expr_type(s, n->children[i]);
        if (!args[i]) return -1;
        if (is_measure(args[i])) { any_measure = 1; continue; }             /* V0.53 */
        if (big_math && is_big(args[i])) {
            any_big = 1;
            continue;
        }
        if ((kind == 5 || kind == 6) && is_big(args[i])) {
            /* int(x) is checked (the value must fit), float(x) rounds to the nearest float */
            char *renamed = malloc(sizeof("@convert"));
            if (!renamed) return -1;
            strcpy(renamed, "@convert");
            free(n->text);
            n->text = renamed;
            return set_type(n, kind == 5 ? "int" : "float") ? 1 : -1;
        }
        int ok = is_numeric(args[i]) || ((kind == 5 || kind == 8) && strcmp(args[i], "bool") == 0) ||
                 ((kind == 5 || kind == 6 || kind == 7) && strcmp(args[i], "string") == 0);   /* int("42"), float("2.5") */
        if (!ok) {
            report("semantic error: argument %zu of %s() expects int or float, got %s\n",
                    i + 1, name, args[i]);
            s->had_error = 1;
            return -1;
        }
    }

    if (any_measure) {
        /* V0.53: sqrt(m), pow(m, 2), atan2(y, x)... of measures: a measure */
        if (!measure_math(name, want)) {
            report("semantic error: %s() is not defined for a measure: use value(m) to work on its value\n", name);
            s->had_error = 1;
            return -1;
        }
        for (size_t i = 0; i < want; i++) {
            if (is_measure(args[i])) continue;
            if (!is_numeric(args[i])) {
                report("semantic error: argument %zu of %s() expects a number or a measure, got %s\n", i + 1, name, args[i]);
                s->had_error = 1;
                return -1;
            }
            if (!to_measure(n->children[i])) return -1;
        }
        char *renamed = malloc(strlen(name) + 2);
        if (!renamed) return -1;
        renamed[0] = '@';
        strcpy(renamed + 1, name);
        free(n->text);
        n->text = renamed;
        return set_type(n, "measure") ? 1 : -1;
    }
    if ((kind == 2 || kind == 4) && !any_big) {
        /* pow(x, 2.0) or max(x, 0.0) with x a float32: the number written is a float32 */
        for (size_t i = 0; i < 2; i++) {
            if (strcmp(args[1 - i], "float32") == 0 && is_float_literal(n->children[i])) {
                if (!set_float32_literal(n->children[i])) return -1;
                args[i] = "float32";
            }
        }
    }
    const char *result = "float";
    if (kind == 1 && strcmp(args[0], "float32") == 0) result = "float32";
    if (kind == 2 && numeric_result(args[0], args[1]) && strcmp(numeric_result(args[0], args[1]), "float32") == 0) result = "float32";
    if (kind == 3) result = args[0];
    if (kind == 4) result = numeric_result(args[0], args[1]);
    if (kind == 4 && !result && !any_big) {
        mix_error(s, strcmp(name, "min") == 0 ? "min()" : "max()", args[0], args[1]);
        return -1;
    }
    if (kind == 5) result = "int";
    if (kind == 7) result = "float32";
    if (kind == 8) {
        /* the type's own name (n->text is replaced below) */
        static const char *const machine_names[] = { "i8", "i16", "i32", "u8", "u16", "u32", "u64" };
        for (size_t i = 0; i < sizeof(machine_names) / sizeof(machine_names[0]); i++) {
            if (strcmp(name, machine_names[i]) == 0) result = machine_names[i];
        }
    }
    if (any_big && kind == 4) {
        char what[16];
        snprintf(what, sizeof(what), "%s()", name);
        result = big_common_type(s, n, what, args[0], args[1]);
        if (!result) return -1;
    } else if (any_big && kind == 2) {          /* pow(x, n): exact, n an int, 0 or more */
        if (!is_big(args[0]) || strcmp(args[1], "int") != 0) {
            report("semantic error: pow() of a big integer expects pow(big integer, int), got pow(%s, %s)\n",
                    args[0], args[1]);
            s->had_error = 1;
            return -1;
        }
        result = args[0];
    }

    if (strcmp(name, "i64") == 0) name = "int";
    char *renamed = malloc(strlen(name) + 2);
    if (!renamed) return -1;
    renamed[0] = '@';
    strcpy(renamed + 1, name);
    free(n->text);
    n->text = renamed;
    set_type(n, result);
    return 1;
}

/* 12345 or -12345 written directly in the program */
static int is_int_literal(const AstNode *n) {
    if (!n) return 0;
    if (n->kind == AST_INTEGER) return 1;
    return n->kind == AST_UNARY && n->text && strcmp(n->text, "-") == 0 && n->child_count == 1 &&
           n->children[0]->kind == AST_INTEGER;
}

/*
 * Gives an integer literal its type (int or a big integer) after checking
 * that the value fits.  For a big integer, -123 becomes a single literal.
 */
static const char *type_int_literal(Semantic *s, AstNode *n, const char *type) {
    int negative = n->kind == AST_UNARY;
    AstNode *digits = negative ? n->children[0] : n;
    if (!digits->text) return NULL;
    size_t len = strlen(digits->text);
    char *text = malloc(len + 2);
    if (!text) return NULL;
    snprintf(text, len + 2, "%s%s", negative ? "-" : "", digits->text);

    int bits = int_bits(type);
    uint64_t words[16];
    if (!bits || !clair_decimal_to_words(text, words, bits / 64, is_ubig(type))) {
        if (strcmp(type, "int") == 0) {
            report("semantic error: integer %s is too large for int "
                            "(64 bits): use int128, int256, int512 or int1024\n", text);
        } else if (negative && is_ubig(type)) {
            report("semantic error: %s cannot hold the negative integer %s\n", type, text);
        } else {
            report("semantic error: integer %s is too large for %s\n", text, type);
        }
        s->had_error = 1;
        free(text);
        return NULL;
    }

    if (negative && is_big(type)) {
        /* one literal "-123": the C code builds the value directly */
        ast_free(digits);
        free(n->children);
        n->children = NULL;
        n->child_count = n->child_capacity = 0;
        n->kind = AST_INTEGER;
        free(n->text);
        n->text = text;
    } else {
        free(text);
        if (negative && !set_type(digits, type)) return NULL;
    }
    return set_type(n, type) ? n->type_name : NULL;
}

/*
 * A number written next to (or into) a u8, i32...: it must fit, and takes
 * that type; -5 becomes a single literal.
 */
static const char *machine_literal(Semantic *s, AstNode *n, const char *type) {
    int negative = n->kind == AST_UNARY;
    const AstNode *digits = negative ? n->children[0] : n;
    if (!digits->text) return NULL;
    int bits = machine_bits(type);
    uint64_t w[2];
    char text[64];
    snprintf(text, sizeof(text), "%s%s", negative ? "-" : "", digits->text);
    /* the value as a signed 128-bit number: enough for every machine integer */
    int ok = strlen(digits->text) <= 40 && clair_decimal_to_words(text, w, 2, 0);
    if (ok) {
        int neg = (w[1] >> 63) != 0;
        uint64_t mag = neg ? (uint64_t)0 - w[0] : w[0];
        if (neg && w[1] != UINT64_MAX) ok = 0;
        else if (!neg && w[1] != 0) ok = 0;
        else if (machine_unsigned(type)) ok = !neg && (bits == 64 || mag < ((uint64_t)1 << bits));
        else ok = neg ? mag <= ((uint64_t)1 << (bits - 1)) : mag < ((uint64_t)1 << (bits - 1));
        if (neg && machine_unsigned(type)) {
            report("semantic error: %s cannot hold the negative integer %s\n", type, text);
            s->had_error = 1;
            return NULL;
        }
    }
    if (!ok) {
        report("semantic error: integer %s does not fit in %s\n", text, type);
        s->had_error = 1;
        return NULL;
    }
    if (negative) {
        ast_free(n->children[0]);
        free(n->children);
        n->children = NULL;
        n->child_count = n->child_capacity = 0;
        n->kind = AST_INTEGER;
        free(n->text);
        n->text = malloc(strlen(text) + 1);
        if (!n->text) return NULL;
        strcpy(n->text, text);
    }
    return set_type(n, type) ? n->type_name : NULL;
}

/* Turns `n` in place into @convert(n): a value changing to a wider (or, explicitly, narrower) type. */
static int wrap_convert(AstNode *n, const char *type) {
    AstNode *inner = malloc(sizeof(*inner));
    char *name = malloc(sizeof("@convert"));
    if (!inner || !name) { free(inner); free(name); return 0; }
    *inner = *n;
    memset(n, 0, sizeof(*n));
    n->kind = AST_CALL;
    strcpy(name, "@convert");
    n->text = name;
    if (!ast_add_child(n, inner)) return 0;
    return set_type(n, type);
}

/*
 * The type in which two integers meet when one of them is big (for an
 * operator, min or max), after converting the other one:
 *   int and int256 -> int256, int128 and int1024 -> int1024 (never loses anything);
 *   uint128 and uint512 -> uint512;
 *   int and uint256 -> uint256 (a negative int stops the program);
 *   int256 and uint128: refused, the program must choose with int256(x) or uint256(x).
 */
static const char *big_common_type(Semantic *s, AstNode *n, const char *what, const char *left, const char *right) {
    if (is_float_type(left) || is_float_type(right)) {
        report("semantic error: %s cannot mix %s and %s: convert with float(x)\n", what, left, right);
        s->had_error = 1;
        return NULL;
    }
    if (!int_bits(left) || !int_bits(right)) {
        report("semantic error: %s expects numbers, got %s and %s\n", what, left, right);
        s->had_error = 1;
        return NULL;
    }
    const char *type = int_bits(left) >= int_bits(right) ? left : right;
    if (is_ubig(left) != is_ubig(right)) {
        const char *other = is_ubig(left) ? right : left;
        if (strcmp(other, "int") != 0) {
            int bits = int_bits(type);
            report("semantic error: %s cannot mix %s and %s: convert one of them with "
                            "int%d(x) or uint%d(x)\n", what, left, right, bits, bits);
            s->had_error = 1;
            return NULL;
        }
        type = is_ubig(left) ? left : right;
    }
    if (strcmp(left, type) != 0 && !wrap_convert(n->children[0], type)) return NULL;
    if (strcmp(right, type) != 0 && !wrap_convert(n->children[1], type)) return NULL;
    return type;
}

/* + - * / % and comparisons when one operand is a big integer */
static const char *big_binary_type(Semantic *s, AstNode *n, const char *left, const char *right) {
    const char *op = n->text;
    char what[64];
    snprintf(what, sizeof(what), "operator '%s'", op);
    const char *type = big_common_type(s, n, what, left, right);
    if (!type) return NULL;

    if (strcmp(op, "+") == 0 || strcmp(op, "-") == 0 || strcmp(op, "*") == 0 ||
        strcmp(op, "/") == 0 || strcmp(op, "%") == 0) {
        return set_type(n, type) ? n->type_name : NULL;
    }
    if (strcmp(op, "==") == 0 || strcmp(op, "!=") == 0 || strcmp(op, "<") == 0 ||
        strcmp(op, "<=") == 0 || strcmp(op, ">") == 0 || strcmp(op, ">=") == 0) {
        return set_type(n, "bool") ? n->type_name : NULL;
    }
    report("semantic error: operator '%s' is not supported for %s\n", op, type);
    s->had_error = 1;
    return NULL;
}

static int is_none_literal(const AstNode *n) {
    return n && ((n->kind == AST_IDENTIFIER && n->text && strcmp(n->text, "None") == 0) ||
                 (n->kind == AST_CALL && n->text && strcmp(n->text, "@js_null") == 0));
}

/* V0.80: x is None, x is not None (x a json value: d.get("k"), json.loads(...), a None kept) */
static const char *is_none_type(Semantic *s, AstNode *n) {
    int negated = strcmp(n->text, "is not") == 0;
    AstNode *lhs = n->children[0], *rhs = n->children[1];
    AstNode *value = is_none_literal(rhs) ? lhs : is_none_literal(lhs) ? rhs : NULL;
    if (!value) {
        error_type(s, "is compares with None only: x is None, x is not None (== compares two values)");
        return NULL;
    }
    const char *type = expr_type(s, value);
    if (!type) return NULL;
    if (!is_json(type)) {
        char message[256];
        snprintf(message, sizeof(message), "%s is never None in Clair (it always has a value): is None is for json values "
                 "(d.get(\"k\"), json.loads(...))", shown_type(type));
        error_type(s, message);
        return NULL;
    }
    /* n becomes @js_isnull(value), or not @js_isnull(value) */
    AstNode *other = value == lhs ? rhs : lhs;
    AstNode *inner = value;
    if (negated) {
        AstNode *call = new_node(AST_CALL, "@js_isnull", "bool");
        if (!call || !ast_add_child(call, value)) { ast_free(call); return NULL; }
        inner = call;
    }
    ast_free(other);
    n->kind = negated ? AST_UNARY : AST_CALL;
    free(n->text);
    n->text = strdup(negated ? "not" : "@js_isnull");
    n->children[0] = inner;
    n->children[1] = NULL;
    n->child_count = 1;
    if (!n->text) return NULL;
    return set_type(n, "bool") ? n->type_name : NULL;
}

static const char *binary_type(Semantic *s, AstNode *n) {
    if (n->child_count != 2 || !n->text) return NULL;
    if (strcmp(n->text, "is") == 0 || strcmp(n->text, "is not") == 0) return is_none_type(s, n);   /* V0.80 */
    AstNode *lhs = n->children[0], *rhs = n->children[1];
    const char *left, *right;
    /* V0.46: [x] * n already typed by its context (let xs: list[u8] = [0] * n) */
    if (strcmp(n->text, "*") == 0 && n->type_name && is_list_type(n->type_name)) return n->type_name;
    /*
     * A number written next to a big integer or a machine integer (u8, i32...)
     * takes its type (it must fit).  Not for shifts: in 1 << n, 1 is an int.
     */
    int shift = strcmp(n->text, "<<") == 0 || strcmp(n->text, ">>") == 0;
    if (is_int_literal(lhs) && !is_int_literal(rhs)) {
        right = expr_type(s, rhs);
        if (!right) return NULL;
        left = is_big(right) ? type_int_literal(s, lhs, right)
             : (!shift && is_small_machine(right)) ? machine_literal(s, lhs, right) : expr_type(s, lhs);
    } else if (is_int_literal(rhs) && !is_int_literal(lhs)) {
        left = expr_type(s, lhs);
        if (!left) return NULL;
        right = is_big(left) ? type_int_literal(s, rhs, left)
              : (!shift && is_small_machine(left)) ? machine_literal(s, rhs, left) : expr_type(s, rhs);
    } else {
        left = expr_type(s, lhs);
        right = expr_type(s, rhs);
    }
    if (!left || !right) return NULL;
    if (is_json(left) || is_json(right)) return check_json_binary(s, n, left, right);       /* V0.77 */
    /* V0.46: xs * n and n * xs repeat a list, like Python (n <= 0 gives an empty list) */
    if (strcmp(n->text, "*") == 0 && (is_list_type(left) || is_list_type(right))) {
        const char *list = is_list_type(left) ? left : right, *count = is_list_type(left) ? right : left;
        if (!is_index_type(count)) {
            report("semantic error: a list can only be repeated by an int (xs * n), got %s * %s\n",
                    left, right);
            s->had_error = 1;
            return NULL;
        }
        return set_type(n, list) ? n->type_name : NULL;
    }
    /* V0.53: value ± uncertainty, and the operators of measures */
    if (strcmp(n->text, "\xc2\xb1") == 0) {
        if (!is_numeric(left) || !is_numeric(right)) {
            report("semantic error: ± writes a measure from two numbers (value ± uncertainty), got %s ± %s\n", left, right);
            s->had_error = 1;
            return NULL;
        }
        return set_type(n, "measure") ? n->type_name : NULL;
    }
    if (is_measure(left) || is_measure(right)) {
        const char *op = n->text, *other = is_measure(left) ? right : left;
        int cmp = !strcmp(op, "==") || !strcmp(op, "!=") || !strcmp(op, "<") || !strcmp(op, "<=") ||
                  !strcmp(op, ">") || !strcmp(op, ">=");
        int arith = !strcmp(op, "+") || !strcmp(op, "-") || !strcmp(op, "*") || !strcmp(op, "/");
        if ((!is_measure(other) && !is_numeric(other)) || (!cmp && !arith)) {
            report("semantic error: operator '%s' is not defined for %s and %s\n", op, left, right);
            s->had_error = 1;
            return NULL;
        }
        if (!to_measure(lhs) || !to_measure(rhs)) return NULL;
        return set_type(n, cmp ? "bool" : "measure") ? n->type_name : NULL;
    }
    if (!strcmp(left, "certfloat") || !strcmp(right, "certfloat")) {
        if (strcmp(left, "certfloat") || strcmp(right, "certfloat") ||
            (strcmp(n->text, "+") && strcmp(n->text, "-") &&
             strcmp(n->text, "*") && strcmp(n->text, "/"))) {
            report("semantic error: certfloat requires two certfloat operands and + - * /\\n");
            s->had_error = 1;
            return NULL;
        }
        return set_type(n, "certfloat") ? n->type_name : NULL;
    }
    int dynleft = strcmp(left, "bigint") == 0 || strcmp(left, "bigfloat") == 0;
    int dynright = strcmp(right, "bigint") == 0 || strcmp(right, "bigfloat") == 0;
    if (dynleft || dynright) {
        const char *op = n->text;
        int comparison = !strcmp(op,"==") || !strcmp(op,"!=") || !strcmp(op,"<") ||
                         !strcmp(op,"<=") || !strcmp(op,">") || !strcmp(op,">=");
        int arithmetic = !strcmp(op,"+") || !strcmp(op,"-") || !strcmp(op,"*") || !strcmp(op,"/") ||
                         (!strcmp(op,"%") && (!strcmp(left,"bigint") || !strcmp(right,"bigint")) &&
                          strcmp(left,"bigfloat") && strcmp(right,"bigfloat"));
        /* V0.44 : bigint avec un int (num * k, acc + 1, x > 0), comme en Python */
        int with_int = (!strcmp(left, "bigint") && is_index_type(right)) ||
                       (!strcmp(right, "bigint") && is_index_type(left));
        /* V0.45 : bigfloat avec un int, un float ou un bigint (converti exactement) */
        int lf = !strcmp(left, "bigfloat"), rf = !strcmp(right, "bigfloat");
        if ((lf || rf) && !(lf && rf)) {
            const char *other = lf ? right : left;
            if (is_index_type(other) || is_float_type(other) || !strcmp(other, "bigint")) {
                if (!strcmp(op, "%")) arithmetic = 0;
                if (!comparison && !arithmetic) {
                    report("semantic error: operator '%s' is not defined for bigfloat\n", op);
                    s->had_error = 1; return NULL;
                }
                set_type(n, comparison ? "bool" : "bigfloat");
                return n->type_name;
            }
        }
        if ((strcmp(left,right) && !with_int) || (!comparison && !arithmetic)) {
            report("semantic error: unsupported or mixed big-number operands: %s %s %s\n",
                    left,op,right);
            s->had_error=1; return NULL;
        }
        set_type(n, comparison ? "bool" : (dynleft ? left : right));
        return n->type_name;
    }
    if (is_ptr_type(left) || is_ptr_type(right)) {
        /* p + k, p - k (k elements further), p == q, p != q */
        if (!require_absolue(s, "arithmetic on a ptr")) return NULL;
        const char *op = n->text;
        if ((strcmp(op, "+") == 0 || strcmp(op, "-") == 0) && is_ptr_type(left) && is_index_type(right))
            return set_type(n, left) ? n->type_name : NULL;
        if (strcmp(op, "+") == 0 && is_index_type(left) && is_ptr_type(right))
            return set_type(n, right) ? n->type_name : NULL;
        if ((strcmp(op, "==") == 0 || strcmp(op, "!=") == 0) && strcmp(left, right) == 0)
            return set_type(n, "bool") ? n->type_name : NULL;
        report("semantic error: operator '%s' cannot use %s and %s (a ptr moves with p + k, p - k)\n",
                op, left, right);
        s->had_error = 1;
        return NULL;
    }
    if (strcmp(n->text, "in") == 0 || strcmp(n->text, "not in") == 0) {
        /* x in xs (a list), s in text (a string), key in d (a dictionary), like Python */
        const char *element = list_element_type(right);
        int ok = 0;
        if (element && is_tuple_type(element) && strcmp(element, left) == 0 && tuple_equality_ok(element)) {
            return set_type(n, "bool") ? n->type_name : NULL;           /* V0.76: (x, y) in visites */
        }
        if (element && is_ref_element(element)) {
            /* V0.74: Python compares objects and lists with ==, which Clair does not have yet */
            report("semantic error: '%s' does not look in a list of %s yet: compare with a loop\n", n->text, element);
            s->had_error = 1;
            return NULL;
        }
        if (element) {
            if (strcmp(element, left) == 0) ok = 1;
            else if (is_small_machine(element) && is_int_literal(lhs)) ok = machine_literal(s, lhs, element) != NULL;
            else if (strcmp(element, "float32") == 0 && is_float_literal(lhs)) ok = set_float32_literal(lhs);
            else if (is_numeric(left) && is_numeric(element) && numeric_result(left, element) &&
                     strcmp(numeric_result(left, element), element) == 0) ok = 1;   /* 2 in list[float] */
            if (!ok && !s->had_error) {
                report("semantic error: '%s' cannot look for %s in %s: convert it first, e.g. %s(x)\n",
                        n->text, left, right, element);
                s->had_error = 1;
                return NULL;
            }
        } else if (is_dict_type(right) && is_tuple_type(dict_key_type(right))) {
            ok = strcmp(left, dict_key_type(right)) == 0;                 /* V0.76: (x, y) in d */
            if (!ok) {
                report("semantic error: '%s' with a %s expects a %s on the left, got %s\n", n->text, right,
                       dict_key_type(right), left);
                s->had_error = 1;
                return NULL;
            }
        } else if (is_dict_type(right) && strcmp(dict_key_type(right), "int") == 0) {
            ok = is_index_type(left);                               /* V0.74: 3 in d, d a dict[int,...] */
            if (!ok) {
                report("semantic error: '%s' with a %s expects an int on the left, got %s\n", n->text, right, left);
                s->had_error = 1;
                return NULL;
            }
        } else if (strcmp(right, "string") == 0 || is_dict_type(right)) {
            ok = strcmp(left, "string") == 0;
            if (!ok) {
                report("semantic error: '%s' %s expects a string on the left, got %s\n", n->text,
                        is_dict_type(right) ? "with a dictionary" : "in a string", left);
                s->had_error = 1;
                return NULL;
            }
        } else {
            report("semantic error: '%s' needs a list, a string or a dictionary on the right, got %s\n",
                    n->text, right);
            s->had_error = 1;
            return NULL;
        }
        if (!ok) return NULL;
        return set_type(n, "bool") ? n->type_name : NULL;
    }
    if (is_big(left) || is_big(right)) return big_binary_type(s, n, left, right);
    if (strcmp(left, "float32") == 0 && is_float_literal(rhs)) {
        if (!set_float32_literal(rhs)) return NULL;
        right = "float32";
    } else if (strcmp(right, "float32") == 0 && is_float_literal(lhs)) {
        if (!set_float32_literal(lhs)) return NULL;
        left = "float32";
    }

    if (strcmp(n->text, "&") == 0 || strcmp(n->text, "|") == 0 || strcmp(n->text, "^") == 0 || shift) {
        char what[32];
        snprintf(what, sizeof(what), "operator '%s'", n->text);
        if (!machine_bits(left) || !machine_bits(right)) {
            report("semantic error: %s works on integers (int, u8 ... u64, i8 ... i32), got %s and %s\n",
                    what, left, right);
            s->had_error = 1;
            return NULL;
        }
        /* a << n has the type of a; & | ^ meet like + */
        const char *type = shift ? left : machine_meet(left, right);
        if (!type) {
            mix_error(s, what, left, right);
            return NULL;
        }
        return set_type(n, type) ? n->type_name : NULL;
    }

    if (strcmp(n->text, "and") == 0 || strcmp(n->text, "or") == 0) {
        if (strcmp(left, "bool") != 0 || strcmp(right, "bool") != 0) {
            error_type(s, "logical operators 'and' and 'or' require bool operands");
            return NULL;
        }
        set_type(n, "bool");
        return n->type_name;
    }

    if (strcmp(n->text, "+") == 0) {
        if (strcmp(left, "string") == 0 && strcmp(right, "string") == 0) {
            set_type(n, "string");
            return n->type_name;
        }
        if (strcmp(left, "string") == 0 || strcmp(right, "string") == 0) {
            clair_v19_set_plus_column(n->op_column);
            report("semantic error: incompatible types for '+': %s and %s\n", left, right);
            s->had_error = 1;
            return NULL;
        }
        if (!is_numeric(left) || !is_numeric(right)) {
            error_type(s, "arithmetic operators require int or float operands");
            return NULL;
        }
        if (!numeric_result(left, right)) {
            char what[32];
            snprintf(what, sizeof(what), "operator '%s'", n->text);
            mix_error(s, what, left, right);
            return NULL;
        }
        set_type(n, numeric_result(left, right));
        return n->type_name;
    }

    /* V0.72: "ab" * 3, 3 * "ab": the text repeated, like Python */
    if (strcmp(n->text, "*") == 0 && n->child_count == 2 &&
        ((strcmp(left, "string") == 0 && is_index_type(right)) || (is_index_type(left) && strcmp(right, "string") == 0))) {
        if (strcmp(right, "string") == 0) {
            AstNode *t = n->children[0];
            n->children[0] = n->children[1];
            n->children[1] = t;
        }
        return to_text_call(n, "repeat", "string");
    }

    if (strcmp(n->text, "-") == 0 || strcmp(n->text, "*") == 0 ||
        strcmp(n->text, "/") == 0) {
        if (!is_numeric(left) || !is_numeric(right)) {
            error_type(s, "arithmetic operators '-', '*' and '/' require int or float operands");
            return NULL;
        }
        if (!numeric_result(left, right)) {
            char what[32];
            snprintf(what, sizeof(what), "operator '%s'", n->text);
            mix_error(s, what, left, right);
            return NULL;
        }
        set_type(n, numeric_result(left, right));
        return n->type_name;
    }

    if (strcmp(n->text, "%") == 0) {
        if (!is_numeric(left) || !is_numeric(right)) {
            error_type(s, "operator '%' requires int or float operands");
            return NULL;
        }
        if (!numeric_result(left, right)) {
            char what[32];
            snprintf(what, sizeof(what), "operator '%s'", n->text);
            mix_error(s, what, left, right);
            return NULL;
        }
        set_type(n, numeric_result(left, right));
        return n->type_name;
    }

    if (strcmp(n->text, "==") == 0 || strcmp(n->text, "!=") == 0) {
        if (is_matrix_type(left) || is_matrix_type(right) ||
            is_matrix_row_type(left) || is_matrix_row_type(right)) {
            error_type(s, "matrix equality is not supported");
            return NULL;
        }
        if (is_list_type(left) || is_list_type(right) ||
            is_dict_type(left) || is_dict_type(right)) {
            error_type(s, "list or dictionary equality is not supported in Clair V0.15");
            return NULL;
        }
        if (find_class(s, left) || find_class(s, right)) {
            error_type(s, "object equality is not supported in Clair V0.14");
            return NULL;
        }
        if (is_fn_type(left) || is_fn_type(right)) {                  /* V0.75 */
            error_type(s, "two functions cannot be compared with == or !=");
            return NULL;
        }
        if (is_tuple_type(left) || is_tuple_type(right)) {            /* V0.76: (x, y) == (0, 0) */
            if (strcmp(left, right) != 0) {
                report("semantic error: '%s' compares two tuples of the same types, got %s and %s\n", n->text, left, right);
                s->had_error = 1;
                return NULL;
            }
            if (!tuple_equality_ok(left)) {
                report("semantic error: '%s' compares tuples of numbers, booleans and texts, not %s\n", n->text, left);
                s->had_error = 1;
                return NULL;
            }
            return set_type(n, "bool") ? n->type_name : NULL;
        }
        int okay = (is_numeric(left) && is_numeric(right)) || strcmp(left, right) == 0;
        if (!okay) {
            error_type(s, "incompatible operands for equality comparison");
            return NULL;
        }
        if (is_numeric(left) && is_numeric(right) && !numeric_result(left, right)) {
            mix_error(s, "comparison", left, right);   /* u32 == i32: -1 would equal 4294967295 in C */
            return NULL;
        }
        set_type(n, "bool");
        return n->type_name;
    }

    if (strcmp(n->text, "<") == 0 || strcmp(n->text, "<=") == 0 ||
        strcmp(n->text, ">") == 0 || strcmp(n->text, ">=") == 0) {
        /* V0.76: texts by code point, booleans, and tuples element by element, as in Python */
        if ((strcmp(left, "string") == 0 && strcmp(right, "string") == 0) ||
            (strcmp(left, "bool") == 0 && strcmp(right, "bool") == 0))
            return set_type(n, "bool") ? n->type_name : NULL;
        if (is_tuple_type(left) || is_tuple_type(right)) {
            if (strcmp(left, right) != 0 || !tuple_orderable(left)) {
                report("semantic error: '%s' compares two tuples of the same types, made of numbers, booleans and texts; "
                       "got %s and %s\n", n->text, left, right);
                s->had_error = 1;
                return NULL;
            }
            return set_type(n, "bool") ? n->type_name : NULL;
        }
        if (!is_numeric(left) || !is_numeric(right)) {
            error_type(s, "ordered comparisons require int or float operands");
            return NULL;
        }
        if (!numeric_result(left, right)) {
            mix_error(s, "comparison", left, right);
            return NULL;
        }
        set_type(n, "bool");
        return n->type_name;
    }

    error_type(s, "unknown binary operator");
    return NULL;
}

static const char *check_matrix_make(Semantic *s, AstNode *n, const char *matrix_type) {
    if (n->child_count != 2) {
        report("semantic error: matrix() expects 2 arguments (rows, cols), got %zu\n", n->child_count);
        s->had_error = 1;
        return NULL;
    }
    for (size_t i = 0; i < 2; i++) {
        const char *t = expr_type(s, n->children[i]);
        if (!t) return NULL;
        if (!is_index_type(t)) {
            report("semantic error: matrix() %s must be int, got %s\n", i == 0 ? "rows" : "cols", t);
            s->had_error = 1;
            return NULL;
        }
    }
    free(n->text);
    n->text = malloc(8);
    if (!n->text) return NULL;
    strcpy(n->text, "@matrix");
    set_type(n, matrix_type);
    return n->type_name;
}

static const char *expr_type_expected_plain(Semantic *s, AstNode *n, const char *expected);

/* xs[a:b:c] (the parser's @slice call): a new list, or a new string; bounds are int */
static const char *check_slice(Semantic *s, AstNode *n) {
    const char *base = expr_type(s, n->children[0]);
    if (!base) return NULL;
    if (!is_list_type(base) && strcmp(base, "string") != 0) {
        report("semantic error: slices [a:b] work on lists and strings, got %s\n", base);
        s->had_error = 1;
        return NULL;
    }
    for (size_t i = 1; i < n->child_count; i++) {
        const char *t = expr_type(s, n->children[i]);
        if (!t) return NULL;
        if (!is_index_type(t)) {
            report("semantic error: slice bounds must be int, got %s\n", t);
            s->had_error = 1;
            return NULL;
        }
    }
    return set_type(n, base) ? n->type_name : NULL;
}

/*
 * Integer conversions done without being written:
 *   int -> int256, int128 -> int1024, uint128 -> uint256, uint128 -> int256:
 *   widening, never loses anything;
 *   int -> uint128 ...: a negative int stops the program.
 */
static int implicit_big(const char *actual, const char *expected) {
    if (!is_big(expected) || !int_bits(actual) || strcmp(actual, expected) == 0) return 0;
    if (is_ubig(expected)) return strcmp(actual, "int") == 0 || (is_ubig(actual) && int_bits(actual) < int_bits(expected));
    return int_bits(actual) < int_bits(expected);
}

static const char *expr_type_expected(Semantic *s, AstNode *n, const char *expected) {
    if (n->kind == AST_CALL && n->text && strcmp(n->text, "alloc") == 0 && is_ptr_type(expected)) {
        s->alloc_type = expected;          /* alloc(n) gives the ptr type it is stored into */
        const char *t = expr_type(s, n);
        s->alloc_type = NULL;
        return t;
    }
    if (is_big(expected) && is_int_literal(n)) return type_int_literal(s, n, expected);
    if (is_small_machine(expected) && is_int_literal(n)) return machine_literal(s, n, expected);
    if (expected && strcmp(expected, "float32") == 0 && is_float_literal(n)) {
        /* let x: float32 = 0.1 : the number written is a float32 (0.1f in C) */
        if (!expr_type(s, n) || !set_float32_literal(n)) return NULL;
        return n->type_name;
    }
    /* pow(2, 1000) where an int1024 is expected: 2 is an int1024 */
    if (is_big(expected) && n && n->kind == AST_CALL && n->text && strcmp(n->text, "pow") == 0 &&
        n->child_count == 2 && is_int_literal(n->children[0]) && !find_function(s, "pow") &&
        !type_int_literal(s, n->children[0], expected)) return NULL;
    const char *actual = expr_type_expected_plain(s, n, expected);
    if (actual && implicit_big(actual, expected)) return wrap_convert(n, expected) ? n->type_name : NULL;
    /* V0.53: a number where a measure is expected (let g: measure = 9.81, return 0.0) */
    if (actual && is_measure(expected) && is_numeric(actual)) return to_measure(n) ? n->type_name : NULL;
    /* V0.77: a value of Clair where json is expected, and json where a type of Clair is (checked when it runs) */
    if (actual && is_json(expected) && !is_json(actual) && js_from_ok(actual, 0))
        return js_wrap(n, "@js_of", "json") ? n->type_name : NULL;
    if (actual && expected && is_json(actual) && !is_json(expected) && n && n->kind == AST_CALL && n->text &&
        strcmp(n->text, "@js_null") == 0) {
        /* V0.80: None goes into a json value only: an int, a text... always has a value in Clair */
        char message[200];
        snprintf(message, sizeof(message), "None where %s is expected: %s always has a value in Clair "
                 "(None goes into a json value: let v: json = None)", shown_type(expected), shown_type(expected));
        error_type(s, message);
        return NULL;
    }
    if (actual && expected && is_json(actual) && !is_json(expected) && js_to_ok(expected, 0))
        return js_wrap(n, "@js_to", expected) ? n->type_name : NULL;
    return actual;
}

/*
 * V0.88: a if c else b, the call @if(c, a, b).  Only one side is computed.  Numbers, bool, texts and
 * addresses ; two numbers of different types meet as they do for a + b.
 */
static const char *check_choice(Semantic *s, AstNode *n, const char *expected) {
    if (n->type_name) return n->type_name;
    if (n->child_count != 3) return NULL;
    const char *c = expr_type(s, n->children[0]);
    if (!c) return NULL;
    if (strcmp(c, "bool") != 0) {
        report("semantic error: a if c else b: the condition must be a bool, got %s\n", shown_type(c));
        s->had_error = 1;
        return NULL;
    }
    const char *t[2];
    for (int i = 0; i < 2; i++) {
        t[i] = expected ? expr_type_expected(s, n->children[i + 1], expected) : NULL;
        if (!expected) {
            /* a number written on one side takes the type of the other: x if c else 0, x a float32 */
            AstNode *other = n->children[2 - i];
            const char *o = is_int_literal(n->children[i + 1]) && !is_int_literal(other) ? expr_type(s, other) : NULL;
            t[i] = o && is_small_machine(o) ? machine_literal(s, n->children[i + 1], o) : expr_type(s, n->children[i + 1]);
        }
        if (!t[i]) return NULL;
    }
    if (strcmp(t[0], "float32") == 0 && is_float_literal(n->children[2]) && set_float32_literal(n->children[2])) t[1] = "float32";
    else if (strcmp(t[1], "float32") == 0 && is_float_literal(n->children[1]) && set_float32_literal(n->children[1])) t[0] = "float32";
    const char *r = strcmp(t[0], t[1]) == 0 ? t[0] : NULL;
    int plain[2];
    for (int i = 0; i < 2; i++)
        plain[i] = is_float_type(t[i]) || is_index_type(t[i]) || machine_bits(t[i]) != 0;
    if (!r && plain[0] && plain[1]) r = numeric_result(t[0], t[1]);
    if (!r) {
        report("semantic error: a if c else b: the two sides are %s and %s, they must have the same type\n", shown_type(t[0]), shown_type(t[1]));
        s->had_error = 1;
        return NULL;
    }
    if (!(plain[0] && plain[1]) && strcmp(r, "bool") != 0 && strcmp(r, "string") != 0 && !is_ptr_type(r)) {
        report("semantic error: a if c else b gives a number, a bool or a text, not a %s yet: write an if\n", shown_type(r));
        s->had_error = 1;
        return NULL;
    }
    return set_type(n, r) ? n->type_name : NULL;
}

static const char *expr_type_expected_plain(Semantic *s, AstNode *n, const char *expected) {
    if (n && n->kind == AST_CALL && n->text && strcmp(n->text, "@if") == 0) return check_choice(s, n, expected);
    if (n && n->kind == AST_TUPLE && is_tuple_type(expected)) return check_tuple_literal(s, n, expected);   /* V0.76 */
    if (n && is_json(expected) && (n->kind == AST_LIST || n->kind == AST_DICT || n->kind == AST_TUPLE))
        return check_json_literal(s, n);                                                                 /* V0.77 */
    /* V0.75: lambda x: x * x, or len, where a def(...) -> ... is expected */
    if (n && is_fn_type(expected) &&
        (n->kind == AST_LAMBDA ||
         (n->kind == AST_IDENTIFIER && n->text && !find_var(s, n->text) &&
          (value_builtin(n->text) || find_function(s, n->text))) ||
         (n->kind == AST_IDENTIFIER && n->text && is_fn_type(find_var(s, n->text))) ||
         (n->kind == AST_MEMBER && n->child_count == 1 && n->children[0]->kind == AST_IDENTIFIER &&
          method_value_params(s, n) > 0)))
        return check_fn_value(s, n, expected);
    /* V0.46: let xs: list[u8] = [0] * n : the list written gets the expected type */
    if (n && n->kind == AST_BINARY && n->text && strcmp(n->text, "*") == 0 && n->child_count == 2 &&
        is_list_type(expected) && !n->type_name &&
        (n->children[0]->kind == AST_LIST || n->children[1]->kind == AST_LIST)) {
        size_t li = n->children[0]->kind == AST_LIST ? 0 : 1;
        const char *lt = expr_type_expected_plain(s, n->children[li], expected);
        const char *ct = lt ? expr_type(s, n->children[1 - li]) : NULL;
        if (!lt || !ct) return NULL;
        if (!is_index_type(ct)) {
            report("semantic error: a list can only be repeated by an int (xs * n), got %s\n", ct);
            s->had_error = 1;
            return NULL;
        }
        return set_type(n, lt) ? n->type_name : NULL;
    }
    if (n && n->kind == AST_CALL && n->text && strcmp(n->text, "matrix") == 0 &&
        is_matrix_type(expected) && !find_function(s, "matrix")) {
        return check_matrix_make(s, n, expected);
    }
    if (n && n->kind == AST_LIST && is_list_type(expected)) {
        return check_list_literal_as(s, n, expected);
    }
    if (n && n->kind == AST_DICT && is_dict_type(expected)) {
        return check_dict_literal_as(s, n, expected);
    }
    return expr_type(s, n);
}

static const char *expr_type_at(Semantic *s, AstNode *n);

/* V0.49: the line of n while it is checked, the line of its parent again afterwards */
static const char *expr_type(Semantic *s, AstNode *n) {
    size_t saved_line = sem_line;
    const char *saved_file = sem_file;
    if (n && n->line) { sem_line = n->line; sem_file = n->file; }
    const char *t = expr_type_at(s, n);
    if (t && strcmp(t, "void") == 0 && n != s->void_ok) {
        /* V0.72: f() without -> type is a statement, never a value */
        report("semantic error: %s() gives nothing back (no return with a value): it cannot be used as a value\n",
               n->text ? shown_name(n->text) : "this call");
        s->had_error = 1;
        t = NULL;
    }
    sem_line = saved_line;
    sem_file = saved_file;
    return t;
}

/* ===== V0.77: json, a value read as in Python (json.loads, r.json() of requests) ===== */

static int is_json(const char *t) { return t && strcmp(t, "json") == 0; }

/* what becomes a json value: numbers, bool, string, json, and lists, dicts and tuples of them */
static int js_from_ok(const char *t, int depth) {
    if (!t || depth > 16) return 0;
    if (is_json(t) || strcmp(t, "string") == 0 || strcmp(t, "bool") == 0 || machine_bits(t) || is_float_type(t)) return 1;
    if (is_list_type(t)) return js_from_ok(list_element_type(t), depth + 1);
    if (is_dict_type(t)) {
        const char *k = dict_key_type(t);
        return k && (strcmp(k, "string") == 0 || strcmp(k, "int") == 0) && js_from_ok(dict_value_type(t), depth + 1);
    }
    if (is_tuple_type(t)) {
        const char *parts[16];
        size_t count = 0;
        if (!tuple_parts(t, parts, 16, &count)) return 0;
        for (size_t i = 0; i < count; i++) if (!js_from_ok(parts[i], depth + 1)) return 0;
        return 1;
    }
    return 0;
}

/* what a json value can become (checked when the program runs): int, float, bool, string, lists and dict[string, ...] of them */
static int js_to_ok(const char *t, int depth) {
    if (!t || depth > 16) return 0;
    if (strcmp(t, "int") == 0 || strcmp(t, "float") == 0 || strcmp(t, "bool") == 0 || strcmp(t, "string") == 0) return 1;
    if (depth > 0) return 0;                          /* list[list[int]]: not yet */
    if (is_list_type(t)) return js_to_ok(list_element_type(t), depth + 1);
    if (is_dict_type(t)) return strcmp(dict_key_type(t), "string") == 0 && js_to_ok(dict_value_type(t), depth + 1);
    return 0;
}

static int js_rename(AstNode *n, const char *name) {
    char *text = malloc(strlen(name) + 1);
    if (!text) return 0;
    strcpy(text, name);
    free(n->text);
    n->text = text;
    return 1;
}

/* n becomes name(n), of type type */
static int js_wrap(AstNode *n, const char *name, const char *type) {
    AstNode *inner = malloc(sizeof(*inner));
    char *text = malloc(strlen(name) + 1);
    if (!inner || !text) { free(inner); free(text); return 0; }
    *inner = *n;
    memset(n, 0, sizeof(*n));
    n->kind = AST_CALL;
    strcpy(text, name);
    n->text = text;
    n->line = inner->line;
    n->file = inner->file;
    if (!ast_add_child(n, inner)) return 0;
    return set_type(n, type);
}

/* c, given where a json value goes: as it is, or converted (expr_type_expected does it) */
static int js_child(Semantic *s, AstNode *c) {
    const char *t = expr_type_expected(s, c, "json");
    if (!t) return 0;
    if (is_json(t)) return 1;
    report("semantic error: a %s cannot become a json value (json takes numbers, texts, booleans, and lists, "
           "dictionaries and tuples of them)\n", shown_type(t));
    s->had_error = 1;
    return 0;
}

/* an operand already typed t: made a json value */
static int js_operand(Semantic *s, AstNode *c, const char *t) {
    if (is_json(t)) return 1;
    if (js_from_ok(t, 0)) return js_wrap(c, "@js_of", "json");
    report("semantic error: a %s cannot become a json value (json takes numbers, texts, booleans, and lists, "
           "dictionaries and tuples of them)\n", shown_type(t));
    s->had_error = 1;
    return 0;
}

/* [1, "a"], {"k": v}, (a, b) written where a json value is expected */
static const char *check_json_literal(Semantic *s, AstNode *n) {
    if (n->kind == AST_DICT) {
        for (size_t i = 0; i + 1 < n->child_count; i += 2) {
            const char *k = expr_type(s, n->children[i]);
            if (!k) return NULL;
            if (strcmp(k, "string") != 0) {
                report("semantic error: the keys of a json dict are texts, got %s\n", shown_type(k));
                s->had_error = 1;
                return NULL;
            }
            if (!js_child(s, n->children[i + 1])) return NULL;
        }
        if (!js_rename(n, "@js_dict")) return NULL;
    } else {
        for (size_t i = 0; i < n->child_count; i++) if (!js_child(s, n->children[i])) return NULL;
        if (!js_rename(n, "@js_list")) return NULL;
    }
    n->kind = AST_CALL;
    return set_type(n, "json") ? n->type_name : NULL;
}

static int js_key_ok(Semantic *s, const char *k) {
    if (k && (is_json(k) || strcmp(k, "string") == 0 || is_index_type(k))) return 1;
    if (k) {
        report("semantic error: a json value is read with a text (d[\"key\"]) or an int (xs[0]), got %s\n", shown_type(k));
        s->had_error = 1;
    }
    return 0;
}

/* v[key] */
static const char *check_json_index(Semantic *s, AstNode *n) {
    if (!js_key_ok(s, expr_type(s, n->children[1]))) return NULL;
    n->kind = AST_CALL;
    if (!js_rename(n, "@js_get")) return NULL;
    return set_type(n, "json") ? n->type_name : NULL;
}

/*
 * v[key] = x (key not NULL) or v.append(x), statements: the statement n becomes the
 * call @js_set(v, key, x) or @js_append(v, x), alone on its line.
 */
static int check_json_store(Semantic *s, AstNode *n, AstNode *base, AstNode *key, AstNode *value) {
    if (key && !js_key_ok(s, expr_type(s, key))) return 0;
    if (!js_child(s, value)) return 0;
    AstNode *call = new_node(AST_CALL, key ? "@js_set" : "@js_append", "void");
    if (!call) return 0;
    call->line = n->line;
    call->file = n->file;
    n->child_count = 0;
    if (!ast_add_child(call, base) || (key && !ast_add_child(call, key)) || !ast_add_child(call, value)) return 0;
    free(n->text);
    n->text = NULL;
    n->kind = AST_EXPR_STMT;
    return ast_add_child(n, call);
}

/* the variable name, as an expression (the target of v[k] = x when v is a variable) */
static AstNode *js_variable(const AstNode *n) {
    AstNode *v = new_node(AST_IDENTIFIER, n->text, "json");
    if (v) { v->line = n->line; v->file = n->file; }
    return v;
}

/* v.get(k), v.get(k, default), v.keys(), v.values(), v.items(), v.append(x), and the methods of a text */
static const char *check_json_method(Semantic *s, AstNode *n) {
    const char *m = n->text;
    size_t argc = n->child_count - 1;
    for (size_t i = 1; i < n->child_count; i++) {
        if (n->children[i]->kind == AST_KWARG) {
            report("semantic error: %s() of a json value has no argument %s=\n", m, n->children[i]->text);
            s->had_error = 1;
            return NULL;
        }
    }
    if (strcmp(m, "get") == 0 && (argc == 1 || argc == 2)) {
        if (!js_child(s, n->children[1])) return NULL;
        if (argc == 2) {
            if (!js_child(s, n->children[2])) return NULL;
        } else {
            AstNode *none = new_node(AST_CALL, "@js_null", "json");       /* Python's None */
            if (!none || !ast_add_child(n, none)) { ast_free(none); return NULL; }
        }
        n->kind = AST_CALL;
        return js_rename(n, "@js_getd") && set_type(n, "json") ? n->type_name : NULL;
    }
    if ((strcmp(m, "keys") == 0 || strcmp(m, "values") == 0 || strcmp(m, "items") == 0) && argc == 0) {
        n->kind = AST_CALL;
        int keys = strcmp(m, "keys") == 0;
        if (!js_rename(n, keys ? "@js_keys" : strcmp(m, "values") == 0 ? "@js_values" : "@js_items")) return NULL;
        return set_type(n, keys ? "list[string]" : "json") ? n->type_name : NULL;
    }
    if (strcmp(m, "append") == 0 && argc == 1) {
        if (!js_child(s, n->children[1])) return NULL;
        n->kind = AST_CALL;
        return js_rename(n, "@js_append") && set_type(n, "void") ? n->type_name : NULL;
    }
    if (text_method(m)) {                                 /* d["nom"].upper(): the text it holds */
        if (!js_wrap(n->children[0], "@js_to", "string")) return NULL;
        return check_text_method(s, n);
    }
    report("semantic error: a json value has no method '%s' (it has get, keys, values, items, append, and the "
           "methods of a text)\n", m);
    s->had_error = 1;
    return NULL;
}

/* len(v), int(v), float(v), str(v), bool(v) of a json value, as in Python; 0 when n is not one */
static const char *check_json_builtin(Semantic *s, AstNode *n, int *handled) {
    static const char *const names[][3] = {
        { "len", "@js_len", "int" }, { "int", "@js_int", "int" }, { "float", "@js_float", "float" },
        { "str", "@js_str", "string" }, { "bool", "@js_bool", "bool" }
    };
    *handled = 0;
    if (!n->text || n->child_count != 1 || find_function(s, n->text) || find_var(s, n->text)) return NULL;
    size_t k = 0;
    while (k < 5 && strcmp(n->text, names[k][0]) != 0) k++;
    if (k == 5) return NULL;
    AstKind c = n->children[0]->kind;
    int truth = k == 4;
    if (!truth && (c == AST_INTEGER || c == AST_FLOAT || c == AST_STRING || c == AST_BOOL || c == AST_LIST ||
                   c == AST_DICT || c == AST_TUPLE || c == AST_LAMBDA || c == AST_KWARG))
        return NULL;
    const char *t = expr_type(s, n->children[0]);
    if (!t) { *handled = 1; return NULL; }
    if (truth && !is_json(t)) {                  /* bool(x) of Clair: x != 0, len(s) != 0, x itself */
        *handled = 1;
        AstNode *x = n->children[0];
        if (strcmp(t, "bool") == 0) {           /* the call gives way to x */
            n->child_count = 0;
            AstNode tmp = *n;
            *n = *x;
            *x = tmp;
            ast_free(x);
            return n->type_name;
        }
        if (machine_bits(t) || is_float_type(t) || strcmp(t, "string") == 0) {
            AstNode *zero = strcmp(t, "string") == 0 || machine_bits(t) ? ast_new(AST_INTEGER, "0", 1) : ast_new(AST_FLOAT, "0.0", 3);
            if (!zero) return NULL;
            if (strcmp(t, "string") == 0) {
                AstNode *len = new_node(AST_CALL, "len", NULL);
                if (!len || !ast_add_child(len, x)) { ast_free(len); ast_free(zero); return NULL; }
                n->children[0] = len;
            }
            if (!ast_add_child(n, zero)) { ast_free(zero); return NULL; }
            n->kind = AST_BINARY;
            if (!js_rename(n, "!=")) return NULL;
            return expr_type(s, n);
        }
        report("semantic error: bool() takes a number, a text, a bool or a json value, got %s\n", shown_type(t));
        s->had_error = 1;
        return NULL;
    }
    if (!is_json(t)) return NULL;
    *handled = 1;
    return js_rename(n, names[k][1]) && set_type(n, names[k][2]) ? n->type_name : NULL;
}

/* a op b with a json value on one side: + - * / % give json, comparisons and in give bool */
static const char *check_json_binary(Semantic *s, AstNode *n, const char *left, const char *right) {
    const char *op = n->text;
    AstNode *a = n->children[0], *b = n->children[1];
    if (!strcmp(op, "and") || !strcmp(op, "or")) {                   /* the truth of the value, as Python */
        if ((is_json(left) && !js_wrap(a, "@js_bool", "bool")) || (is_json(right) && !js_wrap(b, "@js_bool", "bool")))
            return NULL;
        if ((!is_json(left) && strcmp(left, "bool") != 0) || (!is_json(right) && strcmp(right, "bool") != 0)) {
            error_type(s, "logical operators 'and' and 'or' require bool operands");
            return NULL;
        }
        return set_type(n, "bool") ? n->type_name : NULL;
    }
    static const char *const ops[] = { "+", "-", "*", "/", "%", "==", "!=", "<", "<=", ">", ">=", "in", "not in", NULL };
    size_t k = 0;
    while (ops[k] && strcmp(ops[k], op) != 0) k++;
    if (!ops[k]) {
        report("semantic error: operator '%s' does not work on json values\n", op);
        s->had_error = 1;
        return NULL;
    }
    if (!js_operand(s, a, left) || !js_operand(s, b, right)) return NULL;
    char name[16];
    if (k < 5) snprintf(name, sizeof(name), "@js_bin%s", op);
    else if (k < 11) snprintf(name, sizeof(name), "@js_cmp%s", op);
    else snprintf(name, sizeof(name), k == 11 ? "@js_in" : "@js_notin");
    n->kind = AST_CALL;
    if (!js_rename(n, name)) return NULL;
    return set_type(n, k < 5 ? "json" : "bool") ? n->type_name : NULL;
}

/*
 * V0.77: f(1, n=3) and the default values of def f(x: int, n: int = 2), as in Python.
 * The children of n from first on are the arguments; the params of fn from param on
 * (after self for a method), or the fields of a class (constructor), are what they go
 * to.  The call is rewritten with every argument in its place, a default value being
 * a copy of the one written in the def.  0 after an error, 1 otherwise.
 */
static void js_lines(AstNode *n, size_t line) {
    if (!n || !line) return;
    n->line = line;
    for (size_t i = 0; i < n->child_count; i++) js_lines(n->children[i], line);
}

static int bind_arguments(Semantic *s, AstNode *n, const AstNode *fn, size_t first, size_t param, const char *shown) {
    size_t kw = 0, positional = 0, count = 0;
    const AstNode *params[64];
    for (size_t i = param; i < fn->child_count && count < 64; i++) {
        AstNode *c = fn->children[i];
        if (c->kind == AST_PARAM || c->kind == AST_FIELD) params[count++] = c;
    }
    int defaults = 0;
    for (size_t i = 0; i < count; i++) defaults |= params[i]->kind == AST_PARAM && params[i]->child_count == 1;
    for (size_t i = first; i < n->child_count; i++) {
        if (n->children[i]->kind == AST_KWARG) kw++;
        else if (kw) {
            report("semantic error: %s(): a positional argument cannot follow a named argument, as in Python\n", shown);
            s->had_error = 1;
            return 0;
        } else positional++;
    }
    if (!kw && (!defaults || positional >= count)) return 1;      /* nothing to place: the usual checks */
    if (positional > count) return 1;                             /* "expects N arguments" */
    AstNode *slots[64] = { NULL };
    for (size_t i = 0; i < positional; i++) slots[i] = n->children[first + i];
    for (size_t i = first + positional; i < n->child_count; i++) {
        AstNode *k = n->children[i];
        size_t p = 0;
        while (p < count && strcmp(params[p]->text, k->text) != 0) p++;
        if (p == count || (p == 0 && param == 1 && !strcmp(k->text, "self"))) {
            report("semantic error: %s() got an unexpected keyword argument '%s'\n", shown, k->text);
            s->had_error = 1;
            return 0;
        }
        if (slots[p]) {
            report("semantic error: %s() got multiple values for argument '%s'\n", shown, k->text);
            s->had_error = 1;
            return 0;
        }
        if (k->child_count != 1) return 0;
        slots[p] = k->children[0];
    }
    for (size_t p = 0; p < count; p++) {
        if (slots[p]) continue;
        if (params[p]->kind != AST_PARAM || params[p]->child_count != 1) {
            report("semantic error: %s() missing required argument '%s'\n", shown, params[p]->text);
            s->had_error = 1;
            return 0;
        }
        slots[p] = ast_clone(params[p]->children[0]);
        if (!slots[p]) return 0;
        js_lines(slots[p], n->line);            /* json.loads(s) gives the line of the call to its errors */
    }
    for (size_t i = first + positional; i < n->child_count; i++) {      /* the named ones: their values moved */
        n->children[i]->child_count = 0;
        ast_free(n->children[i]);
    }
    n->child_count = first;
    for (size_t p = 0; p < count; p++)
        if (!ast_add_child(n, slots[p])) return 0;
    return 1;
}

/* V0.77: after the checks, the default values are no longer needed (each call has its arguments) */
static void drop_defaults(AstNode *program) {
    for (size_t i = 0; i < program->child_count; i++) {
        AstNode *fn = program->children[i];
        if (fn->kind != AST_FUNCTION) continue;
        for (size_t j = 0; j < fn->child_count; j++) {
            AstNode *p = fn->children[j];
            if (p->kind != AST_PARAM) continue;
            for (size_t k = 0; k < p->child_count; k++) ast_free(p->children[k]);
            p->child_count = 0;
        }
    }
}

static const char *expr_type_at(Semantic *s, AstNode *n) {
    if (!n) return NULL;

    switch (n->kind) {
        case AST_INTEGER:
            if (is_big(n->type_name)) return n->type_name;   /* typed by its context */
            return type_int_literal(s, n, "int");
        case AST_FLOAT:
            if (n->type_name && strcmp(n->type_name, "float32") == 0) return n->type_name;   /* typed by its context */
            set_type(n, "float");
            return n->type_name;
        case AST_BOOL:
            set_type(n, "bool");
            return n->type_name;
        case AST_STRING:
            set_type(n, "string");
            return n->type_name;
        case AST_LIST:
            return infer_list_literal(s, n);
        case AST_DICT:
            return infer_dict_literal(s, n);
        case AST_INDEX: {
            if (n->child_count != 2) return NULL;
            const char *base = expr_type(s, n->children[0]);
            const char *index = expr_type(s, n->children[1]);

            if (base && is_tuple_type(base)) return check_tuple_index(s, n, base);          /* V0.76 */
            if (base && is_json(base)) return check_json_index(s, n);                        /* V0.77 */

            if (base && is_ptr_type(base)) {           /* p[i]: no check at all */
                if (!require_absolue(s, "reading p[i] through a ptr")) return NULL;
                if (!index || !is_index_type(index)) {
                    report("semantic error: ptr index must be int, got %s\n", index ? index : "invalid");
                    s->had_error = 1;
                    return NULL;
                }
                set_type(n, ptr_element(base));
                return n->type_name;
            }

            if (base && is_list_type(base)) {
                if (!index || !is_index_type(index)) {
                    report("semantic error: list index must be int, got %s\n",
                            index ? index : "invalid");
                    s->had_error = 1;
                    return NULL;
                }
                set_type(n, list_element_type(base));
                return n->type_name;
            }

            if (base && (is_matrix_type(base) || is_matrix_row_type(base))) {
                if (!index || !is_index_type(index)) {
                    report("semantic error: matrix index must be int, got %s\n",
                            index ? index : "invalid");
                    s->had_error = 1;
                    return NULL;
                }
                if (is_matrix_type(base)) {
                    char row[32];
                    snprintf(row, sizeof(row), "matrix_row[%s]", matrix_element_type(base));
                    set_type(n, row);
                } else {
                    set_type(n, matrix_element_type(base));
                }
                return n->type_name;
            }

            if (base && is_dict_type(base)) {
                if (!key_fits(dict_key_type(base), index)) {
                    report("semantic error: dictionary key must be %s, got %s\n", dict_key_type(base),
                            index ? index : "invalid");
                    s->had_error = 1;
                    return NULL;
                }
                set_type(n, dict_value_type(base));
                return n->type_name;
            }

            if (base && strcmp(base, "string") == 0) {             /* V0.72: s[i], one character */
                if (!index || !is_index_type(index)) {
                    report("semantic error: string index must be int, got %s\n", index ? index : "invalid");
                    s->had_error = 1;
                    return NULL;
                }
                return to_text_call(n, "at", "string");
            }

            report("semantic error: indexing expects a list, a string or a dictionary, got %s\n",
                    base ? base : "invalid");
            s->had_error = 1;
            return NULL;
        }
        case AST_MEMBER: {
            if (n->child_count != 1 || !n->text) return NULL;
            const char *base = expr_type(s, n->children[0]);
            const AstNode *cls = base ? find_class(s, base) : NULL;
            if (!cls) {
                report("semantic error: member access expects a class object, got %s\n",
                        base ? base : "invalid");
                s->had_error = 1;
                return NULL;
            }
            const AstNode *field = find_field(cls, n->text);
            if (!field) {
                report("semantic error: class '%s' has no field '%s'\n", base, n->text);
                s->had_error = 1;
                return NULL;
            }
            set_type(n, field->type_name);
            return n->type_name;
        }
        case AST_IDENTIFIER: {
            if (n->text && strcmp(n->text, "None") == 0 && !find_var(s, n->text)) {
                /* V0.80: None, the json null of Python (a json value: d.get("k"), json.loads("null")...) */
                n->kind = AST_CALL;
                free(n->text);
                n->text = strdup("@js_null");
                if (!n->text) return NULL;
                return set_type(n, "json") ? n->type_name : NULL;
            }
            const char *type = find_var(s, n->text);
            const AstNode *named = type || !n->text ? NULL : find_function(s, n->text);
            if (named && strcmp(n->text, "main") != 0 && strncmp(n->text, "__test_", 7) != 0) {
                /* V0.75: integrer(carre, 0.0, 1.0): the function carre as a value, @fn:carre */
                const char *params[16];
                size_t count = 0;
                for (size_t i = 0; i < named->child_count && count < 16; i++)
                    if (named->children[i]->kind == AST_PARAM) params[count++] = named->children[i]->type_name;
                int tentative = s->probe_tentative;
                s->probe_tentative = 0;
                const char *result = call_result_type(s, named, NULL);
                if (s->probing && s->probe_tentative) {
                    s->probe_blocked = 1;          /* V0.73: wait until it is guessed for good */
                    result = NULL;
                }
                s->probe_tentative |= tentative;
                if (!result) return NULL;
                const char *ftype = fn_type_make(params, count, result);
                char *text = malloc(strlen(n->text) + 5);
                if (!ftype || !text) { free(text); return NULL; }
                sprintf(text, "@fn:%s", n->text);
                free(n->text);
                n->text = text;
                n->kind = AST_CALL;
                return set_type(n, ftype) ? n->type_name : NULL;
            }
            if (!type) {
                const char *suggestion = sem_quiet ? NULL : clair_v16_suggest(s, n->text);
                if (suggestion)
                    clair_v17_set_suggestion(suggestion);
                report("semantic error: undefined variable '%s'\n", n->text);
                if (suggestion && !clair_v17_diag_enabled()) {
                    fprintf(stderr,
                        "  suggestion : Vouliez-vous dire '%s' ?\n",
                        suggestion);
                }
                s->had_error = 1;
                return NULL;
            }
            set_type(n, type);
            return n->type_name;
        }
        case AST_CALL: {
            if (n->text && strcmp(n->text, "@fstring") == 0) return check_fstring(s, n);     /* V0.81 */
            if (n->text && strcmp(n->text, "@if") == 0) return check_choice(s, n, NULL);     /* V0.88 */
            /* V0.75: ops[i](x), ajouteur(3)(4): a call of the value before the parentheses */
            if (n->text && strcmp(n->text, "@call") == 0 && !n->type_name && n->child_count >= 1) {
                if (n->children[0]->kind == AST_LAMBDA) {
                    error_type(s, "(lambda ...)(x): call it through a variable, let f: def(int) -> int = lambda ...");
                    return NULL;
                }
                const char *ft = expr_type(s, n->children[0]);
                if (!ft) return NULL;
                return check_value_call(s, n, ft, "this value");
            }
            /* V0.75: a function value, a call through one, sorted, min... already checked */
            if (n->text && n->type_name && (strncmp(n->text, "@fn", 3) == 0 || !strcmp(n->text, "@sorted") ||
                                            !strcmp(n->text, "@dict_keys") ||
                                            !strcmp(n->text, "@sort") || !strcmp(n->text, "@minl") ||
                                            !strcmp(n->text, "@maxl") || !strcmp(n->text, "@sum") ||
                                            !strcmp(n->text, "@map") || !strcmp(n->text, "@filter")))
                return n->type_name;
            /* V0.72: a text call already checked (s.lower(), s[i], len(s), s * n) */
            if (n->text && strncmp(n->text, "@tx_", 4) == 0 && n->type_name) return n->type_name;
            /* V0.47: m.sqrt(x) after import math as m: the builtin, even if the program has its own sqrt */
            /* V0.75: f(x) with f a variable holding a function (it hides a function of the same name) */
            if (n->text && n->text[0] != '@') {
                const char *vt = find_var(s, n->text);
                if (vt && is_fn_type(vt)) return check_fn_call(s, n, vt);
            }
            if (n->text && n->text[0] != '@') {                   /* V0.77: len(v), int(v), str(v)... of json */
                int handled = 0;
                const char *jt = check_json_builtin(s, n, &handled);
                if (handled) return jt;
            }
            if (n->text && n->text[0] != '@') {
                int handled = 0;
                const char *lt = check_list_call(s, n, 0, &handled);
                if (handled) return lt;
            }
            if (n->text && strcmp(n->text, "zip") == 0 && !find_function(s, "zip") && !find_var(s, "zip"))
                return check_zip(s, n);                                       /* V0.76 */
            for (size_t i = 0; n->text && n->text[0] != '@' && i < n->child_count &&
                               !find_function(s, n->text) && !find_class(s, n->text); i++) {
                if (n->children[i]->kind == AST_KWARG) {      /* V0.77: the functions of the program take them */
                    report("semantic error: %s() has no argument %s= (named arguments work with the functions of the "
                           "program, sorted, sort, min and max)\n", n->text, n->children[i]->text);
                    s->had_error = 1;
                    return NULL;
                }
            }
            int from_math = 0;
            if (n->text && strncmp(n->text, "math.", 5) == 0) {
                char *plain = malloc(strlen(n->text + 5) + 1);
                if (!plain) return NULL;
                strcpy(plain, n->text + 5);
                free(n->text);
                n->text = plain;
                from_math = 1;
            }
            if (n->text && (!strcmp(n->text, "certfloat") ||
                            !strcmp(n->text, "certsqrt") ||
                            !strcmp(n->text, "certdigits"))) {
                const char *name = n->text;
                size_t expected = !strcmp(name, "certsqrt") ? 1 : 2;

                if (n->child_count != expected) {
                    report("semantic error: %s() expects %zu arguments\\n",
                           name, expected);
                    s->had_error = 1;
                    return NULL;
                }

                const char *first = expr_type(s, n->children[0]);
                const char *second = expected == 2
                    ? expr_type(s, n->children[1]) : NULL;

                const char *wanted = !strcmp(name, "certfloat")
                    ? "string" : "certfloat";

                if (!first || strcmp(first, wanted) ||
                    (expected == 2 && (!second || strcmp(second, "int")))) {
                    report("semantic error: %s() requires (%s%s)\\n",
                           name, wanted,
                           expected == 2 ? ", int" : "");
                    s->had_error = 1;
                    return NULL;
                }

                const char *result = !strcmp(name, "certdigits")
                    ? "string" : "certfloat";

                return set_type(n, result) ? n->type_name : NULL;
            }
            if (n->text && (strcmp(n->text, "bigint") == 0 || strcmp(n->text, "bigfloat") == 0)) {
                int flt = strcmp(n->text, "bigfloat") == 0;
                size_t count = flt ? 2 : 1;
                if (n->child_count != count) {
                    report("semantic error: %s() expects %zu arguments\n", n->text, count);
                    s->had_error = 1; return NULL;
                }
                const char *arg = expr_type(s, n->children[0]);
                if (!flt && arg && is_index_type(arg)) {          /* bigint(k): an int, exactly (V0.43) */
                    set_type(n, "bigint");
                    return n->type_name;
                }
                if (!flt && arg && strcmp(arg, "bigfloat") == 0) { /* bigint(x): vers zero, comme int() (V0.45) */
                    set_type(n, "bigint");
                    return n->type_name;
                }
                /* bigfloat(k, p), bigfloat(x, p), bigfloat(b, p) : int, float, bigint (V0.45) */
                int flt_from_number = flt && arg && (is_index_type(arg) || is_float_type(arg) ||
                                                     strcmp(arg, "bigint") == 0 || strcmp(arg, "bigfloat") == 0);
                if (!arg || (strcmp(arg, "string") != 0 && !flt_from_number)) {
                    report("semantic error: %s() expects a decimal string%s\n", n->text,
                            flt ? ", an int, a float or a bigint" : ", an int or a bigfloat");
                    s->had_error = 1; return NULL;
                }
                if (flt) {
                    const char *p = expr_type(s, n->children[1]);
                    if (!p || strcmp(p, "int") != 0) {
                        report("semantic error: bigfloat() precision must be int\n");
                        s->had_error = 1; return NULL;
                    }
                }
                set_type(n, flt ? "bigfloat" : "bigint");
                return n->type_name;
            }
            if (n->text && strncmp(n->text, "@slice", 6) == 0 && !n->type_name) return check_slice(s, n);
            if (n->text && strcmp(n->text, "@comprehension") == 0) return check_comprehension(s, n);
            if (n->text && n->text[0] == '@') return n->type_name;  /* builtin already checked */
            if (n->text && strcmp(n->text, "input_int") == 0) {
                if (n->child_count != 0) {
                    report("semantic error: input_int() expects 0 arguments, got %zu\n", n->child_count);
                    s->had_error = 1;
                    return NULL;
                }
                set_type(n, "int");
                return n->type_name;
            }

            if (n->text && strcmp(n->text, "len") == 0) {
                if (n->child_count != 1) {
                    report("semantic error: len() expects 1 argument, got %zu\n", n->child_count);
                    s->had_error = 1;
                    return NULL;
                }
                const char *arg = expr_type(s, n->children[0]);
                if (arg && is_matrix_type(arg)) {
                    error_type(s, "len() of a matrix is ambiguous: use rows(m) or cols(m)");
                    return NULL;
                }
                if (arg && is_tuple_type(arg)) {                    /* V0.76: its number of elements */
                    free(n->text);
                    n->text = malloc(6);
                    if (!n->text) return NULL;
                    strcpy(n->text, "@tlen");
                    return set_type(n, "int") ? n->type_name : NULL;
                }
                if (!arg || (strcmp(arg, "string") != 0 && !is_list_type(arg) && !is_dict_type(arg))) {
                    report("semantic error: len() expects string, list or dictionary, got %s\n", arg ? arg : "invalid");
                    s->had_error = 1;
                    return NULL;
                }
                if (strcmp(arg, "string") == 0) return to_text_call(n, "len", "int");   /* V0.72: in characters */
                set_type(n, "int");
                return n->type_name;
            }

            const AstNode *cls = find_class(s, n->text);
            if (cls) {
                if (!bind_arguments(s, n, cls, 0, 0, shown_name(cls->text))) return NULL;     /* V0.77 */
                if (n->child_count != cls->child_count) {
                    report("semantic error: class '%s' constructor expects %zu argument(s), got %zu\n",
                            n->text, cls->child_count, n->child_count);
                    s->had_error = 1;
                    return NULL;
                }
                for (size_t i = 0; i < cls->child_count; i++) {
                    const AstNode *field = cls->children[i];
                    const char *expected = field->type_name;
                    const char *actual = expr_type_expected(s, n->children[i], expected);
                    if (!actual || !assignable(expected, actual)) {
                        if (!sem_quiet) fprintf(stderr,
                                "semantic error: constructor argument %zu for '%s.%s' expects %s, got %s\n",
                                i + 1, cls->text, field->text, expected ? shown_type(expected) : "?",
                                shown_type(actual));
                        s->had_error = 1;
                        return NULL;
                    }
                }
                n->kind = AST_CONSTRUCT;
                set_type(n, cls->text);
                return n->type_name;
            }

            const AstNode *fn = from_math ? NULL : find_function(s, n->text);
            if (!fn) {
                int builtin = check_bignum_call(s, n);
                if (builtin == 0) builtin = check_matrix_builtin(s, n);
                if (builtin == 0) builtin = check_measure_call(s, n);
                if (builtin == 0) builtin = check_builtin_call(s, n);
                if (builtin == 0) builtin = check_random_call(s, n);
                if (builtin == 0) builtin = check_text_call(s, n);
                if (builtin == 0) builtin = check_io_call(s, n);
                if (builtin == 0) builtin = check_assert_call(s, n);
                if (builtin == 0) builtin = check_module_call(s, n);
                if (builtin == 0) builtin = check_absolue_call(s, n);
                if (builtin == 0) builtin = check_format_call(s, n);
                if (builtin == 1) return n->type_name;
                if (builtin == -1) return NULL;
                /* V0.47: f of an imported module is written orbite.f(...) */
                const char *hint = NULL;
                for (size_t i = 0; i < s->program->child_count && !hint; i++) {
                    const AstNode *other = s->program->children[i];
                    const char *dot = other->kind == AST_FUNCTION && other->text ? strchr(other->text, '.') : NULL;
                    if (dot && strcmp(dot + 1, n->text) == 0) hint = other->text;
                }
                const char *vt = find_var(s, n->text);
                if (vt) report("semantic error: %s is a %s, not a function: it cannot be called\n", n->text, shown_type(vt));
                else if (hint) report("semantic error: undefined function or class '%s' (did you mean %s(...)?)\n", n->text, hint);
                else report("semantic error: undefined function or class '%s'\n", n->text);
                s->had_error = 1;
                return NULL;
            }
            size_t param_count = fn->child_count ? fn->child_count - 1 : 0;
            const AstNode *fn_body = fn->child_count ? fn->children[fn->child_count - 1] : NULL;
            if (fn_body && fn_body->text && strcmp(fn_body->text, "absolue") == 0 && s->absolue == 0) {
                report("semantic error: %s() is an absolue def: call it inside an absolue { } block\n", n->text);
                s->had_error = 1;
                return NULL;
            }
            if (!bind_arguments(s, n, fn, 0, 0, shown_name(n->text))) return NULL;          /* V0.77 */
            if (n->child_count != param_count) {
                report("semantic error: function '%s' expects %zu argument(s), got %zu\n",
                        n->text, param_count, n->child_count);
                s->had_error = 1;
                return NULL;
            }
            for (size_t i = 0; i < param_count; i++) {
                const char *expected = fn->children[i]->type_name;
                const char *actual = expr_type_expected(s, n->children[i], expected);
                if (!actual || !assignable(expected, actual)) {
                    report("semantic error: argument %zu of '%s' expects %s, got %s\n",
                            i + 1, n->text, expected ? shown_type(expected) : "?", shown_type(actual));
                    s->had_error = 1;
                    return NULL;
                }
            }
            const char *result = call_result_type(s, fn, n);    /* V0.73 */
            if (!result) return NULL;
            set_type(n, result);
            return n->type_name;
        }
        case AST_METHOD_CALL: {
            /*
             * receiver.method(args) is resolved to the plain function
             * Class__method(receiver, args), so code generation needs no
             * knowledge of methods.  Children are [receiver, args...].
             */
            if (n->child_count < 1 || !n->text) return NULL;
            const char *receiver = expr_type(s, n->children[0]);
            if (receiver && strcmp(receiver, "string") == 0) return check_text_method(s, n);   /* V0.72 */
            if (receiver && is_json(receiver)) return check_json_method(s, n);                 /* V0.77 */
            if (receiver && (is_list_type(receiver) || is_dict_type(receiver))) {               /* V0.84 */
                int handled = 0;
                const char *rt = check_v084_method(s, n, receiver, &handled);
                if (handled) return rt;
            }
            if (receiver && is_dict_type(receiver)) {                                          /* V0.76 */
                int handled = 0;
                const char *dt = check_dict_method(s, n, receiver, &handled);
                if (handled) return dt;
            }
            if (receiver && is_list_type(receiver) && strcmp(n->text, "sort") == 0) {          /* V0.75 */
                int handled = 0;
                return check_list_call(s, n, 1, &handled);
            }
            const AstNode *cls = receiver ? find_class(s, receiver) : NULL;
            if (!cls) {
                if (receiver && is_list_type(receiver) && strcmp(n->text, "append") == 0) {
                    error_type(s, "append() needs a list variable or field, or a list element (v.append(x), obj.items.append(x), grid[i].append(x))");
                    return NULL;
                }
                report("semantic error: method call '%s' expects a class object, got %s\n",
                        n->text, receiver ? receiver : "invalid");
                s->had_error = 1;
                return NULL;
            }

            size_t mangled_len = strlen(cls->text) + 2 + strlen(n->text);
            char *mangled = malloc(mangled_len + 1);
            if (!mangled) return NULL;
            snprintf(mangled, mangled_len + 1, "%s__%s", cls->text, n->text);

            const AstNode *fn = find_function(s, mangled);
            const AstNode *fn_field = fn ? NULL : find_field(cls, n->text);
            if (fn_field && is_fn_type(fn_field->type_name)) {
                /* V0.75: b.action(3), the function kept in the field action */
                free(mangled);
                AstNode *member = new_node(AST_MEMBER, n->text, NULL);
                if (!member || !ast_add_child(member, n->children[0])) { ast_free(member); return NULL; }
                member->line = n->line;
                member->file = n->file;
                n->children[0] = member;
                if (!expr_type(s, member)) return NULL;
                char shown[256];
                snprintf(shown, sizeof(shown), "%s.%s", shown_name(cls->text), n->text);
                return check_value_call(s, n, fn_field->type_name, shown);
            }
            if (!fn) {
                if (find_field(cls, n->text)) {
                    report("semantic error: '%s.%s' is a field, not a method\n",
                            cls->text, n->text);
                } else {
                    report("semantic error: class '%s' has no method '%s'\n",
                            cls->text, n->text);
                }
                s->had_error = 1;
                free(mangled);
                return NULL;
            }

            size_t param_count = fn->child_count ? fn->child_count - 1 : 0; /* includes self */
            {                                                                  /* V0.77: v.f(1, n=2) */
                char shown[256];
                snprintf(shown, sizeof(shown), "%s.%s", shown_name(cls->text), n->text);
                if (!bind_arguments(s, n, fn, 1, 1, shown)) { free(mangled); return NULL; }
            }
            if (n->child_count != param_count) {
                report("semantic error: method '%s.%s' expects %zu argument(s), got %zu\n",
                        cls->text, n->text, param_count - 1, n->child_count - 1);
                s->had_error = 1;
                free(mangled);
                return NULL;
            }
            for (size_t i = 1; i < param_count; i++) {
                const char *expected = fn->children[i]->type_name;
                const char *actual = expr_type_expected(s, n->children[i], expected);
                if (!actual || !assignable(expected, actual)) {
                    report("semantic error: argument %zu of '%s.%s' expects %s, got %s\n",
                            i, cls->text, n->text, expected ? shown_type(expected) : "?",
                            shown_type(actual));
                    s->had_error = 1;
                    free(mangled);
                    return NULL;
                }
            }

            free(n->text);
            n->text = mangled;
            n->kind = AST_CALL;
            const char *result = call_result_type(s, fn, n);    /* V0.73 */
            if (!result) return NULL;
            set_type(n, result);
            return n->type_name;
        }
        case AST_CONSTRUCT:
            return n->type_name;
        case AST_BINARY:
            return binary_type(s, n);
        case AST_UNARY: {
            if (n->child_count != 1 || !n->text) return NULL;
            if (is_int_literal(n)) return type_int_literal(s, n, "int");   /* -9223372036854775808 fits */
            const char *operand = expr_type(s, n->children[0]);
            if (!operand) return NULL;
            if (is_json(operand) && strcmp(n->text, "-") == 0) {            /* V0.77: -v, not v of json */
                n->kind = AST_CALL;
                return js_rename(n, "@js_neg") && set_type(n, "json") ? n->type_name : NULL;
            }
            if (is_json(operand) && strcmp(n->text, "not") == 0) {
                if (!js_wrap(n->children[0], "@js_bool", "bool")) return NULL;
                operand = "bool";
            }
            if (is_measure(operand)) {                                       /* V0.53: -m */
                if (strcmp(n->text, "-") != 0) { error_type(s, "a measure only takes the unary operator '-'"); return NULL; }
                return set_type(n, "measure") ? n->type_name : NULL;
            }
            if (!strcmp(operand,"bigint") || !strcmp(operand,"bigfloat")) {
                if (strcmp(n->text,"-")) {error_type(s,"unary operator not supported for big numbers");return NULL;}
                set_type(n,operand);return n->type_name;
            }
            if (strcmp(n->text, "-") == 0) {
                if (is_ubig(operand)) {
                    report("semantic error: unary '-' is not allowed on %s (never negative): "
                                    "convert with int%d(x)\n", operand, 2 * big_bits(operand) > 1024 ? 1024 : 2 * big_bits(operand));
                    s->had_error = 1;
                    return NULL;
                }
                if (is_big(operand)) {
                    set_type(n, operand);
                    return n->type_name;
                }
                if (!is_numeric(operand)) {
                    error_type(s, "unary '-' requires an int or float operand");
                    return NULL;
                }
                set_type(n, operand);
                return n->type_name;
            }
            if (strcmp(n->text, "~") == 0) {
                if (!machine_bits(operand)) {
                    error_type(s, "'~' works on integers (int, u8 ... u64, i8 ... i32)");
                    return NULL;
                }
                set_type(n, operand);
                return n->type_name;
            }
            if (strcmp(n->text, "not") == 0) {
                if (strcmp(operand, "bool") != 0) {
                    error_type(s, "'not' requires a bool operand");
                    return NULL;
                }
                set_type(n, "bool");
                return n->type_name;
            }
            error_type(s, "unknown unary operator");
            return NULL;
        }
        case AST_TUPLE:
            return check_tuple_literal(s, n, NULL);                /* V0.76 */
        case AST_LAMBDA:
            error_type(s, "a lambda needs to know the types of its parameters: give it where a function is "
                          "expected (a parameter def(float) -> float, key=, map(), filter()), or write "
                          "let f: def(float) -> float = lambda x: ...");
            return NULL;
        case AST_KWARG:
            report("semantic error: named argument %s= is not allowed here\n", n->text);
            s->had_error = 1;
            return NULL;
        default:
            error_type(s, "invalid expression node");
            return NULL;
    }
}

static int check_block(Semantic *s, AstNode *block, int create_scope);

/*
 * Type of the target of a write: a variable named by `text`, or a field
 * chain stored as an extra last child (then `text` is NULL).
 */
static const char *write_target_type(Semantic *s, AstNode *n, size_t plain_children, const char *what) {
    if (!n->text) {
        if (n->child_count != plain_children + 1) return NULL;
        return expr_type(s, n->children[plain_children]);
    }
    const char *base = find_var(s, n->text);
    if (!base) {
        report("semantic error: %s undefined variable '%s'\n", what, n->text);
        s->had_error = 1;
    }
    return base;
}

static int check_stmt_at(Semantic *s, AstNode *n);
static int error_name_ok(const char *name);                          /* V0.80 */
static int check_except_names(Semantic *s, const AstNode *part);

static int check_stmt(Semantic *s, AstNode *n) {
    size_t saved_line = sem_line;
    const char *saved_file = sem_file;
    if (n && n->line) { sem_line = n->line; sem_file = n->file; }
    int ok = check_stmt_at(s, n);
    sem_line = saved_line;
    sem_file = saved_file;
    return ok;
}

static int check_stmt_at(Semantic *s, AstNode *n) {
    switch (n->kind) {
        case AST_LET: {
            if (!n->type_name) {
                /* V0.73: let x = 5, the type of its value, as in Python */
                AstNode *value = n->children[0];
                if ((value->kind == AST_LIST || value->kind == AST_DICT) && value->child_count == 0) {
                    int list = value->kind == AST_LIST;
                    report("semantic error: let %s = %s: an empty %s has no type to guess, write it: let %s: %s = %s\n",
                           n->text, list ? "[]" : "{}", list ? "list" : "dictionary", n->text,
                           list ? "list[int]" : "dict[string, int]", list ? "[]" : "{}");
                    s->had_error = 1;
                    return 0;
                }
                const char *actual = expr_type(s, value);
                if (!actual) return 0;
                if (is_matrix_row_type(actual)) {
                    error_type(s, "m[i] alone is a matrix row: write m[i][j]");
                    return 0;
                }
                if (n->text && strncmp(n->text, "@tup", 4) == 0 &&                      /* V0.76: let a, b = v */
                    !check_unpacked(s, n->text, actual, NULL)) return 0;
                if (!set_type(n, actual)) return 0;
                if (is_ptr_type(n->type_name) && !require_absolue(s, "a ptr variable")) return 0;
                return add_var(s, n->text, n->type_name);
            }
            if (is_ptr_type(n->type_name) && !require_absolue(s, "a ptr variable")) return 0;
            if (!is_known_type(s, n->type_name)) {                    /* V0.74: list[Inconnue] */
                report("semantic error: unknown type '%s' for variable '%s'\n", n->type_name, n->text);
                s->had_error = 1;
                return 0;
            }
            const char *actual = expr_type_expected(s, n->children[0], n->type_name);
            if (!actual) return 0;
            if (!assignable(n->type_name, actual)) {
                if (is_matrix_row_type(actual)) {
                    error_type(s, "m[i] alone is a matrix row: write m[i][j]");
                    return 0;
                }
                report("semantic error: cannot initialize %s '%s' with %s%s\n",
                        shown_type(n->type_name), n->text, shown_type(actual),
                        is_measure(actual) && is_numeric(n->type_name) ? ": value(m) gives its value" : "");
                s->had_error = 1;
                return 0;
            }
            return add_var(s, n->text, n->type_name);
        }
        case AST_ASSIGN: {
            const char *expected = find_var(s, n->text);
            if (!expected) {
                report("semantic error: assignment to undefined variable '%s'\n", n->text);
                s->had_error = 1;
                return 0;
            }
            if (is_ptr_type(expected) && !require_absolue(s, "changing a ptr variable")) return 0;
            if (s->absolue > 0 && block_takes_address(s->absolue_block, n->text)) {
                report("semantic error: %s = ... in this absolue block would free the data that "
                                "address(%s) points to\n", n->text, n->text);
                s->had_error = 1;
                return 0;
            }
            const char *actual = expr_type_expected(s, n->children[0], expected);
            if (!actual || !assignable(expected, actual)) {
                report("semantic error: cannot assign %s to %s variable '%s'%s\n",
                        actual ? actual : "invalid", expected, n->text,
                        is_measure(actual) && is_numeric(expected) ? ": value(m) gives its value" : "");
                s->had_error = 1;
                return 0;
            }
            return 1;
        }
        case AST_MEMBER_ASSIGN: {
            if (n->child_count != 2 || !n->text) return 0;
            const char *base = expr_type(s, n->children[0]);
            const AstNode *cls = base ? find_class(s, base) : NULL;
            if (!cls) {
                report("semantic error: member assignment expects a class object, got %s\n",
                        base ? base : "invalid");
                s->had_error = 1;
                return 0;
            }
            const AstNode *field = find_field(cls, n->text);
            if (!field) {
                report("semantic error: class '%s' has no field '%s'\n", base, n->text);
                s->had_error = 1;
                return 0;
            }
            const char *actual = expr_type_expected(s, n->children[1], field->type_name);
            if (!actual || !assignable(field->type_name, actual)) {
                report("semantic error: field '%s.%s' expects %s, got %s\n",
                        base, n->text, shown_type(field->type_name),
                        shown_type(actual));
                s->had_error = 1;
                return 0;
            }
            set_type(n, field->type_name);
            return 1;
        }
        case AST_INDEX_ASSIGN: {
            const char *base = write_target_type(s, n, 2, "assignment to");
            if (!base) return 0;
            if (is_tuple_type(base)) {                               /* V0.76 */
                error_type(s, "a tuple cannot be changed, as in Python: build a new one, t = (a, b)");
                return 0;
            }
            if (is_json(base)) {                                     /* V0.77: d["k"] = x */
                AstNode *target = n->text ? js_variable(n) : n->children[2];
                return target && check_json_store(s, n, target, n->children[0], n->children[1]);
            }
            if (strcmp(base, "string") == 0) {                     /* V0.72 */
                error_type(s, "a string cannot be changed in place, as in Python: build a new one, "
                              "s[0:i] + c + s[i + 1:]");
                return 0;
            }

            const char *index = expr_type(s, n->children[0]);

            if (is_ptr_type(base)) {
                if (!require_absolue(s, "writing p[i] through a ptr")) return 0;
                if (!index || !is_index_type(index)) {
                    report("semantic error: ptr index must be int, got %s\n", index ? index : "invalid");
                    s->had_error = 1;
                    return 0;
                }
                const char *element = ptr_element(base);
                const char *value = expr_type_expected(s, n->children[1], element);
                if (!value || !assignable(element, value)) {
                    report("semantic error: %s item assignment expects %s, got %s\n", base, element,
                            value ? value : "invalid");
                    s->had_error = 1;
                    return 0;
                }
                set_type(n, base);
                return 1;
            }

            if (is_list_type(base)) {
                if (!index || !is_index_type(index)) {
                    report("semantic error: list index must be int, got %s\n",
                            index ? index : "invalid");
                    s->had_error = 1;
                    return 0;
                }
                const char *element = list_element_type(base);
                const char *value = expr_type_expected(s, n->children[1], element);
                if (!value || !assignable(element, value)) {
                    report("semantic error: %s item assignment expects %s, got %s\n",
                            base, element, value ? value : "invalid");
                    s->had_error = 1;
                    return 0;
                }
                set_type(n, base);
                return 1;
            }

            if (is_dict_type(base)) {
                if (!key_fits(dict_key_type(base), index)) {
                    report("semantic error: dictionary key must be %s, got %s\n", dict_key_type(base),
                            index ? index : "invalid");
                    s->had_error = 1;
                    return 0;
                }
                const char *value_type = dict_value_type(base);
                const char *value = expr_type_expected(s, n->children[1], value_type);
                if (!value || !assignable(value_type, value)) {
                    report("semantic error: %s item assignment expects %s, got %s\n",
                            base, value_type, value ? value : "invalid");
                    s->had_error = 1;
                    return 0;
                }
                set_type(n, base);
                return 1;
            }

            report("semantic error: indexed assignment expects a list or dictionary, got %s\n", base);
            s->had_error = 1;
            return 0;
        }
        case AST_MATRIX_SET: {
            if (n->child_count != 3 && n->child_count != 4) return 0;
            const char *base = write_target_type(s, n, 3, "assignment to");
            if (!base) return 0;
            if (is_list_type(base) || is_dict_type(base) || is_json(base)) {
                /* V0.74: grid[i][j] = v on a list of lists (or d["a"]["b"] = v): (grid[i])[j] = v */
                AstNode *target = n->text ? ast_new(AST_IDENTIFIER, n->text, strlen(n->text)) : n->children[3];
                AstNode *row = ast_new(AST_INDEX, NULL, 0);
                if (!target || !row) { ast_free(row); return 0; }
                target->line = row->line = n->line;
                target->file = row->file = n->file;
                AstNode *i = n->children[0], *j = n->children[1], *value = n->children[2];
                n->child_count = 0;
                if (!ast_add_child(row, target) || !ast_add_child(row, i) || !ast_add_child(n, j) ||
                    !ast_add_child(n, value) || !ast_add_child(n, row)) return 0;
                free(n->text);
                n->text = NULL;
                n->kind = AST_INDEX_ASSIGN;
                return check_stmt_at(s, n);
            }
            if (!is_matrix_type(base)) {
                report("semantic error: '%s[i][j] = ...' needs a matrix, got %s\n",
                        n->text ? n->text : "field", base);
                s->had_error = 1;
                return 0;
            }
            for (size_t i = 0; i < 2; i++) {
                const char *idx = expr_type(s, n->children[i]);
                if (!idx || !is_index_type(idx)) {
                    report("semantic error: matrix index must be int, got %s\n", idx ? idx : "invalid");
                    s->had_error = 1;
                    return 0;
                }
            }
            const char *element = matrix_element_type(base);
            const char *value = expr_type_expected(s, n->children[2], element);
            if (!value || !assignable(element, value)) {
                report("semantic error: %s element assignment expects %s, got %s\n",
                        base, element, value ? value : "invalid");
                s->had_error = 1;
                return 0;
            }
            set_type(n, base);
            return 1;
        }
        case AST_LIST_APPEND: {
            const char *base = write_target_type(s, n, 1, "append on");
            if (!base) return 0;
            if (s->absolue > 0 && n->text && block_takes_address(s->absolue_block, n->text)) {
                report("semantic error: %s.append() in this absolue block could move the data that "
                                "address(%s) points to\n", n->text, n->text);
                s->had_error = 1;
                return 0;
            }
            if (is_json(base)) {                                     /* V0.77: v.append(x) */
                AstNode *target = n->text ? js_variable(n) : n->children[1];
                return target && check_json_store(s, n, target, NULL, n->children[0]);
            }
            if (!is_list_type(base)) {
                report("semantic error: append() expects a list, got %s\n", base);
                s->had_error = 1;
                return 0;
            }
            const char *element = list_element_type(base);
            const char *value = expr_type_expected(s, n->children[0], element);
            if (!value || !assignable(element, value)) {
                report("semantic error: %s.append() expects %s, got %s\n",
                        base, element, value ? value : "invalid");
                s->had_error = 1;
                return 0;
            }
            set_type(n, base);
            return 1;
        }
        case AST_RETURN: {
            /* V0.72: a function without -> type gives nothing back (void) */
            const char *fname = s->function_name ? shown_name(s->function_name) : "the function";
            if (s->return_type && strcmp(s->return_type, "@infer") == 0) {
                /* V0.73: what it gives back is guessed from its return statements */
                if (n->child_count == 0) return 1;
                AstNode *value = n->children[0];
                if (!s->probing) {
                    if ((value->kind == AST_LIST || value->kind == AST_DICT) && value->child_count == 0)
                        report("semantic error: %s() gives back an empty %s, of no known type: write it, "
                               "def %s(...) -> %s\n", fname, value->kind == AST_LIST ? "list" : "dictionary", fname,
                               value->kind == AST_LIST ? "list[int]" : "dict[string, int]");
                    else if (expr_type(s, value))
                        report("semantic error: what %s() gives back cannot be guessed: write its type, "
                               "def %s(...) -> type\n", fname, fname);
                    s->had_error = 1;
                    return 0;
                }
                s->probe_values = 1;
                const char *t = expr_type(s, value);
                if (!t) return 1;               /* not known yet, or a mistake the real check will show */
                if (!s->probe_type) s->probe_type = t;
                else if (strcmp(t, s->probe_type) != 0 && assignable(t, s->probe_type) && !assignable(s->probe_type, t))
                    s->probe_type = t;          /* return 1 here, return 2.5 there: float */
                else if (strcmp(t, s->probe_type) != 0 && tuple_converts(t, s->probe_type))
                    s->probe_type = t;          /* V0.76: return (1, 2) here, return (1.5, 2.0) there */
                return 1;
            }
            if (s->return_type && strcmp(s->return_type, "void") == 0) {
                if (n->child_count == 0) return 1;
                report("semantic error: %s() has no -> type, so it gives nothing back: write return alone, "
                       "or give it a type (def %s(...) -> type)\n", fname, fname);
                s->had_error = 1;
                return 0;
            }
            if (n->child_count == 0) {
                report("semantic error: return needs a value: %s() gives back %s\n", fname,
                       s->return_type ? s->return_type : "a value");
                s->had_error = 1;
                return 0;
            }
            const char *actual = expr_type_expected(s, n->children[0], s->return_type);
            if (!actual || !assignable(s->return_type, actual)) {
                report("semantic error: return expects %s, got %s\n",
                        s->return_type ? shown_type(s->return_type) : "?", shown_type(actual));
                s->had_error = 1;
                return 0;
            }
            return 1;
        }
        case AST_PRINT: {
            const char *type = expr_type(s, n->children[0]);
            if (!type) return 0;
            if (!machine_bits(type) && !is_float_type(type) && !is_measure(type) && !is_json(type) &&
                strcmp(type, "bool") != 0 && strcmp(type, "string") != 0 && !is_big(type) &&
                strcmp(type, "bigint") != 0 && strcmp(type, "bigfloat") != 0) {
                error_type(s, "print() received an unsupported type");
                return 0;
            }
            return 1;
        }
        case AST_IF: {
            const char *cond = expr_type(s, n->children[0]);
            if (is_json(cond)) cond = js_wrap(n->children[0], "@js_bool", "bool") ? "bool" : NULL;     /* V0.77 */
            if (!cond || strcmp(cond, "bool") != 0) {
                error_type(s, "if condition must be bool");
                return 0;
            }
            int absolue = n->children[1]->text && strcmp(n->children[1]->text, "absolue") == 0;
            AstNode *outer = s->absolue_block;
            if (absolue) { s->absolue++; if (!outer) s->absolue_block = n->children[1]; }
            int ok = check_block(s, n->children[1], 1);
            if (absolue) { s->absolue--; s->absolue_block = outer; }
            if (!ok) return 0;
            if (n->child_count == 3 && !check_block(s, n->children[2], 1)) return 0;
            return 1;
        }
        case AST_WHILE: {
            const char *cond = expr_type(s, n->children[0]);
            if (is_json(cond)) cond = js_wrap(n->children[0], "@js_bool", "bool") ? "bool" : NULL;     /* V0.77 */
            if (!cond || strcmp(cond, "bool") != 0) {
                error_type(s, "while condition must be bool");
                return 0;
            }
            return check_block(s, n->children[1], 1);
        }
        case AST_FOR: {
            size_t argc = n->child_count - 1;
            for (size_t i = 0; i < argc; i++) {
                const char *type = expr_type(s, n->children[i]);
                if (!type || !is_index_type(type)) {
                    error_type(s, "range() arguments must be int");
                    return 0;
                }
            }
            enter_scope(s);
            int ok = add_var(s, n->text, "int") && check_block(s, n->children[n->child_count - 1], 0);
            leave_scope(s);
            return ok;
        }
        case AST_FOR_EACH: {
            /* the list is evaluated before the loop variable exists */
            const char *list = expr_type(s, n->children[0]);
            if (!list) return 0;
            const char *element = list_element_type(list);
            if (is_dict_type(list)) element = dict_key_type(list);  /* for k in d: the keys, in order */
            if (strcmp(list, "string") == 0) element = "string";    /* V0.72: for c in s, its characters */
            if (is_json(list)) element = "json";                     /* V0.77: elements, keys or characters */
            if (!element) {
                char message[160];
                if (is_matrix_type(list)) {
                    snprintf(message, sizeof(message),
                             "for ... in needs a list, got %s: use for i in range(rows(m))", list);
                } else {
                    snprintf(message, sizeof(message), "for ... in needs a list, got %s", list);
                }
                error_type(s, message);
                return 0;
            }
            if (!set_type(n, list)) return 0;
            if (n->text && strncmp(n->text, "@elt", 4) == 0 &&                         /* V0.76: for a, b in pairs */
                !check_unpacked(s, n->text, element, list)) return 0;
            enter_scope(s);
            int ok = add_var(s, n->text, element) && check_block(s, n->children[1], 0);
            leave_scope(s);
            return ok;
        }
        case AST_EXPR_STMT:
            /* A call used as a statement; its result, if any, is discarded. */
            s->void_ok = n->child_count == 1 ? n->children[0] : NULL;
            return n->child_count == 1 && expr_type(s, n->children[0]) != NULL;
        case AST_BREAK:
        case AST_CONTINUE:
            return 1;
        case AST_TRY: {                                         /* V0.80 */
            if (!check_block(s, n->children[0], 1)) return 0;
            for (size_t i = 1; i < n->child_count; i++) {
                AstNode *part = n->children[i];
                if (part->kind != AST_EXCEPT || part->child_count != 1) { error_type(s, "invalid try"); return 0; }
                int handler = !part->type_name || part->type_name[0] != '@';
                if (handler && !check_except_names(s, part)) return 0;
                enter_scope(s);
                int ok = !part->text || add_var(s, part->text, "string");   /* except ValueError as e: e is its message */
                if (handler) s->except_depth++;
                ok = ok && check_block(s, part->children[0], 0);
                if (handler) s->except_depth--;
                leave_scope(s);
                if (!ok) return 0;
            }
            return 1;
        }
        case AST_RAISE: {                                       /* V0.80 */
            if (!n->text) {
                if (s->except_depth == 0) {
                    error_type(s, "raise alone gives again the error of an except: here, write raise ValueError(\"...\")");
                    return 0;
                }
                return 1;
            }
            if (!error_name_ok(n->text)) {
                char message[256];
                snprintf(message, sizeof(message), "raise %s: not the name of an error (ValueError, KeyError... or a name of "
                         "yours ending with Error)", n->text);
                error_type(s, message);
                return 0;
            }
            if (n->child_count == 1) {
                const char *type = expr_type(s, n->children[0]);
                if (!type) return 0;
                if (strcmp(type, "string") != 0) {
                    error_type(s, "raise ValueError(message): the message is a string (str(x) for a number)");
                    return 0;
                }
            }
            return 1;
        }
        default:
            error_type(s, "invalid statement node");
            return 0;
    }
}

/* V0.80: the name of an error: those of Python (ValueError, KeyError...), or a name of yours ending with Error or
 * Exception (raise SoldeError("...")), which is then an Exception */
static int error_name_ok(const char *name) {
    if (!name || !*name || !isupper((unsigned char)name[0])) return 0;
    for (const char *c = name; *c; c++) if (!isalnum((unsigned char)*c) && *c != '_') return 0;
    size_t n = strlen(name);
    if (n >= 5 && strcmp(name + n - 5, "Error") == 0) return 1;
    if (n >= 9 && strcmp(name + n - 9, "Exception") == 0) return 1;
    return strcmp(name, "StopIteration") == 0 || strcmp(name, "KeyboardInterrupt") == 0;
}

static int check_except_names(Semantic *s, const AstNode *part) {
    const char *names = part->type_name;
    while (names && *names) {
        const char *end = strchr(names, ',');
        size_t len = end ? (size_t)(end - names) : strlen(names);
        char name[128];
        if (len >= sizeof(name)) len = sizeof(name) - 1;
        memcpy(name, names, len);
        name[len] = '\0';
        if (!error_name_ok(name)) {
            char message[256];
            snprintf(message, sizeof(message), "except %s: not the name of an error (ValueError, KeyError, ZeroDivisionError, "
                     "Exception... or a name of yours ending with Error)", name);
            error_type(s, message);
            return 0;
        }
        names = end ? end + 1 : NULL;
    }
    return 1;
}

static int check_block(Semantic *s, AstNode *block, int create_scope) {
    if (!block || block->kind != AST_BLOCK) return 0;
    if (create_scope) enter_scope(s);
    int ok = 1;
    for (size_t i = 0; i < block->child_count; i++) {
        if (!check_stmt(s, block->children[i])) {
            ok = 0;
            break;
        }
    }
    if (create_scope) leave_scope(s);
    return ok;
}

static int check_class_decl(Semantic *s, AstNode *cls) {
    sem_line = cls->line;          /* V0.49 */
    sem_file = cls->file;
    if (!cls || cls->kind != AST_CLASS || !cls->text) return 0;

    for (size_t i = 0; i < cls->child_count; i++) {
        AstNode *field = cls->children[i];
        if (!field || field->kind != AST_FIELD || !field->text || !field->type_name) return 0;

        if (!is_known_type(s, field->type_name)) {
            report("semantic error: unknown type '%s' for field '%s.%s'\n",
                    field->type_name, cls->text, field->text);
            s->had_error = 1;
            return 0;
        }
        if (is_ptr_type(field->type_name)) {
            report("semantic error: field '%s.%s' cannot be a ptr: a ptr only lives inside absolue code\n",
                    cls->text, field->text);
            s->had_error = 1;
            return 0;
        }

        for (size_t j = 0; j < i; j++) {
            if (strcmp(field->text, cls->children[j]->text) == 0) {
                report("semantic error: duplicate field '%s.%s'\n", cls->text, field->text);
                s->had_error = 1;
                return 0;
            }
        }
    }
    return 1;
}

/*
 * V0.72: a function with a type that can reach its end without return.  Every
 * path ends with return: return itself, a block holding one, if/else whose two
 * branches do, while true with no break out of it.
 */
static int breaks_out(const AstNode *n) {
    if (!n) return 0;
    if (n->kind == AST_BREAK) return 1;
    if (n->kind == AST_WHILE || n->kind == AST_FOR || n->kind == AST_FOR_EACH) return 0;   /* their own break */
    for (size_t i = 0; i < n->child_count; i++) if (breaks_out(n->children[i])) return 1;
    return 0;
}

static int always_returns(const AstNode *n) {
    if (!n) return 0;
    switch (n->kind) {
        case AST_RETURN:
            return 1;
        case AST_BLOCK:
            for (size_t i = 0; i < n->child_count; i++) if (always_returns(n->children[i])) return 1;
            return 0;
        case AST_IF:
            return n->child_count == 3 && always_returns(n->children[1]) && always_returns(n->children[2]);
        case AST_WHILE:
            return n->child_count == 2 && n->children[0]->kind == AST_BOOL && n->children[0]->text &&
                   strcmp(n->children[0]->text, "true") == 0 && !breaks_out(n->children[1]);
        case AST_RAISE:                                         /* V0.80: it never goes on */
            return 1;
        case AST_TRY: {                                         /* V0.80: the try and every except return, or the finally does */
            int all = always_returns(n->children[0]);
            for (size_t i = 1; i < n->child_count; i++) {
                const AstNode *part = n->children[i];
                if (part->type_name && strcmp(part->type_name, "@finally") == 0) {
                    if (always_returns(part->children[0])) return 1;
                } else if (!part->type_name || strcmp(part->type_name, "@else") != 0) {
                    all = all && always_returns(part->children[0]);
                }
            }
            return all;
        }
        default:
            return 0;
    }
}

/* the value given back when such a function reaches its end, as Python gives None: 0, 0.0, false, "", [], {} */
static AstNode *zero_value(const char *type) {
    if (!type) return NULL;
    if (machine_bits(type) || is_big(type)) return ast_new(AST_INTEGER, "0", 1);
    if (strcmp(type, "bigint") == 0) {
        AstNode *call = ast_new(AST_CALL, "bigint", 6), *zero = ast_new(AST_INTEGER, "0", 1);
        if (!call || !zero || !ast_add_child(call, zero)) { ast_free(call); ast_free(zero); return NULL; }
        return call;
    }
    if (is_float_type(type)) return ast_new(AST_FLOAT, "0.0", 3);
    if (strcmp(type, "bool") == 0) return ast_new(AST_BOOL, "false", 5);
    if (strcmp(type, "string") == 0) return ast_new(AST_STRING, "", 0);
    if (is_list_type(type)) return ast_new(AST_LIST, NULL, 0);
    if (is_dict_type(type)) return ast_new(AST_DICT, NULL, 0);
    if (strcmp(type, "json") == 0) {                             /* V0.77: Python's None */
        AstNode *none = ast_new(AST_CALL, "@js_null", 8);
        if (none && !ast_set_type(none, "json", 4)) { ast_free(none); return NULL; }
        return none;
    }
    return NULL;
}

static const char *zero_text(const char *type) {
    if (is_list_type(type)) return "an empty list";
    if (is_dict_type(type)) return "an empty dict";
    if (strcmp(type, "bool") == 0) return "false";
    if (strcmp(type, "string") == 0) return "\"\"";
    if (is_float_type(type)) return "0.0";
    return "0";
}

static int end_with_return(Semantic *s, AstNode *fn) {
    AstNode *body = fn->children[fn->child_count - 1];
    if (strcmp(fn->type_name, "void") == 0 || strcmp(fn->type_name, "@infer") == 0 ||
        strcmp(fn->text, "main") == 0 || always_returns(body)) return 1;
    if (strncmp(fn->text, "__test_", 7) == 0) return 1;
    AstNode *zero = zero_value(fn->type_name);
    if (!zero) {
        report("semantic error: %s() can reach its end without return: add a return of %s at the end\n",
               shown_name(fn->text), fn->type_name);
        s->had_error = 1;
        return 0;
    }
    AstNode *ret = ast_new(AST_RETURN, NULL, 0);
    if (!ret || !ast_add_child(ret, zero)) { ast_free(ret); ast_free(zero); return 0; }
    zero->line = ret->line = fn->line;
    zero->file = ret->file = fn->file;
    if (!ast_add_child(body, ret)) { ast_free(ret); return 0; }
    fprintf(stderr, "warning: %s() can reach its end without return: it then gives back %s", shown_name(fn->text),
            zero_text(fn->type_name));
    if (fn->file) fprintf(stderr, " (%s, line %zu)\n", fn->file, fn->line);
    else fprintf(stderr, " (line %zu)\n", fn->line);
    return 1;
}

static int check_function_signature(Semantic *s, AstNode *fn) {
    sem_line = fn->line;          /* V0.49 */
    sem_file = fn->file;
    if (!fn || fn->kind != AST_FUNCTION || !fn->type_name) return 0;
    if (strcmp(fn->type_name, "void") != 0 && strcmp(fn->type_name, "@infer") != 0 && !is_known_type(s, fn->type_name)) {
        report("semantic error: unknown return type '%s' for function '%s'\n",
                fn->type_name, fn->text);
        s->had_error = 1;
        return 0;
    }

    size_t param_count = fn->child_count ? fn->child_count - 1 : 0;
    for (size_t i = 0; i < param_count; i++) {
        AstNode *param = fn->children[i];
        if (!param->type_name || !is_known_type(s, param->type_name)) {
            report("semantic error: unknown type '%s' for parameter '%s' of '%s'\n",
                    param->type_name ? param->type_name : "?", param->text, fn->text);
            s->had_error = 1;
            return 0;
        }
    }
    return 1;
}

static int check_function(Semantic *s, AstNode *fn) {
    sem_line = fn->line;          /* V0.49 */
    sem_file = fn->file;
    if (!end_with_return(s, fn)) return 0;
    s->return_type = fn->type_name;
    s->function_name = fn->text;
    enter_scope(s);

    size_t param_count = fn->child_count ? fn->child_count - 1 : 0;
    AstNode *body = fn->children[fn->child_count - 1];
    int absolue = body->text && strcmp(body->text, "absolue") == 0;
    int takes_ptr = is_ptr_type(fn->type_name);
    for (size_t i = 0; i < param_count; i++) takes_ptr |= is_ptr_type(fn->children[i]->type_name);
    if (takes_ptr && !absolue) {
        report("semantic error: %s() takes or returns a ptr: write absolue def %s(...)\n", fn->text, fn->text);
        s->had_error = 1;
        leave_scope(s);
        s->return_type = NULL;
        return 0;
    }
    for (size_t i = 0; i < param_count; i++) {
        AstNode *param = fn->children[i];
        if (!add_var(s, param->text, param->type_name)) {
            leave_scope(s);
            return 0;
        }
    }

    if (absolue) { s->absolue++; s->absolue_block = body; }
    int ok = check_block(s, body, 0);
    if (absolue) { s->absolue--; s->absolue_block = NULL; }
    leave_scope(s);
    s->return_type = NULL;
    return ok;
}

/*
 * V0.73: def f(x: int) { return x * 2 } gives back an int, as Python would.  Each
 * function without -> type is read quietly, only to see what its return
 * statements give; one that calls a function not guessed yet waits for the next
 * round.  A recursive one (def fact(n: int) { if n < 2 { return 1 } return n *
 * fact(n - 1) }) takes, for its own calls, what its other return statements give,
 * until the guess no longer changes.  Without any return value: void.
 */
static void guess_return_types(Semantic *s) {
    AstNode *program = s->program;
    size_t count = 0;
    for (size_t i = 0; i < program->child_count; i++) {
        AstNode *fn = program->children[i];
        count += fn->kind == AST_FUNCTION && fn->type_name && strcmp(fn->type_name, "@infer") == 0;
    }
    if (count == 0) return;
    InferEntry *entries = calloc(count, sizeof(*entries));
    if (!entries) return;
    size_t k = 0;
    for (size_t i = 0; i < program->child_count; i++) {
        AstNode *fn = program->children[i];
        if (fn->kind == AST_FUNCTION && fn->type_name && strcmp(fn->type_name, "@infer") == 0) entries[k++].fn = fn;
    }
    s->infer = entries;
    s->infer_count = count;
    for (size_t round = 0; round < 2 * count + 2; round++) {
        int changed = 0;
        for (size_t i = 0; i < count; i++) {
            InferEntry *e = &entries[i];
            if (e->done) continue;
            /* read the body quietly; whatever it changes in the scopes is put back */
            size_t var_count = s->var_count, depth = s->depth;
            int had_error = s->had_error, absolue = s->absolue;
            AstNode *absolue_block = s->absolue_block;
            s->probing = 1;
            s->probe_fn = e->fn;
            s->probe_type = NULL;
            s->probe_values = s->probe_blocked = s->probe_tentative = 0;
            sem_quiet++;
            (void)check_function(s, e->fn);
            sem_quiet--;
            while (s->var_count > var_count) free(s->vars[--s->var_count].name);
            s->depth = depth;
            s->had_error = had_error;
            s->absolue = absolue;
            s->absolue_block = absolue_block;
            s->return_type = NULL;
            s->probing = 0;
            const char *t = s->probe_type;
            if (!s->probe_blocked && (!s->probe_tentative || (t && e->type && strcmp(t, e->type) == 0))) {
                if (t) (void)ast_set_type(e->fn, t, strlen(t));
                else if (!s->probe_values) (void)ast_set_type(e->fn, "void", 4);
                e->done = 1;                    /* still @infer: the real check says why */
                changed = 1;
            } else if (t && (!e->type || strcmp(t, e->type) != 0)) {
                free(e->type);
                e->type = malloc(strlen(t) + 1);
                if (e->type) strcpy(e->type, t);
                changed = 1;
            }
        }
        if (!changed) break;
    }
    for (size_t i = 0; i < count; i++) {
        if (!entries[i].done && entries[i].type) (void)ast_set_type(entries[i].fn, entries[i].type, strlen(entries[i].type));
        free(entries[i].type);
    }
    free(entries);
    s->infer = NULL;
    s->infer_count = 0;
}

int semantic_check(AstNode *program) {
    if (!program || program->kind != AST_PROGRAM) return 0;

    Semantic s = {0};
    s.program = program;
    sem_line = 0;
    sem_file = NULL;

    /* Classes and functions share one top-level namespace because ClassName(...)
       is constructor syntax, just like a call. */
    for (size_t i = 0; i < program->child_count; i++) {
        AstNode *decl = program->children[i];
        if (!decl->text || (decl->kind != AST_CLASS && decl->kind != AST_FUNCTION)) {
            error_type(&s, "invalid top-level declaration");
            goto done;
        }
        for (size_t j = 0; j < i; j++) {
            AstNode *prev = program->children[j];
            if (prev->text && strcmp(decl->text, prev->text) == 0) {
                sem_line = decl->line;
                sem_file = decl->file;
                report("semantic error: duplicate top-level name '%s'\n", decl->text);
                s.had_error = 1;
                goto done;
            }
        }
    }

    for (size_t i = 0; i < program->child_count && !s.had_error; i++) {
        AstNode *decl = program->children[i];
        if (decl->kind == AST_CLASS) {
            if (!check_class_decl(&s, decl)) break;
        } else if (decl->kind == AST_FUNCTION) {
            if (!check_function_signature(&s, decl)) break;
        }
    }

    if (!s.had_error) guess_return_types(&s);          /* V0.73 */
    for (size_t i = 0; i < program->child_count && !s.had_error; i++) {
        AstNode *decl = program->children[i];
        if (decl->kind == AST_FUNCTION && !check_function(&s, decl)) break;
    }

    if (!s.had_error) drop_defaults(program);       /* V0.77 */
done:
    while (s.var_count > 0) free(s.vars[--s.var_count].name);
    free(s.vars);
    return !s.had_error;
}

/*
 * C identifier hygiene.
 *
 * Variables, parameters and fields keep their Clair spelling in the generated
 * C, which breaks when that spelling is a C keyword or a macro / name the
 * generated code itself relies on (`char`, `default`, `NULL`, `strlen`, ...).
 * Such names get a `clair_u_` prefix.  The rename is a pure function of the
 * name, so every reference stays consistent.  It runs after semantic_check so
 * error messages keep showing the original spelling.  Functions need no
 * renaming here: code generation prefixes all of them with `clair_fn_`.
 */
static int collides_with_c(const char *name) {
    static const char *const reserved[] = {
        "auto", "case", "char", "const", "default", "do", "double", "enum",
        "extern", "goto", "inline", "long", "register", "restrict", "short",
        "signed", "sizeof", "static", "struct", "switch", "typedef", "union",
        "unsigned", "void", "volatile",
        "NULL", "EOF", "errno", "stdin", "stdout", "stderr", "offsetof",
        "strlen", "strcmp", "int64_t", "uint64_t", "intmax_t", "size_t",
        "INT64_MIN", "INT64_MAX", "SIZE_MAX",
        NULL
    };
    for (size_t i = 0; reserved[i]; i++) {
        if (strcmp(name, reserved[i]) == 0) return 1;
    }
    if (strncmp(name, "clair_", 6) == 0 || strncmp(name, "Clair", 5) == 0) return 1;
    if (name[0] == '_' && (name[1] == '_' || (name[1] >= 'A' && name[1] <= 'Z'))) return 1;
    return 0;
}

static void mangle_node(AstNode *n) {
    if (!n) return;

    /* V0.47: the function f of the module orbite is orbite.f in Clair, orbite__mod__f in C
       (V0.75: also given as a value, @fn:orbite.f) */
    if ((n->kind == AST_FUNCTION || n->kind == AST_CALL) && n->text && strchr(n->text, '.') &&
        (n->text[0] != '@' || strncmp(n->text, "@fn:", 4) == 0)) {
        size_t dots = 0;
        for (const char *q = n->text; *q; q++) dots += *q == '.';
        char *renamed = malloc(strlen(n->text) + dots * 6 + 1), *w = renamed;
        if (renamed) {
            for (const char *q = n->text; *q; q++) {
                if (*q == '.') { memcpy(w, "__mod__", 7); w += 7; }
                else *w++ = *q;
            }
            *w = '\0';
            free(n->text);
            n->text = renamed;
        }
    }

    switch (n->kind) {
        case AST_IDENTIFIER:
        case AST_LET:
        case AST_ASSIGN:
        case AST_INDEX_ASSIGN:
        case AST_MATRIX_SET:
        case AST_LIST_APPEND:
        case AST_FOR:
        case AST_FOR_EACH:
        case AST_PARAM:
        case AST_FIELD:
        case AST_MEMBER:
        case AST_MEMBER_ASSIGN:
            if (n->text && n->text[0] == '@' && n->kind != AST_MEMBER) {
                /* a variable made by the parser (@enum1): clair_h_enum1, out of reach of user names */
                size_t len = strlen(n->text);
                char *renamed = malloc(len + 8);
                if (renamed) {
                    memcpy(renamed, "clair_h_", 8);
                    memcpy(renamed + 8, n->text + 1, len);
                    free(n->text);
                    n->text = renamed;
                }
            } else if (n->text && collides_with_c(n->text)) {
                size_t len = strlen(n->text);
                char *renamed = malloc(len + 9);
                if (renamed) {
                    memcpy(renamed, "clair_u_", 8);
                    memcpy(renamed + 8, n->text, len + 1);
                    free(n->text);
                    n->text = renamed;
                }
            }
            break;
        default:
            break;
    }

    for (size_t i = 0; i < n->child_count; i++) mangle_node(n->children[i]);
}

void semantic_mangle_c_identifiers(AstNode *program) {
    mangle_node(program);
}
