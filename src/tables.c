#include "tables.h"
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

int table_is(const AstNode *fn) {
    return fn && fn->kind == AST_FUNCTION && fn->src_text && strncmp(fn->src_text, "table ", 6) == 0;
}

int table_size(const AstNode *fn, long *rows, long *columns) {
    return table_is(fn) && sscanf(fn->src_text, "table %ld %ld", rows, columns) == 2;
}

/* ---------- Writing it: every value is worked out here ---------- */

static int fold(const AstNode *n, double *v, int *whole) {
    if (!n) return 0;
    if (n->unit) return 0;
    if (n->kind == AST_INTEGER || n->kind == AST_FLOAT) {
        char *end;
        *v = strtod(n->text, &end);
        *whole = n->kind == AST_INTEGER;
        return *end == '\0' || (n->kind == AST_FLOAT && (*end == 'f' || *end == 'F'));
    }
    double a, b;
    int wa, wb;
    if (n->kind == AST_UNARY && n->text && n->child_count == 1 && n->text[0] == '-' && !n->text[1]) {
        if (!fold(n->children[0], &a, whole)) return 0;
        *v = -a;
        return 1;
    }
    if (n->kind == AST_BINARY && n->text && n->child_count == 2 && !n->text[1] &&
        fold(n->children[0], &a, &wa) && fold(n->children[1], &b, &wb)) {
        *whole = wa && wb;
        switch (n->text[0]) {
            case '+': *v = a + b; return 1;
            case '-': *v = a - b; return 1;
            case '*': *v = a * b; return 1;
            case '/': *v = a / b; return b != 0.0 && !*whole;     /* 1 / 2 of whole numbers: not here */
            default: return 0;
        }
    }
    return 0;
}

typedef struct { char *s; size_t n, cap; } Text;

static int add(Text *t, const char *fmt, ...) {
    for (;;) {
        va_list args;
        va_start(args, fmt);
        int k = vsnprintf(t->s ? t->s + t->n : NULL, t->s ? t->cap - t->n : 0, fmt, args);
        va_end(args);
        if (k < 0) return 0;
        if (t->s && t->n + (size_t)k < t->cap) { t->n += (size_t)k; return 1; }
        size_t cap = t->cap ? t->cap * 2 + (size_t)k : 256 + (size_t)k;
        char *more = realloc(t->s, cap);
        if (!more) return 0;
        t->s = more;
        t->cap = cap;
    }
}

/* a number that both C and GLSL read as a float, or as an int */
static int add_number(Text *t, double v, int as_int) {
    if (as_int) return add(t, "%.0f", v);
    char s[64];
    snprintf(s, sizeof(s), "%.17g", v);
    for (int digits = 6; digits < 17; digits++) {                /* the shortest text that gives the same number */
        char shorter[64];
        snprintf(shorter, sizeof(shorter), "%.*g", digits, v);
        if (strtod(shorter, NULL) == v) { memcpy(s, shorter, sizeof(s)); break; }
    }
    return add(t, "%s%s", s, strpbrk(s, ".e") ? "" : ".0");
}

static int add_value(Text *t, const AstNode *n, const char *type, char *why, size_t size) {
    double v;
    int whole;
    if (strncmp(type, "vec", 3) == 0) {
        size_t want = (size_t)(type[3] - '0');
        if (n->kind != AST_CALL || !n->text || strcmp(n->text, type) != 0 || (n->child_count != want && n->child_count != 1)) {
            snprintf(why, size, "each value must be %s(...), with numbers", type);
            return 0;
        }
        add(t, "%s(", type);
        for (size_t i = 0; i < n->child_count; i++) {
            if (!fold(n->children[i], &v, &whole)) { snprintf(why, size, "the values of a table are numbers, known in advance"); return 0; }
            if (i) add(t, ", ");
            add_number(t, v, 0);
        }
        return add(t, ")\n");
    }
    if (!fold(n, &v, &whole) || !isfinite(v)) { snprintf(why, size, "the values of a table are numbers, known in advance"); return 0; }
    if (strcmp(type, "int") == 0 && (!whole || fabs(v) > 9e15)) { snprintf(why, size, "a table of int holds whole numbers"); return 0; }
    return add_number(t, v, strcmp(type, "int") == 0) && add(t, "\n");
}

static AstNode *param(const char *name) {
    AstNode *p = ast_new(AST_PARAM, name, strlen(name));
    if (p) ast_set_type(p, "int", 3);
    return p;
}

