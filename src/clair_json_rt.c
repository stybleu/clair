/*
 * V0.77: the values of json (json.loads, r.json() of requests), read as in Python,
 * and json.dumps.  Built into the compiler (CMake embeds this file) and written into
 * the program when it uses json; typedef struct ClairJsonObj *ClairJson comes first.
 *
 * A value is null, a bool, an int (64 bits), a float, a text (UTF-8), a list or a
 * dict (its keys in the order they came, like Python).  Everything lives in the arena
 * of the program: a loop that makes values and keeps none gives them back.  Lists and
 * dicts are shared like in Python: d2 = d1 then d2["a"] = 1 changes d1 too.
 */
#include <errno.h>
#include <math.h>
#include <stdarg.h>

enum { CLAIR_JS_NULL, CLAIR_JS_BOOL, CLAIR_JS_INT, CLAIR_JS_FLOAT, CLAIR_JS_STR, CLAIR_JS_LIST, CLAIR_JS_DICT };

struct ClairJsonObj {
    unsigned char kind;
    unsigned char nocase;            /* the headers of a response: keys compared without case */
    bool b;
    int64_t i;
    double f;
    const char *s;                   /* a text: its bytes, s[slen] == 0 */
    size_t slen;
    ClairJson *items;                /* a list: its elements; a dict: its values */
    const char **keys;               /* a dict: its keys */
    size_t len, cap;
    int32_t *index;                  /* a dict of 8 keys or more: where each key is (by hash, -1: free) */
    size_t index_size;
    unsigned char intkeys;           /* V0.84: made from a dict[int, ...]: str() writes its keys as numbers, {3: 't'} */
    unsigned char istuple;           /* V0.84: made from a tuple: str() writes (1, 'a'), json.dumps [1, "a"] */
};

static struct ClairJsonObj clair_js_null_obj = { CLAIR_JS_NULL, 0, false, 0, 0.0, NULL, 0, NULL, NULL, 0, 0, NULL, 0, 0, 0 };
static struct ClairJsonObj clair_js_true_obj = { CLAIR_JS_BOOL, 0, true, 1, 0.0, NULL, 0, NULL, NULL, 0, 0, NULL, 0, 0, 0 };
static struct ClairJsonObj clair_js_false_obj = { CLAIR_JS_BOOL, 0, false, 0, 0.0, NULL, 0, NULL, NULL, 0, 0, NULL, 0, 0, 0 };

static __attribute__((noreturn, format(printf, 2, 3))) void clair_js_fail(int64_t line, const char *fmt, ...) {
    fflush(stdout);
    fputs("Clair runtime error: ", stderr);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    if (line > 0) fprintf(stderr, " (line %lld)", (long long)line);
    fputc('\n', stderr);
    exit(EXIT_FAILURE);
}

static const char *clair_js_type(ClairJson v) {
    static const char *const names[] = { "NoneType", "bool", "int", "float", "str", "list", "dict" };
    return names[v->kind];
}

/* what v is, in a message: None, a bool, an int... */
static const char *clair_js_a(ClairJson v) {
    static const char *const names[] = { "None", "a bool", "an int", "a float", "a str", "a list", "a dict" };
    return names[v->kind];
}

/* ---- making values ---- */

static ClairJson clair_js_node(int kind) {
    ClairJson v = clair_rt_arena_alloc(sizeof(struct ClairJsonObj));
    memset(v, 0, sizeof(*v));
    v->kind = (unsigned char)kind;
    return v;
}

static ClairJson clair_js_null(void) { return &clair_js_null_obj; }
/* V0.80: v is None */
static bool clair_js_isnull(ClairJson v) { return !v || v->kind == CLAIR_JS_NULL; }
static ClairJson clair_js_of_bool(bool b) { return b ? &clair_js_true_obj : &clair_js_false_obj; }

static ClairJson clair_js_of_int(int64_t i) {
    ClairJson v = clair_js_node(CLAIR_JS_INT);
    v->i = i;
    return v;
}

static ClairJson clair_js_of_u64(uint64_t u) {
    if (u <= (uint64_t)INT64_MAX) return clair_js_of_int((int64_t)u);
    ClairJson v = clair_js_node(CLAIR_JS_FLOAT);
    v->f = (double)u;
    return v;
}

static ClairJson clair_js_of_float(double f) {
    ClairJson v = clair_js_node(CLAIR_JS_FLOAT);
    v->f = f;
    return v;
}

/* a text of the program: never changed, so not copied */
static ClairJson clair_js_of_str(const char *s) {
    ClairJson v = clair_js_node(CLAIR_JS_STR);
    v->s = s ? s : "";
    v->slen = strlen(v->s);
    return v;
}

static ClairJson clair_js_of_bytes(const char *s, size_t n) {
    char *copy = clair_rt_arena_alloc(n + 1);
    memcpy(copy, s, n);
    copy[n] = '\0';
    ClairJson v = clair_js_node(CLAIR_JS_STR);
    v->s = copy;
    v->slen = n;
    return v;
}

static ClairJson clair_js_new_list(size_t cap) {
    ClairJson v = clair_js_node(CLAIR_JS_LIST);
    if (cap) v->items = clair_rt_arena_alloc(cap * sizeof(ClairJson));
    v->cap = cap;
    return v;
}

static ClairJson clair_js_new_dict(size_t cap) {
    ClairJson v = clair_js_node(CLAIR_JS_DICT);
    if (cap) {
        v->items = clair_rt_arena_alloc(cap * sizeof(ClairJson));
        v->keys = clair_rt_arena_alloc(cap * sizeof(const char *));
    }
    v->cap = cap;
    return v;
}

/* room for one more element (the arena cannot grow a block: a new one, twice as large) */
static void clair_js_room(ClairJson v) {
    if (v->len < v->cap) return;
    size_t cap = v->cap ? v->cap * 2 : 4;
    ClairJson *items = clair_rt_arena_alloc(cap * sizeof(ClairJson));
    if (v->len) memcpy(items, v->items, v->len * sizeof(ClairJson));
    v->items = items;
    if (v->kind == CLAIR_JS_DICT) {
        const char **keys = clair_rt_arena_alloc(cap * sizeof(const char *));
        if (v->len) memcpy(keys, v->keys, v->len * sizeof(const char *));
        v->keys = keys;
    }
    v->cap = cap;
}

static void clair_js_push(ClairJson list, ClairJson x) {
    clair_js_room(list);
    list->items[list->len++] = x;
}

/* ---- the keys of a dict ---- */

