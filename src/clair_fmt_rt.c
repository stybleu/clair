/*
 * V0.81: f-strings and format(): the format mini-language of Python,
 *
 *     [[fill]align][sign]["z"]["#"]["0"][width][grouping]["." precision][type]
 *
 * f"{x:>10.2f}", f"{n:,}", f"{nom:^20}", f"{n:08b}", format(x, ".1%")... give what Python gives.
 *
 * The compiler includes the first part (CLAIR_FMT_PARSE_ONLY defined) to check a format written in
 * the program before it runs.  The program gets all of it: ClairFStr is the text being built, on the
 * stack while it is small, then put in the arena (like the other strings) by clair_fs_end.
 */
#ifdef CLAIR_FMT_PARSE_ONLY
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#endif

typedef struct {
    char fill[5];          /* the fill character, UTF-8 ("" when not written) */
    char align;            /* '<' '>' '^' '=' or 0 */
    char sign;             /* '+' '-' ' ' or 0 */
    char z, alt, zero;     /* "z", "#" and "0" written */
    char group;            /* ',' '_' or 0 */
    char type;             /* b c d e E f F g G n o s x X % or 0 */
    long width, precision; /* -1 when not written */
} ClairFmtSpec;

static int clair_fmt_char_len(unsigned char c) {
    return c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
}

static int clair_fmt_is_align(char c) { return c == '<' || c == '>' || c == '=' || c == '^'; }

/* reads spec; 0 and *why (the words of Python) when it is not one */
static int clair_fmt_parse(const char *s, ClairFmtSpec *f, const char **why) {
    memset(f, 0, sizeof(*f));
    f->width = f->precision = -1;
    size_t n = strlen(s), i = 0;
    size_t l = n ? (size_t)clair_fmt_char_len((unsigned char)s[0]) : 0;
    if (n && l < n && clair_fmt_is_align(s[l])) {
        memcpy(f->fill, s, l);
        f->fill[l] = '\0';
        f->align = s[l];
        i = l + 1;
    } else if (n && clair_fmt_is_align(s[0])) {
        f->align = s[0];
        i = 1;
    }
    if (s[i] == '+' || s[i] == '-' || s[i] == ' ') f->sign = s[i++];
    if (s[i] == 'z') { f->z = 1; i++; }
    if (s[i] == '#') { f->alt = 1; i++; }
    if (s[i] == '0' && !f->fill[0]) { f->zero = 1; i++; }
    if (s[i] >= '0' && s[i] <= '9') {
        f->width = 0;
        while (s[i] >= '0' && s[i] <= '9') {
            f->width = f->width * 10 + (s[i++] - '0');
            if (f->width > 100000000) { *why = "Too many decimal digits in format string"; return 0; }
        }
    }
    if (s[i] == ',' || s[i] == '_') {
        f->group = s[i++];
        if (s[i] == ',' || s[i] == '_') {
            *why = s[i] == f->group ? (f->group == ',' ? "Cannot specify ',' with ','." : "Cannot specify '_' with '_'.")
                                    : "Cannot specify both ',' and '_'.";
            return 0;
        }
    }
    if (s[i] == '.') {
        i++;
        if (s[i] < '0' || s[i] > '9') { *why = "Format specifier missing precision"; return 0; }
        f->precision = 0;
        while (s[i] >= '0' && s[i] <= '9') {
            f->precision = f->precision * 10 + (s[i++] - '0');
            if (f->precision > 100000000) { *why = "Too many decimal digits in format string"; return 0; }
        }
    }
    if (s[i]) {
        if (s[i + 1] || !strchr("bcdeEfFgGnosxX%", s[i])) { *why = "Invalid format specifier"; return 0; }
        f->type = s[i];
    }
    return 1;
}

/*
 * What a value of the kind k accepts: 's' text, 'i' integer (and bool), 'f' float, 'B' bigint,
 * 'F' bigfloat.  NULL when f fits, otherwise why (a static text).
 */