AstNode *table_make(const AstNode *name, const char *type, AstNode *list, char *why, size_t size) {
    if (strcmp(type, "float") != 0 && strcmp(type, "int") != 0 && strcmp(type, "vec2") != 0 && strcmp(type, "vec3") != 0 &&
        strcmp(type, "vec4") != 0) {
        snprintf(why, size, "a table holds float, int, vec2, vec3 or vec4");
        return NULL;
    }
    if (!list || list->kind != AST_LIST || !list->child_count) { snprintf(why, size, "write its values: table %s: %s = [1.0, 2.0]", name->text, type); return NULL; }
    size_t rows = list->child_count, columns = 0;
    int two = list->children[0]->kind == AST_LIST;
    Text t = { 0 };
    for (size_t i = 0; i < rows; i++) {
        const AstNode *row = list->children[i];
        if ((row->kind == AST_LIST) != two) { snprintf(why, size, "every row must be written the same way"); free(t.s); return NULL; }
        size_t n = two ? row->child_count : 1;
        if (!i) {
            columns = n;
            if (!n) { snprintf(why, size, "a row is empty"); return NULL; }
            if (!add(&t, "table %zu %zu %s\n", rows, two ? columns : (size_t)0, type)) return NULL;
        } else if (n != columns) {
            snprintf(why, size, "row %zu has %zu values, and the first one %zu", i + 1, n, columns);
            free(t.s);
            return NULL;
        }
        for (size_t j = 0; j < n; j++)
            if (!add_value(&t, two ? row->children[j] : row, type, why, size)) { free(t.s); return NULL; }
    }
    AstNode *fn = ast_new(AST_FUNCTION, name->text, strlen(name->text)), *body = ast_new(AST_BLOCK, NULL, 0), *ret = ast_new(AST_RETURN, NULL, 0);
    /* a body the checks accept ; what is written is table_write_c or the GLSL table */
    AstNode *first = two ? list->children[0]->children[0] : list->children[0];
    AstNode *zero = strcmp(type, "float") == 0 ? ast_new(AST_FLOAT, "0.0", 3) : strcmp(type, "int") == 0 ? ast_new(AST_INTEGER, "0", 1) : ast_clone(first);
    int ok = fn && body && ret && zero && ast_set_type(fn, type, strlen(type)) && ast_add_child(fn, param("i")) &&
             (!two || ast_add_child(fn, param("j"))) && ast_add_child(ret, zero) && ast_add_child(body, ret) && ast_add_child(fn, body);
    if (!ok) { snprintf(why, size, "out of memory"); free(t.s); return NULL; }
    fn->src_text = t.s;
    return fn;
}

/* ---------- Reading it ---------- */

static AstNode *all;
static int bad;

static void complain(const AstNode *n, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    fputs("semantic error: ", stderr);
    vfprintf(stderr, fmt, args);
    va_end(args);
    if (n->line && n->file) fprintf(stderr, " (line %zu of %s)", n->line, n->file);
    else if (n->line) fprintf(stderr, " (line %zu)", n->line);
    fputc('\n', stderr);
    bad = 1;
}

/* a parameter or a variable of the function hides the table */
static int hidden(const AstNode *n, const char *name) {
    if (!n) return 0;
    if ((n->kind == AST_PARAM || n->kind == AST_LET || n->kind == AST_FOR || n->kind == AST_FOR_EACH) && n->text && strcmp(n->text, name) == 0) return 1;
    for (size_t i = 0; i < n->child_count; i++) if (hidden(n->children[i], name)) return 1;
    return 0;
}

static const AstNode *find(const AstNode *fn, const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < all->child_count; i++)
        if (table_is(all->children[i]) && strcmp(all->children[i]->text, name) == 0) return hidden(fn, name) ? NULL : all->children[i];
    return NULL;
}

static void check_index(const AstNode *at, const char *name, long n, const char *what) {
    double v;
    int whole;
    if (fold(at, &v, &whole) && whole && (v < 0 || v >= (double)n))
        complain(at, "%s has %ld %s: [%.0f] does not exist, they go from 0 to %ld", name, n, what, v, n - 1);
}