static uint64_t clair_js_hash(const char *k, int nocase) {
    uint64_t h = 1469598103934665603ULL;
    for (; *k; k++) {
        unsigned char c = (unsigned char)*k;
        if (nocase && c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

static int clair_js_same_key(const char *a, const char *b, int nocase) {
    if (!nocase) return strcmp(a, b) == 0;
    for (;; a++, b++) {
        unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x = (unsigned char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (unsigned char)(y + 32);
        if (x != y) return 0;
        if (!x) return 1;
    }
}

static void clair_js_index_put(ClairJson d, size_t k) {
    size_t mask = d->index_size - 1, slot = (size_t)clair_js_hash(d->keys[k], d->nocase) & mask;
    while (d->index[slot] >= 0) slot = (slot + 1) & mask;
    d->index[slot] = (int32_t)k;
}

static void clair_js_reindex(ClairJson d) {
    size_t size = 16;
    while (size < d->len * 3) size *= 2;
    d->index = clair_rt_arena_alloc(size * sizeof(int32_t));
    for (size_t i = 0; i < size; i++) d->index[i] = -1;
    d->index_size = size;
    for (size_t k = 0; k < d->len; k++) clair_js_index_put(d, k);
}

static int64_t clair_js_find(ClairJson d, const char *key) {
    if (!d->index) {
        for (size_t k = 0; k < d->len; k++) if (clair_js_same_key(d->keys[k], key, d->nocase)) return (int64_t)k;
        return -1;
    }
    size_t mask = d->index_size - 1, slot = (size_t)clair_js_hash(key, d->nocase) & mask;
    for (; d->index[slot] >= 0; slot = (slot + 1) & mask)
        if (clair_js_same_key(d->keys[d->index[slot]], key, d->nocase)) return d->index[slot];
    return -1;
}

/* d[key] = x: a new key goes at the end, as in Python */
static void clair_js_put(ClairJson d, const char *key, ClairJson x) {
    int64_t k = clair_js_find(d, key);
    if (k >= 0) { d->items[k] = x; return; }
    if (d->len >= (size_t)INT32_MAX) clair_js_fail(0, "a json dict cannot have more than 2147483647 keys");
    clair_js_room(d);
    d->keys[d->len] = key;
    d->items[d->len] = x;
    d->len++;
    if (d->len >= 8) {
        if (!d->index || d->len * 3 > d->index_size * 2) clair_js_reindex(d);
        else clair_js_index_put(d, d->len - 1);
    }
}

/* ---- texts: repr, str, dumps (a buffer of malloc, copied into the arena at the end) ---- */

typedef struct { char *p; size_t len, cap; } ClairJsBuf;

static void clair_js_add(ClairJsBuf *b, const char *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 64;
        while (b->len + n + 1 > cap) cap *= 2;
        char *p = realloc(b->p, cap);
        if (!p) { fputs("Clair runtime error: out of memory\n", stderr); exit(EXIT_FAILURE); }
        b->p = p;
        b->cap = cap;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = '\0';
}

static void clair_js_adds(ClairJsBuf *b, const char *s) { clair_js_add(b, s, strlen(s)); }
static void clair_js_addc(ClairJsBuf *b, char c) { clair_js_add(b, &c, 1); }

static const char *clair_js_done(ClairJsBuf *b) {
    char *s = clair_rt_arena_alloc(b->len + 1);
    if (b->len) memcpy(s, b->p, b->len);
    s[b->len] = '\0';
    free(b->p);
    return s;
}

/* a float as Python writes it (repr): 0.1, 1.0, 1e+16, 1.5e-05, inf, nan (json: Infinity, NaN) */
static void clair_js_float_text(double x, char out[48], int json) {
    if (isnan(x)) { strcpy(out, json ? "NaN" : "nan"); return; }
    if (isinf(x)) { strcpy(out, x > 0 ? (json ? "Infinity" : "inf") : (json ? "-Infinity" : "-inf")); return; }
    char buf[48];
    /* the shortest that reads back the same, as Python: when 15 digits do, it is them without their last */
    /* zeros (not for the tiny numbers below 2.2e-308, which have fewer bits) */
    for (int p = x != 0 && x > -2.2250738585072014e-308 && x < 2.2250738585072014e-308 ? 1 : 15; p <= 17; p++) {
        snprintf(buf, sizeof(buf), "%.*e", p - 1, x);
        if (strtod(buf, NULL) == x) break;
    }
    const char *q = buf;
    int neg = *q == '-';
    if (neg) q++;
    char digits[24];
    size_t nd = 0;
    for (; *q && *q != 'e' && nd < sizeof(digits) - 1; q++) if (*q >= '0' && *q <= '9') digits[nd++] = *q;
    int e = *q == 'e' ? atoi(q + 1) : 0;
    while (nd > 1 && digits[nd - 1] == '0') nd--;
    char *o = out;
    if (neg) *o++ = '-';
    if (e >= -4 && e < 16) {
        if (e >= 0) {
            for (int k = 0; k <= e; k++) *o++ = (size_t)k < nd ? digits[k] : '0';
            *o++ = '.';
            if ((size_t)e + 1 < nd) for (size_t k = (size_t)e + 1; k < nd; k++) *o++ = digits[k];
            else *o++ = '0';
        } else {
            *o++ = '0';
            *o++ = '.';
            for (int k = 0; k < -e - 1; k++) *o++ = '0';
            for (size_t k = 0; k < nd; k++) *o++ = digits[k];
        }
        *o = '\0';
    } else {
        *o++ = digits[0];
        if (nd > 1) {
            *o++ = '.';
            for (size_t k = 1; k < nd; k++) *o++ = digits[k];
        }
        snprintf(o, 16, "e%c%02d", e < 0 ? '-' : '+', e < 0 ? -e : e);
    }
}

/* a text as Python's repr writes it: 'abc', "l'eau", with \n \t \\ escaped */
static void clair_js_repr_text(ClairJsBuf *b, const char *s, size_t n) {
    int single = memchr(s, '\'', n) != NULL, dbl = memchr(s, '"', n) != NULL;
    char q = single && !dbl ? '"' : '\'';
    clair_js_addc(b, q);
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        char tmp[8];
        if (c == (unsigned char)q || c == '\\') { clair_js_addc(b, '\\'); clair_js_addc(b, (char)c); }
        else if (c == '\n') clair_js_adds(b, "\\n");
        else if (c == '\r') clair_js_adds(b, "\\r");
        else if (c == '\t') clair_js_adds(b, "\\t");
        else if (c < 0x20 || c == 0x7f) { snprintf(tmp, sizeof(tmp), "\\x%02x", c); clair_js_adds(b, tmp); }
        else if (c == 0xc2 && i + 1 < n && ((unsigned char)s[i + 1] <= 0xa0 || (unsigned char)s[i + 1] == 0xad)) {
            snprintf(tmp, sizeof(tmp), "\\x%02x", (unsigned char)s[i + 1]);     /* U+0080..U+00A0, U+00AD */
            clair_js_adds(b, tmp);
            i++;
        } else clair_js_addc(b, (char)c);
    }
    clair_js_addc(b, q);
}

static void clair_js_repr_to(ClairJsBuf *b, ClairJson v, int depth) {
    char tmp[48];
    if (depth > 1000) clair_js_fail(0, "RecursionError: maximum recursion depth exceeded while getting the repr of an object");
    switch (v->kind) {
        case CLAIR_JS_NULL: clair_js_adds(b, "None"); break;
        case CLAIR_JS_BOOL: clair_js_adds(b, v->b ? "True" : "False"); break;
        case CLAIR_JS_INT: snprintf(tmp, sizeof(tmp), "%lld", (long long)v->i); clair_js_adds(b, tmp); break;
        case CLAIR_JS_FLOAT: clair_js_float_text(v->f, tmp, 0); clair_js_adds(b, tmp); break;
        case CLAIR_JS_STR: clair_js_repr_text(b, v->s, v->slen); break;
        case CLAIR_JS_LIST:
            clair_js_addc(b, v->istuple ? '(' : '[');
            for (size_t k = 0; k < v->len; k++) {
                if (k) clair_js_adds(b, ", ");
                clair_js_repr_to(b, v->items[k], depth + 1);
            }
            if (v->istuple && v->len == 1) clair_js_addc(b, ',');
            clair_js_addc(b, v->istuple ? ')' : ']');
            break;
        default:
            clair_js_addc(b, '{');
            for (size_t k = 0; k < v->len; k++) {
                if (k) clair_js_adds(b, ", ");
                if (v->intkeys) clair_js_adds(b, v->keys[k]);
                else clair_js_repr_text(b, v->keys[k], strlen(v->keys[k]));
                clair_js_adds(b, ": ");
                clair_js_repr_to(b, v->items[k], depth + 1);
            }
            clair_js_addc(b, '}');
            break;
    }
}

/* str(v) as Python: a text as it is, anything else as repr */
static const char *clair_js_str(ClairJson v) {
    if (v->kind == CLAIR_JS_STR) return v->s;
    ClairJsBuf b = { NULL, 0, 0 };
    clair_js_repr_to(&b, v, 0);
    return clair_js_done(&b);
}

/* print(v): str(v), without keeping it */
static void clair_js_print(ClairJson v) {
    if (v->kind == CLAIR_JS_STR) { fwrite(v->s, 1, v->slen, stdout); fputc('\n', stdout); return; }
    ClairJsBuf b = { NULL, 0, 0 };
    clair_js_repr_to(&b, v, 0);
    fwrite(b.p, 1, b.len, stdout);
    fputc('\n', stdout);
    free(b.p);
}

/* the next code point of UTF-8 text (a byte that is not UTF-8 stands for itself) */
static uint32_t clair_js_utf8(const unsigned char *s, size_t n, size_t *i) {
    unsigned char c = s[*i];
    int extra = c >= 0xf0 && c < 0xf8 ? 3 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xc0 && c < 0xe0 ? 1 : 0;
    if (!extra || *i + (size_t)extra >= n) { (*i)++; return c; }
    uint32_t cp = c & (0x3f >> extra);
    for (int k = 1; k <= extra; k++) {
        unsigned char d = s[*i + (size_t)k];
        if ((d & 0xc0) != 0x80) { (*i)++; return c; }
        cp = (cp << 6) | (d & 0x3f);
    }
    *i += (size_t)extra + 1;
    return cp;
}

static void clair_js_dump_text(ClairJsBuf *b, const char *s, size_t n, bool ascii) {
    clair_js_addc(b, '"');
    const unsigned char *u = (const unsigned char *)s;
    for (size_t i = 0; i < n;) {
        unsigned char c = u[i];
        char tmp[16];
        if (c == '"') { clair_js_adds(b, "\\\""); i++; }
        else if (c == '\\') { clair_js_adds(b, "\\\\"); i++; }
        else if (c == '\n') { clair_js_adds(b, "\\n"); i++; }
        else if (c == '\r') { clair_js_adds(b, "\\r"); i++; }
        else if (c == '\t') { clair_js_adds(b, "\\t"); i++; }
        else if (c == '\b') { clair_js_adds(b, "\\b"); i++; }
        else if (c == '\f') { clair_js_adds(b, "\\f"); i++; }
        else if (c < 0x20 || (ascii && c == 0x7f)) { snprintf(tmp, sizeof(tmp), "\\u%04x", c); clair_js_adds(b, tmp); i++; }
        else if (c < 0x80 || !ascii) { clair_js_addc(b, (char)c); i++; }
        else {
            uint32_t cp = clair_js_utf8(u, n, &i);
            if (cp >= 0x10000) {
                cp -= 0x10000;
                snprintf(tmp, sizeof(tmp), "\\u%04x\\u%04x", 0xd800 + (cp >> 10), 0xdc00 + (cp & 0x3ff));
            } else snprintf(tmp, sizeof(tmp), "\\u%04x", cp);
            clair_js_adds(b, tmp);
        }
    }
    clair_js_addc(b, '"');
}

static const char **clair_js_sort_keys_of;

static int clair_js_key_order(const void *a, const void *b) {
    return strcmp(clair_js_sort_keys_of[*(const size_t *)a], clair_js_sort_keys_of[*(const size_t *)b]);
}

static void clair_js_newline(ClairJsBuf *b, int64_t indent, int depth) {
    clair_js_addc(b, '\n');
    for (int64_t k = 0; k < indent * depth; k++) clair_js_addc(b, ' ');
}

static void clair_js_dump_to(ClairJsBuf *b, ClairJson v, int64_t indent, int depth, bool ascii, bool sort) {
    char tmp[48];
    if (depth > 1000) clair_js_fail(0, "RecursionError: maximum recursion depth exceeded while encoding a JSON object");
    switch (v->kind) {
        case CLAIR_JS_NULL: clair_js_adds(b, "null"); return;
        case CLAIR_JS_BOOL: clair_js_adds(b, v->b ? "true" : "false"); return;
        case CLAIR_JS_INT: snprintf(tmp, sizeof(tmp), "%lld", (long long)v->i); clair_js_adds(b, tmp); return;
        case CLAIR_JS_FLOAT: clair_js_float_text(v->f, tmp, 1); clair_js_adds(b, tmp); return;
        case CLAIR_JS_STR: clair_js_dump_text(b, v->s, v->slen, ascii); return;
        default: break;
    }
    int list = v->kind == CLAIR_JS_LIST;
    if (!v->len) { clair_js_adds(b, list ? "[]" : "{}"); return; }
    size_t *order = NULL;
    if (!list && sort) {
        order = malloc(v->len * sizeof(size_t));
        if (!order) { fputs("Clair runtime error: out of memory\n", stderr); exit(EXIT_FAILURE); }
        for (size_t k = 0; k < v->len; k++) order[k] = k;
        clair_js_sort_keys_of = v->keys;
        qsort(order, v->len, sizeof(size_t), clair_js_key_order);
    }
    clair_js_addc(b, list ? '[' : '{');
    for (size_t k = 0; k < v->len; k++) {
        size_t at = order ? order[k] : k;
        if (k) clair_js_adds(b, indent >= 0 ? "," : ", ");
        if (indent >= 0) clair_js_newline(b, indent, depth + 1);
        if (!list) {
            clair_js_dump_text(b, v->keys[at], strlen(v->keys[at]), ascii);
            clair_js_adds(b, ": ");
        }
        clair_js_dump_to(b, v->items[at], indent, depth + 1, ascii, sort);
    }
    free(order);
    if (indent >= 0) clair_js_newline(b, indent, depth);
    clair_js_addc(b, list ? ']' : '}');
}

/* json.dumps(v, indent=..., ensure_ascii=..., sort_keys=...): indent -1 is Python's None */
static const char *clair_json_dumps(ClairJson v, int64_t indent, bool ascii, bool sort) {
    ClairJsBuf b = { NULL, 0, 0 };
    clair_js_dump_to(&b, v, indent < 0 ? -1 : indent, 0, ascii, sort);
    return clair_js_done(&b);
}

/* ---- json.loads, with the messages of Python ---- */

typedef struct { const char *s; size_t n, pos; int64_t line; int depth; } ClairJsParse;

static __attribute__((noreturn)) void clair_js_parse_error(ClairJsParse *p, const char *msg, size_t at) {
    size_t lineno = 1, chars = 0, nl = 0;
    int seen_nl = 0;
    for (size_t i = 0; i < at && i < p->n; i++) {
        unsigned char c = (unsigned char)p->s[i];
        if ((c & 0xc0) == 0x80) continue;          /* Python counts characters, not bytes */
        if (c == '\n') { lineno++; nl = chars; seen_nl = 1; }
        chars++;
    }
    size_t col = seen_nl ? chars - nl : chars + 1;
    clair_js_fail(p->line, "JSONDecodeError: %s: line %zu column %zu (char %zu)", msg, lineno, col, chars);
}

static void clair_js_ws(ClairJsParse *p) {
    while (p->pos < p->n && (p->s[p->pos] == ' ' || p->s[p->pos] == '\t' || p->s[p->pos] == '\n' || p->s[p->pos] == '\r'))
        p->pos++;
}

static int clair_js_hex4(const char *s, uint32_t *out) {
    uint32_t v = 0;
    for (int k = 0; k < 4; k++) {
        char c = s[k];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
        else return 0;
    }
    *out = v;
    return 1;
}

static size_t clair_js_put_utf8(char *o, uint32_t cp) {
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xc0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3f)); return 2; }
    if (cp < 0x10000) {
        o[0] = (char)(0xe0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3f)); o[2] = (char)(0x80 | (cp & 0x3f));
        return 3;
    }
    o[0] = (char)(0xf0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
    o[2] = (char)(0x80 | ((cp >> 6) & 0x3f)); o[3] = (char)(0x80 | (cp & 0x3f));
    return 4;
}

