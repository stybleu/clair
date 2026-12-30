#include "tables.h"
#include "glsl.h"
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int glsl_mode = 0;

/* ---------- Types ---------- */

typedef enum { T_NONE, T_VOID, T_BOOL, T_INT, T_UINT, T_FLOAT, T_MAT, T_SAMPLER } Base;
typedef struct {
    Base base;
    int n;               /* 1: a number, 2 to 4: a vector ; the side of a matrix ; the kind of a sampler */
    int count;           /* vec4[16]: 16 ; 0: not an array */
    int half;            /* V0.89: demi ... demi4: the GPU may keep it on 16 bits */
} Type;

enum { S_2D = 1, S_CUBE, S_3D, S_ARRAY, S_SHADOW, S_I2D, S_U2D };

static const Type NOTHING = { T_NONE, 0, 0, 0 };
static Type ty(Base base, int n) { Type t = { base, n, 0, 0 }; return t; }
static int same(Type a, Type b) { return a.base == b.base && a.n == b.n && a.count == b.count; }
static int is_vector(Type t) { return t.n > 1 && !t.count && t.base >= T_BOOL && t.base <= T_FLOAT; }
static int is_floats(Type t) { return t.base == T_FLOAT && !t.count; }
static int is_whole(Type t) { return (t.base == T_INT || t.base == T_UINT) && !t.count; }
static int is_number(Type t) { return is_floats(t) || is_whole(t); }

static const struct { const char *clair, *glsl; Base base; int n; } TYPES[] = {
    { "void", "void", T_VOID, 1 },   { "bool", "bool", T_BOOL, 1 },
    { "int", "int", T_INT, 1 },      { "i32", "int", T_INT, 1 },
    { "u32", "uint", T_UINT, 1 },    { "float", "float", T_FLOAT, 1 },
    { "float32", "float", T_FLOAT, 1 },
    { "vec2", "vec2", T_FLOAT, 2 },  { "vec3", "vec3", T_FLOAT, 3 },  { "vec4", "vec4", T_FLOAT, 4 },
    { "ivec2", "ivec2", T_INT, 2 },  { "ivec3", "ivec3", T_INT, 3 },  { "ivec4", "ivec4", T_INT, 4 },
    { "uvec2", "uvec2", T_UINT, 2 }, { "uvec3", "uvec3", T_UINT, 3 }, { "uvec4", "uvec4", T_UINT, 4 },
    { "bvec2", "bvec2", T_BOOL, 2 }, { "bvec3", "bvec3", T_BOOL, 3 }, { "bvec4", "bvec4", T_BOOL, 4 },
    { "mat2", "mat2", T_MAT, 2 },    { "mat3", "mat3", T_MAT, 3 },    { "mat4", "mat4", T_MAT, 4 },
    { "sampler2D", "sampler2D", T_SAMPLER, S_2D },          { "samplerCube", "samplerCube", T_SAMPLER, S_CUBE },
    { "sampler3D", "sampler3D", T_SAMPLER, S_3D },          { "sampler2DArray", "sampler2DArray", T_SAMPLER, S_ARRAY },
    { "sampler2DShadow", "sampler2DShadow", T_SAMPLER, S_SHADOW },
    { "isampler2D", "isampler2D", T_SAMPLER, S_I2D },       { "usampler2D", "usampler2D", T_SAMPLER, S_U2D },
};
#define TYPE_COUNT (sizeof(TYPES) / sizeof(TYPES[0]))

static const char *type_glsl(Type t) {                /* without the [16] of an array */
    for (size_t i = 0; i < TYPE_COUNT; i++)
        if (TYPES[i].base == t.base && TYPES[i].n == t.n) return TYPES[i].glsl;
    return "?";
}

/* V0.89: the type of a variable, a parameter or a result. demi3 is a vec3 the GPU may keep on 16 bits: mediump vec3 */
static const char *type_decl(Type t) {
    static char text[4][40];
    static int turn;
    if (!t.half) return type_glsl(t);
    char *out = text[turn = (turn + 1) % 4];
    snprintf(out, 40, "mediump %s", type_glsl(t));
    return out;
}

static const char *type_text(Type t) {                /* for the messages, in the words of Clair */
    static char text[4][48];
    static int turn;
    char *out = text[turn = (turn + 1) % 4];
    const char *name = t.base == T_NONE ? "nothing" : "?";
    for (size_t i = 0; i < TYPE_COUNT; i++)
        if (TYPES[i].base == t.base && TYPES[i].n == t.n) { name = TYPES[i].clair; break; }
    if (t.count) snprintf(out, 48, "%s[%d]", name, t.count);
    else snprintf(out, 48, "%s", name);
    return out;
}

/* "vec4[16]" ; 0 when it is no type of a shader */
static int read_type(const char *s, size_t n, Type *out) {
    const char *open = memchr(s, '[', n);
    size_t len = open ? (size_t)(open - s) : n;
    static const char *const HALVES[] = { "demi", "demi2", "demi3", "demi4" };
    for (int i = 0; i < 4 && !open; i++)
        if (strlen(HALVES[i]) == len && strncmp(HALVES[i], s, len) == 0) { *out = ty(T_FLOAT, i + 1); out->half = 1; return 1; }
    for (size_t i = 0; i < TYPE_COUNT; i++) {
        if (strlen(TYPES[i].clair) != len || strncmp(TYPES[i].clair, s, len) != 0) continue;
        *out = ty(TYPES[i].base, TYPES[i].n);
        if (open) out->count = atoi(open + 1);
        return !open || (out->count > 0 && out->base != T_VOID && out->base != T_SAMPLER);
    }
    return 0;
}

typedef enum { WAY_IN, WAY_UNIFORM, WAY_OUT } Way;

static int read_param(const char *s, Way *way, Type *out) {
    size_t n = strlen(s);
    *way = WAY_IN;
    if (strncmp(s, "uniform[", 8) == 0) { *way = WAY_UNIFORM; s += 8; n -= 9; }
    else if (strncmp(s, "out[", 4) == 0) { *way = WAY_OUT; s += 4; n -= 5; }
    return read_type(s, n, out);
}

/* ---------- Errors ---------- */

static int failed;
static const char *now_file;
static size_t now_line;

static void oops(const char *fmt, ...) {
    if (failed) return;
    failed = 1;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "shader error: ");
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    if (now_line && now_file) fprintf(stderr, " (%s, line %zu)", now_file, now_line);
    else if (now_line) fprintf(stderr, " (line %zu)", now_line);
    fprintf(stderr, "\n");
}

/* ---------- Text ---------- */

typedef struct { char *s; size_t n, cap; } Buf;

static void put_n(Buf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        b->cap = (b->n + n + 1) * 2;
        b->s = realloc(b->s, b->cap);
        if (!b->s) { fprintf(stderr, "clair: out of memory\n"); exit(EXIT_FAILURE); }
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = '\0';
}
static void put(Buf *b, const char *s) { put_n(b, s, strlen(s)); }
static void putf(Buf *b, const char *fmt, ...) {
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n > 0) put_n(b, tmp, (size_t)n < sizeof(tmp) ? (size_t)n : sizeof(tmp) - 1);
}

/* ---------- The program ---------- */

typedef struct {
    char name[96], glsl[104];
    Type type;
    Way way;
    int is_param;
    int global;          /* V0.90: glsl is the name of a uniform of the shader, that every function can read */
} Var;

typedef struct {
    const AstNode *fn;
    Type result;
    int state;           /* 0: not written, 1: being written, 2: written */
} Fun;

static const AstNode *prog;
static Fun *funs;
static size_t fun_count;

static Var vars[1024];
static size_t var_count;
static Fun *in_fun;                       /* the function being written */
static int shader_kind;                   /* 'v', 'f' or 0 inside an ordinary function */
static int root_kind;                     /* 'v' or 'f': the shader that calls the function being written */
static char result_name[104];
static int uses_fmod, counter;

static Buf *functions;                    /* the functions already written, before the main */

/* V0.90: an array given to a function is copied by the GPU at every call: 16 colors for every point of the screen.
   When it is a uniform, the function reads the uniform itself, and the parameter goes away. Two calls that give
   different uniforms make two functions. */
typedef struct {
    Fun *f;
    char key[512];       /* the uniform read by each array parameter, or nothing */
    char glsl[136];
} Copy;
static Copy copies_of[512];
static size_t copy_count;
static char alias[32][104];               /* for the function about to be written */

static const char *const RESERVED[] = {
    "attribute", "varying", "coherent", "restrict", "readonly", "writeonly", "resource", "atomic_uint", "noperspective",
    "patch", "sample", "subroutine", "common", "partition", "active", "asm", "class", "union", "enum", "typedef",
    "template", "this", "goto", "inline", "noinline", "volatile", "public", "static", "extern", "external", "interface",
    "long", "short", "double", "half", "fixed", "unsigned", "superp", "input", "output", "filter", "image1D", "image2D",
    "sizeof", "cast", "namespace", "using", "layout", "centroid", "flat", "smooth", "do", "switch", "case", "default",
    "struct", "const", "in", "out", "inout", "uniform", "precision", "highp", "mediump", "lowp", "invariant", "discard",
    "main", "uint", "buffer", "shared", NULL
};