static void visit(const AstNode *fn, AstNode *n) {
    if (!n) return;
    const AstNode *t;
    long rows, columns;
    if (n->kind == AST_INDEX && n->child_count == 2) {
        AstNode *base = n->children[0];
        if (base->kind == AST_INDEX && base->child_count == 2 && base->children[0]->kind == AST_IDENTIFIER &&
            (t = find(fn, base->children[0]->text)) && table_size(t, &rows, &columns) && columns) {
            AstNode *i = base->children[1], *j = n->children[1];
            check_index(i, t->text, rows, "rows");
            check_index(j, t->text, columns, "columns");
            ast_free(base->children[0]);
            base->child_count = 0;
            ast_free(base);
            n->kind = AST_CALL;
            free(n->text);
            n->text = strdup(t->text);
            n->children[0] = i;
            n->children[1] = j;
            visit(fn, i);
            visit(fn, j);
            return;
        }
        if (base->kind == AST_IDENTIFIER && (t = find(fn, base->text)) && table_size(t, &rows, &columns)) {
            if (columns) { complain(n, "%s has rows and columns: read %s[i][j]", t->text, t->text); return; }
            AstNode *i = n->children[1];
            check_index(i, t->text, rows, "values");
            ast_free(base);
            n->kind = AST_CALL;
            free(n->text);
            n->text = strdup(t->text);
            n->children[0] = i;
            n->child_count = 1;
            visit(fn, i);
            return;
        }
    }
    if (n->kind == AST_CALL && n->text && strcmp(n->text, "len") == 0 && n->child_count == 1 && n->children[0]->kind == AST_IDENTIFIER &&
        (t = find(fn, n->children[0]->text)) && table_size(t, &rows, &columns)) {
        char s[32];
        snprintf(s, sizeof(s), "%ld", rows);
        ast_free(n->children[0]);
        n->child_count = 0;
        n->kind = AST_INTEGER;
        free(n->text);
        n->text = strdup(s);
        return;
    }
    if (n->kind == AST_CALL && find(fn, n->text)) { complain(n, "%s is a table: read %s[i]", n->text, n->text); return; }
    if (n->kind == AST_IDENTIFIER && find(fn, n->text)) { complain(n, "%s is a table: read one of its values, %s[i]", n->text, n->text); return; }
    if ((n->kind == AST_INDEX_ASSIGN || n->kind == AST_MATRIX_SET || n->kind == AST_ASSIGN) && find(fn, n->text)) {
        complain(n, "%s is a table: its values never change", n->text);
        return;
    }
    for (size_t i = 0; i < n->child_count && !bad; i++) visit(fn, n->children[i]);
}

int tables_resolve(AstNode *program) {
    all = program;
    bad = 0;
    int any = 0;
    for (size_t i = 0; i < program->child_count; i++) any |= table_is(program->children[i]);
    if (!any) return 1;
    for (size_t i = 0; i < program->child_count && !bad; i++) {
        AstNode *c = program->children[i];
        if (table_is(c)) {
            for (size_t j = 0; j < program->child_count; j++)
                if (j != i && program->children[j]->kind == AST_FUNCTION && strcmp(program->children[j]->text, c->text) == 0) {
                    complain(c, "'%s' is written twice", c->text);
                    break;
                }
        } else if (c->kind == AST_FUNCTION) visit(c, c);
    }
    return !bad;
}

/* ---------- Writing the function ---------- */

/* outside of the table, the nearest value: nothing else is ever read */
void table_write_c(FILE *f, const AstNode *fn) {
    long rows = 0, columns = 0;
    table_size(fn, &rows, &columns);
    const char *values = strchr(fn->src_text, '\n') + 1;
    const char *i = fn->children[0]->text;
    fprintf(f, "    static const %s clair_table[%ld] = {\n        ", strcmp(fn->type_name, "int") == 0 ? "long long" : "double", rows * (columns ? columns : 1));
    long k = 0;
    for (const char *c = values; *c; c++) {
        if (*c != '\n') { fputc(*c, f); continue; }
        k++;
        if (c[1]) fputs(columns ? (k % columns ? ", " : ",\n        ") : (k % 12 ? ", " : ",\n        "), f);
    }
    fprintf(f, "\n    };\n    %s = %s < 0 ? 0 : %s >= %ld ? %ld : %s;\n", i, i, i, rows, rows - 1, i);
    if (columns) {
        const char *j = fn->children[1]->text;
        fprintf(f, "    %s = %s < 0 ? 0 : %s >= %ld ? %ld : %s;\n    return clair_table[%s * %ld + %s];\n", j, j, j, columns, columns - 1, j, i, columns, j);
    } else fprintf(f, "    return clair_table[%s];\n", i);
}

char *table_values_glsl(const AstNode *fn) {
    const char *values = strchr(fn->src_text, '\n') + 1;
    char *out = malloc(strlen(values) * 2 + 1);
    if (!out) return NULL;
    size_t n = 0;
    for (const char *c = values; *c; c++) {
        if (*c != '\n') out[n++] = *c;
        else if (c[1]) { out[n++] = ','; out[n++] = ' '; }
    }
    out[n] = '\0';
    return out;
}