/* the text that starts at p->pos (a '"'): its bytes, in the arena */
static const char *clair_js_parse_text(ClairJsParse *p, size_t *len) {
    size_t start = p->pos++, end = p->pos;
    while (end < p->n && p->s[end] != '"') end += p->s[end] == '\\' ? 2 : 1;
    char *out = clair_rt_arena_alloc((end > p->pos ? end - p->pos : 0) + 1), *o = out;
    for (;;) {
        if (p->pos >= p->n) clair_js_parse_error(p, "Unterminated string starting at", start);
        unsigned char c = (unsigned char)p->s[p->pos];
        if (c == '"') { p->pos++; break; }
        if (c < 0x20) clair_js_parse_error(p, "Invalid control character at", p->pos);
        if (c != '\\') { *o++ = (char)c; p->pos++; continue; }
        if (p->pos + 1 >= p->n) clair_js_parse_error(p, "Unterminated string starting at", start);
        char e = p->s[p->pos + 1];
        switch (e) {
            case '"': *o++ = '"'; break;
            case '\\': *o++ = '\\'; break;
            case '/': *o++ = '/'; break;
            case 'b': *o++ = '\b'; break;
            case 'f': *o++ = '\f'; break;
            case 'n': *o++ = '\n'; break;
            case 'r': *o++ = '\r'; break;
            case 't': *o++ = '\t'; break;
            case 'u': {
                uint32_t cp;
                if (p->pos + 6 > p->n || !clair_js_hex4(p->s + p->pos + 2, &cp))
                    clair_js_parse_error(p, "Invalid \\uXXXX escape", p->pos + 1);
                p->pos += 6;
                uint32_t low;
                if (cp >= 0xd800 && cp < 0xdc00 && p->pos + 6 <= p->n && p->s[p->pos] == '\\' && p->s[p->pos + 1] == 'u' &&
                    clair_js_hex4(p->s + p->pos + 2, &low) && low >= 0xdc00 && low < 0xe000) {
                    cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                    p->pos += 6;
                }
                o += clair_js_put_utf8(o, cp);
                continue;
            }
            default:
                clair_js_parse_error(p, "Invalid \\escape", p->pos);
        }
        p->pos += 2;
    }
    *o = '\0';
    *len = (size_t)(o - out);
    return out;
}