/* a name of Clair in GLSL: orbite.f is orbite_f, sample is sample_ */
static void glsl_name(const char *name, char *out, size_t size) {
    size_t n = 0;
    char last = '\0';
    for (; *name && n + 2 < size; name++) {
        char c = *name == '.' || *name == '@' ? '_' : *name;
        if (c == '_' && last == '_') continue;             /* __ is kept for the GPU */
        out[n++] = last = c;
    }
    out[n] = '\0';
    int clash = strncmp(out, "gl_", 3) == 0;
    for (size_t i = 0; RESERVED[i] && !clash; i++) clash = strcmp(out, RESERVED[i]) == 0;
    if (clash) { out[n++] = '_'; out[n] = '\0'; }
}

static Var *find_var(const char *name) {
    for (size_t i = var_count; i-- > 0; )
        if (strcmp(vars[i].name, name) == 0) return &vars[i];
    return NULL;
}

static Var *add_var(const char *name, Type t, Way way, int is_param) {
    if (var_count == sizeof(vars) / sizeof(vars[0])) { oops("too many variables"); return NULL; }
    if (strlen(name) >= sizeof(vars[0].name)) { oops("name too long: %s", name); return NULL; }
    Var *v = &vars[var_count++];
    strcpy(v->name, name);
    glsl_name(name, v->glsl, sizeof(v->glsl));
    v->type = t;
    v->way = way;
    v->is_param = is_param;
    v->global = 0;
    return v;
}

static Fun *find_fun(const char *name) {
    for (size_t i = 0; i < fun_count; i++)
        if (strcmp(funs[i].fn->text, name) == 0) return &funs[i];
    return NULL;
}

/* gl_FragCoord and the others: what the GPU gives or wants */
static const struct { const char *name; Base base; int n, kind, written; } GL[] = {
    { "gl_FragCoord", T_FLOAT, 4, 'f', 0 }, { "gl_PointCoord", T_FLOAT, 2, 'f', 0 }, { "gl_FrontFacing", T_BOOL, 1, 'f', 0 },
    { "gl_FragDepth", T_FLOAT, 1, 'f', 1 }, { "gl_VertexID", T_INT, 1, 'v', 0 }, { "gl_InstanceID", T_INT, 1, 'v', 0 },
    { "gl_PointSize", T_FLOAT, 1, 'v', 1 }, { "gl_Position", T_FLOAT, 4, 'v', 1 },
};

/* ---------- The functions of GLSL ----------
 * g: float or vecN, all the g alike (a number spreads to them) ; f: float ; i: int, ivecN, uint, uvecN or g ;
 * F: a g, or one float for all ; b: bvecN ; 2 3 4: a vector ; m: a matrix ; result after the '>'
 */
static const struct { const char *name, *glsl, *sig; } BUILTINS[] = {
    { "radians", 0, "g>g" }, { "degrees", 0, "g>g" }, { "sin", 0, "g>g" }, { "cos", 0, "g>g" }, { "tan", 0, "g>g" },
    { "asin", 0, "g>g" }, { "acos", 0, "g>g" }, { "atan", 0, "g>g" }, { "atan", 0, "gg>g" }, { "atan2", "atan", "gg>g" },
    { "sinh", 0, "g>g" }, { "cosh", 0, "g>g" }, { "tanh", 0, "g>g" }, { "exp", 0, "g>g" }, { "log", 0, "g>g" },
    { "exp2", 0, "g>g" }, { "log2", 0, "g>g" }, { "sqrt", 0, "g>g" }, { "inversesqrt", 0, "g>g" }, { "pow", 0, "gg>g" },
    { "floor", 0, "g>g" }, { "ceil", 0, "g>g" }, { "trunc", 0, "g>g" }, { "round", 0, "g>g" }, { "fract", 0, "g>g" },
    { "abs", 0, "i>i" }, { "sign", 0, "i>i" }, { "mod", 0, "gF>g" }, { "min", 0, "II>i" }, { "max", 0, "II>i" },
    { "clamp", 0, "iII>i" }, { "mix", 0, "ggF>g" }, { "mix", 0, "ggb>g" }, { "step", 0, "Fg>g" }, { "smoothstep", 0, "FFg>g" },
    { "length", 0, "g>f" }, { "distance", 0, "gg>f" }, { "dot", 0, "gg>f" }, { "cross", 0, "33>3" }, { "normalize", 0, "g>g" },
    { "reflect", 0, "gg>g" }, { "refract", 0, "ggf>g" }, { "faceforward", 0, "ggg>g" },
    { "dFdx", 0, "g>g" }, { "dFdy", 0, "g>g" }, { "fwidth", 0, "g>g" },
    { "transpose", 0, "m>m" }, { "inverse", 0, "m>m" }, { "determinant", 0, "m>f" },
    { "lessThan", 0, "ii>b" }, { "lessThanEqual", 0, "ii>b" }, { "greaterThan", 0, "ii>b" }, { "greaterThanEqual", 0, "ii>b" },
    { "equal", 0, "ii>b" }, { "notEqual", 0, "ii>b" }, { "any", 0, "b>o" }, { "all", 0, "b>o" },
};
#define BUILTIN_COUNT (sizeof(BUILTINS) / sizeof(BUILTINS[0]))

static int is_builtin(const char *name) {
    for (size_t i = 0; i < BUILTIN_COUNT; i++) if (strcmp(BUILTINS[i].name, name) == 0) return 1;
    return strcmp(name, "texture") == 0 || strcmp(name, "textureLod") == 0 || strcmp(name, "texelFetch") == 0 ||
           strcmp(name, "textureSize") == 0 || strcmp(name, "log10") == 0 || strcmp(name, "discard") == 0;
}

/* ---------- Expressions ---------- */

/* priorities of GLSL, the highest binds first */
enum { P_IF = 1, P_OR, P_AND, P_BITOR, P_XOR, P_BITAND, P_EQ, P_CMP, P_SHIFT, P_ADD, P_MUL, P_UNARY, P_ATOM };

typedef struct { char *s; Type t; int prec; int literal; } Expr;    /* literal: a whole number written as such */

static Expr expression(const AstNode *n);
static int write_function(Fun *f, const char *name);

static Expr made(Buf *b, Type t, int prec) {
    Expr e = { b->s ? b->s : calloc(1, 1), t, prec, 0 };
    return e;
}
static Expr nothing(void) { Buf b = { 0 }; return made(&b, NOTHING, P_ATOM); }

/* 2 is 2.0 where a float is wanted, n is float(n), as everywhere in Clair */
static void to(Expr *e, Base base) {
    if (failed || e->t.base == base || e->t.count || e->t.base < T_BOOL || e->t.base > T_FLOAT) return;
    if (base != T_FLOAT && !(base == T_UINT && e->literal) && !(base == T_INT && e->t.base == T_UINT)) return;
    if (e->t.base == T_BOOL) return;
    Buf b = { 0 };
    if (e->literal && base == T_FLOAT) { put(&b, e->s); put(&b, ".0"); }
    else if (e->literal && base == T_UINT) { put(&b, e->s); put(&b, "u"); }
    else if (base == T_FLOAT) {
        putf(&b, "%s(", type_glsl(ty(T_FLOAT, e->t.n)));
        put(&b, e->s);
        put(&b, ")");
    } else return;
    free(e->s);
    e->s = b.s;
    e->t.base = base;
    e->literal = 0;
    if (e->prec != P_UNARY || base != T_FLOAT || b.s[0] != '-') e->prec = P_ATOM;
}

static void put_expr(Buf *b, const Expr *e, int at_least) {
    if (e->prec < at_least) put(b, "(");
    put(b, e->s);
    if (e->prec < at_least) put(b, ")");
}

static Expr variable(const AstNode *n) {
    Buf b = { 0 };
    Var *v = find_var(n->text);
    if (v) { put(&b, v->glsl); return made(&b, v->type, P_ATOM); }
    for (size_t i = 0; i < sizeof(GL) / sizeof(GL[0]); i++) {
        if (strcmp(GL[i].name, n->text) != 0) continue;
        /* V0.88: an ordinary function reads them too, when the shader that calls it has them */
        if (GL[i].kind != (shader_kind ? shader_kind : root_kind ? root_kind : GL[i].kind))
            oops("%s is read in a @%s shader only", n->text,
                 GL[i].kind == 'v' ? "vertex" : "fragment");
        put(&b, n->text);
        return made(&b, ty(GL[i].base, GL[i].n), P_ATOM);
    }
    oops("undefined variable '%s'", n->text);
    return nothing();
}

