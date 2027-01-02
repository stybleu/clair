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
int glsl_opt, glsl_mediump, glsl_report;
int glsl_wgsl = 0;                        /* V0.92: 1: the same shaders, written in WGSL for WebGPU */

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

static const struct { const char *clair, *glsl; Base base; int n; const char *wgsl; } TYPES[] = {
    { "void", "void", T_VOID, 1, "" },   { "bool", "bool", T_BOOL, 1, "bool" },
    { "int", "int", T_INT, 1, "i32" },      { "i32", "int", T_INT, 1, "i32" },
    { "u32", "uint", T_UINT, 1, "u32" },    { "float", "float", T_FLOAT, 1, "f32" },
    { "float32", "float", T_FLOAT, 1, "f32" },
    { "vec2", "vec2", T_FLOAT, 2, "vec2f" },  { "vec3", "vec3", T_FLOAT, 3, "vec3f" },  { "vec4", "vec4", T_FLOAT, 4, "vec4f" },
    { "ivec2", "ivec2", T_INT, 2, "vec2i" },  { "ivec3", "ivec3", T_INT, 3, "vec3i" },  { "ivec4", "ivec4", T_INT, 4, "vec4i" },
    { "uvec2", "uvec2", T_UINT, 2, "vec2u" }, { "uvec3", "uvec3", T_UINT, 3, "vec3u" }, { "uvec4", "uvec4", T_UINT, 4, "vec4u" },
    { "bvec2", "bvec2", T_BOOL, 2, "vec2<bool>" }, { "bvec3", "bvec3", T_BOOL, 3, "vec3<bool>" }, { "bvec4", "bvec4", T_BOOL, 4, "vec4<bool>" },
    { "mat2", "mat2", T_MAT, 2, "mat2x2f" },    { "mat3", "mat3", T_MAT, 3, "mat3x3f" },    { "mat4", "mat4", T_MAT, 4, "mat4x4f" },
    { "sampler2D", "sampler2D", T_SAMPLER, S_2D, "texture_2d<f32>" },          { "samplerCube", "samplerCube", T_SAMPLER, S_CUBE, "texture_cube<f32>" },
    { "sampler3D", "sampler3D", T_SAMPLER, S_3D, "texture_3d<f32>" },          { "sampler2DArray", "sampler2DArray", T_SAMPLER, S_ARRAY, "texture_2d_array<f32>" },
    { "sampler2DShadow", "sampler2DShadow", T_SAMPLER, S_SHADOW, "texture_depth_2d" },
    { "isampler2D", "isampler2D", T_SAMPLER, S_I2D, "texture_2d<i32>" },       { "usampler2D", "usampler2D", T_SAMPLER, S_U2D, "texture_2d<u32>" },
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

/* V0.92: the same type in WGSL (vec3f, mat4x4f, texture_2d<f32>) */
static const char *type_wgsl(Type t) {
    for (size_t i = 0; i < TYPE_COUNT; i++)
        if (TYPES[i].base == t.base && TYPES[i].n == t.n) return TYPES[i].wgsl;
    return "?";
}

/* the type written in the shader, in the language asked for */
static const char *type_out(Type t) { return glsl_wgsl ? type_wgsl(t) : type_glsl(t); }

/*
 * V0.92: an array in WGSL.  A uniform buffer wants 16 bytes between two elements, so an array of float, vec2
 * or vec3 is kept as an array of vec4 (the page gives each element in 16 bytes), and read with .x, .xy or .xyz ;
 * the bools are kept as u32.  The functions that receive such an array take it in the same form.
 */
static int padded(Type t) { return t.count > 0 && t.base != T_MAT && (t.n < 4 || t.base == T_BOOL); }
static void array_wgsl(Type t, char *out, size_t size) {
    const char *element = t.base == T_MAT ? type_wgsl(ty(T_MAT, t.n)) : t.base == T_FLOAT ? "vec4f" : t.base == T_INT ? "vec4i" : "vec4u";
    if (!padded(t) && t.base != T_MAT) element = type_wgsl(ty(t.base, t.n));
    if (t.count < 0) snprintf(out, size, "array<%s>", type_wgsl(ty(t.base, t.n)));       /* buffer[...]: as it is */
    else snprintf(out, size, "array<%s, %d>", element, t.count);
}

static const char *type_text(Type t) {                /* for the messages, in the words of Clair */
    static char text[4][48];
    static int turn;
    char *out = text[turn = (turn + 1) % 4];
    const char *name = t.base == T_NONE ? "nothing" : "?";
    for (size_t i = 0; i < TYPE_COUNT; i++)
        if (TYPES[i].base == t.base && TYPES[i].n == t.n) { name = TYPES[i].clair; break; }
    if (t.count < 0) snprintf(out, 48, "buffer[%s]", name);                  /* V0.92 */
    else if (t.count) snprintf(out, 48, "%s[%d]", name, t.count);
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

typedef enum { WAY_IN, WAY_UNIFORM, WAY_OUT, WAY_BUFFER } Way;

static int read_param(const char *s, Way *way, Type *out) {
    size_t n = strlen(s);
    *way = WAY_IN;
    if (strncmp(s, "uniform[", 8) == 0) { *way = WAY_UNIFORM; s += 8; n -= 9; }
    else if (strncmp(s, "out[", 4) == 0) { *way = WAY_OUT; s += 4; n -= 5; }
    else if (strncmp(s, "buffer[", 7) == 0) {               /* V0.92: buffer[float], the memory of a @compute */
        *way = WAY_BUFFER;
        if (!read_type(s + 7, n - 8, out) || out->count) return 0;
        out->count = -1;
        return 1;
    }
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
    char *source;        /* only for deduplication in optimized GLSL bundles */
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

/* V0.92: the words WGSL keeps for itself, its types and functions, and the names the translation writes */
static const char *const RESERVED_WGSL[] = {
    "alias", "break", "case", "const", "const_assert", "continue", "continuing", "default", "diagnostic", "discard", "else",
    "enable", "false", "fn", "for", "if", "let", "loop", "override", "requires", "return", "struct", "switch", "true", "var",
    "while", "NULL", "Self", "abstract", "active", "alignas", "alignof", "as", "asm", "asm_fragment", "async", "attribute",
    "auto", "await", "become", "binding_array", "cast", "catch", "class", "co_await", "co_return", "co_yield", "coherent",
    "column_major", "common", "compile", "compile_fragment", "concept", "const_cast", "consteval", "constexpr", "constinit",
    "crate", "debugger", "decltype", "delete", "demote", "demote_to_helper", "do", "dynamic_cast", "enum", "explicit",
    "export", "extends", "extern", "external", "fallthrough", "filter", "final", "finally", "friend", "from", "fxgroup", "get",
    "goto", "groupshared", "highp", "impl", "implements", "import", "inline", "instanceof", "interface", "layout", "lowp",
    "macro", "macro_rules", "match", "mediump", "meta", "mod", "module", "move", "mut", "mutable", "namespace", "new", "nil",
    "noexcept", "noinline", "nointerpolation", "noperspective", "null", "nullptr", "of", "operator", "package", "packoffset",
    "partition", "pass", "patch", "pixelfragment", "precise", "precision", "premerge", "priv", "protected", "pub", "public",
    "readonly", "ref", "regardless", "register", "reinterpret_cast", "require", "resource", "restrict", "self", "set",
    "shared", "sizeof", "smooth", "snorm", "static", "static_assert", "static_cast", "std", "subroutine", "super", "target",
    "template", "this", "thread_local", "throw", "trait", "try", "type", "typedef", "typeid", "typename", "typeof", "union",
    "unless", "unorm", "unsafe", "unsized", "use", "using", "varying", "virtual", "volatile", "wgsl", "where", "with",
    "writeonly", "yield", "f32", "f16", "i32", "u32", "bool", "array", "atomic", "ptr", "sampler", "sampler_comparison",
    "function", "private", "workgroup", "uniform", "storage", "read", "write", "read_write", "select", "atan2", "bitcast",
    "arrayLength", "inverseSqrt", "faceForward", "dpdx", "dpdy", "textureSample", "textureSampleLevel", "textureSampleGrad", "textureSampleBias",
    "textureSampleCompare", "textureSampleCompareLevel", "textureLoad", "textureDimensions", "textureNumLayers",
    "uni", "Uniformes", "sortie", "Sortie", "main", NULL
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
    if (glsl_wgsl) {                                       /* V0.92: and clair_..., the names of the translation */
        /* vec3, vec3f, mat4x4f: the types of WGSL */
        int vm = (strncmp(out, "vec", 3) == 0 && out[3] >= '2' && out[3] <= '4' && (!out[4] || (strchr("fiuh", out[4]) && !out[5]))) ||
                 (strncmp(out, "mat", 3) == 0 && out[3] >= '2' && out[3] <= '4' && out[4] == 'x' && out[5] >= '2' && out[5] <= '4' &&
                  (!out[6] || (strchr("fh", out[6]) && !out[7])));
        clash = clash || vm || strncmp(out, "clair_", 6) == 0 || strncmp(out, "texture", 7) == 0 || (out[0] == '_' && out[1] == '\0');
        for (size_t i = 0; RESERVED_WGSL[i] && !clash; i++) clash = strcmp(out, RESERVED_WGSL[i]) == 0;
    } else
    for (size_t i = 0; RESERVED[i] && !clash; i++) clash = strcmp(out, RESERVED[i]) == 0;
    if (clash) { out[n++] = '_'; out[n] = '\0'; }
}

/* ---------- V0.92: what WGSL needs besides ---------- */

/* the small functions a shader in WGSL needs (mod, inverse...), each written once, before the others */
static Buf *helpers;
static char helper_names[48][40];
static int helper_count;

static void helper(const char *name, const char *fmt, ...) {
    for (int i = 0; i < helper_count; i++) if (strcmp(helper_names[i], name) == 0) return;
    if (helper_count == (int)(sizeof(helper_names) / sizeof(helper_names[0])) || !helpers) return;
    snprintf(helper_names[helper_count++], sizeof(helper_names[0]), "%s", name);
    char tmp[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    put(helpers, tmp);
}

/* the place (@location) of each value going from a @vertex to a @fragment: the same name, the same place */
static char loc_names[64][96];
static int loc_places[64], loc_count;

static int varying_place(const char *name) {
    for (int i = 0; i < loc_count; i++) if (strcmp(loc_names[i], name) == 0) return loc_places[i];
    return 0;
}

/* the WGSL that reads the element at e of an array kept in 16 bytes per element */
static void put_element_wgsl(Buf *b, Type t, const char *element) {
    static const char *const PART[] = { "", ".x", ".xy", ".xyz", "" };
    if (t.base == T_BOOL) {
        if (t.n == 1) putf(b, "(%s.x != 0u)", element);
        else putf(b, "(%s%s != vec%du(0u))", element, PART[t.n], t.n);
    } else if (padded(t)) putf(b, "%s%s", element, PART[t.n]);
    else put(b, element);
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
    /* V0.92: in a @compute, the place of this run among all, in its group, its group, the number of groups */
    { "gl_GlobalInvocationID", T_UINT, 3, 'c', 0 }, { "gl_LocalInvocationID", T_UINT, 3, 'c', 0 },
    { "gl_WorkGroupID", T_UINT, 3, 'c', 0 }, { "gl_NumWorkGroups", T_UINT, 3, 'c', 0 },
    { "gl_LocalInvocationIndex", T_UINT, 1, 'c', 0 },
};

/* V0.92: in WGSL, what a shader writes goes into its Sortie when it has one */
static int has_output_struct;

static const char *gl_wgsl(const char *name) {
    if (strcmp(name, "gl_Position") == 0) return has_output_struct ? "sortie.position" : "gl_Position";
    if (strcmp(name, "gl_FragDepth") == 0) return "sortie.profondeur";
    return name;                                  /* the others are kept in a var<private> of the same name */
}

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
           strcmp(name, "textureGrad") == 0 ||                                              /* V0.93 */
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
        putf(&b, "%s(", type_out(ty(T_FLOAT, e->t.n)));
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

/*
 * V0.92: WGSL wants more parentheses than GLSL: no a & b == c, no a ^ b >> 2, no a && b || c ; the sides
 * of & | ^ << >> are single values, those of == < && || comparisons.  left: the side before the operator.
 */
static int wgsl_side_ok(int prec, int op, int left) {
    switch (op) {
        case P_OR: case P_AND: return (left && prec == op) || prec >= P_EQ;
        case P_BITOR: case P_XOR: case P_BITAND: return (left && prec == op) || prec >= P_UNARY;
        case P_EQ: case P_CMP: return prec >= P_SHIFT;
        case P_SHIFT: return prec >= P_UNARY;
        case P_ADD: return prec >= (left ? P_ADD : P_MUL);
        case P_MUL: return prec >= (left ? P_MUL : P_UNARY);
        default: return prec >= op;
    }
}

static void put_side(Buf *b, const Expr *e, int op, int left) {
    if (!glsl_wgsl) { put_expr(b, e, left ? op : op + 1); return; }
    int ok = wgsl_side_ok(e->prec, op, left);
    if (!ok) put(b, "(");
    put(b, e->s);
    if (!ok) put(b, ")");
}

/* V0.92: a number where WGSL wants a vector of n alike: vec3f(x) */
static void spread_to(Expr *e, int n) {
    if (e->t.n == n || e->t.n != 1 || e->t.count || e->t.base == T_MAT) return;
    Buf b = { 0 };
    putf(&b, "%s(%s)", type_wgsl(ty(e->t.base, n)), e->s);
    free(e->s);
    e->s = b.s;
    e->t.n = n;
    e->prec = P_ATOM;
    e->literal = 0;
}

/* V0.92: a matrix and a number, or two matrices divided: WGSL does it column by column */
static int matrix_helper(Buf *b, const char *op, const Expr *l, const Expr *r) {
    int n = l->t.base == T_MAT ? l->t.n : r->t.n;
    const char *word = op[0] == '+' ? "plus" : op[0] == '-' ? "moins" : "div";
    char name[40];
    const char *ms = l->t.base == T_MAT && r->t.base == T_MAT ? "mm" : l->t.base == T_MAT ? "ms" : "sm";
    snprintf(name, sizeof(name), "clair_mat%d_%s_%s", n, word, ms);
    char cols[256] = "";
    for (int i = 0; i < n; i++) {
        char one[64];
        snprintf(one, sizeof(one), "%sa%s %s b%s", i ? ", " : "", ms[0] == 'm' ? (i == 0 ? "[0]" : i == 1 ? "[1]" : i == 2 ? "[2]" : "[3]") : "",
                 op, ms[1] == 'm' ? (i == 0 ? "[0]" : i == 1 ? "[1]" : i == 2 ? "[2]" : "[3]") : "");
        strcat(cols, one);
    }
    const char *mat = type_wgsl(ty(T_MAT, n));
    helper(name, "fn %s(a: %s, b: %s) -> %s {\n    return %s(%s);\n}\n\n", name, ms[0] == 'm' ? mat : "f32", ms[1] == 'm' ? mat : "f32",
           mat, mat, cols);
    putf(b, "%s(%s, %s)", name, l->s, r->s);
    return P_ATOM;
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
                 GL[i].kind == 'v' ? "vertex" : GL[i].kind == 'c' ? "compute" : "fragment");
        put(&b, glsl_wgsl ? gl_wgsl(n->text) : n->text);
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
        if (glsl_wgsl && shift && r.t.base != T_UINT) {          /* V0.92: WGSL shifts by a u32 */
            if (r.literal) to(&r, T_UINT);
            if (r.t.base != T_UINT) {
                Buf u = { 0 };
                putf(&u, "%s(%s)", type_wgsl(ty(T_UINT, r.t.n)), r.s);
                free(r.s);
                r.s = u.s;
                r.t.base = T_UINT;
                r.prec = P_ATOM;
            }
        }
        if (glsl_wgsl && l.t.n != r.t.n) {                        /* and by as many as there are values */
            if (l.t.n == 1 && !shift) spread_to(&l, r.t.n);
            else spread_to(&r, l.t.n);
        }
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
            if (glsl_wgsl && lt.n > 1) {                         /* V0.92: v == w compares each value in WGSL */
                putf(&b, "%s(", op[0] == '=' ? "all" : "any");
                put_side(&b, &l, P_EQ, 1);
                putf(&b, " %s ", op);
                put_side(&b, &r, P_EQ, 0);
                put(&b, ")");
                prec = P_ATOM;
                goto done;
            }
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
                /* V0.92: WGSL adds two matrices and multiplies by a number, nothing else */
                if (glsl_wgsl && op[0] != '*' && !(op[0] != '/' && lt.base == T_MAT && rt.base == T_MAT)) {
                    if (op[0] == '/' && lt.base == T_MAT && rt.base != T_MAT) {
                        put_side(&b, &l, P_MUL, 1);
                        put(&b, " * (1.0 / ");
                        put_side(&b, &r, P_MUL, 0);
                        put(&b, ")");
                    } else prec = matrix_helper(&b, op, &l, &r);
                    goto done;
                }
            } else {
                if (!is_number(lt) || !is_number(rt) || lt.base != rt.base) goto wrong;
                if (lt.n != rt.n && lt.n != 1 && rt.n != 1) goto wrong;
                t = lt.n >= rt.n ? lt : rt;
                if (op[0] == '%' && is_floats(t)) {
                    /* the % of Clair keeps the sign of the left side ; mod() is the one of GLSL */
                    if (t.n != 1) { oops("'%%' takes two numbers: use mod() for vectors"); goto done; }
                    if (glsl_wgsl) goto write;                   /* V0.92: the % of WGSL is that one */
                    uses_fmod = 1;
                    put(&b, "clair_fmod("); put(&b, l.s); put(&b, ", "); put(&b, r.s); put(&b, ")");
                    prec = P_ATOM;
                    goto done;
                }
            }
        }
    }
write:
    put_side(&b, &l, prec, 1);
    putf(&b, " %s ", op);
    put_side(&b, &r, prec, 0);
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
    if (glsl_wgsl && strpbrk(n->text, "stpq")) {             /* V0.92: WGSL knows xyzw and rgba */
        put(&b, ".");
        for (const char *c = n->text; *c; c++) { char x[2] = { "xyzw"[strchr("stpq", *c) - "stpq"], 0 }; put(&b, x); }
    } else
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
        if (i.literal && size > 0 && atoi(i.s) >= size) oops("[%s] is out of %s", i.s, type_text(e.t));
        if (glsl_wgsl && e.t.count > 0 && padded(e.t)) {        /* V0.92: an element kept in 16 bytes */
            Buf at = { 0 };
            put_expr(&at, &e, P_ATOM);
            putf(&at, "[%s]", i.s);
            put_element_wgsl(&b, e.t, at.s);
            free(at.s);
        } else {
        put_expr(&b, &e, P_ATOM);
        put(&b, "[");
        put(&b, i.s);
        put(&b, "]");
        }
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
            putf(&b, "%s(", type_out(ty(a[i].t.base, gn)));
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

static Expr texture_wgsl(const char *name, Expr *a, size_t count, Type t, int s);

static Expr texture_call(const char *name, Expr *a, size_t count) {
    static const int DIM[] = { 0, 2, 3, 3, 3, 3, 2, 2 };
    if (count < 1 || a[0].t.base != T_SAMPLER) { not_these(name, a, count); return nothing(); }
    int s = a[0].t.n, dim = DIM[s];
    Type t = s == S_SHADOW ? ty(T_FLOAT, 1) : ty(s == S_I2D ? T_INT : s == S_U2D ? T_UINT : T_FLOAT, 4);
    if (strcmp(name, "textureSize") == 0) {
        if (count != 2 || !same(a[1].t, ty(T_INT, 1))) not_these(name, a, count);
        if (glsl_wgsl) return texture_wgsl(name, a, count, ty(T_INT, s == S_CUBE ? 2 : s == S_SHADOW ? 2 : dim), s);
        return join(name, a, count, ty(T_INT, s == S_CUBE ? 2 : s == S_SHADOW ? 2 : dim));
    }
    /* V0.93: textureGrad(t, place, dx, dy): the sharpness from the two slopes given, wherever it is called */
    if (strcmp(name, "textureGrad") == 0) {
        Type slope = ty(T_FLOAT, s == S_ARRAY || s == S_SHADOW ? 2 : dim);
        for (size_t i = 1; i < count; i++) to(&a[i], T_FLOAT);
        if (count != 4 || !same(a[1].t, ty(T_FLOAT, dim)) || !same(a[2].t, slope) || !same(a[3].t, slope) ||
            s == S_I2D || s == S_U2D) not_these(name, a, count);
        if (glsl_wgsl && s == S_SHADOW) oops("textureGrad() does not read a sampler2DShadow in WGSL: use textureLod()");
        if (glsl_wgsl) return texture_wgsl(name, a, count, t, s);
        return join(name, a, count, t);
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
        /* V0.92: in WGSL, the functions a @vertex or a @compute calls are checked too */
        if (!lod && glsl_wgsl && (shader_kind == 'c' || (!shader_kind && root_kind && root_kind != 'f')))
            oops("texture() finds the sharpness by itself, in a @fragment function only: use textureLod() here");
    }
    if (glsl_wgsl) return texture_wgsl(name, a, count, t, s);
    return join(name, a, count, t);
}

/*
 * V0.92: the textures in WGSL: a sampler2D of Clair is a texture and its sampler (carte, carte_sampler) ;
 * texture() is textureSample(), textureLod() textureSampleLevel(), texelFetch() textureLoad()...
 */
static Expr texture_wgsl(const char *name, Expr *a, size_t count, Type t, int s) {
    Buf b = { 0 };
    if (failed) return nothing();
    const char *tex = a[0].s;
    Expr c = count > 1 ? a[1] : a[0];
    Buf at = { 0 };                                     /* the place, readable twice: (p).xy, (p).z */
    put_expr(&at, &c, P_ATOM);
    if (strcmp(name, "textureSize") == 0) {
        if (s == S_ARRAY) putf(&b, "vec3i(vec3u(textureDimensions(%s, %s), textureNumLayers(%s)))", tex, a[1].s, tex);
        else putf(&b, "%s(textureDimensions(%s, %s))", type_wgsl(t), tex, a[1].s);
    } else if (strcmp(name, "texelFetch") == 0) {
        if (s == S_SHADOW) oops("texelFetch() does not read a sampler2DShadow in WGSL: use texture()");
        else if (s == S_ARRAY) putf(&b, "textureLoad(%s, %s.xy, %s.z, %s)", tex, at.s, at.s, a[2].s);
        else putf(&b, "textureLoad(%s, %s, %s)", tex, a[1].s, a[2].s);
    } else if (s == S_I2D || s == S_U2D) {                /* whole numbers are read one by one: the nearest */
        const char *level = count == 3 && strcmp(name, "textureLod") == 0 ? a[2].s : "0";
        putf(&b, "textureLoad(%s, vec2i(clamp(floor(%s * vec2f(textureDimensions(%s, i32(%s)))), vec2f(0.0), "
                 "vec2f(textureDimensions(%s, i32(%s))) - 1.0)), i32(%s))", tex, at.s, tex, level, tex, level, level);
    } else {
        int lod = strcmp(name, "textureLod") == 0, bias = !lod && count == 3;
        char place[600];
        if (s == S_ARRAY) snprintf(place, sizeof(place), "%s.xy, i32(floor(%s.z + 0.5))", at.s, at.s);
        else if (s == S_SHADOW) snprintf(place, sizeof(place), "%s.xy, %s.z", at.s, at.s);
        else snprintf(place, sizeof(place), "%s", c.s);
        if (s == S_SHADOW) putf(&b, "%s(%s, %s_sampler, %s)", lod ? "textureSampleCompareLevel" : "textureSampleCompare", tex, tex, place);
        else if (count == 4) putf(&b, "textureSampleGrad(%s, %s_sampler, %s, %s, %s)", tex, tex, place, a[2].s, a[3].s);
        else if (lod) putf(&b, "textureSampleLevel(%s, %s_sampler, %s, %s)", tex, tex, place, a[2].s);
        else if (bias) putf(&b, "textureSampleBias(%s, %s_sampler, %s, %s)", tex, tex, place, a[2].s);
        else putf(&b, "textureSample(%s, %s_sampler, %s)", tex, tex, place);
    }
    free(at.s);
    return made(&b, t, P_ATOM);
}

/* V0.92: the values of e one by one, as numbers of the base wanted: v.x, v.y ; m[0].x ... */
static void put_numbers(Buf *b, const Expr *e, Base base, int *first) {
    static const char *const LETTER[] = { "x", "y", "z", "w" };
    Buf at = { 0 };
    put_expr(&at, e, P_ATOM);
    int cols = e->t.base == T_MAT ? e->t.n : 1, rows = e->t.n;
    for (int c = 0; c < cols; c++)
        for (int r = 0; r < rows; r++) {
            put(b, *first ? "" : ", ");
            *first = 0;
            int convert = (e->t.base == T_MAT ? T_FLOAT : e->t.base) != base;
            if (convert) putf(b, "%s(", type_wgsl(ty(base, 1)));
            if (e->t.base == T_MAT) putf(b, "%s[%d].%s", at.s, c, LETTER[r]);
            else if (rows == 1) put(b, e->s);
            else putf(b, "%s.%s", at.s, LETTER[r]);
            if (convert) put(b, ")");
        }
    free(at.s);
}

/* V0.92: vec3(1.0), mat3(m4), vec2(v4) in WGSL, which takes fewer forms than GLSL */
static Expr construct_wgsl(Type t, Expr *a, size_t count) {
    static const char *const FIRST[] = { "", "x", "xy", "xyz", "xyzw" };
    Buf b = { 0 };
    const char *name = type_wgsl(t);
    Base base = t.base == T_MAT ? T_FLOAT : t.base;
    if (t.base == T_MAT && count == 1) {
        Type x = a[0].t;
        char h[40];
        Buf body = { 0 };
        if (x.base == T_MAT) {                                    /* mat3(m4): the corner ; mat4(m3): with a 1 */
            snprintf(h, sizeof(h), "clair_mat%d_de_mat%d", t.n, x.n);
            for (int i = 0; i < t.n; i++) {
                if (i) put(&body, ", ");
                if (i < x.n && x.n >= t.n) putf(&body, "m[%d].%s", i, FIRST[t.n]);
                else if (i < x.n) { putf(&body, "vec%df(m[%d]", t.n, i); for (int k = x.n; k < t.n; k++) put(&body, ", 0.0"); put(&body, ")"); }
                else { putf(&body, "vec%df(", t.n); for (int k = 0; k < t.n; k++) putf(&body, "%s%s", k ? ", " : "", k == i ? "1.0" : "0.0"); put(&body, ")"); }
            }
            helper(h, "fn %s(m: %s) -> %s {\n    return %s(%s);\n}\n\n", h, type_wgsl(x), name, name, body.s);
        } else {                                                  /* mat3(s): s on the diagonal */
            snprintf(h, sizeof(h), "clair_mat%d_diagonale", t.n);
            for (int i = 0; i < t.n * t.n; i++) putf(&body, "%s%s", i ? ", " : "", i % (t.n + 1) == 0 ? "s" : "0.0");
            helper(h, "fn %s(s: f32) -> %s {\n    return %s(%s);\n}\n\n", h, name, name, body.s);
        }
        free(body.s);
        if (x.base == T_MAT || x.base == T_FLOAT) putf(&b, "%s(%s)", h, a[0].s);
        else putf(&b, "%s(f32(%s))", h, a[0].s);
        return made(&b, t, P_ATOM);
    }
    if (count == 1 && a[0].t.base != T_MAT && a[0].t.n > t.n) {   /* vec2(v4) is v4.xy, float(v) v.x */
        Buf part = { 0 };
        put_expr(&part, &a[0], P_ATOM);
        putf(&part, ".%s", FIRST[t.n]);
        if (a[0].t.base == t.base) { Expr e = made(&part, t, P_ATOM); return e; }
        putf(&b, "%s(%s)", name, part.s);
        free(part.s);
        return made(&b, t, P_ATOM);
    }
    /* columns, or numbers, all of the base wanted: anything else is taken apart */
    int plain = t.base != T_MAT || count == (size_t)t.n || count == (size_t)(t.n * t.n);
    for (size_t i = 0; i < count; i++) {
        if (a[i].t.base == T_MAT) plain = 0;
        if (t.base == T_MAT && a[i].t.n != (count == (size_t)t.n ? t.n : 1)) plain = 0;
    }
    putf(&b, "%s(", name);
    int first = 1;
    for (size_t i = 0; i < count; i++) {
        if (plain && (a[i].t.base == base || (count == 1 && a[i].t.n == t.n))) { put(&b, first ? "" : ", "); put(&b, a[i].s); first = 0; }
        else if (plain && a[i].t.n > 1) { putf(&b, "%s%s(%s)", first ? "" : ", ", type_wgsl(ty(base, a[i].t.n)), a[i].s); first = 0; }
        else put_numbers(&b, &a[i], base, &first);
    }
    put(&b, ")");
    return made(&b, t, P_ATOM);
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
    if (glsl_wgsl) return construct_wgsl(t, a, count);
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

/* V0.92: a call in WGSL: &c for an out[...], carte, carte_sampler for a texture ; the arrays the function reads
   in the uniforms themselves are not given (V0.90) */
static Expr call_wgsl(const char *name, const AstNode *fn, Type result, Expr *a, size_t count, char now[][104]) {
    Buf b = { 0 };
    int first = 1;
    putf(&b, "%s(", name);
    for (size_t i = 0; i < count; i++) {
        if (i < 32 && now[i][0]) continue;
        Way way;
        Type t;
        read_param(fn->children[i]->type_name, &way, &t);
        if (!first) put(&b, ", ");
        first = 0;
        if (way == WAY_OUT) {
            const char *s = a[i].s;
            if (strncmp(s, "(*", 2) == 0 && s[strlen(s) - 1] == ')') put_n(&b, s + 2, strlen(s) - 3);   /* already a place */
            else { put(&b, "&"); put(&b, s); }
        } else put(&b, a[i].s);
        if (t.base == T_SAMPLER && t.n != S_I2D && t.n != S_U2D) putf(&b, ", %s_sampler", a[i].s);
    }
    put(&b, ")");
    return made(&b, result, P_ATOM);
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
        if (strcmp(copies_of[i].key, key) == 0) return glsl_wgsl ? call_wgsl(copies_of[i].glsl, fn, f->result, a, count, now) : join(copies_of[i].glsl, left, kept, f->result);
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
    if (glsl_wgsl) return call_wgsl(name, fn, f->result, a, count, now);
    return join(name, left, kept, f->result);
}

/* V0.92: the inverse of a matrix, which WGSL does not have */
static void inverse_helper(int n) {
    if (n == 2)
        helper("clair_inverse2", "fn clair_inverse2(m: mat2x2f) -> mat2x2f {\n"
               "    return mat2x2f(m[1][1], -m[0][1], -m[1][0], m[0][0]) * (1.0 / determinant(m));\n}\n\n");
    else if (n == 3)
        helper("clair_inverse3", "fn clair_inverse3(m: mat3x3f) -> mat3x3f {\n"
               "    let a = cross(m[1], m[2]);\n    let b = cross(m[2], m[0]);\n    let c = cross(m[0], m[1]);\n"
               "    return transpose(mat3x3f(a, b, c)) * (1.0 / dot(m[0], a));\n}\n\n");
    else
        helper("clair_inverse4", "fn clair_inverse4(m: mat4x4f) -> mat4x4f {\n"
               "    let a00 = m[0][0]; let a01 = m[0][1]; let a02 = m[0][2]; let a03 = m[0][3];\n"
               "    let a10 = m[1][0]; let a11 = m[1][1]; let a12 = m[1][2]; let a13 = m[1][3];\n"
               "    let a20 = m[2][0]; let a21 = m[2][1]; let a22 = m[2][2]; let a23 = m[2][3];\n"
               "    let a30 = m[3][0]; let a31 = m[3][1]; let a32 = m[3][2]; let a33 = m[3][3];\n"
               "    let b00 = a00 * a11 - a01 * a10; let b01 = a00 * a12 - a02 * a10; let b02 = a00 * a13 - a03 * a10;\n"
               "    let b03 = a01 * a12 - a02 * a11; let b04 = a01 * a13 - a03 * a11; let b05 = a02 * a13 - a03 * a12;\n"
               "    let b06 = a20 * a31 - a21 * a30; let b07 = a20 * a32 - a22 * a30; let b08 = a20 * a33 - a23 * a30;\n"
               "    let b09 = a21 * a32 - a22 * a31; let b10 = a21 * a33 - a23 * a31; let b11 = a22 * a33 - a23 * a32;\n"
               "    let d = 1.0 / (b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 - b04 * b07 + b05 * b06);\n"
               "    return mat4x4f(\n"
               "        a11 * b11 - a12 * b10 + a13 * b09, a02 * b10 - a01 * b11 - a03 * b09, a31 * b05 - a32 * b04 + a33 * b03, a22 * b04 - a21 * b05 - a23 * b03,\n"
               "        a12 * b08 - a10 * b11 - a13 * b07, a00 * b11 - a02 * b08 + a03 * b07, a32 * b02 - a30 * b05 - a33 * b01, a20 * b05 - a22 * b02 + a23 * b01,\n"
               "        a10 * b10 - a11 * b08 + a13 * b06, a01 * b08 - a00 * b10 - a03 * b06, a30 * b04 - a31 * b02 + a33 * b00, a21 * b02 - a20 * b04 - a23 * b00,\n"
               "        a11 * b07 - a10 * b09 - a12 * b06, a00 * b09 - a01 * b07 + a02 * b06, a31 * b01 - a30 * b03 - a32 * b00, a20 * b03 - a21 * b01 + a22 * b00) * d;\n}\n\n");
}

/* V0.92: a function of GLSL, written in WGSL: atan(y, x) is atan2, mix(a, b, bvec) select, mod() a small function */
static Expr builtin_wgsl(const char *name, const char *sig, Expr *a, size_t count, Type t) {
    static const struct { const char *glsl, *wgsl; } NAMES[] = {
        { "inversesqrt", "inverseSqrt" }, { "faceforward", "faceForward" }, { "dFdx", "dpdx" }, { "dFdy", "dpdy" },
        { "atan2", "atan2" },
    };
    static const struct { const char *glsl, *op; } COMPARE[] = {
        { "lessThan", "<" }, { "lessThanEqual", "<=" }, { "greaterThan", ">" }, { "greaterThanEqual", ">=" },
        { "equal", "==" }, { "notEqual", "!=" },
    };
    Buf b = { 0 };
    if ((strcmp(name, "dFdx") == 0 || strcmp(name, "dFdy") == 0 || strcmp(name, "fwidth") == 0) &&
        (shader_kind ? shader_kind : root_kind) != 'f') {
        oops("%s() compares a point with its neighbours, in a @fragment function only", name);
        return nothing();
    }
    for (size_t i = 0; i < sizeof(COMPARE) / sizeof(COMPARE[0]); i++)
        if (strcmp(name, COMPARE[i].glsl) == 0) {                 /* lessThan(a, b) is a < b, a vector of bool */
            put_side(&b, &a[0], P_CMP, 1);
            putf(&b, " %s ", COMPARE[i].op);
            put_side(&b, &a[1], P_CMP, 0);
            return made(&b, t, P_CMP);
        }
    if (strcmp(sig, "ggb>g") == 0) {                              /* mix(a, b, bvec): b where it is true */
        putf(&b, "select(%s, %s, %s)", a[0].s, a[1].s, a[2].s);
        return made(&b, t, P_ATOM);
    }
    /* min(v, 0.0), step(0.5, v), clamp(v, 0.0, 1.0): WGSL wants vectors everywhere, mix(a, b, 0.5) excepted */
    int gn = t.base == T_MAT || t.base == T_BOOL ? 1 : t.n;
    for (size_t i = 0; i < count && gn > 1 && sig[i] != '>'; i++)
        if (strchr("FI", sig[i]) && !(strcmp(name, "mix") == 0 && i == 2)) spread_to(&a[i], gn);
    if (strcmp(name, "atan") == 0 && count == 2) name = "atan2";
    if (strcmp(name, "inverse") == 0) {
        inverse_helper(t.n);
        putf(&b, "clair_inverse%d(%s)", t.n, a[0].s);
        return made(&b, t, P_ATOM);
    }
    if (strcmp(name, "mod") == 0) {                               /* x - y * floor(x / y), the mod of GLSL */
        char h[40];
        const char *type = type_wgsl(t);
        snprintf(h, sizeof(h), "clair_mod_%s", type);
        helper(h, "fn %s(x: %s, y: %s) -> %s {\n    return x - y * floor(x / y);\n}\n\n", h, type, type, type);
        putf(&b, "%s(%s, %s)", h, a[0].s, a[1].s);
        return made(&b, t, P_ATOM);
    }
    if (a[0].t.n == 1 && (strcmp(name, "dot") == 0 || strcmp(name, "normalize") == 0)) {   /* of numbers */
        if (name[0] == 'd') { put_side(&b, &a[0], P_MUL, 1); put(&b, " * "); put_side(&b, &a[1], P_MUL, 0); return made(&b, t, P_MUL); }
        putf(&b, "sign(%s)", a[0].s);
        return made(&b, t, P_ATOM);
    }
    if (a[0].t.n == 1 && (strcmp(name, "reflect") == 0 || strcmp(name, "refract") == 0 || strcmp(name, "faceforward") == 0)) {
        oops("%s() takes vectors in WGSL, not numbers", name);
        return nothing();
    }
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) if (strcmp(name, NAMES[i].glsl) == 0) { name = NAMES[i].wgsl; break; }
    return join(name, a, count, t);
}

/* V0.95: optimize one expression at a time. Never move a calculation out of
   a loop, across an assignment, or out of a conditional arm. */
static struct { size_t shared, selects, medium, deferred, unused; } optimizations;

static int is_call(const AstNode *n, const char *name) {
    return n->kind == AST_CALL && n->text && !strcmp(n->text, name);
}

/* No user calls (in particular out parameters), short circuit, derivative,
   texture lookup or conditional evaluation anywhere in the expression. */
static int pure_math(const AstNode *n) {
    switch (n->kind) {
        case AST_INTEGER: case AST_FLOAT: case AST_BOOL: case AST_IDENTIFIER: return 1;
        case AST_MEMBER: case AST_UNARY: case AST_INDEX: break;
        case AST_BINARY:
            if (!strcmp(n->text, "and") || !strcmp(n->text, "or")) return 0;
            break;
        case AST_CALL: {
            Type t;
            if (!n->text || find_fun(n->text) || is_call(n, "discard") ||
                is_call(n, "dFdx") || is_call(n, "dFdy") || is_call(n, "fwidth") ||
                is_call(n, "texelFetch") || !strncmp(n->text, "texture", 7) ||
                (!is_builtin(n->text) && !read_type(n->text, strlen(n->text), &t))) return 0;
            break;
        }
        default: return 0;
    }
    for (size_t i = 0; i < n->child_count; i++)
        if (!pure_math(n->children[i])) return 0;
    return 1;
}

/* Boolean mix is a selection, not interpolation. Both operands will be
   evaluated, so allow only cheap reads and constants, never e.g. a division. */
static int cheap_value(const AstNode *n) {
    switch (n->kind) {
        case AST_IDENTIFIER: case AST_FLOAT: case AST_INTEGER: return 1;
        case AST_MEMBER: case AST_UNARY: return cheap_value(n->children[0]);
        case AST_CALL: {
            Type t;
            if (!n->text || find_fun(n->text) || !read_type(n->text, strlen(n->text), &t) ||
                !is_floats(t) || n->child_count > 4) return 0;
            for (size_t i = 0; i < n->child_count; i++)
                if (!cheap_value(n->children[i])) return 0;
            return 1;
        }
        default: return 0;
    }
}

static int same_expr(const AstNode *a, const AstNode *b) {
    if (a->kind != b->kind || a->child_count != b->child_count || a->unit || b->unit) return 0;
    if ((a->text == NULL) != (b->text == NULL) || (a->text && strcmp(a->text, b->text))) return 0;
    for (size_t i = 0; i < a->child_count; i++)
        if (!same_expr(a->children[i], b->children[i])) return 0;
    return 1;
}

/* Bound compile time and register pressure: at most one temporary per
   statement. Compare trees, not printed substrings or pointer identity. */
typedef struct { const AstNode *calls[64]; size_t count; } Candidates;
static const AstNode *repeated_call(const AstNode *n, Candidates *seen) {
    if (n->kind == AST_CALL && is_builtin(n->text)) {
        for (size_t i = 0; i < seen->count; i++)
            if (same_expr(seen->calls[i], n)) return n;
        if (seen->count < sizeof(seen->calls) / sizeof(*seen->calls)) seen->calls[seen->count++] = n;
    }
    for (size_t i = 0; i < n->child_count; i++) {
        const AstNode *found = repeated_call(n->children[i], seen);
        if (found) return found;
    }
    return NULL;
}

static const AstNode *shared_call;
static char shared_name[48];
static Type shared_type;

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
            if (glsl_wgsl) {                                 /* V0.92: select(otherwise, then, condition) */
                putf(&out, "select(%s, %s, %s)", b.s, a.s, c.s);
                Type t = a.t;
                free(c.s); free(a.s); free(b.s);
                return made(&out, t, P_ATOM);
            }
            if (glsl_opt && !failed && is_floats(a.t) && pure_math(n->children[0]) &&
                cheap_value(n->children[1]) && cheap_value(n->children[2])) {
                put(&out, "mix(");
                put(&out, b.s);
                put(&out, ", ");
                put(&out, a.s);
                put(&out, ", ");
                if (a.t.n > 1) putf(&out, "bvec%d(", a.t.n);
                put(&out, c.s);
                put(&out, a.t.n > 1 ? "))" : ")");
                optimizations.selects++;
                free(c.s); free(a.s); free(b.s);
                return made(&out, a.t, P_ATOM);
            }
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
        } else if (strcmp(name, "len") == 0 && count == 1 && a[0].t.count) {     /* V0.92: len(lampes), len(xs) */
            Buf b = { 0 };
            if (a[0].t.count > 0) putf(&b, "%d", a[0].t.count);
            else if (glsl_wgsl) putf(&b, "i32(arrayLength(&%s))", a[0].s);
            e = made(&b, ty(T_INT, 1), P_ATOM);
            e.literal = a[0].t.count > 0;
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
                if (glsl_wgsl) e = builtin_wgsl(name, BUILTINS[i].sig, a, count, t);
                else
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
    if (shared_call && same_expr(n, shared_call)) {
        put(&b, shared_name);
        return made(&b, shared_type, P_ATOM);
    }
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

/* Keep mediump out of control flow and address arithmetic. A candidate is
   an inferred, immutable fragment-local scalar used only as mix's weight. */
static int mix_uses(const AstNode *n, const char *name, int weight, int *found) {
    if (n->kind == AST_IDENTIFIER && !strcmp(n->text, name)) {
        *found = 1;
        return weight;
    }
    for (size_t i = 0; i < n->child_count; i++)
        if (!mix_uses(n->children[i], name, i == 2 && is_call(n, "mix"), found)) return 0;
    return 1;
}

static int blend_weight(const AstNode *n, Type t) {
    if (!glsl_mediump || root_kind != 'f' || n->type_name || !same(t, ty(T_FLOAT, 1))) return 0;
    const AstNode *v = n->children[0];
    if (v->child_count != 3 || (!is_call(v, "smoothstep") && !is_call(v, "clamp"))) return 0;
    if (is_call(v, "clamp")) {
        for (size_t i = 1; i <= 2; i++) {
            const AstNode *bound = v->children[i];
            if ((bound->kind != AST_FLOAT && bound->kind != AST_INTEGER) ||
                strtod(bound->text, NULL) != (double)(i - 1)) return 0;
        }
    }
    int found = 0;
    const AstNode *body = in_fun->fn->children[in_fun->fn->child_count - 1];
    return !assigned(body, n->text) && mix_uses(body, n->text, 0, &found) && found;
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
        /* The complete expression above already counted these selections. */
        size_t selects = optimizations.selects;
        Expr left = expression(value->children[0]), right = expression(value->children[1]);
        optimizations.selects = selects;
        Type rt = right.t;
        int simple = !failed && strcmp(left.s, target) == 0 && !(value->text[0] == '*' && (rt.base == T_MAT || t.base == T_MAT)) &&
                     !(glsl_wgsl && t.base == T_MAT);         /* V0.92: m = m / 2.0 is written out in WGSL */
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
        if (glsl_wgsl && shader_kind && has_output_struct) { indent(b, depth); put(b, "return sortie;\n"); }   /* V0.92 */
        else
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
    if (glsl_wgsl && shader_kind) {                    /* V0.92: return clair_webgpu(p), or sortie.couleur = c */
        const char *wrap = shader_kind == 'v' ? "clair_webgpu(" : "";
        if (has_output_struct) {
            putf(b, "%s = %s%s%s;\n", result_name, wrap, e.s, wrap[0] ? ")" : "");
            indent(b, depth);
            put(b, "return sortie;\n");
        } else putf(b, "return %s%s%s;\n", wrap, e.s, wrap[0] ? ")" : "");
    } else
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
        putf(b, glsl_wgsl ? "let %s = " : "int %s = ", end);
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
        putf(b, glsl_wgsl ? "for (var %s = " : "for (int %s = ", turn);
        if (glsl_wgsl && !from) put(b, "0");
        else
        put(b, from ? a.s : "0");
        putf(b, "; %s %s ", turn, by > 0 ? "<" : ">");
        if (end[0]) put(b, end); else if (glsl_wgsl) put_side(b, &z, P_CMP, 0); else put_expr(b, &z, P_SHIFT);
        if (by == 1) putf(b, "; %s++) {\n", turn);
        else if (by == -1) putf(b, "; %s--) {\n", turn);
        else putf(b, "; %s %s= %ld) {\n", turn, by > 0 ? "+" : "-", by > 0 ? by : -by);
        if (copy) { indent(b, depth + 1); putf(b, glsl_wgsl ? "var %s = %s;\n" : "int %s = %s;\n", own, turn); }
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
    if (v && glsl_wgsl) {                                        /* V0.92 */
        indent(b, depth);
        if (e.t.count < 0) putf(b, "for (var tour_%d = 0u; tour_%d < arrayLength(&%s); tour_%d++) {\n", k, k, e.s, k);
        else putf(b, "for (var tour_%d = 0; tour_%d < %d; tour_%d++) {\n", k, k, e.t.count, k);
        indent(b, depth + 1);
        putf(b, "%s %s = ", assigned(n->children[1], n->text) ? "var" : "let", v->glsl);
        Buf at = { 0 };
        putf(&at, "%s[tour_%d]", e.s, k);
        if (e.t.count > 0) put_element_wgsl(b, e.t, at.s); else put(b, at.s);
        free(at.s);
        put(b, ";\n");
        block(b, n->children[1], depth + 1);
        indent(b, depth);
        put(b, "}\n");
    } else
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
            if (!failed && blend_weight(n, t)) {
                t.half = 1;
                optimizations.medium++;
            }
            if (!failed && add_var(n->text, t, WAY_IN, 0)) {
                indent(b, depth);
                if (glsl_wgsl) {                        /* V0.92: let when it never changes, var otherwise */
                    const AstNode *body = in_fun->fn->children[in_fun->fn->child_count - 1];
                    putf(b, "%s %s = ", assigned(body, n->text) ? "var" : "let", vars[var_count - 1].glsl);
                } else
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
            put_assign(b, depth, v ? v->glsl : glsl_wgsl ? gl_wgsl(n->text) : n->text, t, n->children[0]);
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
            if (!failed && glsl_wgsl && strlen(n->text) > 1) {
                /* V0.92: WGSL changes one value of a vector at a time: let part_1 = c.xy * 0.5; c.x = part_1.x; ... */
                Expr whole = expression(n->children[1]);
                fit(&whole, e.t, "assign", e.s);
                Expr base = expression(n->children[0]);
                int k = ++counter;
                if (!failed) {
                    indent(b, depth);
                    putf(b, "let part_%d = %s;\n", k, whole.s);
                    Buf at = { 0 };
                    put_expr(&at, &base, P_ATOM);
                    for (size_t i = 0; n->text[i]; i++) {
                        const char *set = strchr("xyzw", n->text[i]) ? "xyzw" : strchr("rgba", n->text[i]) ? "rgba" : "stpq";
                        indent(b, depth);
                        putf(b, "%s.%c = part_%d.%c;\n", at.s, "xyzw"[strchr(set, n->text[i]) - set], k, "xyzw"[i]);
                    }
                    free(at.s);
                }
                free(whole.s);
                free(base.s);
            } else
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
            /* V0.92: WGSL keeps what a function of the GPU gives back: _ = it */
            if (glsl_wgsl && !failed && !(c->kind == AST_CALL && c->text && find_fun(c->text))) put(b, "_ = ");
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

static void share_calculation(Buf *b, const AstNode *n, int depth) {
    if ((n->kind != AST_LET && n->kind != AST_RETURN && n->kind != AST_ASSIGN) ||
        !n->child_count || !pure_math(n->children[0])) return;
    Candidates seen = { 0 };
    const AstNode *v = repeated_call(n->children[0], &seen);
    if (!v) return;
    Expr e = expression(v);
    if (!failed && is_floats(e.t) && !e.t.half) {
        do {
            snprintf(shared_name, sizeof(shared_name), "clair_calc_%d", ++counter);
        } while (names_it(in_fun->fn, shared_name));
        indent(b, depth);
        putf(b, "%s %s = ", type_glsl(e.t), shared_name);
        put(b, e.s);
        put(b, ";\n");
        shared_call = v;
        shared_type = e.t;
        optimizations.shared++;
    }
    free(e.s);
}

/* V0.97: explicit-LOD reads have no implicit derivatives. Never move a
   user call, a texture() or a derivative across divergent control flow. */
static int independent_read(const AstNode *v) {
    if (pure_math(v)) return 1;
    if (!is_call(v, "texelFetch") && !is_call(v, "textureLod")) return 0;
    if (find_fun(v->text)) return 0;
    for (size_t i = 0; i < v->child_count; i++)
        if (!pure_math(v->children[i])) return 0;
    return 1;
}

static int mentioned(const AstNode *n, const char *name) {
    if (n->text && !strcmp(n->text, name)) return 1;
    for (size_t i = 0; i < n->child_count; i++)
        if (n->children[i] && mentioned(n->children[i], name)) return 1;
    return 0;
}

/* Return the index of a guard we can sink this definition past, or i
   to leave it alone. Only cross independent, straight-line definitions. */
static size_t after_guard(const AstNode *body, size_t i) {
    const char *name = body->children[i]->text;
    for (size_t j = i + 1; j < body->child_count && j - i <= 8; j++) {
        const AstNode *n = body->children[j];
        if (mentioned(n, name)) break;
        if (n->kind == AST_LET && !mentioned(body->children[i]->children[0], n->text) &&
            independent_read(n->children[0])) continue;
        if (n->kind != AST_IF || n->child_count != 2 || !pure_math(n->children[0])) break;
        const AstNode *arm = n->children[1];
        if (!arm->child_count) break;
        const AstNode *last = arm->children[arm->child_count - 1];
        if (last->kind == AST_RETURN || last->kind == AST_BREAK || last->kind == AST_CONTINUE ||
            (last->kind == AST_EXPR_STMT && is_call(last->children[0], "discard"))) return j;
        break;
    }
    return i;
}

static void block(Buf *b, const AstNode *n, int depth) {
    size_t scope = var_count;
    Buf pending = { 0 };
    size_t flush = 0;
    for (size_t i = 0; i < n->child_count && !failed; i++) {
        const AstNode *s = n->children[i];
        Buf *dest = b;
        int unused = 0;
        if (glsl_opt && s->kind == AST_LET && independent_read(s->children[0])) {
            unused = 1;
            for (size_t j = i + 1; j < n->child_count; j++) {
                if (mentioned(n->children[j], s->text)) { unused = 0; break; }
            }
            if (!unused) {
                size_t guard = after_guard(n, i);
                if (guard != i) {
                    dest = &pending;
                    flush = guard;
                    optimizations.deferred++;
                }
            }
        }
        /* Still check the initializer, name and type of unused declarations. */
        size_t start = dest->n;
        if (glsl_opt && !unused) share_calculation(dest, s, depth);
        statement(dest, s, depth, shader_kind && depth == 1 && i + 1 == n->child_count);
        shared_call = NULL;
        if (unused && !failed) {
            dest->n = start;
            dest->s[start] = 0;
            optimizations.unused++;
        }
        if (pending.n && i == flush) {
            put_n(b, pending.s, pending.n);
            pending.n = 0;
        }
    }
    free(pending.s);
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
        char *values = table_values_glsl(fn);
        if (n > 4096) oops("the table '%s' has %ld values: give more than 4096 in a texture", fn->text, n);
        if (glsl_wgsl) {                                           /* V0.92: const POIDS_ = array<f32, 3>(...) */
            putf(&b, "const %s_ = array<%s, %ld>(", name, type_wgsl(f->result), n);
            for (const char *c = values ? values : ""; *c; c++) {
                put_n(&b, c, 1);
                if (strncmp(c, "vec", 3) == 0 && c[3] >= '2' && c[3] <= '4' && c[4] == '(' && (c == values || !isalnum((unsigned char)c[-1]))) {
                    put_n(&b, c + 1, 3);
                    put(&b, "f");
                    c += 3;
                }
            }
            put(&b, ");\n");
        } else {
        const char *type = type_decl(f->result);
        putf(&b, "const %s %s_[%ld] = %s[%ld](", type, name, n, type_glsl(f->result), n);
        put(&b, values ? values : "");
        put(&b, ");\n");
        }
        free(values);
    }
    if (glsl_wgsl) putf(&b, "fn %s(", name);
    else
    putf(&b, "%s %s(", type_decl(f->result), name);
    size_t params = fn->child_count - 1;
    Buf copies = { 0 };
    for (size_t i = 0; i < params && !failed; i++) {
        const AstNode *p = fn->children[i];
        Way way;
        Type t;
        if (!p->type_name || !read_param(p->type_name, &way, &t)) { oops("'%s' is not a type of a shader", p->type_name ? p->type_name : ""); break; }
        if (p->child_count) { oops("default values of parameters do not exist in a shader"); break; }
        if (way == WAY_UNIFORM) { oops("uniform[...] is for @vertex and @fragment: here, %s: %s is enough", p->text, type_text(t)); break; }
        if (way == WAY_BUFFER) { oops("'%s': a buffer[...] is read and written by its @compute function: give %s() its values", p->text, fn->text); break; }
        Var *v = add_var(p->text, t, t.base == T_SAMPLER ? WAY_UNIFORM : way, 1);
        if (!v) break;
        if (t.count) v->way = WAY_UNIFORM;                         /* an array is read, never copied back */
        if (i < 32 && given[i][0]) { strcpy(v->glsl, given[i]); v->global = 1; continue; }     /* the uniform itself */
        if (written++) put(&b, ", ");
        if (glsl_wgsl) {                                           /* V0.92: p: vec3f, w: ptr<function, vec3f> */
            char array[64];
            if (t.base == T_SAMPLER) {
                putf(&b, "%s: %s", v->glsl, type_wgsl(t));
                if (t.n != S_I2D && t.n != S_U2D) putf(&b, ", %s_sampler: %s", v->glsl, t.n == S_SHADOW ? "sampler_comparison" : "sampler");
            } else if (t.count) {
                array_wgsl(t, array, sizeof(array));
                putf(&b, "%s: %s", v->glsl, array);
            } else if (way == WAY_OUT) {
                putf(&b, "%s: ptr<function, %s>", v->glsl, type_wgsl(t));
                char deref[104];
                snprintf(deref, sizeof(deref), "(*%.100s)", v->glsl);
                strcpy(v->glsl, deref);
            } else {
                putf(&b, "%s: %s", v->glsl, type_wgsl(t));
                if (assigned(fn->children[params], p->text)) {     /* a parameter of WGSL does not change: a copy does */
                    putf(&copies, "    var %s_ici = %s;\n", v->glsl, v->glsl);
                    strncat(v->glsl, "_ici", sizeof(v->glsl) - strlen(v->glsl) - 1);
                }
            }
            continue;
        }
        putf(&b, "%s%s %s", way == WAY_OUT ? "out " : "", type_decl(t), v->glsl);
        if (t.count) putf(&b, "[%d]", t.count);
    }
    if (glsl_wgsl && f->result.base != T_VOID) putf(&b, ") -> %s {\n", type_wgsl(f->result));
    else
    put(&b, ") {\n");
    if (copies.s) put(&b, copies.s);
    free(copies.s);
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
        if (strcmp(d->text, "compute") == 0) return 'c';           /* V0.92 */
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
            if (!names_it(fn, result_name) && !find_fun(result_name)) break;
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

/* ---------- V0.92: a shader in WGSL ---------- */

static Buf *places;                       /* what the page needs to know, for the .js: groups, bindings, offsets */

/* the place of a uniform in its buffer: WGSL puts each value at a multiple of its alignment */
static void uniform_size(Type t, int *align, int *size) {
    int mat = t.n == 2 ? 16 : t.n == 3 ? 48 : 64;
    if (t.count > 0) { *align = 16; *size = (t.base == T_MAT ? mat : 16) * t.count; return; }
    if (t.base == T_MAT) { *align = t.n == 2 ? 8 : 16; *size = mat; return; }
    *align = t.n == 1 ? 4 : t.n == 2 ? 8 : 16;
    *size = 4 * t.n;
}

/* is this word in the text, alone (not part of a longer name)? */
static int uses_word(const char *text, const char *word) {
    size_t n = strlen(word);
    for (const char *p = text ? strstr(text, word) : NULL; p; p = strstr(p + 1, word)) {
        int before = p > text && (isalnum((unsigned char)p[-1]) || p[-1] == '_');
        int after = isalnum((unsigned char)p[n]) || p[n] == '_';
        if (!before && !after) return 1;
    }
    return 0;
}

static char *write_shader_wgsl(Fun *f, int kind) {
    static const struct { const char *name, *type, *builtin, *param, *value; int kind; } BUILT[] = {
        { "gl_FragCoord", "vec4f", "position", "clair_position: vec4f", "clair_position", 'f' },
        { "gl_FrontFacing", "bool", "front_facing", "clair_front_facing: bool", "clair_front_facing", 'f' },
        { "gl_VertexID", "i32", "vertex_index", "clair_vertex_index: u32", "i32(clair_vertex_index)", 'v' },
        { "gl_InstanceID", "i32", "instance_index", "clair_instance_index: u32", "i32(clair_instance_index)", 'v' },
        { "gl_GlobalInvocationID", "vec3u", "global_invocation_id", "clair_global_id: vec3u", "clair_global_id", 'c' },
        { "gl_LocalInvocationID", "vec3u", "local_invocation_id", "clair_local_id: vec3u", "clair_local_id", 'c' },
        { "gl_WorkGroupID", "vec3u", "workgroup_id", "clair_group_id: vec3u", "clair_group_id", 'c' },
        { "gl_NumWorkGroups", "vec3u", "num_workgroups", "clair_groups: vec3u", "clair_groups", 'c' },
        { "gl_LocalInvocationIndex", "u32", "local_invocation_index", "clair_local_index: u32", "clair_local_index", 'c' },
    };
    const AstNode *fn = f->fn;
    size_t params = fn->child_count - 1;
    const AstNode *code = fn->children[params];
    Buf head = { 0 }, funcs = { 0 }, body = { 0 }, copies = { 0 }, help = { 0 }, fields = { 0 }, binds = { 0 }, outs = { 0 };
    Buf ins = { 0 }, js_in = { 0 }, js_out = { 0 }, js_uni = { 0 }, js_tex = { 0 }, js_buf = { 0 };
    /* the textures, samplers and buffers: declared once the shader is written, when it uses them (layout: "auto"
       of WebGPU leaves out the others, and the page could not give them) */
    struct { char decl[320], word[112], js[200]; int texture; } res[96];
    int nres = 0;
    for (size_t i = 0; i < fun_count; i++) funs[i].state = 0;
    copy_count = 0;
    memset(alias, 0, sizeof(alias));
    functions = &funcs;
    helpers = &help;
    helper_count = 0;
    var_count = 0;
    uses_fmod = counter = 0;
    in_fun = f;
    shader_kind = root_kind = kind;
    now_line = fn->line;
    now_file = fn->file;
    int group = kind == 'f' ? 1 : 0, gives = f->result.base != T_VOID, many = 0, has_uni = 0;
    for (size_t i = 0; i < params; i++) {
        Way way;
        Type t;
        const AstNode *p = fn->children[i];
        if (!p->type_name || !read_param(p->type_name, &way, &t)) { oops("'%s' is not a type of a shader", p->type_name ? p->type_name : ""); break; }
        many += way == WAY_OUT;
        has_uni |= way == WAY_UNIFORM && t.base != T_SAMPLER;
    }
    if (kind == 'v') {
        if (!failed && !same(f->result, ty(T_FLOAT, 4))) oops("a @vertex function gives back a vec4, the place of the point: -> vec4");
        has_output_struct = many || assigned(code, "gl_Position");
        snprintf(result_name, sizeof(result_name), "sortie.position");
    } else if (kind == 'f') {
        if (!failed && !gives && !many) oops("a @fragment function gives back its color: -> vec4");
        if (!failed && gives && !is_number(f->result)) oops("a @fragment function gives back vec4, vec3, vec2 or float, not %s", type_text(f->result));
        has_output_struct = many || assigned(code, "gl_FragDepth");
        snprintf(result_name, sizeof(result_name), "couleur");
        while (gives) {                                              /* a name the function does not use */
            size_t i = 0;
            while (i < params && strcmp(fn->children[i]->text, result_name) != 0) i++;
            if (i == params && !find_fun(result_name)) break;
            strcat(result_name, "_");
            if (strlen(result_name) > 90) break;
        }
    } else {
        if (!failed && gives) oops("a @compute function gives back nothing: it writes its results in a buffer[...]");
        has_output_struct = 0;
    }
    int binding = has_uni, place = 0, vin = 0, offset = 0, align_all = 4;
    if (kind == 'v' && has_output_struct) put(&outs, "    @builtin(position) position: vec4f,\n");
    if (kind == 'f' && gives) {
        putf(&js_out, "%s%s: [0, \"%s\"]", js_out.s ? ", " : "", result_name, type_text(f->result));
        if (has_output_struct) putf(&outs, "    @location(0) %s: %s,\n", result_name, type_wgsl(f->result));
        char field[104];
        snprintf(field, sizeof(field), "sortie.%s", result_name);
        snprintf(result_name, sizeof(result_name), "%s", field);
        place = 1;
    }
    if (kind == 'f' && assigned(code, "gl_FragDepth")) put(&outs, "    @builtin(frag_depth) profondeur: f32,\n");
    for (size_t i = 0; i < params && !failed; i++) {
        const AstNode *p = fn->children[i];
        Way way;
        Type t;
        read_param(p->type_name, &way, &t);
        if (p->child_count) { oops("default values of parameters do not exist in a shader"); break; }
        if (t.base == T_SAMPLER && way == WAY_OUT) { oops("a sampler is read, not written"); break; }
        if (t.base == T_SAMPLER && way == WAY_BUFFER) { oops("'%s': a buffer holds numbers, not textures", p->text); break; }
        if (t.half) { oops("'%s': demi is for the variables and the functions of a shader, what comes from outside is %s", p->text, type_text(t)); break; }
        if (t.base == T_SAMPLER) way = WAY_UNIFORM;
        if (way == WAY_BUFFER && kind != 'c') { oops("'%s': buffer[...] is for a @compute function (WebGPU)", p->text); break; }
        if (way == WAY_BUFFER && t.base == T_BOOL) { oops("'%s': a buffer holds numbers, not bool: use u32", p->text); break; }
        if (kind == 'c' && way == WAY_IN) {
            oops("'%s': a @compute function gets its values from buffer[...] and uniform[...], and its place from gl_GlobalInvocationID", p->text);
            break;
        }
        if (kind == 'c' && way == WAY_OUT) { oops("'%s': a @compute function writes its results in a buffer[...], not out[...]", p->text); break; }
        if (t.base == T_BOOL && way != WAY_UNIFORM) { oops("'%s': a bool does not go from a shader to the other, use float", p->text); break; }
        if (t.count > 0 && way != WAY_UNIFORM) { oops("'%s': an array comes from the page: uniform[%s]", p->text, type_text(t)); break; }
        Var *v = add_var(p->text, t, way, 1);
        if (!v) break;
        v->global = way == WAY_UNIFORM;                              /* V0.90: a function reads it where it is */
        char own[104], type[64];
        snprintf(own, sizeof(own), "%s", v->glsl);
        if (way == WAY_IN) {
            int loc = kind == 'v' ? vin++ : varying_place(p->text);
            int flat = kind == 'f' && is_whole(t);
            putf(&ins, "%s@location(%d) %s%s: %s", ins.s ? ", " : "", loc, flat ? "@interpolate(flat) " : "", own, type_wgsl(t));
            putf(&js_in, "%s%s: [%d, \"%s\"]", js_in.s ? ", " : "", p->text, loc, type_text(t));
            if (assigned(code, p->text)) {                       /* a value that arrives cannot be changed: a copy can */
                putf(&copies, "    var %s_ici = %s;\n", own, own);
                strncat(v->glsl, "_ici", sizeof(v->glsl) - strlen(v->glsl) - 1);
            }
        } else if (way == WAY_UNIFORM && t.base == T_SAMPLER) {
            if (nres + 2 > 96) { oops("too many textures and buffers in a shader"); break; }
            snprintf(res[nres].decl, sizeof(res[0].decl), "@group(%d) @binding(%d) var %s: %s;\n", group, binding, own, type_wgsl(t));
            snprintf(res[nres].word, sizeof(res[0].word), "%s", own);
            snprintf(res[nres].js, sizeof(res[0].js), "%s: [%d", p->text, binding);
            res[nres++].texture = 1;
            binding++;
            if (t.n != S_I2D && t.n != S_U2D) {
                snprintf(res[nres].decl, sizeof(res[0].decl), "@group(%d) @binding(%d) var %s_sampler: %s;\n", group, binding, own,
                         t.n == S_SHADOW ? "sampler_comparison" : "sampler");
                snprintf(res[nres].word, sizeof(res[0].word), "%s_sampler", own);
                snprintf(res[nres].js, sizeof(res[0].js), ", %d", binding);
                res[nres++].texture = 2;
                binding++;
            }
        } else if (way == WAY_UNIFORM) {
            int al, size;
            uniform_size(t, &al, &size);
            offset = (offset + al - 1) / al * al;
            if (al > align_all) align_all = al;
            if (t.count) array_wgsl(t, type, sizeof(type));
            else snprintf(type, sizeof(type), "%s", type_wgsl(t.base == T_BOOL ? ty(T_UINT, t.n) : t));
            putf(&fields, "    %s%s: %s,\n", t.count ? "@align(16) " : "", own, type);
            if (t.count) putf(&js_uni, "%s%s: [%d, \"%s\", %d]", js_uni.s ? ", " : "", p->text, offset, type_text(ty(t.base, t.n)), t.count);
            else putf(&js_uni, "%s%s: [%d, \"%s\"]", js_uni.s ? ", " : "", p->text, offset, type_text(t));
            offset += size;
            if (t.base == T_BOOL && !t.count) {
                if (t.n == 1) snprintf(v->glsl, sizeof(v->glsl), "(uni.%.90s != 0u)", own);
                else snprintf(v->glsl, sizeof(v->glsl), "(uni.%.80s != vec%du(0u))", own, t.n);
            } else snprintf(v->glsl, sizeof(v->glsl), "uni.%.98s", own);
        } else if (way == WAY_OUT) {
            int loc = kind == 'v' ? varying_place(p->text) : place++;
            int flat = kind == 'v' && is_whole(t);
            putf(&outs, "    @location(%d) %s%s: %s,\n", loc, flat ? "@interpolate(flat) " : "", own, type_wgsl(t));
            putf(&js_out, "%s%s: [%d, \"%s\"]", js_out.s ? ", " : "", p->text, loc, type_text(t));
            snprintf(v->glsl, sizeof(v->glsl), "sortie.%.96s", own);
        } else {                                                     /* buffer[...] */
            const char *access = assigned(code, p->text) ? "read_write" : "read";
            array_wgsl(t, type, sizeof(type));
            if (nres + 1 > 96) { oops("too many textures and buffers in a shader"); break; }
            snprintf(res[nres].decl, sizeof(res[0].decl), "@group(%d) @binding(%d) var<storage, %s> %s: %s;\n", group, binding, access, own, type);
            snprintf(res[nres].word, sizeof(res[0].word), "%s", own);
            snprintf(res[nres].js, sizeof(res[0].js), "%s: [%d, \"%s\", \"%s\"]", p->text, binding, type_text(ty(t.base, t.n)), access);
            res[nres++].texture = 0;
            binding++;
        }
    }
    if (kind == 'v' && vin > 16) oops("a @vertex function takes 16 values at most from the page, not %d", vin);
    if (!failed) block(&body, code, 1);
    if (!failed && gives && !returns(code)) { now_line = fn->line; oops("'%s' must end with return", fn->text); }
    if (!failed && has_output_struct && !returns(code)) put(&body, "    return sortie;\n");
    if (kind == 'v')
        helper("clair_webgpu", "// WebGPU draws as WebGL 2 does: the page turns the image over, and z goes from 0 to w\n"
               "fn clair_webgpu(p: vec4f) -> vec4f {\n    return vec4f(p.x, -p.y, (p.z + p.w) * 0.5, p.w);\n}\n\n");

    /* the module: what the page gives, what goes out, the values of the GPU, the functions, the shader */
    Buf entry = { 0 }, privates = { 0 }, start = { 0 };
    for (size_t i = 0; i < sizeof(BUILT) / sizeof(BUILT[0]); i++) {
        if (BUILT[i].kind != kind || (!uses_word(funcs.s, BUILT[i].name) && !uses_word(body.s, BUILT[i].name))) continue;
        putf(&privates, "var<private> %s: %s;\n", BUILT[i].name, BUILT[i].type);
        putf(&ins, "%s@builtin(%s) %s", ins.s ? ", " : "", BUILT[i].builtin, BUILT[i].param);
        putf(&start, "    %s = %s;\n", BUILT[i].name, BUILT[i].value);
    }
    if (kind == 'f' && (uses_word(funcs.s, "gl_PointCoord") || uses_word(body.s, "gl_PointCoord")))
        put(&privates, "var<private> gl_PointCoord: vec2f = vec2f(0.5);          // WebGPU draws its points one pixel wide\n");
    if (kind == 'v' && (uses_word(funcs.s, "gl_PointSize") || uses_word(body.s, "gl_PointSize")))
        put(&privates, "var<private> gl_PointSize: f32;                          // WebGPU draws its points one pixel wide\n");
    if (kind == 'v' && !has_output_struct && (uses_word(funcs.s, "gl_Position") || uses_word(body.s, "gl_Position")))
        put(&privates, "var<private> gl_Position: vec4f;\n");
    if (kind == 'f') put(&head, "diagnostic(off, derivative_uniformity);\n\n");
    has_uni = has_uni && (uses_word(funcs.s, "uni") || uses_word(body.s, "uni"));
    for (int r = 0; r < nres; r++) {
        int used = uses_word(funcs.s, res[r].word) || uses_word(body.s, res[r].word);
        if (res[r].texture == 1) {                               /* the texture, then its sampler when it is used */
            int with = r + 1 < nres && res[r + 1].texture == 2 && (uses_word(funcs.s, res[r + 1].word) || uses_word(body.s, res[r + 1].word));
            if (used) { put(&binds, res[r].decl); putf(&js_tex, "%s%s%s]", js_tex.s ? ", " : "", res[r].js, with ? res[r + 1].js : ""); }
            if (used && with) put(&binds, res[r + 1].decl);
            if (r + 1 < nres && res[r + 1].texture == 2) r++;
        } else if (used) {
            put(&binds, res[r].decl);
            putf(&js_buf, "%s%s", js_buf.s ? ", " : "", res[r].js);
        }
    }
    if (has_uni) {
        put(&head, "struct Uniformes {\n");
        if (fields.s) put(&head, fields.s);
        putf(&head, "};\n\n@group(%d) @binding(0) var<uniform> uni: Uniformes;\n", group);
    }
    if (binds.s) put(&head, binds.s);
    if (has_uni || binds.s) put(&head, "\n");
    if (has_output_struct) { put(&head, "struct Sortie {\n"); if (outs.s) put(&head, outs.s); put(&head, "};\n\n"); }
    if (privates.s) { put(&head, privates.s); put(&head, "\n"); }
    if (help.s) put(&head, help.s);
    if (funcs.s) put(&head, funcs.s);
    char name[104];
    glsl_name(fn->text, name, sizeof(name));
    if (kind == 'c') {
        int size[3] = { 64, 1, 1 }, sizes = 1;
        for (size_t i = 0; fn->decorators && i < fn->decorators->child_count; i++) {
            const AstNode *d = fn->decorators->children[i];
            if (d->kind != AST_CALL || !d->text || strcmp(d->text, "compute") != 0 || !d->child_count) continue;
            sizes = (int)d->child_count;
            for (size_t k = 0; k < d->child_count && k < 3; k++) size[k] = atoi(d->children[k]->text);
        }
        now_line = fn->line;
        if (size[0] * size[1] * size[2] > 256 || !size[0] || !size[1] || !size[2])
            oops("@compute(%d, %d, %d): a group holds 1 to 256 runs on WebGPU", size[0], size[1], size[2]);
        putf(&entry, "@compute @workgroup_size(%d", size[0]);
        for (int k = 1; k < sizes; k++) putf(&entry, ", %d", size[k]);
        putf(&entry, ")\nfn %s(%s) {\n", name, ins.s ? ins.s : "");
        putf(&js_out, "%staille_groupe: [%d, %d, %d]", "", size[0], size[1], size[2]);
    } else {
        putf(&entry, "@%s\nfn %s(%s) -> ", kind == 'v' ? "vertex" : "fragment", name, ins.s ? ins.s : "");
        if (has_output_struct) put(&entry, "Sortie {\n");
        else if (kind == 'v') put(&entry, "@builtin(position) vec4f {\n");
        else putf(&entry, "@location(0) %s {\n", type_wgsl(f->result));
    }
    if (start.s) put(&entry, start.s);
    if (copies.s) put(&entry, copies.s);
    if (has_output_struct) put(&entry, "    var sortie: Sortie;\n");
    if (body.s) put(&entry, body.s);
    put(&entry, "}\n");
    put(&head, entry.s);

    /* for the page: the place of each value */
    if (places && !failed) {
        putf(places, "  %s: { groupe: %d", name, group);
        if (js_in.s) putf(places, ", entrees: { %s }", js_in.s);
        if (js_out.s && kind != 'c') putf(places, ", sorties: { %s }", js_out.s);
        if (kind == 'c') putf(places, ", %s", js_out.s);
        if (has_uni) putf(places, ", octets: %d, uniformes: { %s }", (offset + align_all - 1) / align_all * align_all, js_uni.s);
        if (js_tex.s) putf(places, ", textures: { %s }", js_tex.s);
        if (js_buf.s) putf(places, ", tampons: { %s }", js_buf.s);
        put(places, " },\n");
    }
    free(funcs.s); free(body.s); free(copies.s); free(help.s); free(fields.s); free(binds.s); free(outs.s); free(ins.s);
    free(js_in.s); free(js_out.s); free(js_uni.s); free(js_tex.s); free(js_buf.s); free(entry.s); free(privates.s); free(start.s);
    helpers = NULL;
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

/* V0.92: the values a @vertex gives (out[...]) or a @fragment receives, by their names */
static size_t varyings(const AstNode *fn, char names[][96], size_t max) {
    int kind = glsl_is_shader(fn);
    size_t count = 0;
    for (size_t i = 0; kind && i + 1 < fn->child_count && count < max; i++) {
        Way way;
        Type t;
        const AstNode *p = fn->children[i];
        if (!p->type_name || !read_param(p->type_name, &way, &t) || t.base == T_SAMPLER || t.count) continue;
        if ((kind == 'v' && way == WAY_OUT) || (kind == 'f' && way == WAY_IN)) snprintf(names[count++], 96, "%.95s", p->text);
    }
    return count;
}

/*
 * V0.92: in WebGPU, a value goes from the @vertex to the @fragment by its place (@location), not by its
 * name.  Each name gets one place for the whole file, the smallest that the names beside it do not have.
 */
static void place_varyings(void) {
    char mine[16][96], other[16][96];
    loc_count = 0;
    for (size_t i = 0; i < fun_count && !failed; i++) {
        size_t n = varyings(funs[i].fn, mine, 16);
        for (size_t k = 0; k < n && !failed; k++) {
            int known = 0, used[17] = { 0 };
            for (int j = 0; j < loc_count; j++) known |= strcmp(loc_names[j], mine[k]) == 0;
            if (known) continue;
            for (size_t s = 0; s < fun_count; s++) {
                size_t m = varyings(funs[s].fn, other, 16), here = 0;
                for (size_t x = 0; x < m; x++) here |= strcmp(other[x], mine[k]) == 0;
                for (size_t x = 0; here && x < m; x++)
                    for (int j = 0; j < loc_count; j++) if (strcmp(loc_names[j], other[x]) == 0) used[loc_places[j]] = 1;
            }
            int place = 0;
            while (place < 16 && used[place]) place++;
            if (place == 16 || loc_count == 64) {
                now_line = funs[i].fn->line;
                oops("too many values between @vertex and @fragment: WebGPU takes 16 places");
                return;
            }
            snprintf(loc_names[loc_count], sizeof(loc_names[0]), "%.95s", mine[k]);
            loc_places[loc_count++] = place;
        }
    }
}

/* V0.92: the bytes of the uniforms, made by the page: shaders.remplis("ciel", { soleil: [0, 1, 0] }) */
static const char *const FILL_JS =
    "  value: function (nom, valeurs) {\n"
    "    const p = this.places[nom];\n"
    "    if (!p) throw new Error(\"remplis : pas de shader \" + nom);\n"
    "    const octets = new ArrayBuffer(p.octets || 16), f = new Float32Array(octets), i = new Int32Array(octets), u = new Uint32Array(octets);\n"
    "    for (const k in valeurs) {\n"
    "      const d = p.uniformes && p.uniformes[k];\n"
    "      if (!d) throw new Error(nom + \" : pas d'uniform \" + k);\n"
    "      const [place, type, nombre] = d, v = valeurs[k], liste = typeof v === \"object\" ? v : [v];\n"
    "      const vue = type[0] === \"i\" ? i : type[0] === \"u\" || type[0] === \"b\" ? u : f;\n"
    "      const n = type === \"u32\" || !/\\d$/.test(type) ? 1 : +type[type.length - 1];\n"
    "      const matrice = type.startsWith(\"mat\"), colonne = n === 2 ? 2 : 4, pas = matrice ? n * colonne : 4;\n"
    "      let j = 0;\n"
    "      for (let e = 0; e < (nombre || 1); e++)\n"
    "        for (let c = 0; c < (matrice ? n : 1); c++)\n"
    "          for (let r = 0; r < n; r++) vue[place / 4 + e * pas + c * colonne + r] = +liste[j++];\n"
    "    }\n"
    "    return octets;\n"
    "  }\n";

/* Count tokens in the emitted source, including the helpers actually reachable
   from this entry point. These are review thresholds, not hardware limits. */
static void report_shader(const char *name, const char *source) {
    size_t branches = 0, loops = 0, textures = 0;
    const char *s = source;
    while (*s) {
        if (*s == '?') branches++;
        if (!isalpha((unsigned char)*s) && *s != '_') { s++; continue; }
        const char *word = s;
        while (isalnum((unsigned char)*s) || *s == '_') s++;
        size_t len = (size_t)(s - word);
#define TOKEN(x) (len == sizeof(x) - 1 && !memcmp(word, x, len))
        if (TOKEN("if")) branches++;
        if (TOKEN("for") || TOKEN("while")) loops++;
        if (*s == '(' && (TOKEN("texture") || TOKEN("textureLod") || TOKEN("textureGrad") || TOKEN("texelFetch"))) textures++;
#undef TOKEN
    }
    size_t bytes = (size_t)(s - source);
    int heavy = bytes >= 16384 || branches >= 32 || loops >= 8 || textures >= 16;
    fprintf(stderr, "GLSL %s%s bytes=%zu branches=%zu loops=%zu textures=%zu shared=%zu selects=%zu mediump_auto=%zu deferred=%zu unused=%zu\n",
            heavy ? "warning " : "", name, bytes, branches, loops, textures,
            optimizations.shared, optimizations.selects, optimizations.medium,
            optimizations.deferred, optimizations.unused);
}

/* No synchronous status query during parallel compilation. The cache owns
   the shaders, not the programs. A restored context invalidates old handles. */
static const char GLSL_CACHE[] =
    "  const contexts = new WeakMap();\n"
    "  function compileGL(gl, stage, source) {\n"
    "    let stages = contexts.get(gl);\n"
    "    if (!stages) {\n"
    "      contexts.set(gl, stages = new Map());\n"
    "      stages.lost = () => contexts.delete(gl);\n"
    "      gl.canvas.addEventListener('webglcontextlost', stages.lost, { once: true });\n"
    "    }\n"
    "    let shaders = stages.get(stage);\n"
    "    if (!shaders) stages.set(stage, shaders = new Map());\n"
    "    const old = shaders.get(source);\n"
    "    if (old) return old;\n"
    "    const shader = gl.createShader(stage);\n"
    "    if (!shader) throw new Error('WebGL: createShader failed');\n"
    "    gl.shaderSource(shader, source);\n"
    "    gl.compileShader(shader);\n"
    "    shaders.set(source, shader);\n"
    "    return shader;\n"
    "  }\n"
    "  compileGL.clear = gl => {\n"
    "    const stages = contexts.get(gl);\n"
    "    if (!stages) return;\n"
    "    gl.canvas.removeEventListener('webglcontextlost', stages.lost);\n"
    "    for (const shaders of stages.values())\n"
    "      for (const shader of shaders.values()) gl.deleteShader(shader);\n"
    "    contexts.delete(gl);\n"
    "  };\n"
    "  return compileGL;\n"
    "})() });\n";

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
        if (n->decorators && !glsl_is_shader(n)) {
            oops(glsl_wgsl ? "only @vertex, @fragment and @compute go before the functions of a shader"
                           : "only @vertex and @fragment go before the functions of a shader");
            break;
        }
        if (!glsl_wgsl && glsl_is_shader(n) == 'c') {           /* V0.92 */
            oops("'%s' is a @compute: WebGL 2 has none, it runs with WebGPU: clair %s --wgsl -o shaders.js", n->text, input);
            break;
        }
        Type t;
        if (!function_type(n, &t)) break;
        funs[fun_count].fn = n;
        funs[fun_count++].result = t;
        shaders += glsl_is_shader(n) != 0;
    }
    if (!failed && !shaders) {
        now_line = 0;
        if (glsl_wgsl) oops("no shader in %s: write @fragment, @vertex or @compute before a def", input);
        else
        oops("no shader in %s: write @fragment or @vertex before a def", input);
    }
    if (!failed && glsl_wgsl) place_varyings();

    int js = output && ends(output, ".js");
    int one = output && (ends(output, ".glsl") || ends(output, ".frag") || ends(output, ".vert"));
    if (glsl_wgsl && one) { now_line = 0; oops("%s is a file of GLSL: a shader in WGSL goes in a .wgsl file, or a .js", output); }
    if (glsl_wgsl) one = output && ends(output, ".wgsl");
    Buf all = { 0 }, where = { 0 }, aliases = { 0 };
    size_t duplicates = 0;
    places = glsl_wgsl && js ? &where : NULL;
    if (!failed && one && shaders > 1) { now_line = 0; oops("%s holds one shader, and %s has %zu: give a name in .js, or a folder", output, input, shaders); }
    char object[256] = "";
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
            size_t used = strlen(object);
            if (used + 1 < sizeof(object)) { object[used] = x[0]; object[used + 1] = '\0'; }
        }
        if (glsl_opt && strlen(name) - 3 >= sizeof(object)) oops("JavaScript file name too long for --glsl-opt");
        put(&all, " = {\n");
    }
    for (size_t i = 0; i < fun_count && !failed; i++) {
        int kind = glsl_is_shader(funs[i].fn);
        if (!kind) continue;
        if (glsl_wgsl && js && (strcmp(funs[i].fn->text, "places") == 0 || strcmp(funs[i].fn->text, "remplis") == 0)) {
            now_line = funs[i].fn->line;
            oops("'%s' is a name the .js keeps for itself (%s.places, %s.remplis): give the shader another one", funs[i].fn->text, object, object);
            break;
        }
        memset(&optimizations, 0, sizeof(optimizations));
        char *text = glsl_wgsl ? write_shader_wgsl(&funs[i], kind) : write_shader(&funs[i], kind);
        if (!failed && glsl_report) report_shader(funs[i].fn->text, text);
        if (!failed && js) {
            char name[104];
            glsl_name(funs[i].fn->text, name, sizeof(name));
            if (glsl_opt && !strcmp(name, "compileGL")) {
                now_line = funs[i].fn->line;
                oops("compileGL is reserved by --glsl-opt in JavaScript");
                free(text);
                break;
            }
            size_t j = 0;
            if (glsl_opt) {
                for (; j < i; j++)
                    if (funs[j].source && !strcmp(funs[j].source, text)) break;
            }
            if (glsl_opt && j < i) {
                char first[104];
                glsl_name(funs[j].fn->text, first, sizeof(first));
                putf(&all, "  %s: null,\n", name);
                putf(&aliases, "%s.%s = %s.%s;\n", object, name, object, first);
                duplicates++;
            } else {
                putf(&all, "  %s: `", name);
                put(&all, text);
                put(&all, "`,\n");
                if (glsl_opt) { funs[i].source = text; text = NULL; }
            }
        } else if (!failed && one) put(&all, text);
        else if (!failed && output) {
            char path[1024];
            if (mkdir(output, 0777) != 0 && errno != EEXIST) { fprintf(stderr, "clair: cannot make the folder %s\n", output); failed = 1; }
            else if ((size_t)snprintf(path, sizeof(path), "%s/%s.%s", output, funs[i].fn->text,
                                      glsl_wgsl ? "wgsl" : kind == 'v' ? "vert" : "frag") >= sizeof(path) ||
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
    if (js && glsl_opt && !failed) {
        if (aliases.s) put(&all, aliases.s);
        putf(&all, "Object.defineProperty(%s, \"compileGL\", { value: (() => {\n", object);
        put(&all, GLSL_CACHE);
        if (glsl_report) fprintf(stderr, "GLSL shaders=%zu unique=%zu\n", shaders, shaders - duplicates);
    }
    free(aliases.s);
    for (size_t i = 0; i < fun_count; i++) free(funs[i].source);
    if (js && glsl_wgsl && where.s) {                   /* V0.92: for WebGPU, where each value goes */
        putf(&all, "\n/*\n * WebGPU: for each shader, its @group ; the @location of what comes in (entrees) and goes out (sorties) ;\n"
                   " * its uniforms in one buffer at @binding(0): [byte, type, number of elements] ; its textures: [binding of\n"
                   " * the texture, of its sampler] ; its buffers: [binding, type, access].  %s.remplis(\"shader\", { name: value })\n"
                   " * gives the bytes of the uniforms for device.queue.writeBuffer(), the values written as for gl.uniform*v.\n"
                   " * The page turns the canvas over (transform: scaleY(-1)) and draws with frontFace: \"cw\", as WebGL 2 does.\n */\n",
             object);
        putf(&all, "Object.defineProperty(%s, \"places\", { value: {\n", object);
        put(&all, where.s);
        put(&all, "} });\n");
        putf(&all, "Object.defineProperty(%s, \"remplis\", {\n", object);
        put(&all, FILL_JS);
        put(&all, "});\n");
    }
    places = NULL;
    free(where.s);
    if (!failed && (js || one) && !save(output, all.s ? all.s : "")) failed = 1;
    free(all.s);
    free(funs);
    funs = NULL;
    return !failed;
}