static ClairJson clair_js_parse_value(ClairJsParse *p);

static int clair_js_word(ClairJsParse *p, const char *w) {
    size_t k = strlen(w);
    if (p->pos + k > p->n || memcmp(p->s + p->pos, w, k) != 0) return 0;
    p->pos += k;
    return 1;
}

static ClairJson clair_js_parse_number(ClairJsParse *p) {
    size_t start = p->pos, i = p->pos;
    if (i < p->n && p->s[i] == '-') i++;
    if (i >= p->n || p->s[i] < '0' || p->s[i] > '9') return NULL;
    if (p->s[i] == '0') i++;
    else while (i < p->n && p->s[i] >= '0' && p->s[i] <= '9') i++;
    int is_float = 0;
    if (i + 1 < p->n && p->s[i] == '.' && p->s[i + 1] >= '0' && p->s[i + 1] <= '9') {
        is_float = 1;
        i++;
        while (i < p->n && p->s[i] >= '0' && p->s[i] <= '9') i++;
    }
    if (i < p->n && (p->s[i] == 'e' || p->s[i] == 'E')) {
        size_t j = i + 1;
        if (j < p->n && (p->s[j] == '+' || p->s[j] == '-')) j++;
        if (j < p->n && p->s[j] >= '0' && p->s[j] <= '9') {
            is_float = 1;
            while (j < p->n && p->s[j] >= '0' && p->s[j] <= '9') j++;
            i = j;
        }
    }
    char tmp[64];
    size_t len = i - start;
    char *text = len < sizeof(tmp) ? tmp : malloc(len + 1);
    if (!text) { fputs("Clair runtime error: out of memory\n", stderr); exit(EXIT_FAILURE); }
    memcpy(text, p->s + start, len);
    text[len] = '\0';
    p->pos = i;
    ClairJson v;
    errno = 0;
    if (!is_float) {
        long long k = strtoll(text, NULL, 10);
        v = errno == ERANGE ? clair_js_of_float(strtod(text, NULL)) : clair_js_of_int((int64_t)k);   /* too large: a float */
    } else v = clair_js_of_float(strtod(text, NULL));
    if (text != tmp) free(text);
    return v;
}