static Expr binary(const AstNode *n) {
    const char *op = n->text;
    Expr l = expression(n->children[0]), r = expression(n->children[1]);
    Buf b = { 0 };
    Type t = NOTHING;
    int prec = P_ATOM;
    if (failed) { free(l.s); free(r.s); return nothing(); }
    Type lt = l.t, rt = r.t;
    int logic = strcmp(op, "and") == 0 || strcmp(op, "or") == 0;
    if (logic) {
        if (!same(lt, ty(T_BOOL, 1)) || !same(rt, ty(T_BOOL, 1))) goto wrong;
        prec = op[0] == 'a' ? P_AND : P_OR;
        op = op[0] == 'a' ? "&&" : "||";
        t = ty(T_BOOL, 1);
    } else if (strcmp(op, "<<") == 0 || strcmp(op, ">>") == 0 || strcmp(op, "&") == 0 || strcmp(op, "|") == 0 || strcmp(op, "^") == 0) {
        if (!is_whole(lt) || !is_whole(rt)) goto wrong;
        int shift = op[0] == '<' || op[0] == '>';
        if (!shift || r.literal) { if (lt.base == T_UINT) to(&r, T_UINT); else if (rt.base == T_UINT) to(&l, T_UINT); }
        if (l.t.base != r.t.base && !shift) goto wrong;
        if (l.t.n != r.t.n && l.t.n != 1 && r.t.n != 1) goto wrong;
        t = l.t.n > 1 ? l.t : r.t;
        if (shift) t = l.t;
        prec = shift ? P_SHIFT : op[0] == '&' ? P_BITAND : op[0] == '^' ? P_XOR : P_BITOR;
    } else {
        int cmp = strcmp(op, "==") == 0 || strcmp(op, "!=") == 0 ? 2 : op[0] == '<' || op[0] == '>';
        int arith = strlen(op) == 1 && strchr("+-*/%", op[0]) != NULL;
        if (!cmp && !arith) { oops("operator '%s' does not exist in a shader", op); goto done; }
        /* a whole number next to a float (or a matrix, or a vector of floats) becomes a float, as in Clair */
        if (lt.base == T_FLOAT || lt.base == T_MAT) to(&r, T_FLOAT);
        if (rt.base == T_FLOAT || rt.base == T_MAT) to(&l, T_FLOAT);
        if (lt.base == T_UINT) to(&r, T_UINT);
        if (rt.base == T_UINT) to(&l, T_UINT);
        lt = l.t; rt = r.t;
        if (cmp) {
            if (lt.base != rt.base || lt.n != rt.n || lt.count || rt.count || (cmp == 1 && lt.n != 1) ||
                (cmp == 1 && !is_number(lt)) || lt.base == T_SAMPLER) {
                if (cmp == 1 && is_vector(lt) && is_vector(rt)) {
                    oops("'%s' compares two numbers, not two %s: see lessThan() and any()", op, type_text(lt));
                    goto done;
                }
                goto wrong;
            }
            t = ty(T_BOOL, 1);
            prec = cmp == 2 ? P_EQ : P_CMP;
        } else {
            prec = op[0] == '+' || op[0] == '-' ? P_ADD : P_MUL;
            if (lt.base == T_MAT || rt.base == T_MAT) {
                if (op[0] == '%') goto wrong;
                if (lt.base == T_MAT && rt.base == T_MAT && lt.n == rt.n) t = lt;
                else if (lt.base == T_MAT && same(rt, ty(T_FLOAT, 1))) t = lt;
                else if (rt.base == T_MAT && same(lt, ty(T_FLOAT, 1))) t = rt;
                else if (op[0] == '*' && lt.base == T_MAT && same(rt, ty(T_FLOAT, lt.n))) t = rt;
                else if (op[0] == '*' && rt.base == T_MAT && same(lt, ty(T_FLOAT, rt.n))) t = lt;
                else goto wrong;
            } else {
                if (!is_number(lt) || !is_number(rt) || lt.base != rt.base) goto wrong;
                if (lt.n != rt.n && lt.n != 1 && rt.n != 1) goto wrong;
                t = lt.n >= rt.n ? lt : rt;
                if (op[0] == '%' && is_floats(t)) {
                    /* the % of Clair keeps the sign of the left side ; mod() is the one of GLSL */
                    if (t.n != 1) { oops("'%%' takes two numbers: use mod() for vectors"); goto done; }
                    uses_fmod = 1;
                    put(&b, "clair_fmod("); put(&b, l.s); put(&b, ", "); put(&b, r.s); put(&b, ")");
                    prec = P_ATOM;
                    goto done;
                }
            }
        }
    }
    put_expr(&b, &l, prec);
    putf(&b, " %s ", op);
    put_expr(&b, &r, prec + 1);
    goto done;
wrong:
    oops("incompatible types for '%s': %s and %s", n->text, type_text(lt), type_text(rt));
done:
    free(l.s);
    free(r.s);
    return made(&b, t, prec);
}

/* x, xy, xyz, rgb, stpq... of a vector */
static int swizzle(const char *s, int n) {
    static const char *const SETS[] = { "xyzw", "rgba", "stpq" };
    size_t len = strlen(s);
    if (len < 1 || len > 4) return 0;
    for (int k = 0; k < 3; k++) {
        size_t i = 0;
        for (; i < len; i++) {
            const char *at = strchr(SETS[k], s[i]);
            if (!at || at - SETS[k] >= n) break;
        }
        if (i == len) return (int)len;
    }
    return 0;
}

static Expr member(const AstNode *n) {
    Expr e = expression(n->children[0]);
    Buf b = { 0 };
    if (failed) return e;
    int len = is_vector(e.t) ? swizzle(n->text, e.t.n) : 0;
    if (!len) {
        oops("%s has no .%s", type_text(e.t), n->text);
        return e;
    }
    put_expr(&b, &e, P_ATOM);
    putf(&b, ".%s", n->text);
    free(e.s);
    return made(&b, ty(e.t.base, len), P_ATOM);
}

static Expr element(const AstNode *base, const AstNode *at) {
    Expr e = expression(base), i = expression(at);
    Buf b = { 0 };
    Type t = NOTHING;
    if (!failed) {
        if (e.t.count) t = ty(e.t.base, e.t.n);
        else if (e.t.base == T_MAT) t = ty(T_FLOAT, e.t.n);
        else if (is_vector(e.t)) t = ty(e.t.base, 1);
        else oops("%s cannot be read with [ ]", type_text(e.t));
        if (!is_whole(i.t) || i.t.n != 1) oops("a place between [ ] is an int, not %s", type_text(i.t));
        int size = e.t.count ? e.t.count : e.t.n;
        if (i.literal && atoi(i.s) >= size) oops("[%s] is out of %s", i.s, type_text(e.t));
        put_expr(&b, &e, P_ATOM);
        put(&b, "[");
        put(&b, i.s);
        put(&b, "]");
    }
    free(e.s);
    free(i.s);
    return made(&b, t, P_ATOM);
}

static Expr join(const char *name, Expr *a, size_t count, Type t) {
    Buf b = { 0 };
    put(&b, name);
    put(&b, "(");
    for (size_t i = 0; i < count; i++) { if (i) put(&b, ", "); put(&b, a[i].s); }
    put(&b, ")");
    return made(&b, t, P_ATOM);
}

/* does the signature accept these arguments? the result in *out, the arguments converted when go is set */
static int fits(const char *sig, Expr *a, size_t count, Type *out, int go) {
    size_t want = strcspn(sig, ">");
    if (want != count) return 0;
    int gn = 1, bn = 0;
    Base ib = T_INT;
    for (size_t i = 0; i < count; i++) {
        if (strchr("giFI", sig[i]) && a[i].t.n > gn && a[i].t.base != T_MAT) gn = a[i].t.n;
        if (sig[i] == 'i' || sig[i] == 'I') {
            if (a[i].t.base == T_FLOAT) ib = T_FLOAT;
            else if (a[i].t.base == T_UINT && ib == T_INT) ib = T_UINT;
        }
    }
    for (size_t i = 0; i < count; i++) {
        Type t = a[i].t;
        if (t.count) return 0;
        Base wants = sig[i] == 'i' || sig[i] == 'I' ? ib : T_FLOAT;
        switch (sig[i]) {
            case 'g': case 'i':
                if (!is_number(t) || t.n != gn) return 0;
                break;
            case 'F': case 'I':
                if (!is_number(t) || (t.n != gn && t.n != 1)) return 0;
                break;
            case 'f': if (!is_number(t) || t.n != 1) return 0; break;
            case '2': case '3': case '4': if (!is_number(t) || t.n != sig[i] - '0') return 0; break;
            case 'm': if (t.base != T_MAT) return 0; gn = t.n; continue;
            case 'b': if (t.base != T_BOOL || t.n < 2) return 0; bn = t.n; continue;
            default: return 0;
        }
        if (wants == T_UINT && t.base == T_INT && !a[i].literal) return 0;
        if (go) to(&a[i], wants);
    }
    switch (sig[want + 1]) {
        case 'g': *out = ty(T_FLOAT, gn); break;
        case 'i': *out = ty(ib, gn); break;
        case 'f': *out = ty(T_FLOAT, 1); break;
        case '3': *out = ty(T_FLOAT, 3); break;
        case 'm': *out = ty(T_MAT, gn); break;
        case 'b': *out = ty(T_BOOL, gn); break;
        case 'o': *out = ty(T_BOOL, 1); break;
        default: return 0;
    }
    if (bn && bn != gn && sig[want + 1] == 'g') return 0;
    /* clamp(v, 0.0, limits): GLSL wants both bounds alike, so the number becomes vec3(0.0) */
    int wide = 0, narrow = 0;
    for (size_t i = 0; i < count; i++) if (sig[i] == 'F' || (sig[i] == 'I' && sig[0] == 'i')) { if (a[i].t.n > 1) wide = 1; else narrow = 1; }
    if (go && wide && narrow)
        for (size_t i = 0; i < count; i++) if ((sig[i] == 'F' || sig[i] == 'I') && a[i].t.n == 1) {
            Buf b = { 0 };
            putf(&b, "%s(", type_glsl(ty(a[i].t.base, gn)));
            put(&b, a[i].s);
            put(&b, ")");
            free(a[i].s);
            a[i].s = b.s;
            a[i].t.n = gn;
            a[i].prec = P_ATOM;
        }
    return 1;
}

