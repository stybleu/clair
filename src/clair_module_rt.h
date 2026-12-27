/* V0.88: what a module of the page has instead of the C library (clair --module): numbers, memory, messages. */
#ifndef CLAIR_MODULE_RT
#define CLAIR_MODULE_RT
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
typedef struct FILE { int bad; } FILE;
static FILE clair_mod_out, clair_mod_err;
#define stdout (&clair_mod_out)
#define stderr (&clair_mod_err)
#define EOF (-1)
#define EXIT_FAILURE 1
#define EXIT_SUCCESS 0
#define PRId64 "lld"
#define PRIi64 "lld"
#define PRIu64 "llu"
#define PRIx64 "llx"
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#define HUGE_VAL __builtin_huge_val()
#define M_PI 3.14159265358979323846
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)
/* what the page gives (written by clair in the .js) ; anything else missing is said by clair, not in the page */
#define PAGE(name) __attribute__((import_module("env"), import_name(name)))
PAGE("clair_page_write") void clair_page_write(const char *text, size_t len, int error);
PAGE("clair_page_stop") _Noreturn void clair_page_stop(int code);
PAGE("clair_page_number") int clair_page_number(double x, int precision, int kind, char *out);      /* %g %f %e, as C writes them */
PAGE("clair_page_read") double clair_page_read(const char *text, int *used);                         /* strtod */
PAGE("sin") double clair_page_sin(double);
#define sin clair_page_sin
PAGE("cos") double clair_page_cos(double);
#define cos clair_page_cos
PAGE("tan") double clair_page_tan(double);
#define tan clair_page_tan
PAGE("asin") double clair_page_asin(double);
#define asin clair_page_asin
PAGE("acos") double clair_page_acos(double);
#define acos clair_page_acos
PAGE("atan") double clair_page_atan(double);
#define atan clair_page_atan
PAGE("exp") double clair_page_exp(double);
#define exp clair_page_exp
PAGE("log") double clair_page_log(double);
#define log clair_page_log
PAGE("log2") double clair_page_log2(double);
#define log2 clair_page_log2
PAGE("log10") double clair_page_log10(double);
#define log10 clair_page_log10
PAGE("sinh") double clair_page_sinh(double);
#define sinh clair_page_sinh
PAGE("cosh") double clair_page_cosh(double);
#define cosh clair_page_cosh
PAGE("tanh") double clair_page_tanh(double);
#define tanh clair_page_tanh
PAGE("cbrt") double clair_page_cbrt(double);
#define cbrt clair_page_cbrt
PAGE("asinh") double clair_page_asinh(double);
#define asinh clair_page_asinh
PAGE("acosh") double clair_page_acosh(double);
#define acosh clair_page_acosh
PAGE("atanh") double clair_page_atanh(double);
#define atanh clair_page_atanh
PAGE("expm1") double clair_page_expm1(double);
#define expm1 clair_page_expm1
PAGE("log1p") double clair_page_log1p(double);
#define log1p clair_page_log1p
PAGE("atan2") double clair_page_atan2(double, double);
#define atan2 clair_page_atan2
PAGE("pow") double clair_page_pow(double, double);
#define pow clair_page_pow
PAGE("fmod") double clair_page_fmod(double, double);
#define fmod clair_page_fmod
#define sqrt __builtin_sqrt
#define floor __builtin_floor
#define ceil __builtin_ceil
#define trunc __builtin_trunc
#define fabs __builtin_fabs
#define sqrtf __builtin_sqrtf
#define floorf __builtin_floorf
#define ceilf __builtin_ceilf
#define truncf __builtin_truncf
#define fabsf __builtin_fabsf
#define copysign __builtin_copysign
#define copysignf __builtin_copysignf
#define rint __builtin_rint
#define nearbyint __builtin_rint
static inline double round(double x) { double t = trunc(x); return fabs(x - t) >= 0.5 ? t + copysign(1.0, x) : t; }
static inline double hypot(double a, double b) { return sqrt(a * a + b * b); }
static inline double exp2(double x) { return pow(2.0, x); }
static inline double clair_mod_min(double a, double b) { return isnan(a) || b < a ? b : a; }
static inline double clair_mod_max(double a, double b) { return isnan(a) || b > a ? b : a; }
#define fmin clair_mod_min
#define fmax clair_mod_max
#define fminf(a, b) ((float)clair_mod_min(a, b))
#define fmaxf(a, b) ((float)clair_mod_max(a, b))
#define sinf(x) ((float)sin(x))
#define cosf(x) ((float)cos(x))
#define tanf(x) ((float)tan(x))
#define expf(x) ((float)exp(x))
#define logf(x) ((float)log(x))
#define tanhf(x) ((float)tanh(x))
#define atan2f(a, b) ((float)atan2(a, b))
#define powf(a, b) ((float)pow(a, b))
#define fmodf(a, b) ((float)fmod(a, b))
#define fma(a, b, c) ((a) * (b) + (c))
#define fmaf(a, b, c) ((a) * (b) + (c))
#define exit clair_mod_exit
#define abort() clair_mod_exit(134)
static _Noreturn void clair_mod_exit(int code) { clair_page_stop(code); }