static ClairJson clair_js_parse_value(ClairJsParse *p) {
    if (p->pos >= p->n) clair_js_parse_error(p, "Expecting value", p->pos);
    if (++p->depth > 1000) clair_js_fail(p->line, "RecursionError: maximum recursion depth exceeded while decoding a JSON document");
    char c = p->s[p->pos];
    ClairJson v = NULL;
    if (c == '"') {
        size_t len;
        const char *s = clair_js_parse_text(p, &len);
        v = clair_js_node(CLAIR_JS_STR);
        v->s = s;
        v->slen = len;
    } else if (c == '{') {
        v = clair_js_new_dict(0);
        p->pos++;
        clair_js_ws(p);
        if (p->pos < p->n && p->s[p->pos] == '}') p->pos++;
        else for (;;) {
            if (p->pos >= p->n || p->s[p->pos] != '"')
                clair_js_parse_error(p, "Expecting property name enclosed in double quotes", p->pos);
            size_t len;
            const char *key = clair_js_parse_text(p, &len);
            clair_js_ws(p);
            if (p->pos >= p->n || p->s[p->pos] != ':') clair_js_parse_error(p, "Expecting ':' delimiter", p->pos);
            p->pos++;
            clair_js_ws(p);
            clair_js_put(v, key, clair_js_parse_value(p));
            clair_js_ws(p);
            if (p->pos < p->n && p->s[p->pos] == '}') { p->pos++; break; }
            if (p->pos >= p->n || p->s[p->pos] != ',') clair_js_parse_error(p, "Expecting ',' delimiter", p->pos);
            p->pos++;
            clair_js_ws(p);
        }
    } else if (c == '[') {
        v = clair_js_new_list(0);
        p->pos++;
        clair_js_ws(p);
        if (p->pos < p->n && p->s[p->pos] == ']') p->pos++;
        else for (;;) {
            clair_js_push(v, clair_js_parse_value(p));
            clair_js_ws(p);
            if (p->pos < p->n && p->s[p->pos] == ']') { p->pos++; break; }
            if (p->pos >= p->n || p->s[p->pos] != ',') clair_js_parse_error(p, "Expecting ',' delimiter", p->pos);
            p->pos++;
            clair_js_ws(p);
        }
    } else if (clair_js_word(p, "null")) v = clair_js_null();
    else if (clair_js_word(p, "true")) v = clair_js_of_bool(true);
    else if (clair_js_word(p, "false")) v = clair_js_of_bool(false);
    else if (clair_js_word(p, "NaN")) v = clair_js_of_float(NAN);
    else if (clair_js_word(p, "Infinity")) v = clair_js_of_float(INFINITY);
    else if (clair_js_word(p, "-Infinity")) v = clair_js_of_float(-INFINITY);
    else v = clair_js_parse_number(p);
    if (!v) clair_js_parse_error(p, "Expecting value", p->pos);
    p->depth--;
    return v;
}

static ClairJson clair_json_loads(const char *s, int64_t line) {
    ClairJsParse p = { s, strlen(s), 0, line, 0 };
    clair_js_ws(&p);
    ClairJson v = clair_js_parse_value(&p);
    clair_js_ws(&p);
    if (p.pos != p.n) clair_js_parse_error(&p, "Extra data", p.pos);
    return v;
}

/* ---- reading a value, as in Python ---- */

static size_t clair_js_chars(const char *s, size_t n) {
    size_t count = 0;
    for (size_t i = 0; i < n; i++) count += ((unsigned char)s[i] & 0xc0) != 0x80;
    return count;
}

/* the k-th character of a text (k >= 0), as a new text */
static ClairJson clair_js_char_at(ClairJson v, int64_t k, int64_t line) {
    int64_t count = (int64_t)clair_js_chars(v->s, v->slen);
    if (k < 0) k += count;
    if (k < 0 || k >= count) clair_js_fail(line, "IndexError: string index out of range");
    size_t i = 0;
    for (int64_t seen = 0; i < v->slen; i++) {
        if (((unsigned char)v->s[i] & 0xc0) == 0x80) continue;
        if (seen++ == k) break;
    }
    size_t j = i + 1;
    while (j < v->slen && ((unsigned char)v->s[j] & 0xc0) == 0x80) j++;
    return clair_js_of_bytes(v->s + i, j - i);
}

static ClairJson clair_js_get_s(ClairJson v, const char *key, int64_t line) {
    if (v->kind == CLAIR_JS_DICT) {
        int64_t k = clair_js_find(v, key);
        if (k < 0) {
            ClairJsBuf b = { NULL, 0, 0 };
            clair_js_repr_text(&b, key, strlen(key));
            clair_js_fail(line, "KeyError: %s", b.p);
        }
        return v->items[k];
    }
    if (v->kind == CLAIR_JS_LIST || v->kind == CLAIR_JS_STR)
        clair_js_fail(line, "TypeError: %s indices must be integers or slices, not str", v->kind == CLAIR_JS_STR ? "string" : "list");
    clair_js_fail(line, "TypeError: '%s' object is not subscriptable", clair_js_type(v));
}

static ClairJson clair_js_get_i(ClairJson v, int64_t k, int64_t line) {
    if (v->kind == CLAIR_JS_LIST) {
        if (k < 0) k += (int64_t)v->len;
        if (k < 0 || k >= (int64_t)v->len) clair_js_fail(line, "IndexError: list index out of range");
        return v->items[k];
    }
    if (v->kind == CLAIR_JS_STR) return clair_js_char_at(v, k, line);
    if (v->kind == CLAIR_JS_DICT) {
        char tmp[32];
        snprintf(tmp, sizeof(tmp), "%lld", (long long)k);
        int64_t at = clair_js_find(v, tmp);          /* the keys of json are texts: d[1] reads "1" */
        if (at < 0) clair_js_fail(line, "KeyError: %lld", (long long)k);
        return v->items[at];
    }
    clair_js_fail(line, "TypeError: '%s' object is not subscriptable", clair_js_type(v));
}

static ClairJson clair_js_get(ClairJson v, ClairJson key, int64_t line) {
    if (key->kind == CLAIR_JS_STR) return clair_js_get_s(v, key->s, line);
    if (key->kind == CLAIR_JS_INT || key->kind == CLAIR_JS_BOOL) return clair_js_get_i(v, key->i, line);
    if (v->kind == CLAIR_JS_DICT) {
        if (key->kind == CLAIR_JS_LIST || key->kind == CLAIR_JS_DICT)
            clair_js_fail(line, "TypeError: unhashable type: '%s'", clair_js_type(key));
        ClairJsBuf b = { NULL, 0, 0 };
        clair_js_repr_to(&b, key, 0);
        clair_js_fail(line, "KeyError: %s", b.p);
    }
    if (v->kind == CLAIR_JS_LIST || v->kind == CLAIR_JS_STR)
        clair_js_fail(line, "TypeError: %s indices must be integers or slices, not %s",
                      v->kind == CLAIR_JS_STR ? "string" : "list", clair_js_type(key));
    clair_js_fail(line, "TypeError: '%s' object is not subscriptable", clair_js_type(v));
}

static void clair_js_set_s(ClairJson v, const char *key, ClairJson x, int64_t line) {
    if (v->kind == CLAIR_JS_DICT) { clair_js_put(v, key, x); return; }
    if (v->kind == CLAIR_JS_LIST) clair_js_fail(line, "TypeError: list indices must be integers or slices, not str");
    clair_js_fail(line, "TypeError: '%s' object does not support item assignment", clair_js_type(v));
}