static void not_these(const char *name, const Expr *a, size_t count) {
    Buf b = { 0 };
    for (size_t i = 0; i < count; i++) { if (i) put(&b, ", "); put(&b, type_text(a[i].t)); }
    oops("%s() does not take (%s)", name, b.s ? b.s : "");
    free(b.s);
}

static Expr texture_call(const char *name, Expr *a, size_t count) {
    static const int DIM[] = { 0, 2, 3, 3, 3, 3, 2, 2 };
    if (count < 1 || a[0].t.base != T_SAMPLER) { not_these(name, a, count); return nothing(); }
    int s = a[0].t.n, dim = DIM[s];
    Type t = s == S_SHADOW ? ty(T_FLOAT, 1) : ty(s == S_I2D ? T_INT : s == S_U2D ? T_UINT : T_FLOAT, 4);
    if (strcmp(name, "textureSize") == 0) {
        if (count != 2 || !same(a[1].t, ty(T_INT, 1))) not_these(name, a, count);
        return join(name, a, count, ty(T_INT, s == S_CUBE ? 2 : s == S_SHADOW ? 2 : dim));
    }
    int fetch = strcmp(name, "texelFetch") == 0, lod = strcmp(name, "textureLod") == 0;
    if (fetch) {
        if (count != 3 || !same(a[1].t, ty(T_INT, dim)) || !same(a[2].t, ty(T_INT, 1)) || s == S_CUBE) not_these(name, a, count);
    } else {
        for (size_t i = 1; i < count; i++) to(&a[i], T_FLOAT);
        if (count < 2 || count > 3 || (lod && count != 3) || !same(a[1].t, ty(T_FLOAT, dim)) ||
            (count == 3 && !same(a[2].t, ty(T_FLOAT, 1)))) not_these(name, a, count);
        if (!lod && shader_kind == 'v')
            oops("texture() finds the sharpness by itself, in a @fragment function only: use textureLod() here");
    }
    return join(name, a, count, t);
}

/* vec3(1.0), vec4(color, 1.0), mat3(a, b, c), float(n) */
static Expr construct(const char *name, Type t, Expr *a, size_t count) {
    char glsl[24];
    snprintf(glsl, sizeof(glsl), "%s", type_glsl(t));
    int have = 0;
    for (size_t i = 0; i < count; i++) {
        Type x = a[i].t;
        if (x.count || x.base < T_BOOL || x.base == T_SAMPLER) { not_these(name, a, count); return nothing(); }
        have += x.base == T_MAT ? x.n * x.n : x.n;
        if (a[i].literal && (t.base == T_FLOAT || t.base == T_MAT)) to(&a[i], T_FLOAT);
        if (a[i].literal && t.base == T_UINT) to(&a[i], T_UINT);
    }
    int need = t.base == T_MAT ? t.n * t.n : t.n;
    int spread = count == 1 && (a[0].t.n == 1 || a[0].t.base == T_MAT || need == 1);   /* vec3(0.0), mat3(m4), float(v) */
    if (count == 1 && t.base != T_MAT && a[0].t.n >= t.n && a[0].t.base != T_MAT) spread = 1;     /* vec2(v4) */
    if (count == 0 || (!spread && have != need)) {
        if (count == 0) oops("%s() needs its values", name);
        else oops("%s() wants %d numbers, got %d", name, need, have);
        return nothing();
    }
    if (count == 1 && same(a[0].t, t)) { Expr e = a[0]; a[0].s = NULL; return e; }
    return join(glsl, a, count, t);
}

/* is this name used anywhere in the function? */
static int names_it(const AstNode *n, const char *name) {
    if (n->text) {
        char g[104];
        glsl_name(n->text, g, sizeof(g));
        if (strcmp(g, name) == 0) return 1;
    }
    for (size_t i = 0; i < n->child_count; i++) if (n->children[i] && names_it(n->children[i], name)) return 1;
    return 0;
}

static Expr user_call(Fun *f, const AstNode *n, Expr *a, size_t count) {
    const AstNode *fn = f->fn;
    size_t want = fn->child_count - 1;
    if (glsl_is_shader(fn)) { oops("'%s' is a shader: the page runs it, a function cannot call it", fn->text); return nothing(); }
    if (count != want) { oops("function '%s' expects %zu argument(s), got %zu", fn->text, want, count); return nothing(); }
    for (size_t i = 0; i < count && !failed; i++) {
        Way way;
        Type t;
        if (!read_param(fn->children[i]->type_name, &way, &t)) return nothing();     /* said when it is written */
        const char *name = fn->children[i]->text;
        if (way == WAY_OUT) {
            const AstNode *arg = n->children[i];
            Var *v = arg->kind == AST_IDENTIFIER ? find_var(arg->text) : NULL;
            if (!v || v->way == WAY_UNIFORM || !same(v->type, t))
                oops("'%s' of %s() is out[%s]: it wants a variable of this type to fill", name, fn->text, type_text(t));
        } else {
            if (t.base == T_FLOAT) to(&a[i], T_FLOAT);
            if (t.base == T_UINT && a[i].literal) to(&a[i], T_UINT);
            if (!same(a[i].t, t)) oops("argument '%s' of %s() is %s, got %s", name, fn->text, type_text(t), type_text(a[i].t));
        }
    }
    if (failed) return nothing();
    if (f->state == 1) { oops("'%s' calls itself: a GPU has no recursion, write a loop", fn->text); return nothing(); }
    char key[512] = "", now[32][104];
    Expr left[32];
    size_t kept = 0;
    memset(now, 0, sizeof(now));
    for (size_t i = 0; i < count; i++) {
        const AstNode *arg = n->children[i], *p = fn->children[i];
        Way way;
        Type t;
        read_param(p->type_name, &way, &t);
        Var *v = t.count && way == WAY_IN && arg->kind == AST_IDENTIFIER ? find_var(arg->text) : NULL;
        if (v && v->global && strlen(key) + strlen(v->glsl) + 24 < sizeof(key)) {
            char own[104];
            int hidden = 0;
            glsl_name(p->text, own, sizeof(own));
            /* a variable of the function with the name of the uniform would hide it */
            if (strcmp(own, v->glsl) != 0)
                for (size_t k = 0; k <= want && !hidden; k++) hidden = names_it(fn->children[k], v->glsl);
            if (!hidden) {
                strcpy(now[i], v->glsl);
                sprintf(key + strlen(key), "%zu=%s,", i, v->glsl);
            }
        }
        if (!now[i][0]) left[kept++] = a[i];
    }
    size_t others = 0;
    for (size_t i = 0; i < copy_count; i++) {
        if (copies_of[i].f != f) continue;
        if (strcmp(copies_of[i].key, key) == 0) return join(copies_of[i].glsl, left, kept, f->result);
        others++;
    }
    if (copy_count == sizeof(copies_of) / sizeof(copies_of[0])) { oops("too many functions"); return nothing(); }
    Copy *c = &copies_of[copy_count++];
    char glsl[104], name[136];
    c->f = f;
    strcpy(c->key, key);
    glsl_name(fn->text, glsl, sizeof(glsl));
    snprintf(name, sizeof(name), "%s", glsl);
    while (others) {                                                 /* a name that nothing else has */
        snprintf(name, sizeof(name), "%s_v%zu", glsl, ++others);
        if (!names_it(prog, name)) break;
    }
    strcpy(c->glsl, name);
    f->state = 0;
    memcpy(alias, now, sizeof(alias));
    if (!write_function(f, name)) return nothing();
    return join(name, left, kept, f->result);
}