__attribute__((unused)) static const char *clair_fmt_check(const ClairFmtSpec *f, char k) {
    static char why[240];
    char t = f->type;
    if (k == 's') {
        if (t && t != 's') snprintf(why, sizeof(why), "Unknown format code '%c' for object of type 'str'", t);
        else if (f->sign) return "Sign not allowed in string format specifier";
        else if (f->alt) return "Alternate form (#) not allowed in string format specifier";
        else if (f->z) return "Negative zero coercion (z) not allowed in format specifier";
        else if (f->group) snprintf(why, sizeof(why), "Cannot specify '%c' with 's'.", f->group);
        else if (f->align == '=') return "'=' alignment not allowed in string format specifier";
        else return NULL;
        return why;
    }
    if (k == 'F') {
        if (t || f->sign || f->alt || f->z || f->group || f->precision >= 0 || f->align == '=' || f->zero)
            return "a bigfloat takes a width and an alignment only, e.g. {x:>40} (it is written with all its digits)";
        return NULL;
    }
    if (k == 'f') {
        if (t && !strchr("eEfFgGn%", t)) {
            snprintf(why, sizeof(why), "Unknown format code '%c' for object of type 'float'%s", t,
                     t == 'd' ? " (.0f writes it without decimals)" : "");
            return why;
        }
        if (f->group && t == 'n') { snprintf(why, sizeof(why), "Cannot specify '%c' with 'n'.", f->group); return why; }
        if (f->precision > 1000) return "a precision goes up to 1000";
        return NULL;
    }
    if (t && !strchr("bcdoxXneEfFgG%", t)) {
        snprintf(why, sizeof(why), "Unknown format code '%c' for object of type 'int'", t);
        return why;
    }
    if (k == 'B' && t && t != 'd' && t != 'n') {
        snprintf(why, sizeof(why), "a bigint is written in base 10 here: d or nothing, not '%c'", t);
        return why;
    }
    int whole = !t || strchr("bcdoxXn", t);
    if (f->precision >= 0 && whole) return "Precision not allowed in integer format specifier";
    if (t == 'c' && f->sign) return "Sign not allowed with integer format specifier 'c'";
    if (t == 'c' && f->alt) return "Alternate form (#) not allowed with integer format specifier 'c'";
    if (f->group == ',' && t && strchr("bcoxXn", t)) { snprintf(why, sizeof(why), "Cannot specify ',' with '%c'.", t); return why; }
    if (f->group == '_' && t && strchr("cn", t)) { snprintf(why, sizeof(why), "Cannot specify '_' with '%c'.", t); return why; }
    if (f->z && whole) return "Negative zero coercion (z) not allowed in integer format specifier";
    if (f->precision > 1000) return "a precision goes up to 1000";
    return NULL;
}

#ifndef CLAIR_FMT_PARSE_ONLY

typedef struct { char *p; size_t len, cap; char small[232]; } ClairFStr;

static void clair_fs_init(ClairFStr *b) { b->p = b->small; b->len = 0; b->cap = sizeof(b->small); }

static void clair_fs_room(ClairFStr *b, size_t more) {
    if (more <= b->cap - b->len) return;
    if (more > (SIZE_MAX >> 2) - b->len) {
        fprintf(stderr, "Clair runtime error: MemoryError: f-string too long\n");
        exit(EXIT_FAILURE);
    }
    size_t cap = b->cap * 2;
    while (cap - b->len < more) cap *= 2;
    char *p = malloc(cap);
    if (!p) {
        fprintf(stderr, "Clair runtime error: out of memory\n");
        exit(EXIT_FAILURE);
    }
    memcpy(p, b->p, b->len);
    if (b->p != b->small) free(b->p);
    b->p = p;
    b->cap = cap;
}

static void clair_fs_put(ClairFStr *b, const char *s, size_t n) {
    clair_fs_room(b, n);
    memcpy(b->p + b->len, s, n);
    b->len += n;
}

static void clair_fs_puts(ClairFStr *b, const char *s) { clair_fs_put(b, s, strlen(s)); }

static const char *clair_fs_end(ClairFStr *b) {
    char *out = clair_rt_arena_alloc(b->len + 1);
    memcpy(out, b->p, b->len);
    out[b->len] = '\0';
    if (b->p != b->small) free(b->p);
    b->p = b->small;
    return out;
}

/* the digits of v, written backwards from end; their count */
static size_t clair_fmt_digits(char *end, uint64_t v, unsigned base, int upper) {
    const char *d = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    size_t n = 0;
    do { *--end = d[v % base]; v /= base; n++; } while (v);
    return n;
}

static void clair_fs_i(ClairFStr *b, int64_t v) {
    char t[24];
    uint64_t m = v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
    size_t n = clair_fmt_digits(t + sizeof(t), m, 10, 0);
    if (v < 0) t[sizeof(t) - ++n] = '-';
    clair_fs_put(b, t + sizeof(t) - n, n);
}