/* a number of the page as an int: 2.9 is 2, nothing at all (undefined, NaN) is 0 */
static inline int64_t clair_mod_whole(double x) { return x > -9.2e18 && x < 9.2e18 ? (int64_t)x : x > 0 ? INT64_MAX : x < 0 ? INT64_MIN : 0; }

/* ---------- memory: blocks of sizes 16, 32, 64... reused by size, taken after the program's data ---------- */
extern unsigned char __heap_base;
static uintptr_t clair_mod_top;
static void *clair_mod_free[28];
static int clair_mod_class(size_t n) { int k = 0; while (((size_t)16 << k) < n) k++; return k; }
static void *malloc(size_t n) {
    if (n > ((size_t)1 << 30)) return NULL;
    int k = clair_mod_class(n + 16);                       /* 16 bytes before the block: its class */
    void **block = clair_mod_free[k];
    if (block) clair_mod_free[k] = block[1];
    else {
        size_t size = (size_t)16 << k;
        if (!clair_mod_top) clair_mod_top = ((uintptr_t)&__heap_base + 63) & ~(uintptr_t)63;
        uintptr_t end = clair_mod_top + size, have = (uintptr_t)__builtin_wasm_memory_size(0) << 16;
        if (end > have) {
            size_t pages = (end - have + 65535) >> 16, more = have >> 18;         /* a quarter more, so as not to ask often */
            if (__builtin_wasm_memory_grow(0, pages + more) == (size_t)-1 && __builtin_wasm_memory_grow(0, pages) == (size_t)-1) return NULL;
        }
        block = (void **)clair_mod_top;
        clair_mod_top = end;
    }
    *(size_t *)block = (size_t)k;
    return (char *)block + 16;
}
static void free(void *p) {
    if (!p) return;
    void **block = (void **)((char *)p - 16);
    size_t k = *(size_t *)block;
    if (k & 0x100) { free(block[1]); return; }             /* an aligned block: the real one is behind */
    block[1] = clair_mod_free[k];
    clair_mod_free[k] = block;
}
void *memcpy(void *to, const void *from, size_t n);
void *memmove(void *to, const void *from, size_t n);
void *memset(void *to, int c, size_t n);
static void *calloc(size_t n, size_t size) {
    if (size && n > (size_t)-1 / size) return NULL;
    void *p = malloc(n * size);
    if (p) __builtin_memset(p, 0, n * size);
    return p;
}
static void *realloc(void *p, size_t n) {
    if (!p) return malloc(n);
    size_t k = *(size_t *)((char *)p - 16), have = ((size_t)16 << k) - 16;
    if (n <= have) return p;
    void *q = malloc(n);
    if (!q) return NULL;
    __builtin_memcpy(q, p, have);
    free(p);
    return q;
}
static int posix_memalign(void **out, size_t align, size_t n) {
    if (align <= 16) { *out = malloc(n); return *out ? 0 : 12; }
    char *raw = malloc(n + align + 16);
    if (!raw) return 12;
    char *p = (char *)(((uintptr_t)raw + 16 + align - 1) & ~(uintptr_t)(align - 1));
    void **block = (void **)(p - 16);
    *(size_t *)block = 0x100;
    block[1] = raw;
    *out = p;
    return 0;
}