static Expr call(const AstNode *n) {
    const char *name = n->text ? n->text : "";
    size_t count = n->child_count;
    if (strcmp(name, "@if") == 0) {                          /* a if c else b */
        Expr c = expression(n->children[0]), a = expression(n->children[1]), b = expression(n->children[2]);
        Buf out = { 0 };
        if (!failed) {
            if (a.t.base == T_FLOAT) to(&b, T_FLOAT);
            if (b.t.base == T_FLOAT) to(&a, T_FLOAT);
            if (a.t.base == T_UINT) to(&b, T_UINT);
            if (b.t.base == T_UINT) to(&a, T_UINT);
            if (!same(c.t, ty(T_BOOL, 1))) oops("the condition of 'if' must be bool, got %s", type_text(c.t));
            else if (!same(a.t, b.t) || a.t.count) oops("both sides of 'if ... else' must be alike: %s and %s", type_text(a.t), type_text(b.t));
            put_expr(&out, &c, P_OR);
            put(&out, " ? ");
            put_expr(&out, &a, P_OR);
            put(&out, " : ");
            put_expr(&out, &b, P_IF);
        }
        Type t = a.t;
        free(c.s); free(a.s); free(b.s);
        return made(&out, t, P_IF);
    }
    if (count > 32) { oops("too many arguments for %s()", name); return nothing(); }
    Expr a[32];
    size_t got = 0;
    for (; got < count && !failed; got++) a[got] = expression(n->children[got]);
    Expr e = nothing();
    if (!failed) {
        Type t;
        Fun *f = find_fun(name);
        free(e.s);
        if (f) e = user_call(f, n, a, count);
        else if (read_type(name, strlen(name), &t) && t.base != T_SAMPLER && t.base != T_VOID) e = construct(name, t, a, count);
        else if (strncmp(name, "texture", 7) == 0 || strcmp(name, "texelFetch") == 0) {
            if (is_builtin(name)) e = texture_call(name, a, count);
            else { oops("unknown function '%s'", name); e = nothing(); }
        } else if (strcmp(name, "log10") == 0 && count == 1 && fits("g>g", a, 1, &t, 1)) {
            Buf b = { 0 };
            put(&b, "log("); put(&b, a[0].s); put(&b, ") * 0.4342944819");
            e = made(&b, t, P_MUL);
        } else {
            int known = 0, done = 0;
            for (size_t i = 0; i < BUILTIN_COUNT && !done; i++) {
                if (strcmp(BUILTINS[i].name, name) != 0) continue;
                known = 1;
                if (!fits(BUILTINS[i].sig, a, count, &t, 0)) continue;
                fits(BUILTINS[i].sig, a, count, &t, 1);
                /* min(0.0, v), max(1, v): GLSL wants the vector first, and the result is the same */
                if ((strcmp(name, "min") == 0 || strcmp(name, "max") == 0) && a[0].t.n < a[1].t.n) { Expr x = a[0]; a[0] = a[1]; a[1] = x; }
                e = join(BUILTINS[i].glsl ? BUILTINS[i].glsl : name, a, count, t);
                done = 1;
            }
            if (!done) {
                if (known) not_these(name, a, count);
                else if (strcmp(name, "discard") == 0) oops("discard() is written alone on its line");
                else oops("unknown function '%s' in a shader", name);
                e = nothing();
            }
        }
    }
    for (size_t i = 0; i < got; i++) free(a[i].s);
    return e;
}

static Expr expression(const AstNode *n) {
    Buf b = { 0 };
    if (failed) return nothing();
    if (n->line) now_line = n->line;
    if (n->unit && n->unit[0] && strcmp(n->unit, "1") != 0) { oops("units ([m], [s]) are not checked in a shader: leave them out"); return nothing(); }
    switch (n->kind) {
        case AST_INTEGER: {
            put(&b, n->text);
            Expr e = made(&b, ty(T_INT, 1), P_ATOM);
            e.literal = 1;
            if (strlen(n->text) > 10) oops("%s is too big: an int has 32 bits in a shader", n->text);
            return e;
        }
        case AST_FLOAT: {
            put(&b, n->text);
            if (!strpbrk(n->text, ".eE")) put(&b, ".0");
            return made(&b, ty(T_FLOAT, 1), P_ATOM);
        }
        case AST_BOOL: put(&b, n->text); return made(&b, ty(T_BOOL, 1), P_ATOM);
        case AST_IDENTIFIER: return variable(n);
        case AST_BINARY: return binary(n);
        case AST_MEMBER: return member(n);
        case AST_INDEX: return element(n->children[0], n->children[1]);
        case AST_CALL: return call(n);
        case AST_UNARY: {
            Expr e = expression(n->children[0]);
            if (failed) return e;
            int no = strcmp(n->text, "not") == 0;
            if (no ? !same(e.t, ty(T_BOOL, 1)) : n->text[0] == '~' ? !is_whole(e.t) : !is_number(e.t) && e.t.base != T_MAT) {
                oops("'%s' does not take %s", n->text, type_text(e.t));
                return e;
            }
            put(&b, no ? "!" : n->text);
            put_expr(&b, &e, n->text[0] == '-' && e.s[0] == '-' ? P_ATOM + 1 : P_UNARY);
            Type t = e.t;
            int literal = e.literal && n->text[0] == '-';
            free(e.s);
            Expr out = made(&b, t, P_UNARY);
            out.literal = literal;
            return out;
        }
        case AST_METHOD_CALL:
            oops("%s.%s() does not exist in a shader", "value", n->text);
            return nothing();
        case AST_STRING: oops("there is no text in a shader"); return nothing();
        case AST_LIST: case AST_DICT: oops("there are no lists or dictionaries in a shader: see uniform[vec4[16]]"); return nothing();
        case AST_TUPLE: oops("a shader function gives back one value: use out[...] parameters for the others"); return nothing();
        default: oops("this cannot be written in a shader"); return nothing();
    }
}

/* ---------- Statements ---------- */

static void indent(Buf *b, int depth) { for (int i = 0; i < depth; i++) put(b, "    "); }

static int assigned(const AstNode *n, const char *name) {
    if ((n->kind == AST_ASSIGN || n->kind == AST_INDEX_ASSIGN || n->kind == AST_MATRIX_SET) && n->text && strcmp(n->text, name) == 0) return 1;
    if (n->kind == AST_MEMBER_ASSIGN || (n->kind == AST_INDEX_ASSIGN && n->child_count == 3)) {
        const AstNode *base = n->children[n->kind == AST_MEMBER_ASSIGN ? 0 : 2];
        while (base->kind == AST_MEMBER || base->kind == AST_INDEX) base = base->children[0];
        if (base->kind == AST_IDENTIFIER && strcmp(base->text, name) == 0) return 1;
    }
    if (n->kind == AST_CALL && n->text) {                    /* f(x) with x: out[...] */
        Fun *f = find_fun(n->text);
        for (size_t i = 0; f && i < n->child_count && i + 1 < f->fn->child_count; i++)
            if (n->children[i]->kind == AST_IDENTIFIER && strcmp(n->children[i]->text, name) == 0 &&
                f->fn->children[i]->type_name && strncmp(f->fn->children[i]->type_name, "out[", 4) == 0) return 1;
    }
    for (size_t i = 0; i < n->child_count; i++) if (assigned(n->children[i], name)) return 1;
    return 0;
}

/* the value e going into a place of type t */
static void fit(Expr *e, Type t, const char *what, const char *name) {
    if (failed) return;
    if (t.base == T_FLOAT) to(e, T_FLOAT);
    if (t.base == T_UINT && e->literal) to(e, T_UINT);
    if (!same(e->t, t)) oops("cannot %s %s (%s) with %s", what, name, type_text(t), type_text(e->t));
}

/* x = x + v is written x += v */
static void put_assign(Buf *b, int depth, const char *target, Type t, const AstNode *value) {
    Expr whole = expression(value);
    fit(&whole, t, "assign", target);
    if (failed) { free(whole.s); return; }
    indent(b, depth);
    put(b, target);
    if (value->kind == AST_BINARY && strlen(value->text) == 1 && strchr("+-*/", value->text[0])) {
        Expr left = expression(value->children[0]), right = expression(value->children[1]);
        Type rt = right.t;
        int simple = !failed && strcmp(left.s, target) == 0 && !(value->text[0] == '*' && (rt.base == T_MAT || t.base == T_MAT));
        if (simple) {
            if (t.base == T_FLOAT || t.base == T_MAT) to(&right, T_FLOAT);
            if (t.base == T_UINT) to(&right, T_UINT);
            putf(b, " %s= ", value->text);
            put(b, right.s);
            put(b, ";\n");
        }
        free(left.s);
        free(right.s);
        if (simple) { free(whole.s); return; }
    }
    put(b, " = ");
    put(b, whole.s);
    put(b, ";\n");
    free(whole.s);
}

static void block(Buf *b, const AstNode *n, int depth);