static void clair_fs_u(ClairFStr *b, uint64_t v) {
    char t[24];
    size_t n = clair_fmt_digits(t + sizeof(t), v, 10, 0);
    clair_fs_put(b, t + sizeof(t) - n, n);
}

/* repr of a float, as str(x): the fewest digits that read back the same (0.1, 100.0, 1e+20) */
static size_t clair_fmt_repr_float(double x, int f32, char *out) {
    if (x != x) { strcpy(out, "nan"); return 3; }
    if (x - x != 0) { strcpy(out, x > 0 ? "inf" : "-inf"); return strlen(out); }
    char text[40];
    /* the fewest digits that read back the same: when 15 do, the shortest is them without their last zeros */
    /* (not for the tiny numbers below 2.2e-308, which have fewer bits) */
    for (int p = f32 || (x != 0 && x > -2.2250738585072014e-308 && x < 2.2250738585072014e-308) ? 1 : 15; p <= 17; p++) {
        snprintf(text, sizeof(text), "%.*e", p - 1, x);
        if (f32 ? strtof(text, NULL) == (float)x : strtod(text, NULL) == x) break;
    }
    char digits[24];
    int count = 0;
    size_t n = 0;
    const char *q = text;
    if (*q == '-') { out[n++] = '-'; q++; }
    for (; *q && *q != 'e'; q++) if (*q != '.') digits[count++] = *q;
    int e = atoi(q + 1);
    while (count > 1 && digits[count - 1] == '0') count--;
    double a = x < 0 ? -x : x;   /* a float32 is written like NumPy: positional in [1e-4, 1e6) */
    if (f32 ? a == 0 || (a >= 1e-4 && a < 1e6) : e >= -4 && e < 16) {
        if (e < 0) {
            out[n++] = '0'; out[n++] = '.';
            for (int i = 0; i < -e - 1; i++) out[n++] = '0';
            for (int i = 0; i < count; i++) out[n++] = digits[i];
        } else {
            for (int i = 0; i <= e; i++) out[n++] = i < count ? digits[i] : '0';
            out[n++] = '.';
            if (count > e + 1) for (int i = e + 1; i < count; i++) out[n++] = digits[i];
            else out[n++] = '0';
        }
        out[n] = '\0';
    } else {
        out[n++] = digits[0];
        if (count > 1) { out[n++] = '.'; for (int i = 1; i < count; i++) out[n++] = digits[i]; }
        n += (size_t)snprintf(out + n, 16, "e%c%02d", e < 0 ? '-' : '+', e < 0 ? -e : e);
    }
    return n;
}

static void clair_fs_f(ClairFStr *b, double x, int f32) {
    char t[64];
    clair_fs_put(b, t, clair_fmt_repr_float(x, f32, t));
}

/* repr of a text, as Python: 'abc', "l'eau", with \n \t \\ escaped */
static void clair_fs_repr(ClairFStr *b, const char *s) {
    size_t n = strlen(s);
    int single = memchr(s, '\'', n) != NULL, dbl = memchr(s, '"', n) != NULL;
    char q = single && !dbl ? '"' : '\'';
    clair_fs_put(b, &q, 1);
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        char tmp[8];
        if (c == (unsigned char)q || c == '\\') { tmp[0] = '\\'; tmp[1] = (char)c; clair_fs_put(b, tmp, 2); }
        else if (c == '\n') clair_fs_put(b, "\\n", 2);
        else if (c == '\r') clair_fs_put(b, "\\r", 2);
        else if (c == '\t') clair_fs_put(b, "\\t", 2);
        else if (c < 0x20 || c == 0x7f) clair_fs_put(b, tmp, (size_t)snprintf(tmp, sizeof(tmp), "\\x%02x", c));
        else if (c == 0xc2 && i + 1 < n && ((unsigned char)s[i + 1] <= 0xa0 || (unsigned char)s[i + 1] == 0xad)) {
            clair_fs_put(b, tmp, (size_t)snprintf(tmp, sizeof(tmp), "\\x%02x", (unsigned char)s[i + 1]));
            i++;
        } else clair_fs_put(b, (const char *)&c, 1);
    }
    clair_fs_put(b, &q, 1);
}

/* the characters of a text (UTF-8): what a width counts */
static size_t clair_fmt_chars(const char *s, size_t n) {
    size_t count = 0;
    for (size_t i = 0; i < n; i++) if (((unsigned char)s[i] & 0xC0) != 0x80) count++;
    return count;
}