/* ---------- texts ---------- */
__attribute__((weak)) void *memcpy(void *to, const void *from, size_t n) { return __builtin_memcpy(to, from, n); }
__attribute__((weak)) void *memmove(void *to, const void *from, size_t n) { return __builtin_memmove(to, from, n); }
__attribute__((weak)) void *memset(void *to, int c, size_t n) { return __builtin_memset(to, c, n); }
/* recent clangs (20 and later) turn a loop that looks for a 0 into a call to strlen or wcslen, and comparisons into memcmp
   or bcmp, whoever wrote them: the four must exist, and must not be turned into themselves */
#define CLAIR_MOD_REAL __attribute__((weak, noinline, no_builtin))
CLAIR_MOD_REAL size_t strlen(const char *s) { const char *p = s; while (*p) p++; return (size_t)(p - s); }
CLAIR_MOD_REAL size_t wcslen(const __WCHAR_TYPE__ *s) { const __WCHAR_TYPE__ *p = s; while (*p) p++; return (size_t)(p - s); }
CLAIR_MOD_REAL int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < n; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}
CLAIR_MOD_REAL int bcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < n; i++) if (x[i] != y[i]) return 1;
    return 0;
}
static size_t clair_mod_strlen(const char *s) { const char *p = s; while (*p) p++; return (size_t)(p - s); }
#define strlen clair_mod_strlen
static int clair_mod_memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++) if (*x != *y) return *x < *y ? -1 : 1;
    return 0;
}
#define memcmp clair_mod_memcmp
static int clair_mod_strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) { if (*a != *b) return (unsigned char)*a < (unsigned char)*b ? -1 : 1; if (!*a) break; }
    return 0;
}
#define strncmp clair_mod_strncmp
#define strcmp(a, b) clair_mod_strncmp(a, b, (size_t)-1)
static void *clair_mod_memchr(const void *s, int c, size_t n) {
    const unsigned char *p = s;
    for (; n; n--, p++) if (*p == (unsigned char)c) return (void *)p;
    return NULL;
}
#define memchr clair_mod_memchr
static char *clair_mod_strchr(const char *s, int c) {
    for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return NULL; }
}
#define strchr clair_mod_strchr
static char *clair_mod_strstr(const char *s, const char *x) {
    size_t n = strlen(x);
    for (;; s++) { if (strncmp(s, x, n) == 0) return (char *)s; if (!*s) return NULL; }
}
#define strstr clair_mod_strstr
static char *clair_mod_strcpy(char *to, const char *from) { __builtin_memcpy(to, from, strlen(from) + 1); return to; }
#define strcpy clair_mod_strcpy
static double clair_mod_strtod(const char *s, char **end) {
    int used = 0;
    double x = clair_page_read(s, &used);
    if (end) *end = (char *)s + used;
    return x;
}
#define strtod clair_mod_strtod
#define strtof(s, end) ((float)clair_mod_strtod(s, end))
static int clair_mod_atoi(const char *s) {
    int n = 0, minus = *s == '-';
    if (*s == '-' || *s == '+') s++;
    while (*s >= '0' && *s <= '9') n = n * 10 + *s++ - '0';
    return minus ? -n : n;
}
#define atoi clair_mod_atoi
#define atexit(f) ((void)(f), 0)                           /* a page never ends its module: it is closed with it */