static int can_write(const AstNode *base, const char *name) {
    while (base && (base->kind == AST_MEMBER || base->kind == AST_INDEX)) base = base->children[0];
    if (base) name = base->kind == AST_IDENTIFIER ? base->text : NULL;
    if (!name) { oops("only a variable can be changed"); return 0; }
    Var *v = find_var(name);
    if (v && v->way != WAY_UNIFORM) return 1;
    if (v) { oops("'%s' is uniform: the page gives it, the shader only reads it", name); return 0; }
    for (size_t i = 0; i < sizeof(GL) / sizeof(GL[0]); i++)
        if (strcmp(GL[i].name, name) == 0) {
            if (GL[i].written && GL[i].kind == shader_kind) return 1;
            oops("%s cannot be changed here", name);
            return 0;
        }
    oops("undefined variable '%s': write let %s = ... the first time", name, name);
    return 0;
}

static void write_return(Buf *b, const AstNode *n, int depth, int last) {
    Type t = in_fun->result;
    if (!n->child_count) {
        if (t.base != T_VOID) oops("return expects %s, got nothing", type_text(t));
        if (!last) { indent(b, depth); put(b, "return;\n"); }
        return;
    }
    if (t.base == T_VOID) { oops("'%s' gives back nothing: write -> %s after its parameters", in_fun->fn->text, "type"); return; }
    Expr e = expression(n->children[0]);
    if (!failed) {
        if (t.base == T_FLOAT) to(&e, T_FLOAT);
        if (t.base == T_UINT && e.literal) to(&e, T_UINT);
        if (!same(e.t, t)) oops("return expects %s, got %s", type_text(t), type_text(e.t));
    }
    indent(b, depth);
    if (shader_kind) {
        putf(b, "%s = ", result_name);
        put(b, e.s);
        put(b, ";\n");
        if (!last) { indent(b, depth); put(b, "return;\n"); }
    } else {
        put(b, "return ");
        put(b, e.s);
        put(b, ";\n");
    }
    free(e.s);
}

/* 0 when the text of e can be read again at each turn of a loop */
static int must_keep(const AstNode *e, const AstNode *body) {
    if (e->kind == AST_INTEGER) return 0;
    if (e->kind == AST_IDENTIFIER) return assigned(body, e->text);
    if (e->kind == AST_BINARY || e->kind == AST_UNARY) {
        for (size_t i = 0; i < e->child_count; i++) if (must_keep(e->children[i], body)) return 1;
        return 0;
    }
    return 1;
}

static void write_for(Buf *b, const AstNode *n, int depth) {
    size_t args = n->child_count - 1;
    const AstNode *body = n->children[args];
    const AstNode *from = args > 1 ? n->children[0] : NULL, *until = n->children[args > 1 ? 1 : 0];
    const AstNode *step = args > 2 ? n->children[2] : NULL;
    long by = 1;
    if (step) {
        const AstNode *s = step->kind == AST_UNARY && step->text[0] == '-' ? step->children[0] : step;
        if (s->kind != AST_INTEGER || atol(s->text) == 0) { oops("the step of range() is a whole number written as such in a shader"); return; }
        by = s == step ? atol(s->text) : -atol(s->text);
    }
    Expr a = { NULL, NOTHING, 0, 0 }, z = expression(until);
    if (from) a = expression(from);
    if (!failed && (!same(z.t, ty(T_INT, 1)) || (from && !same(a.t, ty(T_INT, 1))))) oops("range() takes int values in a shader");
    size_t scope = var_count;
    char end[64] = "", turn[112];
    if (!failed && must_keep(until, body)) {
        snprintf(end, sizeof(end), "fin_%d", ++counter);
        indent(b, depth);
        putf(b, "int %s = ", end);
        put(b, z.s);
        put(b, ";\n");
    }
    Var *v = failed ? NULL : add_var(n->text, ty(T_INT, 1), WAY_IN, 0);
    if (v) {
        char *own = v->glsl;
        int copy = assigned(body, n->text);                       /* i changed inside: the next turn does not see it */
        if (copy) snprintf(turn, sizeof(turn), "tour_%d", ++counter);
        else snprintf(turn, sizeof(turn), "%s", own);
        indent(b, depth);
        putf(b, "for (int %s = ", turn);
        put(b, from ? a.s : "0");
        putf(b, "; %s %s ", turn, by > 0 ? "<" : ">");
        if (end[0]) put(b, end); else put_expr(b, &z, P_SHIFT);
        if (by == 1) putf(b, "; %s++) {\n", turn);
        else if (by == -1) putf(b, "; %s--) {\n", turn);
        else putf(b, "; %s %s= %ld) {\n", turn, by > 0 ? "+" : "-", by > 0 ? by : -by);
        if (copy) { indent(b, depth + 1); putf(b, "int %s = %s;\n", own, turn); }
        block(b, body, depth + 1);
        indent(b, depth);
        put(b, "}\n");
    }
    var_count = scope;
    free(a.s);
    free(z.s);
}

/* for l in lampes { }: each element of a uniform[vec4[16]] */
static void write_each(Buf *b, const AstNode *n, int depth) {
    Expr e = expression(n->children[0]);
    if (failed) { free(e.s); return; }
    if (!e.t.count) { oops("for %s in ... reads an array, like uniform[vec4[16]], not %s", n->text, type_text(e.t)); free(e.s); return; }
    size_t scope = var_count;
    int k = ++counter;
    Var *v = add_var(n->text, ty(e.t.base, e.t.n), WAY_IN, 0);
    if (v) {
        indent(b, depth);
        putf(b, "for (int tour_%d = 0; tour_%d < %d; tour_%d++) {\n", k, k, e.t.count, k);
        indent(b, depth + 1);
        putf(b, "%s %s = %s[tour_%d];\n", type_glsl(v->type), v->glsl, e.s, k);
        block(b, n->children[1], depth + 1);
        indent(b, depth);
        put(b, "}\n");
    }
    var_count = scope;
    free(e.s);
}

static void write_if(Buf *b, const AstNode *n, int depth, int chained) {
    Expr c = expression(n->children[0]);
    if (!failed && !same(c.t, ty(T_BOOL, 1))) oops("the condition of 'if' must be bool, got %s", type_text(c.t));
    if (!chained) indent(b, depth);
    put(b, "if (");
    put(b, c.s);
    put(b, ") {\n");
    free(c.s);
    block(b, n->children[1], depth + 1);
    indent(b, depth);
    put(b, "}");
    if (n->child_count > 2) {
        const AstNode *other = n->children[2];
        put(b, " else ");
        if (other->child_count == 1 && other->children[0]->kind == AST_IF) { write_if(b, other->children[0], depth, 1); return; }
        put(b, "{\n");
        block(b, other, depth + 1);
        indent(b, depth);
        put(b, "}");
    }
    put(b, "\n");
}