static void clair_fs_fill(ClairFStr *b, const char *fill, size_t count) {
    size_t l = strlen(fill);
    clair_fs_room(b, l * count);
    for (size_t i = 0; i < count; i++) clair_fs_put(b, fill, l);
}

/* lead (sign, 0x) then body, padded to the width: align 0 is def */
static void clair_fs_padded(ClairFStr *b, const ClairFmtSpec *f, char def, const char *lead, size_t lead_n,
                            const char *body, size_t body_n) {
    const char *fill = f->fill[0] ? f->fill : (f->zero ? "0" : " ");
    char align = f->align ? f->align : (f->zero && def == '>' ? '=' : def);
    size_t chars = clair_fmt_chars(lead, lead_n) + clair_fmt_chars(body, body_n);
    size_t pad = f->width > 0 && (size_t)f->width > chars ? (size_t)f->width - chars : 0;
    size_t left = align == '>' || align == '=' ? pad : align == '^' ? pad / 2 : 0;
    if (align != '=') clair_fs_fill(b, fill, left);
    clair_fs_put(b, lead, lead_n);
    if (align == '=') clair_fs_fill(b, fill, left);
    clair_fs_put(b, body, body_n);
    clair_fs_fill(b, fill, pad - left);
}

static void clair_fmt_fail(const char *what, long long line) {
    if (line) fprintf(stderr, "Clair runtime error: %s (line %lld)\n", what, line);
    else fprintf(stderr, "Clair runtime error: %s\n", what);
    exit(EXIT_FAILURE);
}

/* a format given while the program runs (f"{x:{largeur}}"): checked then */
static ClairFmtSpec clair_fmt_spec_at(const char *s, char k, long long line) {
    ClairFmtSpec f;
    const char *why = NULL;
    if (!clair_fmt_parse(s, &f, &why) || (why = clair_fmt_check(&f, k)) != NULL) {
        char text[400];
        if (strcmp(why, "Invalid format specifier") == 0)      /* the words of Python 3.12 */
            snprintf(text, sizeof(text), "ValueError: Invalid format specifier '%.200s' for object of type '%s'", s,
                     k == 's' ? "str" : k == 'f' || k == 'F' ? "float" : "int");
        else snprintf(text, sizeof(text), "ValueError: %s", why);
        clair_fmt_fail(text, line);
    }
    return f;
}

/*
 * digits (no sign) grouped by group every size from the right, with zeros in front until the
 * grouped text has min_chars characters (zero padding: format(1234, "010,") is 00,001,234 as in
 * Python).  out has room for 2 * max(n, min_chars) + 2 characters.
 */
static size_t clair_fmt_grouped(char *out, const char *digits, size_t n, char group, size_t size, size_t min_chars) {
    size_t zeros = 0;
    for (;;) {
        size_t d = n + zeros;
        if (d + (group && d ? (d - 1) / size : 0) >= min_chars) break;
        zeros++;
    }
    size_t d = n + zeros, o = 0;
    for (size_t i = 0; i < d; i++) {
        if (group && i > 0 && (d - i) % size == 0) out[o++] = group;
        out[o++] = i < zeros ? '0' : digits[i - zeros];
    }
    return o;
}

/*
 * A number written as text: neg, then the prefix (0x...), then text whose integer part (the digits
 * up to '.', 'e', '%' or the end) is grouped.  Padding and alignment of f.
 */
static void clair_fs_number(ClairFStr *b, const ClairFmtSpec *f, int neg, const char *prefix, const char *text,
                            size_t text_n, size_t group_size) {
    char lead[8];
    size_t lead_n = 0;
    if (neg) lead[lead_n++] = '-';
    else if (f->sign == '+') lead[lead_n++] = '+';
    else if (f->sign == ' ') lead[lead_n++] = ' ';
    for (const char *p = prefix; *p; p++) lead[lead_n++] = *p;
    size_t int_n = 0;
    while (int_n < text_n && text[int_n] >= '0' && text[int_n] <= '9') int_n++;
    if (!f->group || int_n == 0) { clair_fs_padded(b, f, '>', lead, lead_n, text, text_n); return; }
    const char *fill = f->fill[0] ? f->fill : (f->zero ? "0" : " ");
    char align = f->align ? f->align : (f->zero ? '=' : '>');
    size_t min_chars = 0;
    if (fill[0] == '0' && !fill[1] && align == '=' && f->width > 0) {
        size_t rest = lead_n + (text_n - int_n);
        min_chars = (size_t)f->width > rest ? (size_t)f->width - rest : 0;
    }
    size_t room = 2 * (int_n > min_chars ? int_n : min_chars) + 2 + (text_n - int_n);
    char small[256], *body = room <= sizeof(small) ? small : malloc(room);
    if (!body) clair_fmt_fail("out of memory", 0);
    size_t n = clair_fmt_grouped(body, text, int_n, f->group, group_size, min_chars);
    memcpy(body + n, text + int_n, text_n - int_n);
    n += text_n - int_n;
    clair_fs_padded(b, f, '>', lead, lead_n, body, n);
    if (body != small) free(body);
}