/* ---------- printf: what Clair programs write ---------- */
typedef struct { char *to; size_t cap, n; FILE *file; char part[256]; size_t filled; } ClairModOut;
static void clair_mod_flush(ClairModOut *o) { if (o->file && o->filled) clair_page_write(o->part, o->filled, o->file == stderr); o->filled = 0; }
static void clair_mod_put(ClairModOut *o, const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (o->file) { if (o->filled == sizeof(o->part)) clair_mod_flush(o); o->part[o->filled++] = s[i]; }
        else if (o->n + 1 < o->cap) o->to[o->n] = s[i];
        o->n++;
    }
}
static void clair_mod_format(ClairModOut *o, const char *f, va_list ap) {
    for (; *f; f++) {
        if (*f != '%') { clair_mod_put(o, f, 1); continue; }
        int left = 0, zero = 0, plus = 0, width = 0, prec = -1, wide = 0;
        for (f++;; f++) { if (*f == '-') left = 1; else if (*f == '0') zero = 1; else if (*f == '+') plus = 1; else if (*f != ' ' && *f != '#') break; }
        if (*f == '*') { width = va_arg(ap, int); f++; } else while (*f >= '0' && *f <= '9') width = width * 10 + *f++ - '0';
        if (*f == '.') {
            prec = 0;
            f++;
            if (*f == '*') { prec = va_arg(ap, int); f++; } else while (*f >= '0' && *f <= '9') prec = prec * 10 + *f++ - '0';
        }
        while (*f == 'l' || *f == 'z' || *f == 'h' || *f == 'j') { if (*f == 'l') wide++; else if (*f == 'j') wide = 2; f++; }
        char tmp[400], sign = 0;
        const char *s = tmp;
        size_t n = 0;
        if (*f == 'd' || *f == 'i' || *f == 'u' || *f == 'x') {
            int is_signed = *f == 'd' || *f == 'i';
            uint64_t v;
            if (is_signed) { int64_t x = wide >= 2 ? va_arg(ap, long long) : va_arg(ap, int); if (x < 0) sign = '-'; v = x < 0 ? 0 - (uint64_t)x : (uint64_t)x; }
            else v = wide >= 2 ? va_arg(ap, unsigned long long) : va_arg(ap, unsigned);
            unsigned base = *f == 'x' ? 16 : 10;
            char *p = tmp + sizeof(tmp);
            do { *--p = "0123456789abcdef"[v % base]; v /= base; } while (v);
            s = p;
            n = (size_t)(tmp + sizeof(tmp) - p);
            if (!sign && plus) sign = '+';
        } else if (*f == 's') {
            s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            while ((prec < 0 || n < (size_t)prec) && s[n]) n++;
            zero = 0;
        } else if (*f == 'c') { tmp[0] = (char)va_arg(ap, int); n = 1; zero = 0; }
        else if (*f == 'g' || *f == 'f' || *f == 'e') {
            double x = va_arg(ap, double);
            if (signbit(x) && !isnan(x)) { sign = '-'; x = -x; } else if (plus) sign = '+';
            n = (size_t)clair_page_number(x, prec < 0 ? 6 : prec, *f, tmp);
        } else { clair_mod_put(o, f, *f ? 1 : 0); if (!*f) return; continue; }
        size_t all = n + (sign != 0), pad = (size_t)width > all ? (size_t)width - all : 0;
        if (!left && !zero) for (; pad; pad--) clair_mod_put(o, " ", 1);
        if (sign) clair_mod_put(o, &sign, 1);
        if (!left) for (; pad; pad--) clair_mod_put(o, "0", 1);
        clair_mod_put(o, s, n);
        for (; pad; pad--) clair_mod_put(o, " ", 1);
    }
}
static int clair_mod_vsnprintf(char *to, size_t cap, const char *f, va_list ap) {
    ClairModOut o = { .to = to, .cap = cap };
    clair_mod_format(&o, f, ap);
    if (cap) to[o.n < cap ? o.n : cap - 1] = '\0';
    return (int)o.n;
}
#define vsnprintf clair_mod_vsnprintf
static int clair_mod_snprintf(char *to, size_t cap, const char *f, ...) { va_list ap; va_start(ap, f); int n = clair_mod_vsnprintf(to, cap, f, ap); va_end(ap); return n; }
#define snprintf clair_mod_snprintf
static int clair_mod_fprintf(FILE *file, const char *f, ...) {
    ClairModOut o = { .file = file };
    va_list ap;
    va_start(ap, f);
    clair_mod_format(&o, f, ap);
    va_end(ap);
    clair_mod_flush(&o);
    return (int)o.n;
}
#define fprintf clair_mod_fprintf
#define printf(...) clair_mod_fprintf(stdout, __VA_ARGS__)
static size_t clair_mod_fwrite(const void *s, size_t size, size_t n, FILE *file) { clair_page_write(s, size * n, file == stderr); return n; }
#define fwrite clair_mod_fwrite
static int clair_mod_fputs(const char *s, FILE *file) { clair_page_write(s, strlen(s), file == stderr); return 0; }
#define fputs clair_mod_fputs
static int clair_mod_fputc(int c, FILE *file) { char x = (char)c; clair_page_write(&x, 1, file == stderr); return c; }
#define fputc clair_mod_fputc
#define putc clair_mod_fputc
#define putchar(c) clair_mod_fputc(c, stdout)
#define puts(s) (clair_mod_fputs(s, stdout), clair_mod_fputc('\n', stdout))
#define fflush(f) 0
#define perror(s) clair_mod_fprintf(stderr, "%s\n", s)
#endif