static void statement(Buf *b, const AstNode *n, int depth, int last) {
    if (failed) return;
    if (n->line) now_line = n->line;
    if (n->unit && n->unit[0] && strcmp(n->unit, "1") != 0) { oops("units ([m], [s]) are not checked in a shader: leave them out"); return; }
    switch (n->kind) {
        case AST_LET: {
            if (n->text[0] == '@') { oops("a shader function gives back one value: use out[...] parameters for the others"); return; }
            Expr e = expression(n->children[0]);
            Type t = e.t;
            t.half = 0;                                  /* let y = x: 32 bits, unless the program says demi */
            if (!failed && n->type_name) {
                Way way;
                if (!read_param(n->type_name, &way, &t) || way != WAY_IN || t.count) oops("'%s' is not a type of a shader variable", n->type_name);
                else fit(&e, t, "initialize", n->text);
            }
            if (!failed && (t.base == T_SAMPLER || t.base == T_VOID || t.base == T_NONE || t.count)) oops("a variable cannot hold %s", type_text(t));
            if (!failed && find_fun(n->text) && !glsl_is_shader(find_fun(n->text)->fn)) oops("'%s' is already a function", n->text);
            if (!failed && add_var(n->text, t, WAY_IN, 0)) {
                indent(b, depth);
                putf(b, "%s %s = ", type_decl(t), vars[var_count - 1].glsl);
                put(b, e.s);
                put(b, ";\n");
            }
            free(e.s);
            return;
        }
        case AST_ASSIGN: {
            if (!can_write(NULL, n->text)) return;
            Var *v = find_var(n->text);
            Type t = NOTHING;
            if (v) t = v->type;
            else for (size_t i = 0; i < sizeof(GL) / sizeof(GL[0]); i++) if (strcmp(GL[i].name, n->text) == 0) t = ty(GL[i].base, GL[i].n);
            put_assign(b, depth, v ? v->glsl : n->text, t, n->children[0]);
            return;
        }
        case AST_MEMBER_ASSIGN: {                        /* v.xy = value */
            if (!can_write(n->children[0], NULL)) return;
            AstNode place = { 0 };
            AstNode *kids[1] = { n->children[0] };
            place.kind = AST_MEMBER; place.text = n->text; place.children = kids; place.child_count = 1; place.line = n->line;
            Expr e = expression(&place);
            for (size_t i = 0; !failed && n->text[i]; i++)
                if (strchr(n->text + i + 1, n->text[i])) oops(".%s cannot be changed: a letter is there twice", n->text);
            if (!failed) put_assign(b, depth, e.s, e.t, n->children[1]);
            free(e.s);
            return;
        }
        case AST_INDEX_ASSIGN: {                         /* v[i] = value */
            AstNode name = { 0 };
            name.kind = AST_IDENTIFIER; name.text = n->text; name.line = n->line;
            const AstNode *base = n->child_count == 3 ? n->children[2] : &name;
            if (!can_write(base, NULL)) return;
            Expr e = element(base, n->children[0]);
            if (!failed) put_assign(b, depth, e.s, e.t, n->children[1]);
            free(e.s);
            return;
        }
        case AST_MATRIX_SET: {                           /* m[i][j] = value */
            AstNode name = { 0 }, row = { 0 };
            name.kind = AST_IDENTIFIER; name.text = n->text; name.line = n->line;
            AstNode *kids[2] = { n->child_count == 4 ? n->children[3] : &name, n->children[0] };
            row.kind = AST_INDEX; row.children = kids; row.child_count = 2; row.line = n->line;
            if (!can_write(kids[0], NULL)) return;
            Expr e = element(&row, n->children[1]);
            if (!failed) put_assign(b, depth, e.s, e.t, n->children[2]);
            free(e.s);
            return;
        }
        case AST_RETURN: write_return(b, n, depth, last); return;
        case AST_IF: write_if(b, n, depth, 0); return;
        case AST_FOR: write_for(b, n, depth); return;
        case AST_FOR_EACH: write_each(b, n, depth); return;
        case AST_WHILE: {
            Expr c = expression(n->children[0]);
            if (!failed && !same(c.t, ty(T_BOOL, 1))) oops("the condition of 'while' must be bool, got %s", type_text(c.t));
            indent(b, depth);
            put(b, "while (");
            put(b, c.s);
            put(b, ") {\n");
            free(c.s);
            block(b, n->children[1], depth + 1);
            indent(b, depth);
            put(b, "}\n");
            return;
        }
        case AST_BREAK: indent(b, depth); put(b, "break;\n"); return;
        case AST_CONTINUE: indent(b, depth); put(b, "continue;\n"); return;
        case AST_BLOCK: block(b, n, depth); return;
        case AST_EXPR_STMT: {
            const AstNode *c = n->children[0];
            if (c->kind == AST_CALL && c->text && strcmp(c->text, "discard") == 0) {
                if (c->child_count) oops("discard() takes no argument");
                if (shader_kind != 'f') oops("discard() is written in a @fragment function only");
                indent(b, depth);
                put(b, "discard;\n");
                return;
            }
            Expr e = expression(c);
            indent(b, depth);
            put(b, e.s);
            put(b, ";\n");
            free(e.s);
            return;
        }
        case AST_PRINT: oops("a shader cannot print: it only gives a color"); return;
        case AST_LIST_APPEND: oops("there are no lists in a shader: see uniform[vec4[16]]"); return;
        case AST_TRY: case AST_RAISE: oops("there are no exceptions in a shader"); return;
        default: oops("this cannot be written in a shader"); return;
    }
}

static void block(Buf *b, const AstNode *n, int depth) {
    size_t scope = var_count;
    for (size_t i = 0; i < n->child_count && !failed; i++)
        statement(b, n->children[i], depth, shader_kind && depth == 1 && i + 1 == n->child_count);
    var_count = scope;
}

/* does each way through the block end with return? */
static int returns(const AstNode *n) {
    if (!n->child_count) return 0;
    const AstNode *last = n->children[n->child_count - 1];
    if (last->kind == AST_RETURN) return 1;
    return last->kind == AST_IF && last->child_count > 2 && returns(last->children[1]) && returns(last->children[2]);
}

/* ---------- Functions ---------- */

static int function_type(const AstNode *fn, Type *t) {
    if (fn->type_name && strcmp(fn->type_name, "@infer") == 0) { *t = ty(T_VOID, 1); return 1; }
    Way way;
    if (!fn->type_name || !read_param(fn->type_name, &way, t) || way != WAY_IN || t->count || t->base == T_SAMPLER) {
        now_line = fn->line;
        oops("'%s' gives back '%s', which is not a type of a shader", fn->text, fn->type_name ? fn->type_name : "");
        return 0;
    }
    return 1;
}

static int write_function(Fun *f, const char *name) {
    if (f->state == 2) return 1;
    const AstNode *fn = f->fn;
    if (f->state == 1) { oops("'%s' calls itself: a GPU has no recursion, write a loop", fn->text); return 0; }
    f->state = 1;
    /* put the function being written aside */
    static int deep;
    Fun *kept_fun = in_fun;
    int kept_kind = shader_kind;
    size_t kept_line = now_line, kept_count = var_count;
    const char *kept_file = now_file;
    if (++deep > 64) { oops("too many functions calling each other"); return 0; }
    Var *kept = malloc((kept_count + 1) * sizeof(Var));
    if (!kept) { fprintf(stderr, "clair: out of memory\n"); exit(EXIT_FAILURE); }
    memcpy(kept, vars, kept_count * sizeof(Var));
    var_count = 0;
    in_fun = f;
    shader_kind = 0;
    now_line = fn->line;
    now_file = fn->file;

    char given[32][104];
    memcpy(given, alias, sizeof(given));
    memset(alias, 0, sizeof(alias));
    Buf b = { 0 };
    int written = 0;
    if (is_builtin(fn->text)) oops("'%s' is a function of the GPU: give yours another name", fn->text);
    if (table_is(fn)) {                                            /* V0.91: its values, before the function that reads them */
        long rows = 0, columns = 0;
        table_size(fn, &rows, &columns);
        long n = rows * (columns ? columns : 1);
        const char *type = type_decl(f->result);
        char *values = table_values_glsl(fn);
        if (n > 4096) oops("the table '%s' has %ld values: give more than 4096 in a texture", fn->text, n);
        putf(&b, "const %s %s_[%ld] = %s[%ld](", type, name, n, type_glsl(f->result), n);
        put(&b, values ? values : "");
        put(&b, ");\n");
        free(values);
    }
    putf(&b, "%s %s(", type_decl(f->result), name);
    size_t params = fn->child_count - 1;
    for (size_t i = 0; i < params && !failed; i++) {
        const AstNode *p = fn->children[i];
        Way way;
        Type t;
        if (!p->type_name || !read_param(p->type_name, &way, &t)) { oops("'%s' is not a type of a shader", p->type_name ? p->type_name : ""); break; }
        if (p->child_count) { oops("default values of parameters do not exist in a shader"); break; }
        if (way == WAY_UNIFORM) { oops("uniform[...] is for @vertex and @fragment: here, %s: %s is enough", p->text, type_text(t)); break; }
        Var *v = add_var(p->text, t, t.base == T_SAMPLER ? WAY_UNIFORM : way, 1);
        if (!v) break;
        if (t.count) v->way = WAY_UNIFORM;                         /* an array is read, never copied back */
        if (i < 32 && given[i][0]) { strcpy(v->glsl, given[i]); v->global = 1; continue; }     /* the uniform itself */
        if (written++) put(&b, ", ");
        putf(&b, "%s%s %s", way == WAY_OUT ? "out " : "", type_decl(t), v->glsl);
        if (t.count) putf(&b, "[%d]", t.count);
    }
    put(&b, ") {\n");
    if (!failed && table_is(fn)) {
        long rows = 0, columns = 0;
        table_size(fn, &rows, &columns);
        const char *i = find_var(fn->children[0]->text)->glsl;
        if (columns) putf(&b, "    return %s_[clamp(%s, 0, %ld) * %ld + clamp(%s, 0, %ld)];\n", name, i, rows - 1, columns, find_var(fn->children[1]->text)->glsl, columns - 1);
        else putf(&b, "    return %s_[clamp(%s, 0, %ld)];\n", name, i, rows - 1);
    } else if (!failed) block(&b, fn->children[params], 1);
    put(&b, "}\n\n");
    if (!failed && f->result.base != T_VOID && !returns(fn->children[params])) {
        now_line = fn->line;
        oops("'%s' must end with return", fn->text);
    }
    if (b.s) put(functions, b.s);                                   /* after the functions it calls */
    free(b.s);
    memcpy(vars, kept, kept_count * sizeof(Var));
    free(kept);
    var_count = kept_count;
    in_fun = kept_fun;
    shader_kind = kept_kind;
    now_line = kept_line;
    now_file = kept_file;
    deep--;
    f->state = 2;
    return !failed;
}

int glsl_is_shader(const AstNode *fn) {
    if (!fn || fn->kind != AST_FUNCTION || !fn->decorators) return 0;
    for (size_t i = 0; i < fn->decorators->child_count; i++) {
        const AstNode *d = fn->decorators->children[i];
        if (d->kind != AST_CALL || !d->text) continue;
        if (strcmp(d->text, "vertex") == 0) return 'v';
        if (strcmp(d->text, "fragment") == 0) return 'f';
    }
    return 0;
}