static void clair_fs_fmt_f(ClairFStr *b, double x, int f32, const ClairFmtSpec *f);

/* an integer (neg and its magnitude) with a format */
static void clair_fs_fmt_mag(ClairFStr *b, int neg, uint64_t m, const ClairFmtSpec *f, long long line) {
    char t = f->type;
    if (t && strchr("eEfFgG%", t)) {
        double x = (double)m;
        clair_fs_fmt_f(b, neg ? -x : x, 0, f);
        return;
    }
    if (t == 'c') {
        if (neg || m > 0x10FFFF) clair_fmt_fail("OverflowError: %c arg not in range(0x110000)", line);
        char u[5];
        size_t n;
        if (m < 0x80) { u[0] = (char)m; n = 1; }
        else if (m < 0x800) { u[0] = (char)(0xC0 | (m >> 6)); u[1] = (char)(0x80 | (m & 63)); n = 2; }
        else if (m < 0x10000) { u[0] = (char)(0xE0 | (m >> 12)); u[1] = (char)(0x80 | ((m >> 6) & 63)); u[2] = (char)(0x80 | (m & 63)); n = 3; }
        else { u[0] = (char)(0xF0 | (m >> 18)); u[1] = (char)(0x80 | ((m >> 12) & 63)); u[2] = (char)(0x80 | ((m >> 6) & 63)); u[3] = (char)(0x80 | (m & 63)); n = 4; }
        clair_fs_padded(b, f, '>', "", 0, u, n);
        return;
    }
    unsigned base = t == 'b' ? 2 : t == 'o' ? 8 : (t == 'x' || t == 'X') ? 16 : 10;
    const char *prefix = !f->alt ? "" : t == 'b' ? "0b" : t == 'o' ? "0o" : t == 'x' ? "0x" : t == 'X' ? "0X" : "";
    char d[72];
    size_t n = clair_fmt_digits(d + sizeof(d), m, base, t == 'X');
    clair_fs_number(b, f, neg, prefix, d + sizeof(d) - n, n, base == 10 ? 3 : 4);
}

static void clair_fs_fmt_i(ClairFStr *b, int64_t v, const ClairFmtSpec *f, long long line) {
    clair_fs_fmt_mag(b, v < 0, v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v, f, line);
}

static void clair_fs_fmt_u(ClairFStr *b, uint64_t v, const ClairFmtSpec *f, long long line) {
    clair_fs_fmt_mag(b, 0, v, f, line);
}

/* the digits of a bigint (str(x): "-123...") with d, n or nothing */
static void clair_fs_fmt_bigdigits(ClairFStr *b, const char *s, const ClairFmtSpec *f) {
    int neg = *s == '-';
    if (neg) s++;
    clair_fs_number(b, f, neg, "", s, strlen(s), 3);
}