static void clair_js_set_i(ClairJson v, int64_t k, ClairJson x, int64_t line) {
    if (v->kind == CLAIR_JS_LIST) {
        if (k < 0) k += (int64_t)v->len;
        if (k < 0 || k >= (int64_t)v->len) clair_js_fail(line, "IndexError: list assignment index out of range");
        v->items[k] = x;
        return;
    }
    if (v->kind == CLAIR_JS_DICT) {
        char tmp[32];
        snprintf(tmp, sizeof(tmp), "%lld", (long long)k);
        ClairJson key = clair_js_of_bytes(tmp, strlen(tmp));
        clair_js_put(v, key->s, x);
        return;
    }
    clair_js_fail(line, "TypeError: '%s' object does not support item assignment", clair_js_type(v));
}

static void clair_js_set(ClairJson v, ClairJson key, ClairJson x, int64_t line) {
    if (key->kind == CLAIR_JS_STR) clair_js_set_s(v, key->s, x, line);
    else if (key->kind == CLAIR_JS_INT || key->kind == CLAIR_JS_BOOL) clair_js_set_i(v, key->i, x, line);
    else if (v->kind == CLAIR_JS_DICT) clair_js_fail(line, "TypeError: a json dict has text keys, not %s", clair_js_type(key));
    else if (v->kind == CLAIR_JS_LIST) clair_js_fail(line, "TypeError: list indices must be integers or slices, not %s", clair_js_type(key));
    else clair_js_fail(line, "TypeError: '%s' object does not support item assignment", clair_js_type(v));
}

static __attribute__((noreturn)) void clair_js_no_method(ClairJson v, const char *name, int64_t line) {
    clair_js_fail(line, "AttributeError: '%s' object has no attribute '%s'", clair_js_type(v), name);
}

static void clair_js_append(ClairJson v, ClairJson x, int64_t line) {
    if (v->kind != CLAIR_JS_LIST) clair_js_no_method(v, "append", line);
    clair_js_push(v, x);
}

/* d.get(key, default): default when the key is missing (Python's None without default) */
static ClairJson clair_js_getd(ClairJson v, ClairJson key, ClairJson dflt, int64_t line) {
    if (v->kind != CLAIR_JS_DICT) clair_js_no_method(v, "get", line);
    if (key->kind == CLAIR_JS_LIST || key->kind == CLAIR_JS_DICT)
        clair_js_fail(line, "TypeError: unhashable type: '%s'", clair_js_type(key));
    if (key->kind != CLAIR_JS_STR) return dflt;
    int64_t k = clair_js_find(v, key->s);
    return k < 0 ? dflt : v->items[k];
}

static ClairJson clair_js_dict_of(ClairJson v, const char *what, int64_t line) {
    if (v->kind != CLAIR_JS_DICT) clair_js_no_method(v, what, line);
    return v;
}

/* d.values(), and d.items() as a list of [key, value] */
static ClairJson clair_js_values(ClairJson v, int64_t line) {
    clair_js_dict_of(v, "values", line);
    ClairJson r = clair_js_new_list(v->len);
    for (size_t k = 0; k < v->len; k++) r->items[k] = v->items[k];
    r->len = v->len;
    return r;
}

static ClairJson clair_js_items(ClairJson v, int64_t line) {
    clair_js_dict_of(v, "items", line);
    ClairJson r = clair_js_new_list(v->len);
    for (size_t k = 0; k < v->len; k++) {
        ClairJson pair = clair_js_new_list(2);
        pair->items[0] = clair_js_of_str(v->keys[k]);
        pair->items[1] = v->items[k];
        pair->len = 2;
        r->items[k] = pair;
    }
    r->len = v->len;
    return r;
}

static int64_t clair_js_len(ClairJson v, int64_t line) {
    if (v->kind == CLAIR_JS_STR) return (int64_t)clair_js_chars(v->s, v->slen);
    if (v->kind == CLAIR_JS_LIST || v->kind == CLAIR_JS_DICT) return (int64_t)v->len;
    clair_js_fail(line, "TypeError: object of type '%s' has no len()", clair_js_type(v));
}

static bool clair_js_true(ClairJson v) {
    switch (v->kind) {
        case CLAIR_JS_NULL: return false;
        case CLAIR_JS_BOOL: return v->b;
        case CLAIR_JS_INT: return v->i != 0;
        case CLAIR_JS_FLOAT: return v->f != 0.0;
        case CLAIR_JS_STR: return v->slen != 0;
        default: return v->len != 0;
    }
}

static int clair_js_number(ClairJson v) { return v->kind == CLAIR_JS_BOOL || v->kind == CLAIR_JS_INT || v->kind == CLAIR_JS_FLOAT; }
static double clair_js_double(ClairJson v) { return v->kind == CLAIR_JS_FLOAT ? v->f : (double)v->i; }

static bool clair_js_eq(ClairJson a, ClairJson b) {
    if (clair_js_number(a) && clair_js_number(b)) {
        if (a->kind != CLAIR_JS_FLOAT && b->kind != CLAIR_JS_FLOAT) return a->i == b->i;
        return clair_js_double(a) == clair_js_double(b);
    }
    if (a->kind != b->kind) return false;
    switch (a->kind) {
        case CLAIR_JS_NULL: return true;
        case CLAIR_JS_STR: return a->slen == b->slen && memcmp(a->s, b->s, a->slen) == 0;
        case CLAIR_JS_LIST:
            if (a->len != b->len) return false;
            for (size_t k = 0; k < a->len; k++) if (!clair_js_eq(a->items[k], b->items[k])) return false;
            return true;
        default:
            if (a->len != b->len) return false;
            for (size_t k = 0; k < a->len; k++) {
                int64_t at = clair_js_find(b, a->keys[k]);
                if (at < 0 || !clair_js_eq(a->items[k], b->items[at])) return false;
            }
            return true;
    }
}

static const char *const clair_js_cmp_ops[] = { "==", "!=", "<", "<=", ">", ">=" };

/* a op b for <, <=, >, >= (op 2..5), as Python orders numbers, texts and lists */
static bool clair_js_order(ClairJson a, ClairJson b, int op, int64_t line) {
    int c;
    if (clair_js_number(a) && clair_js_number(b)) {
        if (a->kind != CLAIR_JS_FLOAT && b->kind != CLAIR_JS_FLOAT) c = (a->i > b->i) - (a->i < b->i);
        else {
            double x = clair_js_double(a), y = clair_js_double(b);
            if (isnan(x) || isnan(y)) return false;
            c = (x > y) - (x < y);
        }
    } else if (a->kind == CLAIR_JS_STR && b->kind == CLAIR_JS_STR) {
        size_t n = a->slen < b->slen ? a->slen : b->slen;
        c = memcmp(a->s, b->s, n);
        if (c == 0) c = (a->slen > b->slen) - (a->slen < b->slen);
        c = (c > 0) - (c < 0);
    } else if (a->kind == CLAIR_JS_LIST && b->kind == CLAIR_JS_LIST) {
        size_t k = 0;
        while (k < a->len && k < b->len && clair_js_eq(a->items[k], b->items[k])) k++;
        if (k < a->len && k < b->len) return clair_js_order(a->items[k], b->items[k], op, line);
        c = (a->len > b->len) - (a->len < b->len);
    } else {
        clair_js_fail(line, "TypeError: '%s' not supported between instances of '%s' and '%s'",
                      clair_js_cmp_ops[op], clair_js_type(a), clair_js_type(b));
    }
    switch (op) {
        case 2: return c < 0;
        case 3: return c <= 0;
        case 4: return c > 0;
        default: return c >= 0;
    }
}