static char *write_shader(Fun *f, int kind) {
    const AstNode *fn = f->fn;
    size_t params = fn->child_count - 1;
    Buf head = { 0 }, funcs = { 0 }, body = { 0 }, copies = { 0 };
    for (size_t i = 0; i < fun_count; i++) funs[i].state = 0;
    copy_count = 0;
    memset(alias, 0, sizeof(alias));
    functions = &funcs;
    var_count = 0;
    uses_fmod = counter = 0;
    in_fun = f;
    shader_kind = root_kind = kind;
    now_line = fn->line;
    now_file = fn->file;
    int samplers[8] = { 0 }, place = 0, many = 0;
    put(&head, "#version 300 es\nprecision highp float;\nprecision highp int;\n");
    for (size_t i = 0; i < params; i++) {
        Way way;
        Type t;
        const AstNode *p = fn->children[i];
        if (!p->type_name || !read_param(p->type_name, &way, &t)) { oops("'%s' is not a type of a shader", p->type_name ? p->type_name : ""); break; }
        if (t.base == T_SAMPLER && !samplers[t.n]) { samplers[t.n] = 1; if (t.n != S_2D && t.n != S_CUBE) putf(&head, "precision highp %s;\n", type_glsl(t)); else putf(&head, "precision highp %s;\n", type_glsl(t)); }
        many += way == WAY_OUT;
    }
    put(&head, "\n");
    int gives = f->result.base != T_VOID;
    if (kind == 'v') {
        if (!failed && !same(f->result, ty(T_FLOAT, 4))) oops("a @vertex function gives back a vec4, the place of the point: -> vec4");
        snprintf(result_name, sizeof(result_name), "gl_Position");
    } else {
        if (!failed && !gives && !many) oops("a @fragment function gives back its color: -> vec4");
        if (!failed && gives && !is_number(f->result)) oops("a @fragment function gives back vec4, vec3, vec2 or float, not %s", type_text(f->result));
        snprintf(result_name, sizeof(result_name), "couleur");
        while (gives) {                                              /* a name the function does not use */
            size_t i = 0;
            while (i < params && strcmp(fn->children[i]->text, result_name) != 0) i++;
            if (i == params && !find_fun(result_name)) break;
            strcat(result_name, "_");
            if (strlen(result_name) > 90) break;
        }
        if (gives) {
            if (many) putf(&head, "layout(location = %d) ", place);
            putf(&head, "out %s %s;\n", type_glsl(f->result), result_name);
            place++;
        }
    }
    for (size_t i = 0; i < params && !failed; i++) {
        const AstNode *p = fn->children[i];
        Way way;
        Type t;
        read_param(p->type_name, &way, &t);
        if (p->child_count) { oops("default values of parameters do not exist in a shader"); break; }
        if (t.base == T_SAMPLER && way == WAY_OUT) { oops("a sampler is read, not written"); break; }
        if (t.half) { oops("'%s': demi is for the variables and the functions of a shader, what comes from outside is %s", p->text, type_text(t)); break; }
        if (t.base == T_SAMPLER) way = WAY_UNIFORM;
        if (t.base == T_BOOL && way != WAY_UNIFORM) { oops("'%s': a bool does not go from a shader to the other, use float", p->text); break; }
        if (t.count && way != WAY_UNIFORM) { oops("'%s': an array comes from the page: uniform[%s]", p->text, type_text(t)); break; }
        Var *v = add_var(p->text, t, way, 1);
        if (!v) break;
        v->global = way == WAY_UNIFORM;
        int flat = is_whole(t) && ((way == WAY_IN && kind == 'f') || (way == WAY_OUT && kind == 'v'));
        if (way == WAY_OUT && kind == 'f') {
            if (gives || many > 1) putf(&head, "layout(location = %d) ", place);
            place++;
        }
        putf(&head, "%s%s %s %s", flat ? "flat " : "", way == WAY_UNIFORM ? "uniform" : way == WAY_OUT ? "out" : "in", type_glsl(t), v->glsl);
        if (t.count) putf(&head, "[%d]", t.count);
        put(&head, ";\n");
        if (way == WAY_IN && assigned(fn->children[params], p->text)) {     /* a value that arrives cannot be changed: a copy can */
            putf(&copies, "    %s %s_ici = %s;\n", type_glsl(t), v->glsl, v->glsl);
            strncat(v->glsl, "_ici", sizeof(v->glsl) - strlen(v->glsl) - 1);
        }
    }
    if (!failed) block(&body, fn->children[params], 1);
    if (!failed && gives && !returns(fn->children[params])) { now_line = fn->line; oops("'%s' must end with return", fn->text); }
    put(&head, "\n");
    if (uses_fmod) put(&head, "float clair_fmod(float a, float b) {\n    return a - b * trunc(a / b);\n}\n\n");
    if (funcs.s) put(&head, funcs.s);
    put(&head, "void main() {\n");
    if (copies.s) put(&head, copies.s);
    if (body.s) put(&head, body.s);
    put(&head, "}\n");
    free(funcs.s);
    free(body.s);
    free(copies.s);
    return head.s;
}

/* ---------- Files ---------- */

static int ends(const char *s, const char *end) {
    size_t n = strlen(s), k = strlen(end);
    return n > k && strcmp(s + n - k, end) == 0;
}

static int save(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f || fputs(text, f) < 0 || fclose(f) != 0) { fprintf(stderr, "clair: cannot write %s\n", path); return 0; }
    return 1;
}

int glsl_file(AstNode *program, const char *input, const char *output) {
    prog = program;
    failed = 0;
    now_line = 0;
    now_file = NULL;
    funs = calloc(program->child_count + 1, sizeof(Fun));
    if (!funs) return 0;
    fun_count = 0;
    size_t shaders = 0;
    for (size_t i = 0; i < program->child_count && !failed; i++) {
        const AstNode *n = program->children[i];
        now_line = n->line;
        now_file = n->file;
        if (n->kind == AST_CLASS) { oops("classes do not exist in a shader yet: '%s'", n->text); break; }
        if (n->kind != AST_FUNCTION || strcmp(n->text, "main") == 0) continue;
        if (n->decorators && !glsl_is_shader(n)) { oops("only @vertex and @fragment go before the functions of a shader"); break; }
        Type t;
        if (!function_type(n, &t)) break;
        funs[fun_count].fn = n;
        funs[fun_count++].result = t;
        shaders += glsl_is_shader(n) != 0;
    }
    if (!failed && !shaders) { now_line = 0; oops("no shader in %s: write @fragment or @vertex before a def", input); }

    int js = output && ends(output, ".js");
    int one = output && (ends(output, ".glsl") || ends(output, ".frag") || ends(output, ".vert"));
    Buf all = { 0 };
    if (!failed && one && shaders > 1) { now_line = 0; oops("%s holds one shader, and %s has %zu: give a name in .js, or a folder", output, input, shaders); }
    if (js) {
        const char *name = strrchr(output, '/');
        name = name ? name + 1 : output;
        put(&all, "/* Written by Clair from ");
        const char *source = strrchr(input, '/');
        put(&all, source ? source + 1 : input);
        put(&all, ": change that file, not this one. */\nconst ");
        for (const char *c = name; *c && strcmp(c, ".js") != 0; c++) {
            char x[2] = { (char)(isalnum((unsigned char)*c) ? *c : '_'), 0 };
            put(&all, x);
        }
        put(&all, " = {\n");
    }
    for (size_t i = 0; i < fun_count && !failed; i++) {
        int kind = glsl_is_shader(funs[i].fn);
        if (!kind) continue;
        char *text = write_shader(&funs[i], kind);
        if (!failed && js) {
            char name[104];
            glsl_name(funs[i].fn->text, name, sizeof(name));
            putf(&all, "  %s: `", name);
            put(&all, text);
            put(&all, "`,\n");
        } else if (!failed && one) put(&all, text);
        else if (!failed && output) {
            char path[1024];
            if (mkdir(output, 0777) != 0 && errno != EEXIST) { fprintf(stderr, "clair: cannot make the folder %s\n", output); failed = 1; }
            else if ((size_t)snprintf(path, sizeof(path), "%s/%s.%s", output, funs[i].fn->text, kind == 'v' ? "vert" : "frag") >= sizeof(path) ||
                     !save(path, text)) failed = 1;
        }
        free(text);
    }
    /* the functions no shader calls are checked too */
    if (!failed && !output) {
        Buf unused = { 0 };
        for (size_t i = 0; i < fun_count; i++) funs[i].state = 0;
        copy_count = 0;
        functions = &unused;
        shader_kind = root_kind = 0;
        in_fun = NULL;
        var_count = 0;
        for (size_t i = 0; i < fun_count && !failed; i++) if (!glsl_is_shader(funs[i].fn)) write_function(&funs[i], funs[i].fn->text);
        free(unused.s);
    }
    if (js) put(&all, "};\n");
    if (!failed && (js || one) && !save(output, all.s ? all.s : "")) failed = 1;
    free(all.s);
    free(funs);
    funs = NULL;
    return !failed;
}