static void clair_fs_fmt_f(ClairFStr *b, double x, int f32, const ClairFmtSpec *f) {
    char t = f->type, text[1400];
    int neg = signbit(x) && !isnan(x);
    double a = fabs(x);
    long p = f->precision;
    size_t n;
    if (!t && p < 0) {                                   /* nothing: as str(x) */
        n = clair_fmt_repr_float(a, f32, text);
    } else if (!t) {                     /* ".3": as g, but 1.0 keeps its ".0" and 123.0 is 1.23e+02 */
        int q = (int)(p == 0 ? 1 : p);
        n = (size_t)snprintf(text, sizeof(text), "%.*e", q - 1, a);
        const char *e = strchr(text, 'e');
        int x = e ? atoi(e + 1) : 0;
        if (isfinite(a) && x >= -4 && x < q - 1) {
            n = (size_t)snprintf(text, sizeof(text), "%.*f", q - 1 - x, a);
            if (!f->alt && strchr(text, '.')) {
                while (n > 0 && text[n - 1] == '0') n--;
                if (n > 0 && text[n - 1] == '.') n--;
            }
            if (!memchr(text, '.', n)) { text[n++] = '.'; text[n++] = '0'; }
            text[n] = '\0';
        } else if (isfinite(a) && !f->alt && e) {         /* 1.50e+02 -> 1.5e+02 */
            size_t m = (size_t)(e - text), k = m;
            if (memchr(text, '.', m)) {
                while (k > 0 && text[k - 1] == '0') k--;
                if (k > 0 && text[k - 1] == '.') k--;
            }
            memmove(text + k, e, strlen(e) + 1);
            n = strlen(text);
        }
    } else if (t == '%') {
        n = (size_t)snprintf(text, sizeof(text), f->alt ? "%#.*f" : "%.*f", (int)(p < 0 ? 6 : p), a * 100.0);
        if (n + 1 < sizeof(text)) { text[n++] = '%'; text[n] = '\0'; }
    } else {
        char how[8] = "%.*_", c = t == 'n' ? 'g' : t;
        if (f->alt) memcpy(how, "%#.*_", 6);
        how[strlen(how) - 1] = c;
        n = (size_t)snprintf(text, sizeof(text), how, (int)(p < 0 ? 6 : p), a);
    }
    if (n >= sizeof(text)) n = sizeof(text) - 1;
    if (neg && f->z) {                                    /* -0.00 -> 0.00 */
        int zero = 1;
        for (size_t i = 0; i < n && text[i] != 'e' && text[i] != 'E'; i++) if (text[i] >= '1' && text[i] <= '9') zero = 0;
        if (zero && isfinite(a)) neg = 0;
    }
    clair_fs_number(b, f, neg, "", text, n, 3);
}

/* a text with a format: width, alignment, precision (how many characters are kept) */
static void clair_fs_fmt_s(ClairFStr *b, const char *s, const ClairFmtSpec *f) {
    size_t n = strlen(s);
    if (f->precision >= 0) {
        size_t chars = 0, i = 0;
        while (i < n) {
            if (((unsigned char)s[i] & 0xC0) != 0x80) {
                if (chars == (size_t)f->precision) break;
                chars++;
            }
            i++;
        }
        n = i;
    }
    ClairFmtSpec g = *f;
    if (g.zero && !g.fill[0]) { g.zero = 0; memcpy(g.fill, "0", 2); }
    clair_fs_padded(b, &g, '<', "", 0, s, n);
}

#ifdef CLAIR_FMT_JSON
/*
 * a json value (mode 0), its repr (1) or a tuple of Clair (2: (1, 'a'), (1,)); with a format its kind
 * says how it is written: f"{v['prix']:.2f}", as Python
 */
static void clair_fs_js(ClairFStr *b, ClairJson v, const char *spec, int mode, long long line) {
    int formatted = spec && spec[0];
    if (formatted && mode == 0) {
        char k = v->kind == CLAIR_JS_INT || v->kind == CLAIR_JS_BOOL ? 'i' : v->kind == CLAIR_JS_FLOAT ? 'f' :
                 v->kind == CLAIR_JS_STR ? 's' : 0;
        if (k) {
            ClairFmtSpec f = clair_fmt_spec_at(spec, k, line);
            if (k == 'i') clair_fs_fmt_i(b, v->kind == CLAIR_JS_BOOL ? (int64_t)v->b : v->i, &f, line);
            else if (k == 'f') clair_fs_fmt_f(b, v->f, 0, &f);
            else clair_fs_fmt_s(b, v->s, &f);
            return;
        }
    }
    if (formatted) {
        char why[160];
        snprintf(why, sizeof(why), "TypeError: unsupported format string passed to %s.__format__",
                 mode == 2 ? "tuple" : v->kind == CLAIR_JS_NULL ? "NoneType" : v->kind == CLAIR_JS_LIST ? "list" : "dict");
        clair_fmt_fail(why, line);
    }
    if (mode == 0) { clair_fs_puts(b, clair_js_str(v)); return; }
    ClairJsBuf jb = { NULL, 0, 0 };
    if (mode == 2 && v->kind == CLAIR_JS_LIST) {
        clair_js_addc(&jb, '(');
        for (size_t k = 0; k < v->len; k++) {
            if (k) clair_js_adds(&jb, ", ");
            clair_js_repr_to(&jb, v->items[k], 1);
        }
        if (v->len == 1) clair_js_addc(&jb, ',');
        clair_js_addc(&jb, ')');
    } else {
        clair_js_repr_to(&jb, v, 0);
    }
    if (jb.len) clair_fs_put(b, jb.p, jb.len);
    free(jb.p);
}
#endif
#endif