static bool clair_js_compare(ClairJson a, ClairJson b, int op, int64_t line) {
    if (op == 0) return clair_js_eq(a, b);
    if (op == 1) return !clair_js_eq(a, b);
    return clair_js_order(a, b, op, line);
}

/* x in v: a key of a dict, an element of a list, a piece of a text */
static bool clair_js_in(ClairJson v, ClairJson x, int64_t line) {
    if (v->kind == CLAIR_JS_DICT) {
        if (x->kind == CLAIR_JS_LIST || x->kind == CLAIR_JS_DICT)
            clair_js_fail(line, "TypeError: unhashable type: '%s'", clair_js_type(x));
        return x->kind == CLAIR_JS_STR && clair_js_find(v, x->s) >= 0;
    }
    if (v->kind == CLAIR_JS_LIST) {
        for (size_t k = 0; k < v->len; k++) if (clair_js_eq(v->items[k], x)) return true;
        return false;
    }
    if (v->kind == CLAIR_JS_STR) {
        if (x->kind != CLAIR_JS_STR)
            clair_js_fail(line, "TypeError: 'in <string>' requires string as left operand, not %s", clair_js_type(x));
        if (x->slen == 0) return true;
        for (size_t i = 0; i + x->slen <= v->slen; i++) if (memcmp(v->s + i, x->s, x->slen) == 0) return true;
        return false;
    }
    clair_js_fail(line, "TypeError: argument of type '%s' is not iterable", clair_js_type(v));
}

static const char *const clair_js_arith_ops[] = { "+", "-", "*", "/", "%" };

static ClairJson clair_js_repeat(ClairJson seq, int64_t n) {
    if (n < 0) n = 0;
    if (seq->kind == CLAIR_JS_STR) {
        if (n && seq->slen > (SIZE_MAX / 2) / (size_t)n) clair_js_fail(0, "MemoryError");
        size_t len = seq->slen * (size_t)n;
        char *s = clair_rt_arena_alloc(len + 1);
        for (int64_t k = 0; k < n; k++) memcpy(s + (size_t)k * seq->slen, seq->s, seq->slen);
        s[len] = '\0';
        ClairJson v = clair_js_node(CLAIR_JS_STR);
        v->s = s;
        v->slen = len;
        return v;
    }
    if (n && seq->len > (SIZE_MAX / 16) / (size_t)n) clair_js_fail(0, "MemoryError");
    ClairJson v = clair_js_new_list(seq->len * (size_t)n);
    for (int64_t k = 0; k < n; k++)
        for (size_t j = 0; j < seq->len; j++) v->items[v->len++] = seq->items[j];
    return v;
}

/* a op b for + - * / % (op 0..4), as Python: / always gives a float, % takes the sign of b */
static ClairJson clair_js_arith(ClairJson a, ClairJson b, int op, int64_t line) {
    if (clair_js_number(a) && clair_js_number(b)) {
        if (a->kind != CLAIR_JS_FLOAT && b->kind != CLAIR_JS_FLOAT && op != 3) {
            int64_t x = a->i, y = b->i, r = 0;
            int over = 0;
            switch (op) {
                case 0: over = __builtin_add_overflow(x, y, &r); break;
                case 1: over = __builtin_sub_overflow(x, y, &r); break;
                case 2: over = __builtin_mul_overflow(x, y, &r); break;
                default:
                    if (y == 0) clair_js_fail(line, "ZeroDivisionError: integer modulo by zero");
                    r = y == -1 ? 0 : x % y;
                    if (r != 0 && ((r < 0) != (y < 0))) r += y;
                    break;
            }
            if (over) clair_js_fail(line, "OverflowError: the int of json goes past 64 bits");
            return clair_js_of_int(r);
        }
        double x = clair_js_double(a), y = clair_js_double(b), r;
        switch (op) {
            case 0: r = x + y; break;
            case 1: r = x - y; break;
            case 2: r = x * y; break;
            case 3:
                if (y == 0.0) clair_js_fail(line, "ZeroDivisionError: %s", a->kind == CLAIR_JS_FLOAT || b->kind == CLAIR_JS_FLOAT
                                                                           ? "float division by zero" : "division by zero");
                r = x / y;
                break;
            default:
                if (y == 0.0) clair_js_fail(line, "ZeroDivisionError: float modulo by zero");
                r = fmod(x, y);
                if (r != 0.0) { if ((y < 0) != (r < 0)) r += y; }
                else r = copysign(0.0, y);
                break;
        }
        return clair_js_of_float(r);
    }
    if (op == 0 && a->kind == CLAIR_JS_STR && b->kind == CLAIR_JS_STR) {
        char *s = clair_rt_arena_alloc(a->slen + b->slen + 1);
        memcpy(s, a->s, a->slen);
        memcpy(s + a->slen, b->s, b->slen);
        s[a->slen + b->slen] = '\0';
        ClairJson v = clair_js_node(CLAIR_JS_STR);
        v->s = s;
        v->slen = a->slen + b->slen;
        return v;
    }
    if (op == 0 && a->kind == CLAIR_JS_LIST && b->kind == CLAIR_JS_LIST) {
        ClairJson v = clair_js_new_list(a->len + b->len);
        for (size_t k = 0; k < a->len; k++) v->items[v->len++] = a->items[k];
        for (size_t k = 0; k < b->len; k++) v->items[v->len++] = b->items[k];
        return v;
    }
    if (op == 2) {
        ClairJson seq = a->kind == CLAIR_JS_STR || a->kind == CLAIR_JS_LIST ? a : b, n = seq == a ? b : a;
        if ((seq->kind == CLAIR_JS_STR || seq->kind == CLAIR_JS_LIST) && (n->kind == CLAIR_JS_INT || n->kind == CLAIR_JS_BOOL))
            return clair_js_repeat(seq, n->i);
        if (seq->kind == CLAIR_JS_STR || seq->kind == CLAIR_JS_LIST)
            clair_js_fail(line, "TypeError: can't multiply sequence by non-int of type '%s'", clair_js_type(n));
    }
    if (op == 0 && (a->kind == CLAIR_JS_STR || a->kind == CLAIR_JS_LIST))
        clair_js_fail(line, "TypeError: can only concatenate %s (not \"%s\") to %s", clair_js_type(a), clair_js_type(b), clair_js_type(a));
    clair_js_fail(line, "TypeError: unsupported operand type(s) for %s: '%s' and '%s'", clair_js_arith_ops[op],
                  clair_js_type(a), clair_js_type(b));
}

static ClairJson clair_js_neg(ClairJson a, int64_t line) {
    if (a->kind == CLAIR_JS_FLOAT) return clair_js_of_float(-a->f);
    if (a->kind == CLAIR_JS_INT || a->kind == CLAIR_JS_BOOL) {
        if (a->i == INT64_MIN) clair_js_fail(line, "OverflowError: the int of json goes past 64 bits");
        return clair_js_of_int(-a->i);
    }
    clair_js_fail(line, "TypeError: bad operand type for unary -: '%s'", clair_js_type(a));
}

/* ---- into the types of Clair ---- */

/* let n: int = v (strict: an int of json) ; int(v) is clair_js_int */
static int64_t clair_js_to_int(ClairJson v, int64_t line) {
    if (v->kind == CLAIR_JS_INT) return v->i;
    clair_js_fail(line, "the json value is %s, not an int (int(x) converts it)", clair_js_a(v));
}

static double clair_js_to_float(ClairJson v, int64_t line) {
    if (v->kind == CLAIR_JS_INT || v->kind == CLAIR_JS_FLOAT) return clair_js_double(v);
    clair_js_fail(line, "the json value is %s, not a float (float(x) converts it)", clair_js_a(v));
}

static bool clair_js_to_bool(ClairJson v, int64_t line) {
    if (v->kind == CLAIR_JS_BOOL) return v->b;
    clair_js_fail(line, "the json value is %s, not a bool (bool(x) gives its truth, as in Python)", clair_js_a(v));
}

static const char *clair_js_to_str(ClairJson v, int64_t line) {
    if (v->kind == CLAIR_JS_STR) return v->s;
    clair_js_fail(line, "the json value is %s, not a str (str(x) converts it)", clair_js_a(v));
}

static void clair_js_strip(const char *s, size_t n, size_t *from, size_t *to) {
    size_t a = 0, b = n;
    while (a < b && (s[a] == ' ' || (s[a] >= '\t' && s[a] <= '\r'))) a++;
    while (b > a && (s[b - 1] == ' ' || (s[b - 1] >= '\t' && s[b - 1] <= '\r'))) b--;
    *from = a;
    *to = b;
}

/* int(v), as Python: a float goes toward zero, a text is read */
static int64_t clair_js_int(ClairJson v, int64_t line) {
    if (v->kind == CLAIR_JS_INT || v->kind == CLAIR_JS_BOOL) return v->i;
    if (v->kind == CLAIR_JS_FLOAT) {
        if (isnan(v->f)) clair_js_fail(line, "ValueError: cannot convert float NaN to integer");
        if (isinf(v->f)) clair_js_fail(line, "OverflowError: cannot convert float infinity to integer");
        double t = trunc(v->f);
        if (t < -9223372036854775808.0 || t >= 9223372036854775808.0)
            clair_js_fail(line, "OverflowError: the int of json goes past 64 bits");
        return (int64_t)t;
    }
    if (v->kind == CLAIR_JS_STR) {
        size_t a, b;
        clair_js_strip(v->s, v->slen, &a, &b);
        char tmp[40];
        size_t k = 0;
        int ok = b > a && b - a < sizeof(tmp);
        for (size_t i = a; ok && i < b; i++) {
            char c = v->s[i];
            if (c == '_' && i > a && i + 1 < b && v->s[i - 1] >= '0' && v->s[i - 1] <= '9' && v->s[i + 1] >= '0' && v->s[i + 1] <= '9')
                continue;
            if (!((c >= '0' && c <= '9') || ((c == '+' || c == '-') && i == a))) ok = 0;
            tmp[k++] = c;
        }
        tmp[k] = '\0';
        ok = ok && k > 0 && !(k == 1 && (tmp[0] == '+' || tmp[0] == '-'));
        if (ok) {
            errno = 0;
            long long r = strtoll(tmp, NULL, 10);
            if (errno == ERANGE) clair_js_fail(line, "OverflowError: the int of json goes past 64 bits");
            return (int64_t)r;
        }
        ClairJsBuf buf = { NULL, 0, 0 };
        clair_js_repr_text(&buf, v->s, v->slen);
        clair_js_fail(line, "ValueError: invalid literal for int() with base 10: %s", buf.p);
    }
    clair_js_fail(line, "TypeError: int() argument must be a string, a bytes-like object or a real number, not '%s'",
                  clair_js_type(v));
}

static double clair_js_float(ClairJson v, int64_t line) {
    if (clair_js_number(v)) return clair_js_double(v);
    if (v->kind == CLAIR_JS_STR) {
        size_t a, b;
        clair_js_strip(v->s, v->slen, &a, &b);
        char *tmp = malloc(b - a + 1), *end = NULL;
        if (!tmp) { fputs("Clair runtime error: out of memory\n", stderr); exit(EXIT_FAILURE); }
        memcpy(tmp, v->s + a, b - a);
        tmp[b - a] = '\0';
        int hex = strchr(tmp, 'x') || strchr(tmp, 'X');
        double r = strtod(tmp, &end);
        int ok = b > a && end && *end == '\0' && !hex;
        free(tmp);
        if (ok) return r;
        ClairJsBuf buf = { NULL, 0, 0 };
        clair_js_repr_text(&buf, v->s, v->slen);
        clair_js_fail(line, "ValueError: could not convert string to float: %s", buf.p);
    }
    clair_js_fail(line, "TypeError: float() argument must be a string or a real number, not '%s'", clair_js_type(v));
}

/* ---- for x in v: the elements of a list, the keys of a dict, the characters of a text ---- */

typedef struct { ClairJson v; size_t k, count; } ClairJsIter;

static ClairJsIter clair_js_iter(ClairJson v, int64_t line) {
    if (v->kind != CLAIR_JS_LIST && v->kind != CLAIR_JS_DICT && v->kind != CLAIR_JS_STR)
        clair_js_fail(line, "TypeError: '%s' object is not iterable", clair_js_type(v));
    ClairJsIter it = { v, 0, v->len };
    return it;
}

static ClairJson clair_js_next(ClairJsIter *it, int64_t line) {
    ClairJson v = it->v;
    if (v->kind == CLAIR_JS_LIST) return it->k < v->len ? v->items[it->k++] : NULL;
    if (v->kind == CLAIR_JS_DICT) {
        if (v->len != it->count) clair_js_fail(line, "RuntimeError: dictionary changed size during iteration");
        return it->k < v->len ? clair_js_of_str(v->keys[it->k++]) : NULL;
    }
    if (it->k >= v->slen) return NULL;
    size_t j = it->k + 1;
    while (j < v->slen && ((unsigned char)v->s[j] & 0xc0) == 0x80) j++;
    ClairJson c = clair_js_of_bytes(v->s + it->k, j - it->k);
    it->k = j;
    return c;
}

/* the values written in the program: [a, b], {"k": v} */
static ClairJson clair_js_list_of(size_t n, const ClairJson *items) {
    ClairJson v = clair_js_new_list(n);
    for (size_t k = 0; k < n; k++) v->items[k] = items[k];
    v->len = n;
    return v;
}

/* V0.84: a tuple of Clair, inside a list or a dictionary: str() writes it (1, 'a') as Python */
static ClairJson clair_js_tuple_of(size_t n, const ClairJson *items) {
    ClairJson v = clair_js_list_of(n, items);
    v->istuple = 1;
    return v;
}

static ClairJson clair_js_dict_lit(size_t n, const char *const *keys, const ClairJson *items) {
    ClairJson v = clair_js_new_dict(n);
    for (size_t k = 0; k < n; k++) clair_js_put(v, keys[k], items[k]);
    return v;
}
