/*
 * V0.79.1: the module pdf (import pdf): the text of a PDF, its lines and its columns kept.
 *
 * Copied into the C of the programs that import pdf (tools/embed_file.cmake), after the
 * runtime of strings and lists, which it uses.  Nothing to install: no poppler, no zlib.
 *
 *   the file      its objects found through the xref tables and streams (and the object
 *                 streams); when they are broken, by a scan of the file
 *   the streams   Flate (with the PNG and TIFF predictors), LZW, ASCII85, ASCIIHex, RunLength
 *   the pages     their content run: text operators, text and graphics state, form XObjects,
 *                 inline images skipped
 *   the fonts     codes turned into Unicode: ToUnicode, encodings and their Differences,
 *                 glyph names, Type0 fonts (Identity or an embedded CMap), widths (Widths, W,
 *                 and the metrics of the standard fonts)
 *   the layout    the glyphs put back in lines (top to bottom) and words; a word far from the
 *                 one before keeps its column, so the columns of a table stay apart
 *   encryption    a PDF that opens without a password (RC4, AES-128, AES-256) is decrypted
 *
 * Errors do not stop the program: pdf.pages() gives [] and pdf.error() says why.
 * Everything is freed at the end, except the texts given to the program (in its arena).
 */

#include <setjmp.h>

static char clair_pdf_err[512] = "";

typedef struct ClairPdfObj ClairPdfObj;
enum { PDF_NULL, PDF_BOOL, PDF_INT, PDF_REAL, PDF_STR, PDF_NAME, PDF_ARR, PDF_DICT, PDF_REF, PDF_STREAM, PDF_KW };

struct ClairPdfObj {
    int t;
    long long i;                       /* int, bool; ref: number */
    double r;                          /* real */
    unsigned char *s;                  /* string, name, keyword (0-terminated too) */
    size_t n;                          /* their length; array: count; dict: count */
    ClairPdfObj **v;                   /* array: items; dict: values; stream: [0] its dict */
    char **k;                          /* dict: keys */
    int gen;                           /* ref: generation */
    size_t off, len;                   /* stream: where its data is (raw, in the buffer below) */
    const unsigned char *buf;
    int num;                           /* stream: its object (for decryption) */
};

typedef struct ClairPdfMem { struct ClairPdfMem *next; size_t used, cap; } ClairPdfMem;

typedef struct ClairPdfFont ClairPdfFont;

typedef struct {
    const unsigned char *data;
    size_t size;
    jmp_buf fail;
    ClairPdfMem *mem;
    void **big;                        /* malloc'd buffers, freed at the end */
    size_t nbig, capbig;
    /* the objects: xref entries */
    int nobj;
    unsigned char *xtype;              /* 0 none, 1 at an offset, 2 in an object stream */
    size_t *xoff;                      /* offset, or the object stream */
    int *xidx;                         /* index in the object stream */
    ClairPdfObj **cache;
    unsigned char *loading;
    int scanned;
    ClairPdfObj *trailer;
    /* object streams already decoded */
    int *stm_num;
    unsigned char **stm_data;
    size_t *stm_len;
    int nstm, capstm;
    /* fonts already read */
    ClairPdfObj **font_key;
    ClairPdfFont **font_val;
    int nfont, capfont;
    /* encryption */
    int crypt;                         /* 0 none, 1 RC4, 2 AES-128, 3 AES-256 */
    int enc_num;                       /* the object of the Encrypt dictionary: never decrypted */
    int objstm_scanned;
    int crypt_str, crypt_stm;          /* 0: identity for strings / streams */
    unsigned char key[32];
    int keylen;
    long long work;                    /* operators run: a limit against loops */
} ClairPdfDoc;

_Noreturn static void clair_pdf_fail(ClairPdfDoc *d, const char *what) {
    snprintf(clair_pdf_err, sizeof(clair_pdf_err), "%s", what);
    longjmp(d->fail, 1);
}

static void *clair_pdf_alloc(ClairPdfDoc *d, size_t n) {
    n = (n + 15) & ~(size_t)15;
    if (!d->mem || d->mem->cap - d->mem->used < n) {
        size_t cap = n > ((size_t)1 << 20) ? n : ((size_t)1 << 20);
        ClairPdfMem *m = malloc(sizeof(ClairPdfMem) + cap + 16);
        if (!m) clair_pdf_fail(d, "out of memory");
        m->next = d->mem;
        m->used = 0;
        m->cap = cap;
        d->mem = m;
    }
    void *p = (unsigned char *)(d->mem + 1) + d->mem->used;
    d->mem->used += n;
    memset(p, 0, n);
    return p;
}

static void *clair_pdf_keep(ClairPdfDoc *d, void *p) {
    if (d->nbig == d->capbig) {
        size_t cap = d->capbig ? d->capbig * 2 : 64;
        void **b = realloc(d->big, cap * sizeof(void *));
        if (!b) { free(p); clair_pdf_fail(d, "out of memory"); }
        d->big = b;
        d->capbig = cap;
    }
    d->big[d->nbig++] = p;
    return p;
}

static void *clair_pdf_malloc(ClairPdfDoc *d, size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) clair_pdf_fail(d, "out of memory");
    return clair_pdf_keep(d, p);
}

/* a growing buffer of bytes */
typedef struct { unsigned char *p; size_t n, cap; } ClairPdfBuf;

static int clair_pdf_buf_room(ClairPdfBuf *b, size_t more) {
    if (b->n + more <= b->cap) return 1;
    size_t cap = b->cap ? b->cap : 256;
    while (cap < b->n + more) {
        if (cap > ((size_t)1 << 30)) return 0;
        cap *= 2;
    }
    unsigned char *p = realloc(b->p, cap);
    if (!p) return 0;
    b->p = p;
    b->cap = cap;
    return 1;
}

static int clair_pdf_buf_add(ClairPdfBuf *b, const void *s, size_t n) {
    if (!clair_pdf_buf_room(b, n + 1)) return 0;
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Inflate (RFC 1950, 1951): the FlateDecode filter                   */
/* ------------------------------------------------------------------ */

typedef struct {
    const unsigned char *in;
    size_t inlen, inpos;
    unsigned bitbuf;
    int bitcnt;
    ClairPdfBuf *out;
    size_t max;
    int err;
} ClairPdfInf;

typedef struct { short count[16]; short symbol[320]; } ClairPdfHuff;

static int clair_pdf_bits(ClairPdfInf *s, int need) {
    long val = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->inpos >= s->inlen) { s->err = 1; return 0; }
        val |= (long)s->in[s->inpos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = (unsigned)(val >> need);
    s->bitcnt -= need;
    return (int)(val & ((1L << need) - 1));
}

static int clair_pdf_huff_make(ClairPdfHuff *h, const short *length, int n) {
    short offs[16];
    for (int len = 0; len < 16; len++) h->count[len] = 0;
    for (int sym = 0; sym < n; sym++) h->count[length[sym]]++;
    if (h->count[0] == n) return 0;
    int left = 1;
    for (int len = 1; len < 16; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return -1;
    }
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (int sym = 0; sym < n; sym++) if (length[sym] != 0) h->symbol[offs[length[sym]]++] = (short)sym;
    return left;
}

static int clair_pdf_decode(ClairPdfInf *s, const ClairPdfHuff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= clair_pdf_bits(s, 1);
        if (s->err) return -1;
        int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    s->err = 1;
    return -1;
}

static int clair_pdf_put(ClairPdfInf *s, unsigned char c) {
    if (s->out->n >= s->max) { s->err = 2; return 0; }
    if (s->out->n + 1 >= s->out->cap && !clair_pdf_buf_room(s->out, 1 + (s->out->cap ? s->out->cap : 4096))) { s->err = 2; return 0; }
    s->out->p[s->out->n++] = c;
    return 1;
}

static void clair_pdf_codes(ClairPdfInf *s, const ClairPdfHuff *lencode, const ClairPdfHuff *distcode) {
    static const short lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const short lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const short dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
                                     4097, 6145, 8193, 12289, 16385, 24577 };
    static const short dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
    for (;;) {
        int sym = clair_pdf_decode(s, lencode);
        if (sym < 0) return;
        if (sym < 256) {
            if (!clair_pdf_put(s, (unsigned char)sym)) return;
        } else if (sym == 256) {
            return;
        } else {
            sym -= 257;
            if (sym >= 29) { s->err = 1; return; }
            int len = lbase[sym] + clair_pdf_bits(s, lext[sym]);
            int ds = clair_pdf_decode(s, distcode);
            if (ds < 0 || ds >= 30) { s->err = 1; return; }
            size_t dist = (size_t)(dbase[ds] + clair_pdf_bits(s, dext[ds]));
            if (s->err) return;
            if (dist > s->out->n) { s->err = 1; return; }
            while (len--) {
                if (!clair_pdf_put(s, s->out->p[s->out->n - dist])) return;
            }
        }
    }
}

/* the bytes inflated; on a broken stream, what could be read (like the readers of PDF do) */
static void clair_pdf_inflate(const unsigned char *in, size_t inlen, ClairPdfBuf *out, size_t max) {
    ClairPdfInf s = { in, inlen, 0, 0, 0, out, max, 0 };
    if (inlen >= 2 && (in[0] & 0x0F) == 8 && ((in[0] << 8) | in[1]) % 31 == 0) s.inpos = 2;   /* the zlib header */
    int last;
    do {
        last = clair_pdf_bits(&s, 1);
        int type = clair_pdf_bits(&s, 2);
        if (s.err) break;
        if (type == 0) {
            s.bitbuf = 0;
            s.bitcnt = 0;
            if (s.inpos + 4 > inlen) break;
            unsigned len = in[s.inpos] | (in[s.inpos + 1] << 8);
            s.inpos += 4;
            if (s.inpos + len > inlen) len = (unsigned)(inlen - s.inpos);
            for (unsigned i = 0; i < len; i++) if (!clair_pdf_put(&s, in[s.inpos + i])) break;
            s.inpos += len;
        } else if (type == 1) {
            static ClairPdfHuff lf, df;
            static int ready = 0;
            if (!ready) {
                short lengths[288];
                int sym = 0;
                for (; sym < 144; sym++) lengths[sym] = 8;
                for (; sym < 256; sym++) lengths[sym] = 9;
                for (; sym < 280; sym++) lengths[sym] = 7;
                for (; sym < 288; sym++) lengths[sym] = 8;
                clair_pdf_huff_make(&lf, lengths, 288);
                for (sym = 0; sym < 30; sym++) lengths[sym] = 5;
                clair_pdf_huff_make(&df, lengths, 30);
                ready = 1;
            }
            clair_pdf_codes(&s, &lf, &df);
        } else if (type == 2) {
            static const short order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
            short lengths[320];
            int nlen = clair_pdf_bits(&s, 5) + 257, ndist = clair_pdf_bits(&s, 5) + 1, ncode = clair_pdf_bits(&s, 4) + 4;
            if (s.err || nlen > 286 || ndist > 30) break;
            int index;
            for (index = 0; index < ncode; index++) lengths[order[index]] = (short)clair_pdf_bits(&s, 3);
            for (; index < 19; index++) lengths[order[index]] = 0;
            ClairPdfHuff lencode, distcode;
            if (s.err || clair_pdf_huff_make(&lencode, lengths, 19) != 0) break;
            index = 0;
            while (index < nlen + ndist) {
                int sym = clair_pdf_decode(&s, &lencode);
                if (sym < 0) break;
                if (sym < 16) {
                    lengths[index++] = (short)sym;
                } else {
                    int len = 0, rep;
                    if (sym == 16) {
                        if (index == 0) { s.err = 1; break; }
                        len = lengths[index - 1];
                        rep = 3 + clair_pdf_bits(&s, 2);
                    } else if (sym == 17) {
                        rep = 3 + clair_pdf_bits(&s, 3);
                    } else {
                        rep = 11 + clair_pdf_bits(&s, 7);
                    }
                    if (index + rep > nlen + ndist) { s.err = 1; break; }
                    while (rep--) lengths[index++] = (short)len;
                }
            }
            if (s.err || lengths[256] == 0) break;
            int err = clair_pdf_huff_make(&lencode, lengths, nlen);
            if (err < 0 || (err > 0 && nlen - lencode.count[0] != 1)) break;
            err = clair_pdf_huff_make(&distcode, lengths + nlen, ndist);
            if (err < 0 || (err > 0 && ndist - distcode.count[0] != 1)) break;
            clair_pdf_codes(&s, &lencode, &distcode);
        } else {
            break;
        }
    } while (!last && !s.err);
}

/* ------------------------------------------------------------------ */
/* The other filters                                                  */
/* ------------------------------------------------------------------ */

static void clair_pdf_lzw(const unsigned char *in, size_t inlen, ClairPdfBuf *out, int early, size_t max) {
    static unsigned short prefix[4096];
    static unsigned char suffix[4096], first[4096];
    unsigned short lens[4096];
    unsigned char stack[4096];
    for (int i = 0; i < 256; i++) { prefix[i] = 0xFFFF; suffix[i] = (unsigned char)i; first[i] = (unsigned char)i; lens[i] = 1; }
    int next = 258, width = 9, prev = -1;
    unsigned long buf = 0;
    int bits = 0;
    size_t pos = 0;
    for (;;) {
        while (bits < width && pos < inlen) { buf = (buf << 8) | in[pos++]; bits += 8; }
        if (bits < width) break;
        int code = (int)((buf >> (bits - width)) & ((1u << width) - 1));
        bits -= width;
        if (code == 256) { next = 258; width = 9; prev = -1; continue; }
        if (code == 257) break;
        int c = code;
        unsigned char firstc;
        if (code < next && (code < 256 || code >= 258)) {
            firstc = first[code];
        } else if (code == next && prev >= 0) {
            firstc = first[prev];
        } else {
            break;
        }
        if (prev >= 0 && next < 4096) {
            prefix[next] = (unsigned short)prev;
            suffix[next] = firstc;
            first[next] = first[prev];
            lens[next] = (unsigned short)(lens[prev] + 1);
            next++;
        }
        int sp = 0;
        while (c != 0xFFFF && sp < 4096) {
            stack[sp++] = suffix[c];
            c = c < 256 ? 0xFFFF : prefix[c];
        }
        if (out->n + (size_t)sp > max || !clair_pdf_buf_room(out, (size_t)sp + 1)) break;
        while (sp) out->p[out->n++] = stack[--sp];
        prev = code;
        if (next + early >= (1 << width) && width < 12) width++;
    }
}

static int clair_pdf_hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void clair_pdf_ascii_hex(const unsigned char *in, size_t n, ClairPdfBuf *out) {
    int hi = -1;
    for (size_t i = 0; i < n && in[i] != '>'; i++) {
        int v = clair_pdf_hexval(in[i]);
        if (v < 0) continue;
        if (hi < 0) { hi = v; continue; }
        unsigned char c = (unsigned char)(hi * 16 + v);
        clair_pdf_buf_add(out, &c, 1);
        hi = -1;
    }
    if (hi >= 0) { unsigned char c = (unsigned char)(hi * 16); clair_pdf_buf_add(out, &c, 1); }
}

static void clair_pdf_ascii85(const unsigned char *in, size_t n, ClairPdfBuf *out) {
    unsigned long tuple = 0;
    int count = 0;
    for (size_t i = 0; i < n; i++) {
        int c = in[i];
        if (c == '~') break;
        if (c == 'z' && count == 0) { clair_pdf_buf_add(out, "\0\0\0\0", 4); continue; }
        if (c < '!' || c > 'u') continue;
        tuple = tuple * 85 + (unsigned long)(c - '!');
        if (++count == 5) {
            unsigned char b[4] = { (unsigned char)(tuple >> 24), (unsigned char)(tuple >> 16), (unsigned char)(tuple >> 8), (unsigned char)tuple };
            clair_pdf_buf_add(out, b, 4);
            tuple = 0;
            count = 0;
        }
    }
    if (count > 1) {
        for (int k = count; k < 5; k++) tuple = tuple * 85 + 84;
        unsigned char b[4] = { (unsigned char)(tuple >> 24), (unsigned char)(tuple >> 16), (unsigned char)(tuple >> 8), (unsigned char)tuple };
        clair_pdf_buf_add(out, b, (size_t)(count - 1));
    }
}

static void clair_pdf_run_length(const unsigned char *in, size_t n, ClairPdfBuf *out) {
    size_t i = 0;
    while (i < n) {
        int len = in[i++];
        if (len == 128) break;
        if (len < 128) {
            size_t k = (size_t)len + 1;
            if (i + k > n) k = n - i;
            clair_pdf_buf_add(out, in + i, k);
            i += k;
        } else if (i < n) {
            for (int k = 0; k < 257 - len; k++) clair_pdf_buf_add(out, in + i, 1);
            i++;
        }
    }
}

/* the PNG (10 to 15) and TIFF (2) predictors of Flate and LZW */
static void clair_pdf_predict(ClairPdfBuf *b, int predictor, int colors, int bpc, int columns) {
    if (predictor < 2 || colors < 1 || bpc < 1 || columns < 1 || colors > 32 || bpc > 16) return;
    size_t bpp = (size_t)((colors * bpc + 7) / 8);
    size_t row = ((size_t)colors * (size_t)bpc * (size_t)columns + 7) / 8;
    if (predictor == 2) {
        if (bpc != 8) return;
        for (size_t r = 0; r + row <= b->n; r += row)
            for (size_t i = bpp; i < row; i++) b->p[r + i] = (unsigned char)(b->p[r + i] + b->p[r + i - bpp]);
        return;
    }
    unsigned char *prev = calloc(row, 1);
    if (!prev) return;
    size_t w = 0;
    for (size_t r = 0; r + row + 1 <= b->n; r += row + 1) {
        int type = b->p[r];
        unsigned char *cur = b->p + r + 1;
        for (size_t i = 0; i < row; i++) {
            int left = i >= bpp ? cur[i - bpp] : 0, up = prev[i], ul = i >= bpp ? prev[i - bpp] : 0, v = cur[i];
            switch (type) {
                case 1: v += left; break;
                case 2: v += up; break;
                case 3: v += (left + up) / 2; break;
                case 4: {
                    int p = left + up - ul, pa = abs(p - left), pb = abs(p - up), pc = abs(p - ul);
                    v += (pa <= pb && pa <= pc) ? left : (pb <= pc ? up : ul);
                    break;
                }
                default: break;
            }
            cur[i] = (unsigned char)v;
        }
        memcpy(prev, cur, row);
        memmove(b->p + w, cur, row);
        w += row;
    }
    free(prev);
    b->n = w;
}

/* ------------------------------------------------------------------ */
/* MD5, RC4, AES, SHA-2: the encryption of the standard security       */
/* handler, for the PDFs that open without a password                  */
/* ------------------------------------------------------------------ */

static void clair_pdf_md5(const unsigned char *msg, size_t len, unsigned char out[16]) {
    static const unsigned r[64] = { 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
                                    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21 };
    static unsigned k[64];
    static int ready = 0;
    if (!ready) {
        for (int i = 0; i < 64; i++) {
            double v = fabs(sin((double)(i + 1))) * 4294967296.0;
            k[i] = (unsigned)(unsigned long long)v;
        }
        ready = 1;
    }
    unsigned h0 = 0x67452301, h1 = 0xefcdab89, h2 = 0x98badcfe, h3 = 0x10325476;
    size_t total = ((len + 8) / 64 + 1) * 64;
    unsigned char *m = calloc(total, 1);
    if (!m) { memset(out, 0, 16); return; }
    memcpy(m, msg, len);
    m[len] = 0x80;
    unsigned long long bits = (unsigned long long)len * 8;
    for (int i = 0; i < 8; i++) m[total - 8 + i] = (unsigned char)(bits >> (8 * i));
    for (size_t off = 0; off < total; off += 64) {
        unsigned w[16];
        for (int i = 0; i < 16; i++) w[i] = m[off + 4 * i] | (m[off + 4 * i + 1] << 8) | (m[off + 4 * i + 2] << 16) | ((unsigned)m[off + 4 * i + 3] << 24);
        unsigned a = h0, b = h1, c = h2, dd = h3;
        for (int i = 0; i < 64; i++) {
            unsigned f;
            int g;
            if (i < 16) { f = (b & c) | (~b & dd); g = i; }
            else if (i < 32) { f = (dd & b) | (~dd & c); g = (5 * i + 1) % 16; }
            else if (i < 48) { f = b ^ c ^ dd; g = (3 * i + 5) % 16; }
            else { f = c ^ (b | ~dd); g = (7 * i) % 16; }
            unsigned t = dd;
            dd = c;
            c = b;
            unsigned x = a + f + k[i] + w[g];
            b = b + ((x << r[i]) | (x >> (32 - r[i])));
            a = t;
        }
        h0 += a; h1 += b; h2 += c; h3 += dd;
    }
    free(m);
    unsigned hs[4] = { h0, h1, h2, h3 };
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) out[4 * i + j] = (unsigned char)(hs[i] >> (8 * j));
}

static void clair_pdf_rc4(const unsigned char *key, int keylen, unsigned char *data, size_t n) {
    unsigned char s[256];
    for (int i = 0; i < 256; i++) s[i] = (unsigned char)i;
    for (int i = 0, j = 0; i < 256; i++) {
        j = (j + s[i] + key[i % keylen]) & 255;
        unsigned char t = s[i]; s[i] = s[j]; s[j] = t;
    }
    int i = 0, j = 0;
    for (size_t x = 0; x < n; x++) {
        i = (i + 1) & 255;
        j = (j + s[i]) & 255;
        unsigned char t = s[i]; s[i] = s[j]; s[j] = t;
        data[x] ^= s[(s[i] + s[j]) & 255];
    }
}

static unsigned char clair_pdf_sbox[256], clair_pdf_inv[256];

static unsigned char clair_pdf_xt(unsigned char x) { return (unsigned char)((x << 1) ^ ((x & 0x80) ? 0x1b : 0)); }

static unsigned char clair_pdf_gmul(unsigned char a, unsigned char b) {
    unsigned char p = 0;
    while (b) {
        if (b & 1) p ^= a;
        a = clair_pdf_xt(a);
        b >>= 1;
    }
    return p;
}

static void clair_pdf_aes_tables(void) {
    if (clair_pdf_sbox[0] == 0x63) return;
    unsigned char p = 1, q = 1;
    do {
        p = (unsigned char)(p ^ (p << 1) ^ ((p & 0x80) ? 0x1b : 0));
        q ^= (unsigned char)(q << 1);
        q ^= (unsigned char)(q << 2);
        q ^= (unsigned char)(q << 4);
        if (q & 0x80) q ^= 0x09;
        unsigned char x = (unsigned char)(q ^ ((q << 1) | (q >> 7)) ^ ((q << 2) | (q >> 6)) ^ ((q << 3) | (q >> 5)) ^ ((q << 4) | (q >> 4)));
        clair_pdf_sbox[p] = (unsigned char)(x ^ 0x63);
    } while (p != 1);
    clair_pdf_sbox[0] = 0x63;
    for (int i = 0; i < 256; i++) clair_pdf_inv[clair_pdf_sbox[i]] = (unsigned char)i;
}

/* the round keys of AES-128 (nk 4) or AES-256 (nk 8) */
static int clair_pdf_aes_keys(const unsigned char *key, int nk, unsigned char *w) {
    clair_pdf_aes_tables();
    int nr = nk + 6, total = 4 * (nr + 1);
    memcpy(w, key, (size_t)(4 * nk));
    unsigned char rcon = 1;
    for (int i = nk; i < total; i++) {
        unsigned char t[4];
        memcpy(t, w + 4 * (i - 1), 4);
        if (i % nk == 0) {
            unsigned char x = t[0];
            t[0] = (unsigned char)(clair_pdf_sbox[t[1]] ^ rcon); t[1] = clair_pdf_sbox[t[2]]; t[2] = clair_pdf_sbox[t[3]]; t[3] = clair_pdf_sbox[x];
            rcon = clair_pdf_xt(rcon);
        } else if (nk > 6 && i % nk == 4) {
            for (int j = 0; j < 4; j++) t[j] = clair_pdf_sbox[t[j]];
        }
        for (int j = 0; j < 4; j++) w[4 * i + j] = (unsigned char)(w[4 * (i - nk) + j] ^ t[j]);
    }
    return nr;
}

static void clair_pdf_aes_block(const unsigned char *w, int nr, unsigned char *b, int decrypt) {
    if (!decrypt) {
        for (int i = 0; i < 16; i++) b[i] ^= w[i];
        for (int round = 1; round <= nr; round++) {
            unsigned char t[16];
            for (int i = 0; i < 16; i++) t[i] = clair_pdf_sbox[b[i]];
            for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) b[4 * c + r] = t[4 * ((c + r) % 4) + r];
            if (round != nr) {
                for (int c = 0; c < 4; c++) {
                    unsigned char *s = b + 4 * c, a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3];
                    s[0] = (unsigned char)(clair_pdf_xt(a0) ^ clair_pdf_xt(a1) ^ a1 ^ a2 ^ a3);
                    s[1] = (unsigned char)(a0 ^ clair_pdf_xt(a1) ^ clair_pdf_xt(a2) ^ a2 ^ a3);
                    s[2] = (unsigned char)(a0 ^ a1 ^ clair_pdf_xt(a2) ^ clair_pdf_xt(a3) ^ a3);
                    s[3] = (unsigned char)(clair_pdf_xt(a0) ^ a0 ^ a1 ^ a2 ^ clair_pdf_xt(a3));
                }
            }
            for (int i = 0; i < 16; i++) b[i] ^= w[16 * round + i];
        }
        return;
    }
    for (int i = 0; i < 16; i++) b[i] ^= w[16 * nr + i];
    for (int round = nr - 1; round >= 0; round--) {
        unsigned char t[16];
        for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) t[4 * ((c + r) % 4) + r] = b[4 * c + r];
        for (int i = 0; i < 16; i++) b[i] = (unsigned char)(clair_pdf_inv[t[i]] ^ w[16 * round + i]);
        if (round != 0) {
            for (int c = 0; c < 4; c++) {
                unsigned char *s = b + 4 * c, a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3];
                s[0] = (unsigned char)(clair_pdf_gmul(a0, 14) ^ clair_pdf_gmul(a1, 11) ^ clair_pdf_gmul(a2, 13) ^ clair_pdf_gmul(a3, 9));
                s[1] = (unsigned char)(clair_pdf_gmul(a0, 9) ^ clair_pdf_gmul(a1, 14) ^ clair_pdf_gmul(a2, 11) ^ clair_pdf_gmul(a3, 13));
                s[2] = (unsigned char)(clair_pdf_gmul(a0, 13) ^ clair_pdf_gmul(a1, 9) ^ clair_pdf_gmul(a2, 14) ^ clair_pdf_gmul(a3, 11));
                s[3] = (unsigned char)(clair_pdf_gmul(a0, 11) ^ clair_pdf_gmul(a1, 13) ^ clair_pdf_gmul(a2, 9) ^ clair_pdf_gmul(a3, 14));
            }
        }
    }
}

/* AES-CBC: data[0..16) is the IV when iv is NULL; gives the length kept */
static size_t clair_pdf_aes_cbc(const unsigned char *key, int keylen, const unsigned char *iv, unsigned char *data, size_t n, int decrypt, int unpad) {
    unsigned char w[240], chain[16];
    int nr = clair_pdf_aes_keys(key, keylen / 4, w);
    size_t start = 0;
    if (iv) {
        memcpy(chain, iv, 16);
    } else {
        if (n < 16) return 0;
        memcpy(chain, data, 16);
        start = 16;
    }
    size_t out = 0;
    for (size_t i = start; i + 16 <= n; i += 16) {
        unsigned char blk[16];
        memcpy(blk, data + i, 16);
        if (decrypt) {
            unsigned char c[16];
            memcpy(c, blk, 16);
            clair_pdf_aes_block(w, nr, blk, 1);
            for (int j = 0; j < 16; j++) blk[j] ^= chain[j];
            memcpy(chain, c, 16);
        } else {
            for (int j = 0; j < 16; j++) blk[j] ^= chain[j];
            clair_pdf_aes_block(w, nr, blk, 0);
            memcpy(chain, blk, 16);
        }
        memcpy(data + out, blk, 16);
        out += 16;
    }
    if (unpad && out > 0) {
        int pad = data[out - 1];
        if (pad >= 1 && pad <= 16 && (size_t)pad <= out) out -= (size_t)pad;
    }
    return out;
}

static void clair_pdf_sha256(const unsigned char *msg, size_t len, unsigned char out[32]) {
    static const unsigned k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
        0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
        0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
    unsigned h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    size_t total = ((len + 8) / 64 + 1) * 64;
    unsigned char *m = calloc(total, 1);
    if (!m) { memset(out, 0, 32); return; }
    memcpy(m, msg, len);
    m[len] = 0x80;
    unsigned long long bits = (unsigned long long)len * 8;
    for (int i = 0; i < 8; i++) m[total - 1 - i] = (unsigned char)(bits >> (8 * i));
#define CLAIR_PDF_R32(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
    for (size_t off = 0; off < total; off += 64) {
        unsigned w[64];
        for (int i = 0; i < 16; i++) w[i] = ((unsigned)m[off + 4 * i] << 24) | (m[off + 4 * i + 1] << 16) | (m[off + 4 * i + 2] << 8) | m[off + 4 * i + 3];
        for (int i = 16; i < 64; i++) {
            unsigned s0 = CLAIR_PDF_R32(w[i - 15], 7) ^ CLAIR_PDF_R32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            unsigned s1 = CLAIR_PDF_R32(w[i - 2], 17) ^ CLAIR_PDF_R32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        unsigned a = h[0], b = h[1], c = h[2], dd = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            unsigned t1 = hh + (CLAIR_PDF_R32(e, 6) ^ CLAIR_PDF_R32(e, 11) ^ CLAIR_PDF_R32(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            unsigned t2 = (CLAIR_PDF_R32(a, 2) ^ CLAIR_PDF_R32(a, 13) ^ CLAIR_PDF_R32(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = dd + t1; dd = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += dd; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
#undef CLAIR_PDF_R32
    free(m);
    for (int i = 0; i < 8; i++) for (int j = 0; j < 4; j++) out[4 * i + j] = (unsigned char)(h[i] >> (24 - 8 * j));
}

/* SHA-512 (outlen 64) or SHA-384 (outlen 48) */
static void clair_pdf_sha512(const unsigned char *msg, size_t len, unsigned char *out, int outlen) {
    static const unsigned long long k[80] = {
        0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL, 0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL,
        0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL, 0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
        0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL, 0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL,
        0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL, 0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
        0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL, 0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL,
        0x06ca6351e003826fULL, 0x142929670a0e6e70ULL, 0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
        0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL, 0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL,
        0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL, 0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
        0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL, 0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL,
        0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL, 0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
        0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL, 0xca273eceea26619cULL, 0xd186b8c721c0c207ULL,
        0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL, 0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
        0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL, 0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL,
        0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL };
    unsigned long long h[8];
    if (outlen == 48) {
        const unsigned long long h384[8] = { 0xcbbb9d5dc1059ed8ULL, 0x629a292a367cd507ULL, 0x9159015a3070dd17ULL, 0x152fecd8f70e5939ULL,
                                             0x67332667ffc00b31ULL, 0x8eb44a8768581511ULL, 0xdb0c2e0d64f98fa7ULL, 0x47b5481dbefa4fa4ULL };
        memcpy(h, h384, sizeof(h));
    } else {
        const unsigned long long h512[8] = { 0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
                                             0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL };
        memcpy(h, h512, sizeof(h));
    }
    size_t total = ((len + 16) / 128 + 1) * 128;
    unsigned char *m = calloc(total, 1);
    if (!m) { memset(out, 0, (size_t)outlen); return; }
    memcpy(m, msg, len);
    m[len] = 0x80;
    unsigned long long bits = (unsigned long long)len * 8;
    for (int i = 0; i < 8; i++) m[total - 1 - i] = (unsigned char)(bits >> (8 * i));
#define CLAIR_PDF_R64(x, n) (((x) >> (n)) | ((x) << (64 - (n))))
    for (size_t off = 0; off < total; off += 128) {
        unsigned long long w[80];
        for (int i = 0; i < 16; i++) {
            w[i] = 0;
            for (int j = 0; j < 8; j++) w[i] = (w[i] << 8) | m[off + 8 * i + j];
        }
        for (int i = 16; i < 80; i++) {
            unsigned long long s0 = CLAIR_PDF_R64(w[i - 15], 1) ^ CLAIR_PDF_R64(w[i - 15], 8) ^ (w[i - 15] >> 7);
            unsigned long long s1 = CLAIR_PDF_R64(w[i - 2], 19) ^ CLAIR_PDF_R64(w[i - 2], 61) ^ (w[i - 2] >> 6);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        unsigned long long a = h[0], b = h[1], c = h[2], dd = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 80; i++) {
            unsigned long long t1 = hh + (CLAIR_PDF_R64(e, 14) ^ CLAIR_PDF_R64(e, 18) ^ CLAIR_PDF_R64(e, 41)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            unsigned long long t2 = (CLAIR_PDF_R64(a, 28) ^ CLAIR_PDF_R64(a, 34) ^ CLAIR_PDF_R64(a, 39)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = dd + t1; dd = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += dd; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
#undef CLAIR_PDF_R64
    free(m);
    for (int i = 0; i < outlen / 8; i++) for (int j = 0; j < 8; j++) out[8 * i + j] = (unsigned char)(h[i] >> (56 - 8 * j));
}

/* ------------------------------------------------------------------ */
/* Reading objects                                                    */
/* ------------------------------------------------------------------ */

typedef struct { const unsigned char *p; size_t n, i; } ClairPdfLex;

static int clair_pdf_ws(int c) { return c == 0 || c == 9 || c == 10 || c == 12 || c == 13 || c == 32; }
static int clair_pdf_delim(int c) {
    return c == '(' || c == ')' || c == '<' || c == '>' || c == '[' || c == ']' || c == '{' || c == '}' || c == '/' || c == '%';
}

static void clair_pdf_skip(ClairPdfLex *L) {
    while (L->i < L->n) {
        int c = L->p[L->i];
        if (clair_pdf_ws(c)) {
            L->i++;
        } else if (c == '%') {
            while (L->i < L->n && L->p[L->i] != '\n' && L->p[L->i] != '\r') L->i++;
        } else {
            break;
        }
    }
}

static ClairPdfObj *clair_pdf_new(ClairPdfDoc *d, int t) {
    ClairPdfObj *o = clair_pdf_alloc(d, sizeof(ClairPdfObj));
    o->t = t;
    return o;
}

static ClairPdfObj clair_pdf_null_obj = { PDF_NULL, 0, 0, NULL, 0, NULL, NULL, 0, 0, 0, NULL, 0 };

/* a keyword or a number at L: its bytes */
static size_t clair_pdf_word(ClairPdfLex *L, const unsigned char **w) {
    clair_pdf_skip(L);
    *w = L->p + L->i;
    size_t start = L->i;
    while (L->i < L->n && !clair_pdf_ws(L->p[L->i]) && !clair_pdf_delim(L->p[L->i])) L->i++;
    return L->i - start;
}

static int clair_pdf_is_number(const unsigned char *w, size_t n, int *real) {
    size_t i = 0;
    int digits = 0, dot = 0;
    if (i < n && (w[i] == '+' || w[i] == '-')) i++;
    while (i < n && (w[i] == '-' || w[i] == '+')) i++;     /* "--5" seen in the wild */
    for (; i < n; i++) {
        if (w[i] >= '0' && w[i] <= '9') digits++;
        else if (w[i] == '.' && !dot) dot = 1;
        else return 0;
    }
    *real = dot;
    return digits > 0;
}

static double clair_pdf_atof(const unsigned char *w, size_t n) {
    double v = 0, scale = 1;
    int neg = 0, dot = 0;
    for (size_t i = 0; i < n; i++) {
        int c = w[i];
        if (c == '-') neg = !neg;
        else if (c == '.') dot = 1;
        else if (c >= '0' && c <= '9') {
            if (dot) { scale /= 10; v += (c - '0') * scale; }
            else v = v * 10 + (c - '0');
        }
    }
    return neg ? -v : v;
}

static long long clair_pdf_atoll(const unsigned char *w, size_t n) {
    long long v = 0;
    int neg = 0;
    for (size_t i = 0; i < n; i++) {
        if (w[i] == '-') neg = !neg;
        else if (w[i] >= '0' && w[i] <= '9' && v < 100000000000000LL) v = v * 10 + (w[i] - '0');
    }
    return neg ? -v : v;
}

static ClairPdfObj *clair_pdf_parse(ClairPdfDoc *d, ClairPdfLex *L, int depth, int refs);

static ClairPdfObj *clair_pdf_string(ClairPdfDoc *d, ClairPdfLex *L) {
    ClairPdfBuf b = { 0 };
    int nest = 1;
    L->i++;
    while (L->i < L->n) {
        int c = L->p[L->i++];
        if (c == '(') nest++;
        else if (c == ')' && --nest == 0) break;
        if (c == '\\' && L->i < L->n) {
            c = L->p[L->i++];
            switch (c) {
                case 'n': c = '\n'; break;
                case 'r': c = '\r'; break;
                case 't': c = '\t'; break;
                case 'b': c = '\b'; break;
                case 'f': c = '\f'; break;
                case '\r': if (L->i < L->n && L->p[L->i] == '\n') L->i++; continue;
                case '\n': continue;
                default:
                    if (c >= '0' && c <= '7') {
                        int v = c - '0';
                        for (int k = 0; k < 2 && L->i < L->n && L->p[L->i] >= '0' && L->p[L->i] <= '7'; k++) v = v * 8 + (L->p[L->i++] - '0');
                        c = v & 255;
                    }
                    break;
            }
        } else if (c == '\r') {
            if (L->i < L->n && L->p[L->i] == '\n') L->i++;
            c = '\n';
        }
        unsigned char ch = (unsigned char)c;
        if (!clair_pdf_buf_add(&b, &ch, 1)) { free(b.p); clair_pdf_fail(d, "out of memory"); }
    }
    ClairPdfObj *o = clair_pdf_new(d, PDF_STR);
    o->s = clair_pdf_alloc(d, b.n + 1);
    if (b.n) memcpy(o->s, b.p, b.n);
    o->n = b.n;
    free(b.p);
    return o;
}

static ClairPdfObj *clair_pdf_hex(ClairPdfDoc *d, ClairPdfLex *L) {
    L->i++;
    size_t start = L->i;
    while (L->i < L->n && L->p[L->i] != '>') L->i++;
    ClairPdfObj *o = clair_pdf_new(d, PDF_STR);
    o->s = clair_pdf_alloc(d, (L->i - start) / 2 + 2);
    int hi = -1;
    for (size_t k = start; k < L->i; k++) {
        int v = clair_pdf_hexval(L->p[k]);
        if (v < 0) continue;
        if (hi < 0) { hi = v; continue; }
        o->s[o->n++] = (unsigned char)(hi * 16 + v);
        hi = -1;
    }
    if (hi >= 0) o->s[o->n++] = (unsigned char)(hi * 16);
    if (L->i < L->n) L->i++;
    return o;
}

static ClairPdfObj *clair_pdf_name(ClairPdfDoc *d, ClairPdfLex *L) {
    L->i++;
    size_t start = L->i;
    while (L->i < L->n && !clair_pdf_ws(L->p[L->i]) && !clair_pdf_delim(L->p[L->i])) L->i++;
    ClairPdfObj *o = clair_pdf_new(d, PDF_NAME);
    o->s = clair_pdf_alloc(d, L->i - start + 1);
    for (size_t k = start; k < L->i; k++) {
        int c = L->p[k];
        if (c == '#' && k + 2 < L->i && clair_pdf_hexval(L->p[k + 1]) >= 0 && clair_pdf_hexval(L->p[k + 2]) >= 0) {
            c = clair_pdf_hexval(L->p[k + 1]) * 16 + clair_pdf_hexval(L->p[k + 2]);
            k += 2;
        }
        o->s[o->n++] = (unsigned char)c;
    }
    return o;
}

/* one object at L; refs: "1 0 R" are references (not in a content stream) */
static ClairPdfObj *clair_pdf_parse(ClairPdfDoc *d, ClairPdfLex *L, int depth, int refs) {
    clair_pdf_skip(L);
    if (L->i >= L->n) return NULL;
    if (depth > 64) clair_pdf_fail(d, "the PDF nests its objects too deeply");
    int c = L->p[L->i];
    if (c == '(') return clair_pdf_string(d, L);
    if (c == '/') return clair_pdf_name(d, L);
    if (c == '<' && L->i + 1 < L->n && L->p[L->i + 1] == '<') {
        L->i += 2;
        size_t cap = 8, n = 0;
        char **keys = clair_pdf_alloc(d, cap * sizeof(char *));
        ClairPdfObj **vals = clair_pdf_alloc(d, cap * sizeof(ClairPdfObj *));
        for (;;) {
            clair_pdf_skip(L);
            if (L->i >= L->n) break;
            if (L->p[L->i] == '>' && L->i + 1 < L->n && L->p[L->i + 1] == '>') { L->i += 2; break; }
            if (L->p[L->i] != '/') {
                ClairPdfObj *junk = clair_pdf_parse(d, L, depth + 1, refs);       /* a broken dictionary: skipped */
                if (!junk) break;
                if (junk->t == PDF_KW && (strcmp((char *)junk->s, "endobj") == 0 || strcmp((char *)junk->s, "stream") == 0)) {
                    L->i -= junk->n;
                    break;
                }
                continue;
            }
            ClairPdfObj *k = clair_pdf_name(d, L);
            ClairPdfObj *v = clair_pdf_parse(d, L, depth + 1, refs);
            if (!v) break;
            if (v->t == PDF_KW && (strcmp((char *)v->s, "endobj") == 0 || strcmp((char *)v->s, "stream") == 0)) { L->i -= v->n; break; }
            if (n == cap) {
                char **k2 = clair_pdf_alloc(d, cap * 2 * sizeof(char *));
                ClairPdfObj **v2 = clair_pdf_alloc(d, cap * 2 * sizeof(ClairPdfObj *));
                memcpy(k2, keys, cap * sizeof(char *));
                memcpy(v2, vals, cap * sizeof(ClairPdfObj *));
                keys = k2;
                vals = v2;
                cap *= 2;
            }
            keys[n] = (char *)k->s;
            vals[n++] = v;
        }
        ClairPdfObj *o = clair_pdf_new(d, PDF_DICT);
        o->k = keys;
        o->v = vals;
        o->n = n;
        return o;
    }
    if (c == '<') return clair_pdf_hex(d, L);
    if (c == '[') {
        L->i++;
        size_t cap = 8, n = 0;
        ClairPdfObj **items = clair_pdf_alloc(d, cap * sizeof(ClairPdfObj *));
        for (;;) {
            clair_pdf_skip(L);
            if (L->i >= L->n) break;
            if (L->p[L->i] == ']') { L->i++; break; }
            ClairPdfObj *v = clair_pdf_parse(d, L, depth + 1, refs);
            if (!v) break;
            if (v->t == PDF_KW && refs && (strcmp((char *)v->s, "endobj") == 0 || strcmp((char *)v->s, "stream") == 0)) { L->i -= v->n; break; }
            if (n == cap) {
                ClairPdfObj **i2 = clair_pdf_alloc(d, cap * 2 * sizeof(ClairPdfObj *));
                memcpy(i2, items, cap * sizeof(ClairPdfObj *));
                items = i2;
                cap *= 2;
            }
            items[n++] = v;
        }
        ClairPdfObj *o = clair_pdf_new(d, PDF_ARR);
        o->v = items;
        o->n = n;
        return o;
    }
    if (c == ')' || c == '>' || c == ']' || c == '}' || c == '{') {     /* stray: a keyword of its own */
        ClairPdfObj *o = clair_pdf_new(d, PDF_KW);
        o->s = clair_pdf_alloc(d, 2);
        o->s[0] = (unsigned char)c;
        o->n = 1;
        L->i++;
        return o;
    }
    const unsigned char *w;
    size_t wl = clair_pdf_word(L, &w);
    int real;
    if (clair_pdf_is_number(w, wl, &real)) {
        if (real) {
            ClairPdfObj *o = clair_pdf_new(d, PDF_REAL);
            o->r = clair_pdf_atof(w, wl);
            return o;
        }
        long long v = clair_pdf_atoll(w, wl);
        if (refs) {                                                    /* 12 0 R */
            size_t save = L->i;
            const unsigned char *w2, *w3;
            size_t l2 = clair_pdf_word(L, &w2);
            int r2;
            if (l2 && clair_pdf_is_number(w2, l2, &r2) && !r2) {
                size_t l3 = clair_pdf_word(L, &w3);
                if (l3 == 1 && w3[0] == 'R') {
                    ClairPdfObj *o = clair_pdf_new(d, PDF_REF);
                    o->i = v;
                    o->gen = (int)clair_pdf_atoll(w2, l2);
                    return o;
                }
            }
            L->i = save;
        }
        ClairPdfObj *o = clair_pdf_new(d, PDF_INT);
        o->i = v;
        return o;
    }
    if (wl == 0) { L->i++; return clair_pdf_parse(d, L, depth, refs); }
    if (wl == 4 && memcmp(w, "true", 4) == 0) { ClairPdfObj *o = clair_pdf_new(d, PDF_BOOL); o->i = 1; return o; }
    if (wl == 5 && memcmp(w, "false", 5) == 0) return clair_pdf_new(d, PDF_BOOL);
    if (wl == 4 && memcmp(w, "null", 4) == 0) return clair_pdf_new(d, PDF_NULL);
    ClairPdfObj *o = clair_pdf_new(d, PDF_KW);
    o->s = clair_pdf_alloc(d, wl + 1);
    memcpy(o->s, w, wl);
    o->n = wl;
    return o;
}

static ClairPdfObj *clair_pdf_get(ClairPdfDoc *d, int num);

static ClairPdfObj *clair_pdf_res(ClairPdfDoc *d, ClairPdfObj *o) {
    for (int k = 0; o && o->t == PDF_REF && k < 32; k++) o = clair_pdf_get(d, (int)o->i);
    return o && o->t != PDF_REF ? o : NULL;
}

static ClairPdfObj *clair_pdf_key(ClairPdfDoc *d, ClairPdfObj *dict, const char *key) {
    if (dict && dict->t == PDF_STREAM) dict = dict->v[0];
    if (!dict || dict->t != PDF_DICT) return NULL;
    for (size_t i = 0; i < dict->n; i++) if (strcmp(dict->k[i], key) == 0) return clair_pdf_res(d, dict->v[i]);
    return NULL;
}

static int clair_pdf_is_name(ClairPdfObj *o, const char *name) { return o && o->t == PDF_NAME && strcmp((char *)o->s, name) == 0; }

static double clair_pdf_num(ClairPdfObj *o, double otherwise) {
    if (!o) return otherwise;
    if (o->t == PDF_INT) return (double)o->i;
    if (o->t == PDF_REAL) return o->r;
    return otherwise;
}

/* a number of the file as an integer, kept in [lo, hi] (a float too big for an int is undefined in C) */
static long long clair_pdf_clamp(double v, long long lo, long long hi) {
    if (!(v >= (double)lo)) return lo;
    if (v >= (double)hi) return hi;
    return (long long)v;
}

static long long clair_pdf_int(ClairPdfDoc *d, ClairPdfObj *dict, const char *key, long long otherwise) {
    ClairPdfObj *o = clair_pdf_key(d, dict, key);
    if (o && o->t == PDF_INT) return o->i;
    if (o && o->t == PDF_REAL) return clair_pdf_clamp(o->r, -100000000000000LL, 100000000000000LL);
    return otherwise;
}

/* ------------------------------------------------------------------ */
/* Encryption: the key of the file (an empty user password)           */
/* ------------------------------------------------------------------ */

static const unsigned char clair_pdf_pad[32] = { 0x28, 0xBF, 0x4E, 0x5E, 0x4E, 0x75, 0x8A, 0x41, 0x64, 0x00, 0x4E, 0x56, 0xFF, 0xFA, 0x01, 0x08,
                                                 0x2E, 0x2E, 0x00, 0xB6, 0xD0, 0x68, 0x3E, 0x80, 0x2F, 0x0C, 0xA9, 0xFE, 0x64, 0x53, 0x69, 0x7A };

/* the hash of R6 (ISO 32000-2, 7.6.4.3.4), the password empty */
static void clair_pdf_hash6(const unsigned char *salt, unsigned char out[32]) {
    unsigned char k[64];
    int klen = 32;
    clair_pdf_sha256(salt, 8, k);
    unsigned char *k1 = malloc(64 * (64 + 48));
    if (!k1) return;
    for (int round = 0;; round++) {
        size_t one = (size_t)klen, n = one * 64;
        for (int r = 0; r < 64; r++) memcpy(k1 + one * (size_t)r, k, one);
        unsigned char iv[16];
        memcpy(iv, k + 16, 16);
        clair_pdf_aes_cbc(k, 16, iv, k1, n, 0, 0);
        int sum = 0;
        for (int i = 0; i < 16; i++) sum += k1[i];
        int which = sum % 3;
        if (which == 0) { clair_pdf_sha256(k1, n, k); klen = 32; }
        else if (which == 1) { clair_pdf_sha512(k1, n, k, 48); klen = 48; }
        else { clair_pdf_sha512(k1, n, k, 64); klen = 64; }
        if (round >= 63 && k1[n - 1] <= round - 31) break;     /* after 64 rounds at least, as the last byte says */
    }
    free(k1);
    memcpy(out, k, 32);
}

static void clair_pdf_setup_crypt(ClairPdfDoc *d, ClairPdfObj *enc) {
    if (!enc || enc->t != PDF_DICT) return;
    if (!clair_pdf_is_name(clair_pdf_key(d, enc, "Filter"), "Standard"))
        clair_pdf_fail(d, "this PDF is encrypted with a method Clair does not know (not the standard one)");
    int v = (int)clair_pdf_int(d, enc, "V", 0), r = (int)clair_pdf_int(d, enc, "R", 2);
    ClairPdfObj *o = clair_pdf_key(d, enc, "O"), *u = clair_pdf_key(d, enc, "U");
    if (!o || !u || o->t != PDF_STR || u->t != PDF_STR || o->n < 32 || u->n < 32) clair_pdf_fail(d, "this PDF is encrypted, and its encryption is broken");
    d->crypt = 1;
    d->crypt_str = d->crypt_stm = 1;
    if (v >= 4) {
        ClairPdfObj *cf = clair_pdf_key(d, enc, "CF"), *stmf = clair_pdf_key(d, enc, "StmF"), *strf = clair_pdf_key(d, enc, "StrF");
        const char *names[2] = { stmf && stmf->t == PDF_NAME ? (char *)stmf->s : "Identity", strf && strf->t == PDF_NAME ? (char *)strf->s : "Identity" };
        for (int which = 0; which < 2; which++) {
            int kind = 0;
            if (strcmp(names[which], "Identity") != 0) {
                ClairPdfObj *f = clair_pdf_key(d, cf, names[which]);
                ClairPdfObj *cfm = clair_pdf_key(d, f, "CFM");
                if (clair_pdf_is_name(cfm, "AESV2")) kind = 2;
                else if (clair_pdf_is_name(cfm, "AESV3")) kind = 3;
                else if (clair_pdf_is_name(cfm, "None")) kind = 0;
                else kind = 1;
            }
            if (which == 0) d->crypt_stm = kind; else d->crypt_str = kind;
            if (kind) d->crypt = kind;
        }
    }
    if (r >= 5) {                                              /* AES-256: SHA-256, or the hash of R6 */
        ClairPdfObj *ue = clair_pdf_key(d, enc, "UE");
        if (!ue || ue->t != PDF_STR || ue->n < 32 || u->n < 48) clair_pdf_fail(d, "this PDF is encrypted, and its encryption is broken");
        unsigned char h[32];
        if (r == 5) clair_pdf_sha256(u->s + 32, 8, h); else clair_pdf_hash6(u->s + 32, h);
        if (memcmp(h, u->s, 32) != 0) clair_pdf_fail(d, "this PDF is protected by a password: Clair cannot open it");
        if (r == 5) clair_pdf_sha256(u->s + 40, 8, h); else clair_pdf_hash6(u->s + 40, h);
        unsigned char key[32], zero[16] = { 0 };
        memcpy(key, ue->s, 32);
        clair_pdf_aes_cbc(h, 32, zero, key, 32, 1, 0);
        memcpy(d->key, key, 32);
        d->keylen = 32;
        return;
    }
    long long p = clair_pdf_int(d, enc, "P", 0);
    int len = (int)(r == 2 ? 5 : clair_pdf_int(d, enc, "Length", 40) / 8);
    if (len < 5 || len > 16) len = r == 2 ? 5 : 16;
    ClairPdfObj *ids = clair_pdf_key(d, d->trailer, "ID");
    ClairPdfObj *id0 = ids && ids->t == PDF_ARR && ids->n > 0 ? clair_pdf_res(d, ids->v[0]) : NULL;
    ClairPdfObj *em = clair_pdf_key(d, enc, "EncryptMetadata");
    unsigned char buf[32 + 32 + 4 + 256 + 4];
    size_t n = 0;
    memcpy(buf, clair_pdf_pad, 32); n += 32;
    memcpy(buf + n, o->s, 32); n += 32;
    for (int i = 0; i < 4; i++) buf[n++] = (unsigned char)((unsigned long long)p >> (8 * i));
    if (id0 && id0->t == PDF_STR) {
        size_t k = id0->n > 256 ? 256 : id0->n;
        memcpy(buf + n, id0->s, k);
        n += k;
    }
    if (r >= 4 && em && em->t == PDF_BOOL && !em->i) { memset(buf + n, 0xFF, 4); n += 4; }
    unsigned char h[16];
    clair_pdf_md5(buf, n, h);
    if (r >= 3) for (int i = 0; i < 50; i++) clair_pdf_md5(h, (size_t)len, h);
    memcpy(d->key, h, (size_t)len);
    d->keylen = len;
    /* the empty password is the right one: U checks it */
    unsigned char check[32];
    if (r == 2) {
        memcpy(check, clair_pdf_pad, 32);
        clair_pdf_rc4(d->key, len, check, 32);
        if (memcmp(check, u->s, 32) != 0) clair_pdf_fail(d, "this PDF is protected by a password: Clair cannot open it");
    } else {
        unsigned char b2[32 + 256];
        size_t m = 32;
        memcpy(b2, clair_pdf_pad, 32);
        if (id0 && id0->t == PDF_STR) {
            size_t k = id0->n > 256 ? 256 : id0->n;
            memcpy(b2 + m, id0->s, k);
            m += k;
        }
        clair_pdf_md5(b2, m, check);
        for (int i = 0; i < 20; i++) {
            unsigned char k2[16];
            for (int j = 0; j < len; j++) k2[j] = (unsigned char)(d->key[j] ^ i);
            clair_pdf_rc4(k2, len, check, 16);
        }
        if (memcmp(check, u->s, 16) != 0) clair_pdf_fail(d, "this PDF is protected by a password: Clair cannot open it");
    }
}

/* the bytes of a string or a stream of the object num, decrypted (in place); gives their new length */
static size_t clair_pdf_decrypt(ClairPdfDoc *d, int kind, int num, int gen, unsigned char *s, size_t n) {
    if (!kind || !n) return n;
    if (kind == 3) return clair_pdf_aes_cbc(d->key, 32, NULL, s, n, 1, 1);
    unsigned char buf[16 + 5 + 4], key[16];
    memcpy(buf, d->key, (size_t)d->keylen);
    size_t m = (size_t)d->keylen;
    buf[m++] = (unsigned char)num; buf[m++] = (unsigned char)(num >> 8); buf[m++] = (unsigned char)(num >> 16);
    buf[m++] = (unsigned char)gen; buf[m++] = (unsigned char)(gen >> 8);
    if (kind == 2) { memcpy(buf + m, "sAlT", 4); m += 4; }
    clair_pdf_md5(buf, m, key);
    int kl = d->keylen + 5 > 16 ? 16 : d->keylen + 5;
    if (kind == 2) return clair_pdf_aes_cbc(key, 16, NULL, s, n, 1, 1);
    clair_pdf_rc4(key, kl, s, n);
    return n;
}

static void clair_pdf_decrypt_strings(ClairPdfDoc *d, ClairPdfObj *o, int num, int gen, int depth) {
    if (!o || depth > 32) return;
    if (o->t == PDF_STR) {
        o->n = clair_pdf_decrypt(d, d->crypt_str, num, gen, o->s, o->n);
    } else if (o->t == PDF_ARR || o->t == PDF_DICT) {
        for (size_t i = 0; i < o->n; i++) clair_pdf_decrypt_strings(d, o->v[i], num, gen, depth + 1);
    } else if (o->t == PDF_STREAM) {
        clair_pdf_decrypt_strings(d, o->v[0], num, gen, depth + 1);
    }
}

/* ------------------------------------------------------------------ */
/* The objects of the file                                            */
/* ------------------------------------------------------------------ */

static void clair_pdf_grow_table(ClairPdfDoc *d, int num) {
    if (num < d->nobj) return;
    if (num > 8000000) clair_pdf_fail(d, "the PDF has too many objects");
    int n = d->nobj ? d->nobj : 64;
    while (n <= num) n *= 2;
    unsigned char *t = calloc((size_t)n, 1);
    size_t *off = calloc((size_t)n, sizeof(size_t));
    int *idx = calloc((size_t)n, sizeof(int));
    ClairPdfObj **cache = calloc((size_t)n, sizeof(ClairPdfObj *));
    unsigned char *loading = calloc((size_t)n, 1);
    if (!t || !off || !idx || !cache || !loading) {
        free(t); free(off); free(idx); free(cache); free(loading);
        clair_pdf_fail(d, "out of memory");
    }
    if (d->nobj) {
        memcpy(t, d->xtype, (size_t)d->nobj);
        memcpy(off, d->xoff, (size_t)d->nobj * sizeof(size_t));
        memcpy(idx, d->xidx, (size_t)d->nobj * sizeof(int));
        memcpy(cache, d->cache, (size_t)d->nobj * sizeof(ClairPdfObj *));
        memcpy(loading, d->loading, (size_t)d->nobj);
    }
    free(d->xtype); free(d->xoff); free(d->xidx); free(d->cache); free(d->loading);
    d->xtype = t; d->xoff = off; d->xidx = idx; d->cache = cache; d->loading = loading;
    d->nobj = n;
}

static void clair_pdf_set(ClairPdfDoc *d, int num, int type, size_t off, int idx, int override) {
    if (num <= 0) return;
    clair_pdf_grow_table(d, num);
    if (d->xtype[num] && !override) return;
    d->xtype[num] = (unsigned char)type;
    d->xoff[num] = off;
    d->xidx[num] = idx;
}

static size_t clair_pdf_find(const unsigned char *p, size_t n, size_t from, const char *what) {
    size_t wl = strlen(what);
    for (size_t i = from; i + wl <= n; i++) if (p[i] == (unsigned char)what[0] && memcmp(p + i, what, wl) == 0) return i;
    return (size_t)-1;
}

/* the stream after its dictionary, at L (after "stream") */
static ClairPdfObj *clair_pdf_stream_at(ClairPdfDoc *d, ClairPdfLex *L, ClairPdfObj *dict, int num) {
    size_t i = L->i;
    if (i < L->n && L->p[i] == '\r') i++;
    if (i < L->n && L->p[i] == '\n') i++;
    ClairPdfObj *lo = NULL;
    for (size_t k = 0; k < dict->n; k++) if (strcmp(dict->k[k], "Length") == 0) lo = dict->v[k];
    long long len = -1;
    if (lo && lo->t == PDF_INT) len = lo->i;
    else if (lo && lo->t == PDF_REF && (int)lo->i != num) {
        ClairPdfObj *r = clair_pdf_res(d, lo);
        if (r && r->t == PDF_INT) len = r->i;
    }
    int ok = len >= 0 && (size_t)len <= L->n - i;
    if (ok) {                                          /* "endstream" must follow */
        size_t e = i + (size_t)len;
        while (e < L->n && clair_pdf_ws(L->p[e])) e++;
        ok = e + 9 <= L->n && memcmp(L->p + e, "endstream", 9) == 0;
    }
    if (!ok) {
        size_t e = clair_pdf_find(L->p, L->n, i, "endstream");
        if (e == (size_t)-1) e = L->n;
        size_t end = e;
        if (end > i && L->p[end - 1] == '\n') end--;
        if (end > i && L->p[end - 1] == '\r') end--;
        len = (long long)(end - i);
    }
    ClairPdfObj *s = clair_pdf_new(d, PDF_STREAM);
    s->v = clair_pdf_alloc(d, sizeof(ClairPdfObj *));
    s->v[0] = dict;
    s->buf = L->p;
    s->off = i;
    s->len = (size_t)len;
    s->num = num;
    L->i = i + (size_t)len;
    return s;
}

/* "12 0 obj ... endobj" at off: its object (num is checked when given) */
static ClairPdfObj *clair_pdf_object_at(ClairPdfDoc *d, size_t off, int num, int *gen) {
    if (off >= d->size) return NULL;
    ClairPdfLex L = { d->data, d->size, off };
    const unsigned char *w;
    size_t l1 = clair_pdf_word(&L, &w);
    int real;
    if (!l1 || !clair_pdf_is_number(w, l1, &real) || real) return NULL;
    if (num >= 0 && clair_pdf_atoll(w, l1) != num) return NULL;
    int n = (int)clair_pdf_atoll(w, l1);
    size_t l2 = clair_pdf_word(&L, &w);
    if (!l2 || !clair_pdf_is_number(w, l2, &real) || real) return NULL;
    *gen = (int)clair_pdf_atoll(w, l2);
    size_t l3 = clair_pdf_word(&L, &w);
    if (l3 != 3 || memcmp(w, "obj", 3) != 0) return NULL;
    ClairPdfObj *o = clair_pdf_parse(d, &L, 0, 1);
    if (!o) return &clair_pdf_null_obj;
    if (o->t == PDF_DICT) {
        size_t save = L.i;
        size_t l4 = clair_pdf_word(&L, &w);
        if (l4 == 6 && memcmp(w, "stream", 6) == 0) return clair_pdf_stream_at(d, &L, o, n);
        L.i = save;
    }
    return o;
}

/* when the xref is broken: every "n g obj" of the file, the last one winning */
static void clair_pdf_scan(ClairPdfDoc *d) {
    if (d->scanned) return;
    d->scanned = 1;
    const unsigned char *p = d->data;
    size_t n = d->size;
    for (size_t i = 0; i + 3 <= n; i++) {
        if (p[i] != 'o' || p[i + 1] != 'b' || p[i + 2] != 'j') continue;
        if (i + 3 < n && !clair_pdf_ws(p[i + 3]) && !clair_pdf_delim(p[i + 3])) continue;
        size_t j = i;
        while (j > 0 && clair_pdf_ws(p[j - 1])) j--;
        size_t ge = j;
        while (j > 0 && p[j - 1] >= '0' && p[j - 1] <= '9') j--;
        if (j == ge) continue;
        while (j > 0 && clair_pdf_ws(p[j - 1])) j--;
        size_t ne = j;
        while (j > 0 && p[j - 1] >= '0' && p[j - 1] <= '9') j--;
        if (j == ne) continue;
        if (j > 0 && !clair_pdf_ws(p[j - 1]) && !clair_pdf_delim(p[j - 1])) continue;
        int num = (int)clair_pdf_atoll(p + j, ne - j);
        if (num > 0 && num < 8000000) {
            clair_pdf_grow_table(d, num);
            if (d->xtype[num] != 2) { clair_pdf_set(d, num, 1, j, 0, 1); d->cache[num] = NULL; }
        }
    }
    if (!d->trailer || !clair_pdf_key(d, d->trailer, "Root")) {
        size_t at = 0, last = (size_t)-1;
        while ((at = clair_pdf_find(p, n, at, "trailer")) != (size_t)-1) { last = at; at += 7; }
        if (last != (size_t)-1) {
            ClairPdfLex L = { p, n, last + 7 };
            ClairPdfObj *t = clair_pdf_parse(d, &L, 0, 1);
            if (t && t->t == PDF_DICT) d->trailer = t;
        }
    }
}

static unsigned char *clair_pdf_stream_data(ClairPdfDoc *d, ClairPdfObj *s, size_t *len, int *ok);

/* the object streams, decoded once */
static ClairPdfObj *clair_pdf_from_objstm(ClairPdfDoc *d, int stm, int idx, int num) {
    unsigned char *data = NULL;
    size_t len = 0;
    for (int i = 0; i < d->nstm; i++) if (d->stm_num[i] == stm) { data = d->stm_data[i]; len = d->stm_len[i]; }
    ClairPdfObj *s = clair_pdf_get(d, stm);
    if (!s || s->t != PDF_STREAM) return NULL;
    if (!data) {
        int ok;
        data = clair_pdf_stream_data(d, s, &len, &ok);
        if (d->nstm == d->capstm) {
            int cap = d->capstm ? d->capstm * 2 : 16;
            int *n2 = realloc(d->stm_num, (size_t)cap * sizeof(int));
            if (n2) d->stm_num = n2;
            unsigned char **d2 = realloc(d->stm_data, (size_t)cap * sizeof(unsigned char *));
            if (d2) d->stm_data = d2;
            size_t *l2 = realloc(d->stm_len, (size_t)cap * sizeof(size_t));
            if (l2) d->stm_len = l2;
            if (!n2 || !d2 || !l2) clair_pdf_fail(d, "out of memory");
            d->capstm = cap;
        }
        d->stm_num[d->nstm] = stm;
        d->stm_data[d->nstm] = data;
        d->stm_len[d->nstm++] = len;
    }
    long long count = clair_pdf_int(d, s, "N", 0), first = clair_pdf_int(d, s, "First", 0);
    if (first < 0 || (size_t)first > len) return NULL;
    ClairPdfLex L = { data, len, 0 };
    for (long long k = 0; k < count; k++) {
        ClairPdfObj *on = clair_pdf_parse(d, &L, 0, 0), *oo = clair_pdf_parse(d, &L, 0, 0);
        if (!on || !oo || on->t != PDF_INT || oo->t != PDF_INT) return NULL;
        if ((k == idx || idx < 0) && on->i == num) {
            ClairPdfLex O = { data, len, (size_t)(first + oo->i) };
            return clair_pdf_parse(d, &O, 0, 1);
        }
    }
    return NULL;
}

static void clair_pdf_scan_objstm(ClairPdfDoc *d);

static ClairPdfObj *clair_pdf_get(ClairPdfDoc *d, int num) {
    if (num <= 0) return NULL;
    if (num >= d->nobj || !d->xtype[num]) {
        clair_pdf_scan(d);
        if (num >= d->nobj || !d->xtype[num]) clair_pdf_scan_objstm(d);
        if (num >= d->nobj || !d->xtype[num]) return NULL;
    }
    if (d->cache[num]) return d->cache[num];
    if (d->loading[num]) return NULL;                        /* an object made of itself */
    d->loading[num] = 1;
    ClairPdfObj *o = NULL;
    int gen = 0;
    if (d->xtype[num] == 2) {
        o = clair_pdf_from_objstm(d, (int)d->xoff[num], d->xidx[num], num);
        if (!o) o = clair_pdf_from_objstm(d, (int)d->xoff[num], -1, num);
    } else {
        o = clair_pdf_object_at(d, d->xoff[num], num, &gen);
        if (!o && !d->scanned) {                             /* the xref points to the wrong place */
            clair_pdf_scan(d);
            if (d->xtype[num] == 1) o = clair_pdf_object_at(d, d->xoff[num], num, &gen);
        }
        if (o && d->crypt && o != &clair_pdf_null_obj) {
            ClairPdfObj *type = o->t == PDF_STREAM || o->t == PDF_DICT ? clair_pdf_key(d, o, "Type") : NULL;
            if (num != d->enc_num && !clair_pdf_is_name(type, "XRef")) {
                clair_pdf_decrypt_strings(d, o, num, gen, 0);
                if (o->t == PDF_STREAM) o->gen = gen + 1;     /* its data: decrypted when read (gen + 1: to do) */
            }
        }
    }
    d->loading[num] = 0;
    d->cache[num] = o;
    return o;
}

/* when an object is nowhere: the object streams of the file give theirs */
static void clair_pdf_scan_objstm(ClairPdfDoc *d) {
    if (d->objstm_scanned) return;
    d->objstm_scanned = 1;
    int n = d->nobj;
    for (int num = 1; num < n; num++) {
        if (d->xtype[num] != 1) continue;
        ClairPdfObj *o = clair_pdf_get(d, num);
        if (!o || o->t != PDF_STREAM || !clair_pdf_is_name(clair_pdf_key(d, o, "Type"), "ObjStm")) continue;
        int ok;
        size_t len;
        unsigned char *data = clair_pdf_stream_data(d, o, &len, &ok);
        long long count = clair_pdf_int(d, o, "N", 0);
        ClairPdfLex L = { data, len, 0 };
        for (long long k = 0; k < count && k < 1000000; k++) {
            ClairPdfObj *on = clair_pdf_parse(d, &L, 0, 0), *oo = clair_pdf_parse(d, &L, 0, 0);
            if (!on || !oo || on->t != PDF_INT || oo->t != PDF_INT) break;
            if (on->i > 0 && on->i < 8000000) {
                clair_pdf_grow_table(d, (int)on->i);
                if (!d->xtype[on->i]) clair_pdf_set(d, (int)on->i, 2, (size_t)num, (int)k, 0);
            }
        }
    }
}

/* the decoded data of a stream (ok: 0 when a filter is an image's or unknown) */
static unsigned char *clair_pdf_stream_data(ClairPdfDoc *d, ClairPdfObj *s, size_t *len, int *ok) {
    *ok = 1;
    ClairPdfBuf cur = { 0 };
    if (s->off > d->size && s->buf == d->data) { *len = 0; return (unsigned char *)""; }
    clair_pdf_buf_add(&cur, s->buf + s->off, s->len);
    if (!cur.p) clair_pdf_buf_add(&cur, "", 0);
    if (s->gen > 0 && d->crypt && d->crypt_stm) cur.n = clair_pdf_decrypt(d, d->crypt_stm, s->num, s->gen - 1, cur.p, cur.n);
    ClairPdfObj *filter = clair_pdf_key(d, s, "Filter"), *parms = clair_pdf_key(d, s, "DecodeParms");
    if (!parms) parms = clair_pdf_key(d, s, "DP");
    if (!filter) filter = clair_pdf_key(d, s, "F");
    size_t nf = filter ? (filter->t == PDF_ARR ? filter->n : 1) : 0;
    for (size_t f = 0; f < nf; f++) {
        ClairPdfObj *fo = filter->t == PDF_ARR ? clair_pdf_res(d, filter->v[f]) : filter;
        ClairPdfObj *po = parms && parms->t == PDF_ARR ? (f < parms->n ? clair_pdf_res(d, parms->v[f]) : NULL) : parms;
        if (!fo || fo->t != PDF_NAME) break;
        const char *name = (const char *)fo->s;
        ClairPdfBuf out = { 0 };
        size_t max = (size_t)512 << 20;
        if (strcmp(name, "FlateDecode") == 0 || strcmp(name, "Fl") == 0) {
            clair_pdf_inflate(cur.p, cur.n, &out, max);
        } else if (strcmp(name, "LZWDecode") == 0 || strcmp(name, "LZW") == 0) {
            clair_pdf_lzw(cur.p, cur.n, &out, (int)clair_pdf_int(d, po, "EarlyChange", 1), max);
        } else if (strcmp(name, "ASCIIHexDecode") == 0 || strcmp(name, "AHx") == 0) {
            clair_pdf_ascii_hex(cur.p, cur.n, &out);
        } else if (strcmp(name, "ASCII85Decode") == 0 || strcmp(name, "A85") == 0) {
            clair_pdf_ascii85(cur.p, cur.n, &out);
        } else if (strcmp(name, "RunLengthDecode") == 0 || strcmp(name, "RL") == 0) {
            clair_pdf_run_length(cur.p, cur.n, &out);
        } else if (strcmp(name, "Crypt") == 0) {
            clair_pdf_buf_add(&out, cur.p, cur.n);
        } else {
            *ok = 0;                                  /* DCT, JPX, CCITT, JBIG2: an image */
            free(out.p);
            break;
        }
        if (!out.p) clair_pdf_buf_add(&out, "", 0);
        if (po && (strcmp(name, "FlateDecode") == 0 || strcmp(name, "Fl") == 0 || strcmp(name, "LZWDecode") == 0 || strcmp(name, "LZW") == 0)) {
            clair_pdf_predict(&out, (int)clair_pdf_int(d, po, "Predictor", 1), (int)clair_pdf_int(d, po, "Colors", 1),
                              (int)clair_pdf_int(d, po, "BitsPerComponent", 8), (int)clair_pdf_int(d, po, "Columns", 1));
        }
        free(cur.p);
        cur = out;
    }
    *len = cur.n;
    if (!clair_pdf_buf_room(&cur, 1)) { free(cur.p); clair_pdf_fail(d, "out of memory"); }
    cur.p[cur.n] = 0;
    return clair_pdf_keep(d, cur.p);
}

/* ------------------------------------------------------------------ */
/* The cross-reference tables and streams                             */
/* ------------------------------------------------------------------ */

static int clair_pdf_xref_at(ClairPdfDoc *d, size_t off, ClairPdfObj **trailer) {
    ClairPdfLex L = { d->data, d->size, off };
    const unsigned char *w;
    size_t save = L.i;
    size_t wl = clair_pdf_word(&L, &w);
    if (wl == 4 && memcmp(w, "xref", 4) == 0) {
        for (;;) {
            save = L.i;
            const unsigned char *a, *b;
            size_t la = clair_pdf_word(&L, &a);
            int real;
            if (!la || !clair_pdf_is_number(a, la, &real) || real) { L.i = save; break; }
            size_t lb = clair_pdf_word(&L, &b);
            if (!lb || !clair_pdf_is_number(b, lb, &real) || real) return 0;
            long long start = clair_pdf_atoll(a, la), count = clair_pdf_atoll(b, lb);
            if (start < 0 || count < 0 || count > 8000000) return 0;
            for (long long k = 0; k < count; k++) {
                const unsigned char *e1, *e2, *e3;
                size_t l1 = clair_pdf_word(&L, &e1), l2 = clair_pdf_word(&L, &e2), l3 = clair_pdf_word(&L, &e3);
                if (!l1 || !l2 || l3 != 1) return 0;
                int num = (int)(start + k);
                if (e3[0] == 'n' && num > 0) {
                    long long o = clair_pdf_atoll(e1, l1);
                    if (o > 0 && (size_t)o < d->size) clair_pdf_set(d, num, 1, (size_t)o, 0, 0);
                } else if (num > 0 && num < 8000000) {
                    clair_pdf_grow_table(d, num);
                    if (!d->xtype[num]) d->xtype[num] = 3;       /* free: newer than the older tables */
                }
            }
        }
        wl = clair_pdf_word(&L, &w);
        if (wl != 7 || memcmp(w, "trailer", 7) != 0) return 0;
        ClairPdfObj *t = clair_pdf_parse(d, &L, 0, 1);
        if (!t || t->t != PDF_DICT) return 0;
        *trailer = t;
        long long xs = clair_pdf_int(d, t, "XRefStm", -1);         /* a hybrid file */
        if (xs > 0 && (size_t)xs < d->size) {
            ClairPdfObj *t2 = NULL;
            clair_pdf_xref_at(d, (size_t)xs, &t2);
        }
        return 1;
    }
    L.i = save;
    int gen;
    ClairPdfObj *s = clair_pdf_object_at(d, off, -1, &gen);
    if (!s || s->t != PDF_STREAM || !clair_pdf_is_name(clair_pdf_key(d, s, "Type"), "XRef")) return 0;
    ClairPdfObj *wo = clair_pdf_key(d, s, "W");
    if (!wo || wo->t != PDF_ARR || wo->n < 3) return 0;
    int wd[3];
    for (int k = 0; k < 3; k++) {
        wd[k] = (int)clair_pdf_clamp(clair_pdf_num(clair_pdf_res(d, wo->v[k]), 0), -1, 9);
        if (wd[k] < 0 || wd[k] > 8) return 0;
    }
    int ok;
    size_t len;
    unsigned char *data = clair_pdf_stream_data(d, s, &len, &ok);
    ClairPdfObj *index = clair_pdf_key(d, s, "Index");
    long long size = clair_pdf_int(d, s, "Size", 0);
    size_t row = (size_t)(wd[0] + wd[1] + wd[2]), pos = 0;
    if (row == 0) return 0;
    size_t pairs = index && index->t == PDF_ARR ? index->n / 2 : 1;
    for (size_t pi = 0; pi < pairs; pi++) {
        long long start = 0, count = size;
        if (index && index->t == PDF_ARR) {
            start = clair_pdf_clamp(clair_pdf_num(clair_pdf_res(d, index->v[2 * pi]), 0), 0, 8000000);
            count = clair_pdf_clamp(clair_pdf_num(clair_pdf_res(d, index->v[2 * pi + 1]), 0), 0, 8000000);
        }
        for (long long k = 0; k < count && pos + row <= len; k++, pos += row) {
            unsigned long long f[3] = { 1, 0, 0 };
            size_t q = pos;
            for (int c = 0; c < 3; c++) {
                if (wd[c] == 0) continue;
                unsigned long long v = 0;
                for (int b = 0; b < wd[c]; b++) v = (v << 8) | data[q++];
                f[c] = v;
            }
            int num = (int)(start + k);
            if (num <= 0 || num >= 8000000) continue;
            if (f[0] == 1 && f[1] < d->size) clair_pdf_set(d, num, 1, (size_t)f[1], 0, 0);
            else if (f[0] == 2) clair_pdf_set(d, num, 2, (size_t)f[1], (int)f[2], 0);
            else if (f[0] == 0) { clair_pdf_grow_table(d, num); if (!d->xtype[num]) d->xtype[num] = 3; }
        }
    }
    *trailer = s->v[0];
    return 1;
}

static void clair_pdf_read_xref(ClairPdfDoc *d) {
    size_t from = d->size > 2048 ? d->size - 2048 : 0, at = (size_t)-1, k = from;
    while ((k = clair_pdf_find(d->data, d->size, k, "startxref")) != (size_t)-1) { at = k; k += 9; }
    int ok = 0;
    if (at != (size_t)-1) {
        ClairPdfLex L = { d->data, d->size, at + 9 };
        ClairPdfObj *o = clair_pdf_parse(d, &L, 0, 0);
        size_t off = o && o->t == PDF_INT && o->i > 0 ? (size_t)o->i : 0;
        size_t seen[64];
        int nseen = 0;
        while (off > 0 && off < d->size && nseen < 64) {
            int loop = 0;
            for (int i = 0; i < nseen; i++) loop |= seen[i] == off;
            if (loop) break;
            seen[nseen++] = off;
            ClairPdfObj *t = NULL;
            if (!clair_pdf_xref_at(d, off, &t)) {
                ok = 0;
                break;
            }
            if (!d->trailer) d->trailer = t;
            ok = 1;
            long long prev = clair_pdf_int(d, t, "Prev", -1);
            off = prev > 0 ? (size_t)prev : 0;
        }
    }
    for (int i = 0; i < d->nobj; i++) if (d->xtype[i] == 3) d->xtype[i] = 0;
    if (!ok || !d->trailer || !clair_pdf_key(d, d->trailer, "Root")) {
        d->scanned = 0;
        clair_pdf_scan(d);
    }
}

/* ------------------------------------------------------------------ */
/* Fonts: from codes to Unicode, and their widths                     */
/* ------------------------------------------------------------------ */

/* glyph names (Adobe Glyph List): the Latin ones, enough for French and its neighbours */
static const struct { const char *name; unsigned short u; } clair_pdf_glyphs[] = {
    { "A", 0x41 }, { "AE", 0xC6 }, { "Aacute", 0xC1 }, { "Abreve", 0x102 }, { "Acircumflex", 0xC2 }, { "Adieresis", 0xC4 }, { "Agrave", 0xC0 },
    { "Amacron", 0x100 }, { "Aogonek", 0x104 }, { "Aring", 0xC5 }, { "Atilde", 0xC3 }, { "B", 0x42 }, { "C", 0x43 }, { "Cacute", 0x106 },
    { "Ccaron", 0x10C }, { "Ccedilla", 0xC7 }, { "D", 0x44 }, { "Dcaron", 0x10E }, { "Dcroat", 0x110 }, { "E", 0x45 }, { "Eacute", 0xC9 },
    { "Ecaron", 0x11A }, { "Ecircumflex", 0xCA }, { "Edieresis", 0xCB }, { "Edotaccent", 0x116 }, { "Egrave", 0xC8 }, { "Emacron", 0x112 },
    { "Eogonek", 0x118 }, { "Eth", 0xD0 }, { "Euro", 0x20AC }, { "F", 0x46 }, { "G", 0x47 }, { "Gbreve", 0x11E }, { "H", 0x48 }, { "I", 0x49 },
    { "Iacute", 0xCD }, { "Icircumflex", 0xCE }, { "Idieresis", 0xCF }, { "Idotaccent", 0x130 }, { "Igrave", 0xCC }, { "J", 0x4A }, { "K", 0x4B },
    { "L", 0x4C }, { "Lacute", 0x139 }, { "Lcaron", 0x13D }, { "Lslash", 0x141 }, { "M", 0x4D }, { "N", 0x4E }, { "Nacute", 0x143 },
    { "Ncaron", 0x147 }, { "Ntilde", 0xD1 }, { "O", 0x4F }, { "OE", 0x152 }, { "Oacute", 0xD3 }, { "Ocircumflex", 0xD4 }, { "Odieresis", 0xD6 },
    { "Ograve", 0xD2 }, { "Ohungarumlaut", 0x150 }, { "Omacron", 0x14C }, { "Oslash", 0xD8 }, { "Otilde", 0xD5 }, { "P", 0x50 }, { "Q", 0x51 },
    { "R", 0x52 }, { "Racute", 0x154 }, { "Rcaron", 0x158 }, { "S", 0x53 }, { "Sacute", 0x15A }, { "Scaron", 0x160 }, { "Scedilla", 0x15E },
    { "T", 0x54 }, { "Tcaron", 0x164 }, { "Thorn", 0xDE }, { "U", 0x55 }, { "Uacute", 0xDA }, { "Ucircumflex", 0xDB }, { "Udieresis", 0xDC },
    { "Ugrave", 0xD9 }, { "Uhungarumlaut", 0x170 }, { "Umacron", 0x16A }, { "Uogonek", 0x172 }, { "Uring", 0x16E }, { "V", 0x56 }, { "W", 0x57 },
    { "X", 0x58 }, { "Y", 0x59 }, { "Yacute", 0xDD }, { "Ydieresis", 0x178 }, { "Z", 0x5A }, { "Zacute", 0x179 }, { "Zcaron", 0x17D },
    { "Zdotaccent", 0x17B }, { "a", 0x61 }, { "aacute", 0xE1 }, { "abreve", 0x103 }, { "acircumflex", 0xE2 }, { "acute", 0xB4 },
    { "adieresis", 0xE4 }, { "ae", 0xE6 }, { "agrave", 0xE0 }, { "amacron", 0x101 }, { "ampersand", 0x26 }, { "aogonek", 0x105 }, { "aring", 0xE5 },
    { "asciicircum", 0x5E }, { "asciitilde", 0x7E }, { "asterisk", 0x2A }, { "at", 0x40 }, { "atilde", 0xE3 }, { "b", 0x62 }, { "backslash", 0x5C },
    { "bar", 0x7C }, { "braceleft", 0x7B }, { "braceright", 0x7D }, { "bracketleft", 0x5B }, { "bracketright", 0x5D }, { "breve", 0x2D8 },
    { "brokenbar", 0xA6 }, { "bullet", 0x2022 }, { "c", 0x63 }, { "cacute", 0x107 }, { "caron", 0x2C7 }, { "ccaron", 0x10D }, { "ccedilla", 0xE7 },
    { "cedilla", 0xB8 }, { "cent", 0xA2 }, { "circumflex", 0x2C6 }, { "colon", 0x3A }, { "comma", 0x2C }, { "copyright", 0xA9 },
    { "currency", 0xA4 }, { "d", 0x64 }, { "dagger", 0x2020 }, { "daggerdbl", 0x2021 }, { "dcaron", 0x10F }, { "dcroat", 0x111 }, { "degree", 0xB0 },
    { "dieresis", 0xA8 }, { "divide", 0xF7 }, { "dollar", 0x24 }, { "dotaccent", 0x2D9 }, { "dotlessi", 0x131 }, { "e", 0x65 }, { "eacute", 0xE9 },
    { "ecaron", 0x11B }, { "ecircumflex", 0xEA }, { "edieresis", 0xEB }, { "edotaccent", 0x117 }, { "egrave", 0xE8 }, { "eight", 0x38 },
    { "ellipsis", 0x2026 }, { "emacron", 0x113 }, { "emdash", 0x2014 }, { "endash", 0x2013 }, { "eogonek", 0x119 }, { "equal", 0x3D }, { "eth", 0xF0 },
    { "exclam", 0x21 }, { "exclamdown", 0xA1 }, { "f", 0x66 }, { "ff", 0xFB00 }, { "ffi", 0xFB03 }, { "ffl", 0xFB04 }, { "fi", 0xFB01 },
    { "five", 0x35 }, { "fl", 0xFB02 }, { "florin", 0x192 }, { "four", 0x34 }, { "fraction", 0x2044 }, { "g", 0x67 }, { "gbreve", 0x11F },
    { "germandbls", 0xDF }, { "grave", 0x60 }, { "greater", 0x3E }, { "guillemotleft", 0xAB }, { "guillemotright", 0xBB }, { "guilsinglleft", 0x2039 },
    { "guilsinglright", 0x203A }, { "h", 0x68 }, { "hungarumlaut", 0x2DD }, { "hyphen", 0x2D }, { "i", 0x69 }, { "iacute", 0xED },
    { "icircumflex", 0xEE }, { "idieresis", 0xEF }, { "igrave", 0xEC }, { "imacron", 0x12B }, { "iogonek", 0x12F }, { "j", 0x6A }, { "k", 0x6B },
    { "l", 0x6C }, { "lacute", 0x13A }, { "lcaron", 0x13E }, { "less", 0x3C }, { "logicalnot", 0xAC }, { "lslash", 0x142 }, { "m", 0x6D },
    { "macron", 0xAF }, { "minus", 0x2212 }, { "mu", 0xB5 }, { "multiply", 0xD7 }, { "n", 0x6E }, { "nacute", 0x144 }, { "nbspace", 0xA0 },
    { "ncaron", 0x148 }, { "nine", 0x39 }, { "ntilde", 0xF1 }, { "numbersign", 0x23 }, { "o", 0x6F }, { "oacute", 0xF3 }, { "ocircumflex", 0xF4 },
    { "odieresis", 0xF6 }, { "oe", 0x153 }, { "ogonek", 0x2DB }, { "ograve", 0xF2 }, { "ohungarumlaut", 0x151 }, { "omacron", 0x14D },
    { "one", 0x31 }, { "onehalf", 0xBD }, { "onequarter", 0xBC }, { "onesuperior", 0xB9 }, { "ordfeminine", 0xAA }, { "ordmasculine", 0xBA },
    { "oslash", 0xF8 }, { "otilde", 0xF5 }, { "p", 0x70 }, { "paragraph", 0xB6 }, { "parenleft", 0x28 }, { "parenright", 0x29 },
    { "percent", 0x25 }, { "period", 0x2E }, { "periodcentered", 0xB7 }, { "perthousand", 0x2030 }, { "plus", 0x2B }, { "plusminus", 0xB1 },
    { "q", 0x71 }, { "question", 0x3F }, { "questiondown", 0xBF }, { "quotedbl", 0x22 }, { "quotedblbase", 0x201E }, { "quotedblleft", 0x201C },
    { "quotedblright", 0x201D }, { "quoteleft", 0x2018 }, { "quoteright", 0x2019 }, { "quotesinglbase", 0x201A }, { "quotesingle", 0x27 },
    { "r", 0x72 }, { "racute", 0x155 }, { "rcaron", 0x159 }, { "registered", 0xAE }, { "ring", 0x2DA }, { "s", 0x73 }, { "sacute", 0x15B },
    { "scaron", 0x161 }, { "scedilla", 0x15F }, { "section", 0xA7 }, { "semicolon", 0x3B }, { "seven", 0x37 }, { "six", 0x36 }, { "slash", 0x2F },
    { "space", 0x20 }, { "sterling", 0xA3 }, { "t", 0x74 }, { "tcaron", 0x165 }, { "thorn", 0xFE }, { "three", 0x33 }, { "threequarters", 0xBE },
    { "threesuperior", 0xB3 }, { "tilde", 0x2DC }, { "trademark", 0x2122 }, { "two", 0x32 }, { "twosuperior", 0xB2 }, { "u", 0x75 },
    { "uacute", 0xFA }, { "ucircumflex", 0xFB }, { "udieresis", 0xFC }, { "ugrave", 0xF9 }, { "uhungarumlaut", 0x171 }, { "umacron", 0x16B },
    { "underscore", 0x5F }, { "uogonek", 0x173 }, { "uring", 0x16F }, { "v", 0x76 }, { "w", 0x77 }, { "x", 0x78 }, { "y", 0x79 },
    { "yacute", 0xFD }, { "ydieresis", 0xFF }, { "yen", 0xA5 }, { "z", 0x7A }, { "zacute", 0x17A }, { "zcaron", 0x17E }, { "zdotaccent", 0x17C },
    { "zero", 0x30 }, { "nbsp", 0xA0 }, { "uni00A0", 0xA0 }, { "sfthyphen", 0xAD }, { "periodcentered", 0xB7 }, { "commaaccent", 0x326 },
    { NULL, 0 } };

static unsigned clair_pdf_glyph_unicode(const char *name) {
    if (!name || !*name) return 0;
    char base[64];
    size_t n = 0;
    while (name[n] && name[n] != '.' && n < sizeof(base) - 1) { base[n] = name[n]; n++; }   /* "a.sc": a */
    base[n] = 0;
    if (n == 7 && strncmp(base, "uni", 3) == 0) {
        unsigned v = 0;
        for (int i = 3; i < 7; i++) { int h = clair_pdf_hexval(base[i]); if (h < 0) return 0; v = v * 16 + (unsigned)h; }
        return v;
    }
    if (n >= 5 && n <= 7 && base[0] == 'u') {
        unsigned v = 0;
        for (size_t i = 1; i < n; i++) { int h = clair_pdf_hexval(base[i]); if (h < 0) { v = 0; break; } v = v * 16 + (unsigned)h; }
        if (v) return v;
    }
    for (int i = 0; clair_pdf_glyphs[i].name; i++) if (strcmp(clair_pdf_glyphs[i].name, base) == 0) return clair_pdf_glyphs[i].u;
    return 0;
}

/* WinAnsiEncoding from 128 to 159 (the rest is Latin-1) */
static const unsigned short clair_pdf_win128[32] = { 0x20AC, 0, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0,
                                                      0x17D, 0, 0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A,
                                                      0x153, 0, 0x17E, 0x178 };
/* MacRomanEncoding from 128 */
static const unsigned short clair_pdf_mac128[128] = {
    0xC4, 0xC5, 0xC7, 0xC9, 0xD1, 0xD6, 0xDC, 0xE1, 0xE0, 0xE2, 0xE4, 0xE3, 0xE5, 0xE7, 0xE9, 0xE8, 0xEA, 0xEB, 0xED, 0xEC, 0xEE, 0xEF, 0xF1, 0xF3,
    0xF2, 0xF4, 0xF6, 0xF5, 0xFA, 0xF9, 0xFB, 0xFC, 0x2020, 0xB0, 0xA2, 0xA3, 0xA7, 0x2022, 0xB6, 0xDF, 0xAE, 0xA9, 0x2122, 0xB4, 0xA8, 0x2260, 0xC6,
    0xD8, 0x221E, 0xB1, 0x2264, 0x2265, 0xA5, 0xB5, 0x2202, 0x2211, 0x220F, 0x3C0, 0x222B, 0xAA, 0xBA, 0x3A9, 0xE6, 0xF8, 0xBF, 0xA1, 0xAC, 0x221A,
    0x192, 0x2248, 0x2206, 0xAB, 0xBB, 0x2026, 0xA0, 0xC0, 0xC3, 0xD5, 0x152, 0x153, 0x2013, 0x2014, 0x201C, 0x201D, 0x2018, 0x2019, 0xF7, 0x25CA,
    0xFF, 0x178, 0x2044, 0x20AC, 0x2039, 0x203A, 0xFB01, 0xFB02, 0x2021, 0xB7, 0x201A, 0x201E, 0x2030, 0xC2, 0xCA, 0xC1, 0xCB, 0xC8, 0xCD, 0xCE, 0xCF,
    0xCC, 0xD3, 0xD4, 0xF8FF, 0xD2, 0xDA, 0xDB, 0xD9, 0x131, 0x2C6, 0x2DC, 0xAF, 0x2D8, 0x2D9, 0x2DA, 0xB8, 0x2DD, 0x2DB, 0x2C7 };
/* StandardEncoding from 161 (0: none) */
static const unsigned short clair_pdf_std161[95] = {
    0xA1, 0xA2, 0xA3, 0x2044, 0xA5, 0x192, 0xA7, 0xA4, 0x27, 0x201C, 0xAB, 0x2039, 0x203A, 0xFB01, 0xFB02, 0, 0x2013, 0x2020, 0x2021, 0xB7, 0,
    0xB6, 0x2022, 0x201A, 0x201E, 0x201D, 0xBB, 0x2026, 0x2030, 0, 0xBF, 0, 0x60, 0xB4, 0x2C6, 0x2DC, 0xAF, 0x2D8, 0x2D9, 0xA8, 0, 0x2DA, 0xB8, 0,
    0x2DD, 0x2DB, 0x2C7, 0x2014, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xC6, 0, 0xAA, 0, 0, 0, 0, 0x141, 0xD8, 0x152, 0xBA, 0, 0, 0, 0, 0,
    0xE6, 0, 0, 0, 0x131, 0, 0, 0x142, 0xF8, 0x153, 0xDF, 0, 0, 0, 0 };

static unsigned clair_pdf_base_encoding(int which, int c) {
    if (which == 1) {                                  /* MacRoman */
        if (c >= 128) return clair_pdf_mac128[c - 128];
    } else if (which == 2) {                           /* Standard */
        if (c == 0x27) return 0x2019;
        if (c == 0x60) return 0x2018;
        if (c >= 161) return clair_pdf_std161[c - 161];
        if (c >= 127) return 0;
    } else {                                           /* WinAnsi */
        if (c >= 128 && c < 160) return clair_pdf_win128[c - 128];
        if (c == 127) return 0;
    }
    if (c < 32) return 0;
    return (unsigned)c;
}

/* the widths of the standard fonts from 32 to 126 (their AFM files): Helvetica, Helvetica-Bold, Times-Roman, Times-Bold */
static const unsigned short clair_pdf_std_widths[4][95] = {
    { 278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556, 556, 556, 556, 556, 556, 556, 556, 278, 278, 584,
      584, 584, 556, 1015, 667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833, 722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667,
      667, 611, 278, 278, 278, 469, 556, 333, 556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500, 222, 833, 556, 556, 556, 556, 333, 500, 278, 556,
      500, 722, 500, 500, 500, 334, 260, 334, 584 },
    { 278, 333, 474, 556, 556, 889, 722, 238, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556, 556, 556, 556, 556, 556, 556, 556, 333, 333, 584,
      584, 584, 611, 975, 722, 722, 722, 722, 667, 611, 778, 722, 278, 556, 722, 611, 833, 722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667,
      667, 611, 333, 278, 333, 584, 556, 333, 556, 611, 556, 611, 556, 333, 611, 611, 278, 278, 556, 278, 889, 611, 611, 611, 611, 389, 556, 333, 611,
      556, 778, 556, 556, 500, 389, 280, 389, 584 },
    { 250, 333, 408, 500, 500, 833, 778, 180, 333, 333, 500, 564, 250, 333, 250, 278, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 278, 278, 564,
      564, 564, 444, 921, 722, 667, 667, 722, 611, 556, 722, 722, 333, 389, 722, 611, 889, 722, 722, 556, 722, 667, 556, 611, 722, 722, 944, 722,
      722, 611, 333, 278, 333, 469, 500, 333, 444, 500, 444, 500, 444, 333, 500, 500, 278, 278, 500, 278, 778, 500, 500, 500, 500, 333, 389, 278, 500,
      500, 722, 500, 500, 444, 480, 200, 480, 541 },
    { 250, 333, 555, 500, 500, 1000, 833, 278, 333, 333, 500, 570, 250, 333, 250, 278, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 333, 333, 570,
      570, 570, 500, 930, 722, 667, 722, 722, 667, 611, 778, 778, 389, 500, 778, 667, 944, 722, 778, 611, 778, 722, 556, 667, 722, 722, 1000, 722,
      722, 667, 333, 278, 333, 581, 500, 333, 500, 556, 444, 556, 444, 333, 500, 556, 278, 333, 556, 278, 833, 556, 500, 556, 556, 444, 389, 333, 556,
      500, 722, 500, 500, 444, 394, 220, 394, 520 } };

typedef struct { unsigned code; int len; const char *utf8; } ClairPdfMap;
typedef struct { unsigned lo, hi; int len; } ClairPdfSpace;
typedef struct { unsigned lo, hi, cid; } ClairPdfCid;
typedef struct { unsigned lo, hi; double w; } ClairPdfW;

struct ClairPdfFont {
    int cid;                           /* Type0: codes of 1 to 4 bytes, through codespace ranges */
    ClairPdfSpace *space;
    int nspace;
    ClairPdfCid *cidmap;               /* code -> CID, when the Encoding is an embedded CMap */
    int ncidmap, identity;
    ClairPdfMap *map;                  /* ToUnicode: code -> text (sorted) */
    int nmap;
    const char *simple[256];           /* simple fonts: the text of each code */
    double width[256];                 /* simple fonts: in text space (1 = the size of the font) */
    ClairPdfW *w;                      /* CID fonts: widths by CID */
    int nw;
    double dw;
    double vscale;                     /* Type3: the height of the glyph space */
};

static const char *clair_pdf_utf8(ClairPdfDoc *d, const unsigned *cp, int n) {
    char *s = clair_pdf_alloc(d, (size_t)n * 12 + 1), *w = s;
    for (int i = 0; i < n; i++) {
        unsigned c = cp[i];
        if (c == 0 || (c >= 0xD800 && c <= 0xDFFF) || c > 0x10FFFF) continue;
        if (c >= 0xFB00 && c <= 0xFB06) {              /* the ligatures: their letters, as pdftotext does */
            static const char *const lig[7] = { "ff", "fi", "fl", "ffi", "ffl", "st", "st" };
            for (const char *l = lig[c - 0xFB00]; *l; l++) *w++ = *l;
            continue;
        }
        if (c < 0x80) { *w++ = (char)c; }
        else if (c < 0x800) { *w++ = (char)(0xC0 | (c >> 6)); *w++ = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { *w++ = (char)(0xE0 | (c >> 12)); *w++ = (char)(0x80 | ((c >> 6) & 63)); *w++ = (char)(0x80 | (c & 63)); }
        else { *w++ = (char)(0xF0 | (c >> 18)); *w++ = (char)(0x80 | ((c >> 12) & 63)); *w++ = (char)(0x80 | ((c >> 6) & 63)); *w++ = (char)(0x80 | (c & 63)); }
    }
    *w = 0;
    return s;
}

/* UTF-16BE (a ToUnicode destination) to UTF-8; the ligatures fi, fl... become their letters */
static const char *clair_pdf_utf16(ClairPdfDoc *d, const unsigned char *s, size_t n) {
    unsigned cp[64];
    int k = 0;
    for (size_t i = 0; i + 1 < n && k < 60; i += 2) {
        unsigned c = ((unsigned)s[i] << 8) | s[i + 1];
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < n) {
            unsigned c2 = ((unsigned)s[i + 2] << 8) | s[i + 3];
            if (c2 >= 0xDC00 && c2 < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (c2 - 0xDC00); i += 2; }
        }
        cp[k++] = c;
    }
    if (n == 1) cp[k++] = s[0];
    return clair_pdf_utf8(d, cp, k);
}

static const char *clair_pdf_text_of(ClairPdfDoc *d, unsigned u) {
    return clair_pdf_utf8(d, &u, 1);
}

static unsigned clair_pdf_hexcode(const ClairPdfObj *o) {
    unsigned v = 0;
    for (size_t i = 0; i < o->n && i < 4; i++) v = (v << 8) | o->s[i];
    return v;
}

static int clair_pdf_map_cmp(const void *a, const void *b) {
    const ClairPdfMap *x = a, *y = b;
    if (x->len != y->len) return x->len - y->len;
    return x->code < y->code ? -1 : x->code > y->code;
}

/* a CMap stream: its codespace ranges, its bfchar and bfrange (ToUnicode), its cidchar and cidrange (Encoding) */
static void clair_pdf_cmap(ClairPdfDoc *d, ClairPdfFont *f, ClairPdfObj *stream, int to_unicode, int depth) {
    if (!stream || stream->t != PDF_STREAM || depth > 4) return;
    int ok;
    size_t len;
    unsigned char *data = clair_pdf_stream_data(d, stream, &len, &ok);
    ClairPdfObj *use = clair_pdf_key(d, stream, "UseCMap");
    if (use && use->t == PDF_STREAM) clair_pdf_cmap(d, f, use, to_unicode, depth + 1);
    ClairPdfLex L = { data, len, 0 };
    size_t capmap = (size_t)f->nmap + 64, capcid = (size_t)f->ncidmap + 16, capsp = (size_t)f->nspace + 4;
    ClairPdfMap *map = clair_pdf_alloc(d, capmap * sizeof(ClairPdfMap));
    if (f->nmap) memcpy(map, f->map, (size_t)f->nmap * sizeof(ClairPdfMap));
    ClairPdfCid *cid = clair_pdf_alloc(d, capcid * sizeof(ClairPdfCid));
    if (f->ncidmap) memcpy(cid, f->cidmap, (size_t)f->ncidmap * sizeof(ClairPdfCid));
    ClairPdfSpace *sp = clair_pdf_alloc(d, capsp * sizeof(ClairPdfSpace));
    if (f->nspace) memcpy(sp, f->space, (size_t)f->nspace * sizeof(ClairPdfSpace));
#define CLAIR_PDF_ROOM(arr, n, cap, type) do { if ((size_t)(n) >= (cap)) { type *a2 = clair_pdf_alloc(d, (cap) * 2 * sizeof(type)); \
        memcpy(a2, arr, (cap) * sizeof(type)); arr = a2; (cap) *= 2; } } while (0)
    ClairPdfObj *ops[3] = { NULL, NULL, NULL };
    int mode = 0;                                       /* 1 codespace, 2 bfchar, 3 bfrange, 4 cidchar, 5 cidrange */
    int got = 0;
    for (long guard = 0; guard < 4000000; guard++) {
        ClairPdfObj *o = clair_pdf_parse(d, &L, 0, 0);
        if (!o) break;
        if (o->t == PDF_KW) {
            const char *k = (const char *)o->s;
            if (strcmp(k, "begincodespacerange") == 0) mode = 1;
            else if (strcmp(k, "beginbfchar") == 0) mode = 2;
            else if (strcmp(k, "beginbfrange") == 0) mode = 3;
            else if (strcmp(k, "begincidchar") == 0) mode = 4;
            else if (strcmp(k, "begincidrange") == 0) mode = 5;
            else if (strncmp(k, "end", 3) == 0) mode = 0;
            got = 0;
            continue;
        }
        if (!mode) continue;
        ops[got++] = o;
        int need = (mode == 2 || mode == 4 || mode == 1) ? 2 : 3;
        if (got < need) continue;
        got = 0;
        if (ops[0]->t != PDF_STR) continue;
        unsigned lo = clair_pdf_hexcode(ops[0]);
        int clen = (int)(ops[0]->n > 4 ? 4 : ops[0]->n);
        if (mode == 1) {
            if (ops[1]->t != PDF_STR) continue;
            CLAIR_PDF_ROOM(sp, f->nspace, capsp, ClairPdfSpace);
            sp[f->nspace++] = (ClairPdfSpace){ lo, clair_pdf_hexcode(ops[1]), clen };
        } else if (mode == 2 && to_unicode) {
            CLAIR_PDF_ROOM(map, f->nmap, capmap, ClairPdfMap);
            const char *u = ops[1]->t == PDF_STR ? clair_pdf_utf16(d, ops[1]->s, ops[1]->n)
                          : ops[1]->t == PDF_NAME ? clair_pdf_text_of(d, clair_pdf_glyph_unicode((char *)ops[1]->s)) : "";
            map[f->nmap++] = (ClairPdfMap){ lo, clen, u };
        } else if (mode == 3 && to_unicode) {
            if (ops[1]->t != PDF_STR) continue;
            unsigned hi = clair_pdf_hexcode(ops[1]);
            if (hi < lo || hi - lo > 65535) continue;
            for (unsigned c = lo; c <= hi; c++) {
                CLAIR_PDF_ROOM(map, f->nmap, capmap, ClairPdfMap);
                const char *u = "";
                if (ops[2]->t == PDF_STR && ops[2]->n >= 1) {
                    unsigned char tmp[64];
                    size_t n = ops[2]->n > 64 ? 64 : ops[2]->n;
                    memcpy(tmp, ops[2]->s, n);
                    unsigned add = c - lo;                     /* the last byte goes up */
                    for (size_t b = n; b > 0 && add; b--) {
                        unsigned v = tmp[b - 1] + add;
                        tmp[b - 1] = (unsigned char)v;
                        add = v >> 8;
                    }
                    u = clair_pdf_utf16(d, tmp, n);
                } else if (ops[2]->t == PDF_ARR && c - lo < ops[2]->n) {
                    ClairPdfObj *e = clair_pdf_res(d, ops[2]->v[c - lo]);
                    if (e && e->t == PDF_STR) u = clair_pdf_utf16(d, e->s, e->n);
                }
                map[f->nmap++] = (ClairPdfMap){ c, clen, u };
            }
        } else if (mode == 4 && !to_unicode) {
            CLAIR_PDF_ROOM(cid, f->ncidmap, capcid, ClairPdfCid);
            cid[f->ncidmap++] = (ClairPdfCid){ lo, lo, (unsigned)clair_pdf_clamp(clair_pdf_num(ops[1], 0), 0, 0xFFFFFFFF) };
        } else if (mode == 5 && !to_unicode) {
            if (ops[1]->t != PDF_STR) continue;
            CLAIR_PDF_ROOM(cid, f->ncidmap, capcid, ClairPdfCid);
            cid[f->ncidmap++] = (ClairPdfCid){ lo, clair_pdf_hexcode(ops[1]), (unsigned)clair_pdf_clamp(clair_pdf_num(ops[2], 0), 0, 0xFFFFFFFF) };
        }
    }
#undef CLAIR_PDF_ROOM
    f->map = map;
    f->cidmap = cid;
    f->space = sp;
    if (to_unicode && f->nmap > 1) qsort(f->map, (size_t)f->nmap, sizeof(ClairPdfMap), clair_pdf_map_cmp);
}

static const char *clair_pdf_lookup(const ClairPdfFont *f, unsigned code, int len) {
    int lo = 0, hi = f->nmap - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        const ClairPdfMap *m = &f->map[mid];
        int c = m->len != len ? m->len - len : (m->code < code ? -1 : m->code > code);
        if (c == 0) return m->utf8;
        if (c < 0) lo = mid + 1; else hi = mid - 1;
    }
    for (int l = 1; l <= 4; l++) {                       /* a CMap may write its codes on more bytes than the font */
        if (l == len) continue;
        lo = 0; hi = f->nmap - 1;
        while (lo <= hi) {
            int mid = (lo + hi) / 2;
            const ClairPdfMap *m = &f->map[mid];
            int c = m->len != l ? m->len - l : (m->code < code ? -1 : m->code > code);
            if (c == 0) return m->utf8;
            if (c < 0) lo = mid + 1; else hi = mid - 1;
        }
    }
    return NULL;
}

static ClairPdfFont *clair_pdf_font(ClairPdfDoc *d, ClairPdfObj *fd) {
    if (!fd || fd->t != PDF_DICT) return NULL;
    for (int i = 0; i < d->nfont; i++) if (d->font_key[i] == fd) return d->font_val[i];
    ClairPdfFont *f = clair_pdf_alloc(d, sizeof(ClairPdfFont));
    f->vscale = 1;
    ClairPdfObj *sub = clair_pdf_key(d, fd, "Subtype");
    ClairPdfObj *tou = clair_pdf_key(d, fd, "ToUnicode");
    if (tou && tou->t == PDF_STREAM) clair_pdf_cmap(d, f, tou, 1, 0);
    if (clair_pdf_is_name(sub, "Type0")) {
        f->cid = 1;
        ClairPdfObj *enc = clair_pdf_key(d, fd, "Encoding");
        if (enc && enc->t == PDF_STREAM) {
            int had = f->nspace;
            f->nspace = 0;
            clair_pdf_cmap(d, f, enc, 0, 0);
            if (!f->nspace) f->nspace = had;
        } else {
            f->identity = 1;
        }
        if (enc && enc->t == PDF_STREAM) f->identity = f->ncidmap == 0;
        if (!enc || enc->t != PDF_STREAM || !f->nspace) {
            f->space = clair_pdf_alloc(d, sizeof(ClairPdfSpace));
            f->space[0] = (ClairPdfSpace){ 0, 0xFFFF, 2 };
            f->nspace = 1;
        }
        ClairPdfObj *desc = clair_pdf_key(d, fd, "DescendantFonts");
        ClairPdfObj *df = desc && desc->t == PDF_ARR && desc->n ? clair_pdf_res(d, desc->v[0]) : desc;
        f->dw = clair_pdf_num(clair_pdf_key(d, df, "DW"), 1000) / 1000.0;
        ClairPdfObj *w = clair_pdf_key(d, df, "W");
        if (w && w->t == PDF_ARR) {
            size_t cap = 64;
            f->w = clair_pdf_alloc(d, cap * sizeof(ClairPdfW));
            for (size_t i = 0; i < w->n;) {
                ClairPdfObj *a = clair_pdf_res(d, w->v[i]), *b = i + 1 < w->n ? clair_pdf_res(d, w->v[i + 1]) : NULL;
                if (!a || !b) break;
                unsigned first = (unsigned)clair_pdf_clamp(clair_pdf_num(a, 0), 0, 0xFFFFFFFF);
                if (b->t == PDF_ARR) {
                    for (size_t k = 0; k < b->n; k++) {
                        if ((size_t)f->nw >= cap) { ClairPdfW *w2 = clair_pdf_alloc(d, cap * 2 * sizeof(ClairPdfW)); memcpy(w2, f->w, cap * sizeof(ClairPdfW)); f->w = w2; cap *= 2; }
                        f->w[f->nw++] = (ClairPdfW){ first + (unsigned)k, first + (unsigned)k, clair_pdf_num(clair_pdf_res(d, b->v[k]), 0) / 1000.0 };
                    }
                    i += 2;
                } else {
                    ClairPdfObj *c = i + 2 < w->n ? clair_pdf_res(d, w->v[i + 2]) : NULL;
                    if ((size_t)f->nw >= cap) { ClairPdfW *w2 = clair_pdf_alloc(d, cap * 2 * sizeof(ClairPdfW)); memcpy(w2, f->w, cap * sizeof(ClairPdfW)); f->w = w2; cap *= 2; }
                    f->w[f->nw++] = (ClairPdfW){ first, (unsigned)clair_pdf_clamp(clair_pdf_num(b, 0), 0, 0xFFFFFFFF), clair_pdf_num(c, 0) / 1000.0 };
                    i += 3;
                }
            }
        }
    } else {
        int base = 0;                                   /* WinAnsi */
        int std = -1;                                   /* the widths of a standard font */
        ClairPdfObj *bf = clair_pdf_key(d, fd, "BaseFont");
        const char *bname = bf && bf->t == PDF_NAME ? (const char *)bf->s : "";
        if (strlen(bname) > 7 && bname[6] == '+') bname += 7;                       /* ABCDEF+Helvetica */
        int bold = strstr(bname, "Bold") != NULL || strstr(bname, "Black") != NULL;
        int courier = strstr(bname, "Courier") != NULL;
        if (strstr(bname, "Times") || strstr(bname, "Georgia") || strstr(bname, "Serif")) std = bold ? 3 : 2;
        else if (!courier) std = bold ? 1 : 0;
        ClairPdfObj *enc = clair_pdf_key(d, fd, "Encoding"), *diff = NULL;
        ClairPdfObj *desc = clair_pdf_key(d, fd, "FontDescriptor");
        int embedded = clair_pdf_key(d, desc, "FontFile") || clair_pdf_key(d, desc, "FontFile2") || clair_pdf_key(d, desc, "FontFile3");
        if (!enc && clair_pdf_is_name(sub, "Type1") && !embedded && !strstr(bname, "Symbol") && !strstr(bname, "Dingbats")) base = 2;
        if (enc && enc->t == PDF_DICT) {
            ClairPdfObj *be = clair_pdf_key(d, enc, "BaseEncoding");
            if (clair_pdf_is_name(be, "MacRomanEncoding")) base = 1;
            else if (clair_pdf_is_name(be, "StandardEncoding")) base = 2;
            diff = clair_pdf_key(d, enc, "Differences");
        } else if (clair_pdf_is_name(enc, "MacRomanEncoding")) {
            base = 1;
        } else if (clair_pdf_is_name(enc, "StandardEncoding")) {
            base = 2;
        }
        unsigned uni[256];
        for (int c = 0; c < 256; c++) uni[c] = clair_pdf_base_encoding(base, c);
        if (diff && diff->t == PDF_ARR) {
            int code = 0;
            for (size_t i = 0; i < diff->n; i++) {
                ClairPdfObj *e = clair_pdf_res(d, diff->v[i]);
                if (!e) continue;
                if (e->t == PDF_INT) code = (int)e->i;
                else if (e->t == PDF_NAME) {
                    /* an unknown name ("a82", "g12"): the code keeps its base meaning, as pdftotext does */
                    unsigned u = clair_pdf_glyph_unicode((const char *)e->s);
                    if (code >= 0 && code < 256 && (u || strcmp((const char *)e->s, ".notdef") == 0)) uni[code] = u;
                    code++;
                }
            }
        }
        for (int c = 0; c < 256; c++) {
            const char *t = f->nmap ? clair_pdf_lookup(f, (unsigned)c, 1) : NULL;
            f->simple[c] = t ? t : (uni[c] ? clair_pdf_text_of(d, uni[c]) : NULL);
        }
        double scale = 0.001;
        if (clair_pdf_is_name(sub, "Type3")) {
            ClairPdfObj *fm = clair_pdf_key(d, fd, "FontMatrix");
            if (fm && fm->t == PDF_ARR && fm->n >= 4) {
                scale = clair_pdf_num(clair_pdf_res(d, fm->v[0]), 0.001);
                /* the height of its glyphs in text space: its FontBBox through its FontMatrix */
                ClairPdfObj *bb = clair_pdf_key(d, fd, "FontBBox");
                if (bb && bb->t == PDF_ARR && bb->n >= 4) {
                    double h = fabs(clair_pdf_num(clair_pdf_res(d, bb->v[3]), 0) - clair_pdf_num(clair_pdf_res(d, bb->v[1]), 0));
                    f->vscale = h * fabs(clair_pdf_num(clair_pdf_res(d, fm->v[3]), 0.001));
                }
                if (!(f->vscale >= 0.3 && f->vscale <= 3)) f->vscale = 1;
            }
        }
        double missing = clair_pdf_num(clair_pdf_key(d, desc, "MissingWidth"), courier ? 600 : 0);
        for (int c = 0; c < 256; c++) {
            if (courier) f->width[c] = 0.6;
            else if (std >= 0 && c >= 32 && c <= 126) f->width[c] = clair_pdf_std_widths[std][c - 32] / 1000.0;
            else f->width[c] = (std >= 0 ? 556 : missing) / 1000.0;
        }
        ClairPdfObj *widths = clair_pdf_key(d, fd, "Widths");
        if (widths && widths->t == PDF_ARR) {
            long long first = clair_pdf_int(d, fd, "FirstChar", 0);
            for (int c = 0; c < 256; c++) if (c < first || (size_t)(c - first) >= widths->n) f->width[c] = missing * scale;
            for (size_t i = 0; i < widths->n; i++) {
                long long c = first + (long long)i;
                if (c >= 0 && c < 256) f->width[c] = clair_pdf_num(clair_pdf_res(d, widths->v[i]), 0) * scale;
            }
        }
    }
    if (d->nfont == d->capfont) {
        int cap = d->capfont ? d->capfont * 2 : 32;
        ClairPdfObj **k = clair_pdf_alloc(d, (size_t)cap * sizeof(ClairPdfObj *));
        ClairPdfFont **v = clair_pdf_alloc(d, (size_t)cap * sizeof(ClairPdfFont *));
        if (d->nfont) { memcpy(k, d->font_key, (size_t)d->nfont * sizeof(ClairPdfObj *)); memcpy(v, d->font_val, (size_t)d->nfont * sizeof(ClairPdfFont *)); }
        d->font_key = k; d->font_val = v; d->capfont = cap;
    }
    d->font_key[d->nfont] = fd;
    d->font_val[d->nfont++] = f;
    return f;
}

static double clair_pdf_cid_width(const ClairPdfFont *f, unsigned cid) {
    for (int i = 0; i < f->nw; i++) if (cid >= f->w[i].lo && cid <= f->w[i].hi) return f->w[i].w;
    return f->dw;
}

/* ------------------------------------------------------------------ */
/* Running the content of a page                                      */
/* ------------------------------------------------------------------ */

typedef struct {
    double ox, oy, ex, ey;             /* where it starts and ends on the page */
    double x0, x1, y, size;            /* the same, once the page is turned so that most text is horizontal */
    double cs;                         /* the spacing added after each letter (Tc), on the page */
    const char *text;
    int space, seq, horizontal;
    double dx, dy;                     /* its direction */
} ClairPdfGlyph;

typedef struct {
    double ctm[6];
    ClairPdfFont *font;
    double fs, tc, tw, th, tl, rise;
} ClairPdfState;

typedef struct {
    ClairPdfDoc *d;
    ClairPdfGlyph *g;
    size_t ng, capg;
    double rot[6];                     /* the rotation of the page */
    int seq;
    double tm[6], tlm[6];
    ClairPdfState st[64];
    int sp;
    int forms[16], nforms;
} ClairPdfRun;

static void clair_pdf_mul(const double *a, const double *b, double *r) {     /* r = a x b */
    double t[6] = { a[0] * b[0] + a[1] * b[2], a[0] * b[1] + a[1] * b[3], a[2] * b[0] + a[3] * b[2], a[2] * b[1] + a[3] * b[3],
                    a[4] * b[0] + a[5] * b[2] + b[4], a[4] * b[1] + a[5] * b[3] + b[5] };
    memcpy(r, t, sizeof(t));
}

static void clair_pdf_glyph(ClairPdfRun *R, const char *text, double w0) {
    ClairPdfState *s = &R->st[R->sp];
    double m[6], trm[6], tmp[6];
    double fsm[6] = { s->fs * s->th, 0, 0, s->fs * (s->font ? s->font->vscale : 1), 0, s->rise };
    clair_pdf_mul(R->tm, s->ctm, tmp);
    clair_pdf_mul(tmp, R->rot, m);
    clair_pdf_mul(fsm, m, trm);
    double adv = w0;                                   /* in the units of the font */
    double x0 = trm[4], y0 = trm[5], x1 = x0 + adv * trm[0], y1 = y0 + adv * trm[1];
    double size = sqrt(trm[2] * trm[2] + trm[3] * trm[3]);
    if (!(size > 0)) size = 1;
    double dx = trm[0], dy = trm[1], dl = sqrt(dx * dx + dy * dy);
    if (dl > 0) { dx /= dl; dy /= dl; } else { dx = 1; dy = 0; }
    if (!text || !*text) return;
    if (R->ng == R->capg) {
        size_t cap = R->capg ? R->capg * 2 : 1024;
        if (cap > ((size_t)8 << 20)) return;
        ClairPdfGlyph *g = realloc(R->g, cap * sizeof(ClairPdfGlyph));
        if (!g) return;
        R->g = g;
        R->capg = cap;
    }
    ClairPdfGlyph *g = &R->g[R->ng++];
    int space = 1;                                     /* only blanks: a space, a tab, U+00A0, U+2000 to U+200B, U+202F, U+3000 */
    for (const unsigned char *p = (const unsigned char *)text; *p && space;) {
        if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') { p++; continue; }
        if (p[0] == 0xC2 && p[1] == 0xA0) { p += 2; continue; }
        if (p[0] == 0xE2 && p[1] == 0x80 && p[2] && (p[2] <= 0x8B || p[2] == 0xAF)) { p += 3; continue; }
        if (p[0] == 0xE3 && p[1] == 0x80 && p[2] == 0x80) { p += 3; continue; }
        space = 0;
    }
    g->cs = s->tc * s->th * sqrt(m[0] * m[0] + m[1] * m[1]);
    if (g->cs < 0) g->cs = 0;
    g->ox = x0;
    g->oy = y0;
    g->ex = x1;
    g->ey = y1;
    g->size = size;
    g->text = text;
    g->space = space;
    g->seq = R->seq++;
    g->dx = dx;
    g->dy = dy;
}

static void clair_pdf_show(ClairPdfRun *R, const ClairPdfObj *str) {
    ClairPdfState *s = &R->st[R->sp];
    ClairPdfFont *f = s->font;
    if (!str || str->t != PDF_STR) return;
    size_t i = 0;
    while (i < str->n) {
        unsigned code = str->s[i];
        int len = 1;
        const char *text = NULL;
        double w0 = 0;
        if (f && f->cid) {
            int found = 0;
            for (int l = 1; l <= 4 && !found; l++) {
                if (i + (size_t)l > str->n) break;
                unsigned c = 0;
                for (int k = 0; k < l; k++) c = (c << 8) | str->s[i + (size_t)k];
                for (int r = 0; r < f->nspace; r++) {
                    if (f->space[r].len == l && c >= f->space[r].lo && c <= f->space[r].hi) { code = c; len = l; found = 1; break; }
                }
            }
            if (!found) {
                len = i + 1 < str->n ? 2 : 1;
                code = len == 2 ? ((unsigned)str->s[i] << 8) | str->s[i + 1] : str->s[i];
            }
            unsigned cid = code;
            if (!f->identity) {
                cid = 0;
                for (int r = 0; r < f->ncidmap; r++) if (code >= f->cidmap[r].lo && code <= f->cidmap[r].hi) { cid = f->cidmap[r].cid + (code - f->cidmap[r].lo); break; }
            }
            text = f->nmap ? clair_pdf_lookup(f, code, len) : NULL;
            w0 = clair_pdf_cid_width(f, cid);
        } else if (f) {
            text = f->simple[code];
            w0 = f->width[code];
        } else {
            unsigned u = clair_pdf_base_encoding(0, (int)code);
            text = u ? clair_pdf_text_of(R->d, u) : NULL;
            w0 = 0.5;
        }
        clair_pdf_glyph(R, text, w0);
        double tx = (w0 * s->fs + s->tc + (len == 1 && code == 32 ? s->tw : 0)) * s->th;
        double t[6] = { 1, 0, 0, 1, tx, 0 };
        clair_pdf_mul(t, R->tm, R->tm);
        i += (size_t)len;
    }
}

static void clair_pdf_run(ClairPdfRun *R, const unsigned char *data, size_t len, ClairPdfObj *resources, int depth);

static void clair_pdf_do(ClairPdfRun *R, ClairPdfObj *resources, ClairPdfObj *name, int depth) {
    ClairPdfDoc *d = R->d;
    if (!name || name->t != PDF_NAME || depth > 12) return;
    ClairPdfObj *xobjs = clair_pdf_key(d, resources, "XObject");
    if (!xobjs || xobjs->t != PDF_DICT) return;
    ClairPdfObj *ref = NULL;
    for (size_t i = 0; i < xobjs->n; i++) if (strcmp(xobjs->k[i], (char *)name->s) == 0) ref = xobjs->v[i];
    ClairPdfObj *x = clair_pdf_res(d, ref);
    if (!x || x->t != PDF_STREAM || !clair_pdf_is_name(clair_pdf_key(d, x, "Subtype"), "Form")) return;
    int id = ref && ref->t == PDF_REF ? (int)ref->i : -1;
    for (int i = 0; i < R->nforms; i++) if (R->forms[i] == id) return;   /* a form drawing itself */
    if (R->nforms >= 16 || R->sp >= 63) return;
    int ok;
    size_t len;
    unsigned char *data = clair_pdf_stream_data(d, x, &len, &ok);
    if (!ok) return;
    ClairPdfObj *res = clair_pdf_key(d, x, "Resources");
    ClairPdfObj *mo = clair_pdf_key(d, x, "Matrix");
    R->forms[R->nforms++] = id;
    R->st[R->sp + 1] = R->st[R->sp];
    R->sp++;
    if (mo && mo->t == PDF_ARR && mo->n >= 6) {
        double m[6];
        for (int k = 0; k < 6; k++) m[k] = clair_pdf_num(clair_pdf_res(d, mo->v[k]), k == 0 || k == 3 ? 1 : 0);
        clair_pdf_mul(m, R->st[R->sp].ctm, R->st[R->sp].ctm);
    }
    double tm[6], tlm[6];
    memcpy(tm, R->tm, sizeof(tm));
    memcpy(tlm, R->tlm, sizeof(tlm));
    int sp = R->sp;
    clair_pdf_run(R, data, len, res ? res : resources, depth + 1);
    R->sp = sp - 1;
    memcpy(R->tm, tm, sizeof(tm));
    memcpy(R->tlm, tlm, sizeof(tlm));
    R->nforms--;
}

static void clair_pdf_run(ClairPdfRun *R, const unsigned char *data, size_t len, ClairPdfObj *resources, int depth) {
    ClairPdfDoc *d = R->d;
    ClairPdfLex L = { data, len, 0 };
    ClairPdfObj *ops[64];
    int nops = 0;
    for (;;) {
        ClairPdfObj *o = clair_pdf_parse(d, &L, 0, 0);
        if (!o) break;
        if (++d->work > 50000000) clair_pdf_fail(d, "the PDF is too long to read (more than 50 million operations)");
        if (o->t != PDF_KW) {
            if (nops == 64) { memmove(ops, ops + 1, 63 * sizeof(ClairPdfObj *)); nops--; }
            ops[nops++] = o;
            continue;
        }
        const char *op = (const char *)o->s;
        ClairPdfState *s = &R->st[R->sp];
#define CLAIR_PDF_N(k) clair_pdf_num(nops > (k) ? ops[nops - 1 - (k)] : NULL, 0)
        switch (op[0]) {
            case 'q':
                if (!op[1] && R->sp < 63) { R->st[R->sp + 1] = *s; R->sp++; }
                break;
            case 'Q':
                if (!op[1] && R->sp > 0 && R->sp > (R->nforms ? 0 : 0)) R->sp--;
                break;
            case 'c':
                if (op[1] == 'm' && !op[2] && nops >= 6) {
                    double m[6] = { CLAIR_PDF_N(5), CLAIR_PDF_N(4), CLAIR_PDF_N(3), CLAIR_PDF_N(2), CLAIR_PDF_N(1), CLAIR_PDF_N(0) };
                    clair_pdf_mul(m, s->ctm, s->ctm);
                }
                break;
            case 'B':
                if (op[1] == 'T' && !op[2]) {
                    double id[6] = { 1, 0, 0, 1, 0, 0 };
                    memcpy(R->tm, id, sizeof(id));
                    memcpy(R->tlm, id, sizeof(id));
                } else if (op[1] == 'I' && !op[2]) {                  /* an inline image: skipped */
                    for (;;) {
                        ClairPdfObj *k = clair_pdf_parse(d, &L, 0, 0);
                        if (!k || (k->t == PDF_KW && strcmp((char *)k->s, "ID") == 0)) break;
                    }
                    if (L.i < L.n) L.i++;
                    while (L.i + 2 <= L.n) {
                        if (L.p[L.i] == 'E' && L.p[L.i + 1] == 'I' && (L.i == 0 || clair_pdf_ws(L.p[L.i - 1])) &&
                            (L.i + 2 == L.n || clair_pdf_ws(L.p[L.i + 2]))) { L.i += 2; break; }
                        L.i++;
                    }
                    if (L.i + 2 > L.n) L.i = L.n;
                }
                break;
            case 'T':
                if (!op[2]) {
                    switch (op[1]) {
                        case 'f':
                            if (nops >= 2) {
                                ClairPdfObj *fonts = clair_pdf_key(d, resources, "Font");
                                ClairPdfObj *nm = ops[nops - 2];
                                s->font = NULL;
                                if (fonts && fonts->t == PDF_DICT && nm->t == PDF_NAME)
                                    for (size_t i = 0; i < fonts->n; i++)
                                        if (strcmp(fonts->k[i], (char *)nm->s) == 0) s->font = clair_pdf_font(d, clair_pdf_res(d, fonts->v[i]));
                                s->fs = CLAIR_PDF_N(0);
                            }
                            break;
                        case 'c': s->tc = CLAIR_PDF_N(0); break;
                        case 'w': s->tw = CLAIR_PDF_N(0); break;
                        case 'z': s->th = CLAIR_PDF_N(0) / 100.0; break;
                        case 'L': s->tl = CLAIR_PDF_N(0); break;
                        case 's': s->rise = CLAIR_PDF_N(0); break;
                        case 'd': case 'D': {
                            double tx = CLAIR_PDF_N(1), ty = CLAIR_PDF_N(0);
                            if (op[1] == 'D') s->tl = -ty;
                            double t[6] = { 1, 0, 0, 1, tx, ty };
                            clair_pdf_mul(t, R->tlm, R->tlm);
                            memcpy(R->tm, R->tlm, sizeof(R->tm));
                            break;
                        }
                        case 'm':
                            if (nops >= 6) {
                                double m[6] = { CLAIR_PDF_N(5), CLAIR_PDF_N(4), CLAIR_PDF_N(3), CLAIR_PDF_N(2), CLAIR_PDF_N(1), CLAIR_PDF_N(0) };
                                memcpy(R->tm, m, sizeof(m));
                                memcpy(R->tlm, m, sizeof(m));
                            }
                            break;
                        case '*': {
                            double t[6] = { 1, 0, 0, 1, 0, -s->tl };
                            clair_pdf_mul(t, R->tlm, R->tlm);
                            memcpy(R->tm, R->tlm, sizeof(R->tm));
                            break;
                        }
                        case 'j':
                            if (nops) clair_pdf_show(R, ops[nops - 1]);
                            break;
                        case 'J':
                            if (nops && ops[nops - 1]->t == PDF_ARR) {
                                ClairPdfObj *a = ops[nops - 1];
                                for (size_t i = 0; i < a->n; i++) {
                                    ClairPdfObj *e = a->v[i];
                                    if (e->t == PDF_STR) {
                                        clair_pdf_show(R, e);
                                    } else if (e->t == PDF_INT || e->t == PDF_REAL) {
                                        double tx = -clair_pdf_num(e, 0) / 1000.0 * s->fs * s->th;
                                        double t[6] = { 1, 0, 0, 1, tx, 0 };
                                        clair_pdf_mul(t, R->tm, R->tm);
                                        /* a big gap in a TJ: a space (pdftotext does the same) */
                                        if (clair_pdf_num(e, 0) < -180 && s->fs > 0) clair_pdf_glyph(R, " ", 0);
                                    }
                                }
                            }
                            break;
                        default: break;
                    }
                }
                break;
            case '\'': case '"': {
                if (op[0] == '"' && nops >= 3) { s->tw = CLAIR_PDF_N(2); s->tc = CLAIR_PDF_N(1); }
                double t[6] = { 1, 0, 0, 1, 0, -s->tl };
                clair_pdf_mul(t, R->tlm, R->tlm);
                memcpy(R->tm, R->tlm, sizeof(R->tm));
                if (nops) clair_pdf_show(R, ops[nops - 1]);
                break;
            }
            case 'D':
                if (op[1] == 'o' && !op[2] && nops) clair_pdf_do(R, resources, ops[nops - 1], depth);
                break;
            default: break;
        }
#undef CLAIR_PDF_N
        nops = 0;
    }
}

/* ------------------------------------------------------------------ */
/* Lines and columns                                                  */
/* ------------------------------------------------------------------ */

static int clair_pdf_by_y(const void *a, const void *b) {
    const ClairPdfGlyph *x = a, *y = b;
    if (x->y != y->y) return x->y > y->y ? -1 : 1;
    if (x->x0 != y->x0) return x->x0 < y->x0 ? -1 : 1;
    return x->seq - y->seq;
}

static int clair_pdf_by_x(const void *a, const void *b) {
    const ClairPdfGlyph *x = a, *y = b;
    if (x->x0 != y->x0) return x->x0 < y->x0 ? -1 : 1;
    return x->seq - y->seq;
}

static int clair_pdf_by_seq(const void *a, const void *b) {
    return ((const ClairPdfGlyph *)a)->seq - ((const ClairPdfGlyph *)b)->seq;
}

static int clair_pdf_cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static size_t clair_pdf_chars(const char *s) {
    size_t n = 0;
    for (; *s; s++) n += ((unsigned char)*s & 0xC0) != 0x80;
    return n;
}

/* the column of a word: its distance to the left of the page, in letters (at most 400: a broken PDF can say anything) */
static size_t clair_pdf_column(double x, double minx, double cw) {
    double v = floor((x - minx) / cw + 0.5);
    if (!(v >= 0)) return 0;
    return v > 400 ? 400 : (size_t)v;
}

static void clair_pdf_layout(ClairPdfGlyph *g, size_t n, ClairPdfBuf *out) {
    /* the direction of most of the text (a page drawn sideways, a scan turned): it becomes horizontal */
    size_t bins[4] = { 0, 0, 0, 0 };
    for (size_t i = 0; i < n; i++) {
        if (g[i].space) continue;
        if (g[i].dx > 0.7) bins[0]++;
        else if (g[i].dy > 0.7) bins[1]++;
        else if (g[i].dx < -0.7) bins[2]++;
        else if (g[i].dy < -0.7) bins[3]++;
    }
    int r = 0;
    for (int k = 1; k < 4; k++) if (bins[k] > bins[r]) r = k;
    for (size_t i = 0; i < n; i++) {
        double pts[3][2] = { { g[i].ox, g[i].oy }, { g[i].ex, g[i].ey }, { g[i].dx, g[i].dy } };
        for (int k = 0; k < 3; k++) {
            double x = pts[k][0], y = pts[k][1];
            if (r == 1) { pts[k][0] = y; pts[k][1] = -x; }
            else if (r == 2) { pts[k][0] = -x; pts[k][1] = -y; }
            else if (r == 3) { pts[k][0] = -y; pts[k][1] = x; }
        }
        g[i].x0 = pts[0][0];
        g[i].y = pts[0][1];
        g[i].x1 = pts[1][0];
        g[i].dx = pts[2][0];
        g[i].dy = pts[2][1];
        g[i].horizontal = g[i].dx > 0.98 && fabs(g[i].dy) < 0.2;
    }
    size_t nh = 0;
    for (size_t i = 0; i < n; i++) if (g[i].horizontal) { ClairPdfGlyph t = g[nh]; g[nh++] = g[i]; g[i] = t; }
    /* the width of a column: the median width of a letter */
    double *ws = malloc((nh + 1) * sizeof(double)), *sz = malloc((nh + 1) * sizeof(double));
    size_t nw = 0, ns = 0;
    double minx = 1e300;
    for (size_t i = 0; i < nh && ws && sz; i++) {
        if (g[i].space) continue;
        sz[ns++] = g[i].size;
        size_t c = clair_pdf_chars(g[i].text);
        if (c && g[i].x1 > g[i].x0) ws[nw++] = (g[i].x1 - g[i].x0) / (double)c;
        if (g[i].x0 < minx) minx = g[i].x0;
    }
    double cw = 0, msize = 10;
    if (ns) { qsort(sz, ns, sizeof(double), clair_pdf_cmp_double); msize = sz[ns / 2]; }
    if (nw) { qsort(ws, nw, sizeof(double), clair_pdf_cmp_double); cw = ws[nw / 2]; }
    if (!(cw > 0.05 * msize)) cw = 0.5 * msize;
    free(ws);
    free(sz);
    if (nh) qsort(g, nh, sizeof(ClairPdfGlyph), clair_pdf_by_y);
    size_t i = 0;
    double prev_y = 0, prev_size = 0;
    int first_line = 1;
    while (i < nh) {
        /* a line: the glyphs whose baseline is close to the first one's */
        size_t j = i + 1;
        double y = g[i].y, size = g[i].size;
        while (j < nh && fabs(g[j].y - y) < 0.45 * (g[j].size < size ? g[j].size : size)) j++;
        qsort(g + i, j - i, sizeof(ClairPdfGlyph), clair_pdf_by_x);
        /* the same glyph drawn twice (a fake bold, a shadow): once */
        size_t k = i;
        for (size_t a = i; a < j; a++) {
            int dup = 0;
            for (size_t b = k; b > i; b--) {
                ClairPdfGlyph *p = &g[b - 1];
                if (g[a].x0 - p->x0 > 0.1 * g[a].size) break;
                if (g[a].space == p->space && strcmp(p->text, g[a].text) == 0 && fabs(p->y - g[a].y) < 0.1 * g[a].size) { dup = 1; break; }
            }
            if (!dup) g[k++] = g[a];
        }
        size_t lstart = out->n;
        int any = 0;
        for (size_t a = i; a < k; a++) if (!g[a].space) { any = 1; break; }
        if (any) {
            if (!first_line && prev_y - y > 1.9 * (prev_size > size ? prev_size : size)) clair_pdf_buf_add(out, "\n", 1);
            first_line = 0;
            lstart = out->n;
            size_t col = 0;                                   /* the characters of the line written so far */
            double last_x1 = -1e300, last_cs = 0;
            int spaces = 0;                                   /* the spaces drawn since the last letter */
            for (size_t a = i; a < k; a++) {
                ClairPdfGlyph *c = &g[a];
                if (c->space) { spaces++; continue; }
                double gap = c->x0 - last_x1 - last_cs;       /* the letter spacing (Tc) is not a gap */
                int far = spaces >= 2 || gap > (spaces ? 1.5 : 0.8) * c->size;
                if (col > 0) {
                    if (far) {                                /* far: its column, two spaces at least */
                        size_t want = clair_pdf_column(c->x0, minx, cw);
                        if (want < col + 2) want = col + 2;
                        while (col < want) { clair_pdf_buf_add(out, " ", 1); col++; }
                    } else if (spaces || gap > 0.15 * c->size) {
                        clair_pdf_buf_add(out, " ", 1);
                        col++;
                    }
                } else {
                    size_t want = clair_pdf_column(c->x0, minx, cw);
                    while (col < want) { clair_pdf_buf_add(out, " ", 1); col++; }
                }
                clair_pdf_buf_add(out, c->text, strlen(c->text));
                col += clair_pdf_chars(c->text);
                double end = c->x1 > c->x0 ? c->x1 : c->x0 + 0.5 * c->size;
                if (end > last_x1) last_x1 = end;
                last_cs = c->cs;
                spaces = 0;
            }
            while (out->n > lstart && out->p[out->n - 1] == ' ') out->n--;
            clair_pdf_buf_add(out, "\n", 1);
            prev_y = y;
            prev_size = size;
        }
        i = j;
    }
    /* the text that is not horizontal (along a margin, upside down): its runs, in the order drawn */
    if (nh < n) {
        qsort(g + nh, n - nh, sizeof(ClairPdfGlyph), clair_pdf_by_seq);
        size_t a = nh;
        while (a < n) {
            size_t b = a + 1;
            while (b < n && fabs(g[b].dx - g[a].dx) < 0.05 && fabs(g[b].dy - g[a].dy) < 0.05 && g[b].seq == g[b - 1].seq + 1) b++;
            size_t lstart = out->n;
            for (size_t c = a; c < b; c++) {
                if (g[c].space) { if (out->n > lstart && out->p[out->n - 1] != ' ') clair_pdf_buf_add(out, " ", 1); continue; }
                clair_pdf_buf_add(out, g[c].text, strlen(g[c].text));
            }
            while (out->n > lstart && out->p[out->n - 1] == ' ') out->n--;
            if (out->n > lstart) clair_pdf_buf_add(out, "\n", 1);
            a = b;
        }
    }
    while (out->n && out->p[out->n - 1] == '\n') out->n--;
    if (out->p) out->p[out->n] = 0;
}

/* ------------------------------------------------------------------ */
/* The pages                                                          */
/* ------------------------------------------------------------------ */

typedef struct { ClairPdfObj *page, *resources; int rotate; } ClairPdfPage;

static void clair_pdf_collect(ClairPdfDoc *d, ClairPdfObj *node, ClairPdfObj *res, int rotate, int depth,
                              ClairPdfPage **pages, size_t *n, size_t *cap, ClairPdfObj **seen, size_t *nseen) {
    if (!node || node->t != PDF_DICT || depth > 64) return;
    for (size_t i = 0; i < *nseen; i++) if (seen[i] == node) return;
    if (*nseen < 100000) seen[(*nseen)++] = node;
    ClairPdfObj *r = clair_pdf_key(d, node, "Resources");
    if (r) res = r;
    ClairPdfObj *ro = clair_pdf_key(d, node, "Rotate");
    if (ro) rotate = (int)clair_pdf_clamp(clair_pdf_num(ro, 0), -3600, 3600);
    ClairPdfObj *kids = clair_pdf_key(d, node, "Kids");
    ClairPdfObj *type = clair_pdf_key(d, node, "Type");
    if (kids && kids->t == PDF_ARR && !clair_pdf_is_name(type, "Page")) {
        for (size_t i = 0; i < kids->n; i++)
            clair_pdf_collect(d, clair_pdf_res(d, kids->v[i]), res, rotate, depth + 1, pages, n, cap, seen, nseen);
        return;
    }
    if (*n == *cap) {
        size_t c2 = *cap ? *cap * 2 : 16;
        ClairPdfPage *p = clair_pdf_alloc(d, c2 * sizeof(ClairPdfPage));
        if (*n) memcpy(p, *pages, *n * sizeof(ClairPdfPage));
        *pages = p;
        *cap = c2;
    }
    (*pages)[(*n)++] = (ClairPdfPage){ node, res, rotate };
}

/* the text of each page: a list of strings in the arena of the program (NULL on error) */
static int clair_pdf_read(const char *path, ClairPdfBuf **texts, size_t *count) {
    ClairPdfDoc *d = calloc(1, sizeof(ClairPdfDoc));
    if (!d) { snprintf(clair_pdf_err, sizeof(clair_pdf_err), "out of memory"); return 0; }
    volatile int ok = 0;
    FILE *volatile fp = NULL;
    ClairPdfBuf *volatile out = NULL;
    volatile size_t nout = 0;
    ClairPdfRun *volatile run = NULL;
    if (setjmp(d->fail) == 0) {
        fp = fopen(path, "rb");
        if (!fp) {
            snprintf(clair_pdf_err, sizeof(clair_pdf_err), "cannot read %.400s: %s", path, strerror(errno));
            longjmp(d->fail, 1);
        }
        ClairPdfBuf file = { 0 };
        unsigned char chunk[65536];
        size_t r;
        while ((r = fread(chunk, 1, sizeof(chunk), fp)) > 0) {
            if (file.n + r > ((size_t)512 << 20)) { free(file.p); clair_pdf_fail(d, "the file is too big (more than 512 MB)"); }
            if (!clair_pdf_buf_add(&file, chunk, r)) { free(file.p); clair_pdf_fail(d, "out of memory"); }
        }
        fclose(fp);
        fp = NULL;
        if (!file.p) clair_pdf_buf_add(&file, "", 0);
        clair_pdf_keep(d, file.p);
        d->data = file.p;
        d->size = file.n;
        size_t head = clair_pdf_find(d->data, d->size > 1024 ? 1024 : d->size, 0, "%PDF-");
        if (head == (size_t)-1) {
            snprintf(clair_pdf_err, sizeof(clair_pdf_err), "%.400s is not a PDF", path);
            longjmp(d->fail, 1);
        }
        clair_pdf_read_xref(d);
        if (!d->trailer) d->trailer = clair_pdf_new(d, PDF_DICT);   /* no trailer at all: the catalog is searched below */
        for (size_t k = 0; k < d->trailer->n; k++)
            if (strcmp(d->trailer->k[k], "Encrypt") == 0 && d->trailer->v[k]->t == PDF_REF) d->enc_num = (int)d->trailer->v[k]->i;
        ClairPdfObj *enc = clair_pdf_key(d, d->trailer, "Encrypt");
        if (enc) {
            clair_pdf_setup_crypt(d, enc);
            /* what was read before the key was known is read again, decrypted (the Encrypt dictionary is kept) */
            for (int i = 1; i < d->nobj; i++) if (i != d->enc_num) d->cache[i] = NULL;
            d->nstm = 0;
            d->nfont = 0;
        }
        ClairPdfObj *root = clair_pdf_key(d, d->trailer, "Root");
        if (!root || root->t != PDF_DICT) {                     /* the catalog, found another way */
            clair_pdf_scan(d);
            for (int num = 1; num < d->nobj && !root; num++) {
                if (!d->xtype[num]) continue;
                ClairPdfObj *o = clair_pdf_get(d, num);
                if (o && o->t == PDF_DICT && clair_pdf_is_name(clair_pdf_key(d, o, "Type"), "Catalog")) root = o;
            }
        }
        ClairPdfObj *tree = clair_pdf_key(d, root, "Pages");
        ClairPdfPage *pages = NULL;
        size_t np = 0, cap = 0, nseen = 0;
        ClairPdfObj **seen = clair_pdf_malloc(d, 100000 * sizeof(ClairPdfObj *));
        clair_pdf_collect(d, tree, NULL, 0, 0, &pages, &np, &cap, seen, &nseen);
        if (np == 0) {                                          /* no page tree: the objects of type Page */
            clair_pdf_scan(d);
            for (int num = 1; num < d->nobj; num++) {
                if (!d->xtype[num]) continue;
                ClairPdfObj *o = clair_pdf_get(d, num);
                if (o && o->t == PDF_DICT && clair_pdf_is_name(clair_pdf_key(d, o, "Type"), "Page"))
                    clair_pdf_collect(d, o, clair_pdf_key(d, o, "Resources"), 0, 0, &pages, &np, &cap, seen, &nseen);
            }
        }
        if (np == 0) clair_pdf_fail(d, "this PDF has no page");
        out = calloc(np, sizeof(ClairPdfBuf));
        run = calloc(1, sizeof(ClairPdfRun));
        if (!out || !run) clair_pdf_fail(d, "out of memory");
        for (size_t p = 0; p < np; p++) {
            ClairPdfRun *R = run;
            R->d = d;
            R->ng = 0;
            R->seq = 0;
            R->sp = 0;
            R->nforms = 0;
            int rot = ((pages[p].rotate % 360) + 360) % 360;
            double rots[4][6] = { { 1, 0, 0, 1, 0, 0 }, { 0, -1, 1, 0, 0, 0 }, { -1, 0, 0, -1, 0, 0 }, { 0, 1, -1, 0, 0, 0 } };
            memcpy(R->rot, rots[rot / 90 % 4], sizeof(R->rot));
            ClairPdfState *s = &R->st[0];
            memset(s, 0, sizeof(*s));
            double id[6] = { 1, 0, 0, 1, 0, 0 };
            memcpy(s->ctm, id, sizeof(id));
            s->th = 1;
            ClairPdfObj *contents = clair_pdf_key(d, pages[p].page, "Contents");
            ClairPdfBuf all = { 0 };
            size_t parts = contents ? (contents->t == PDF_ARR ? contents->n : 1) : 0;
            for (size_t c = 0; c < parts; c++) {
                ClairPdfObj *cs = contents->t == PDF_ARR ? clair_pdf_res(d, contents->v[c]) : contents;
                if (!cs || cs->t != PDF_STREAM) continue;
                int sok;
                size_t len;
                unsigned char *data = clair_pdf_stream_data(d, cs, &len, &sok);
                if (!sok) continue;
                clair_pdf_buf_add(&all, data, len);
                clair_pdf_buf_add(&all, "\n", 1);
            }
            clair_pdf_keep(d, all.p);
            if (all.p) clair_pdf_run(R, all.p, all.n, pages[p].resources, 0);
            clair_pdf_buf_add((ClairPdfBuf *)&out[p], "", 0);
            clair_pdf_layout(R->g, R->ng, (ClairPdfBuf *)&out[p]);
            nout = p + 1;
        }
        ok = 1;
    }
    if (fp) fclose(fp);
    if (run) { free(run->g); free(run); }
    while (d->mem) { ClairPdfMem *m = d->mem->next; free(d->mem); d->mem = m; }
    for (size_t i = 0; i < d->nbig; i++) free(d->big[i]);
    free(d->big);
    free(d->xtype); free(d->xoff); free(d->xidx); free(d->cache); free(d->loading);
    free(d->stm_num); free(d->stm_data); free(d->stm_len);
    free(d);
    if (!ok) {
        for (size_t i = 0; out && i < nout; i++) free(out[i].p);
        free(out);
        return 0;
    }
    *texts = out;
    *count = nout;
    return 1;
}

/* pdf.pages(path): the text of each page ([] when the file cannot be read: pdf.error() says why) */
static ClairList clair_pdf_pages(const char *path) {
    clair_pdf_err[0] = 0;
    ClairPdfBuf *texts = NULL;
    size_t n = 0;
    if (!clair_pdf_read(path, &texts, &n)) return clair_rt_list_make(NULL, 0, sizeof(const char *));
    const char **items = malloc((n ? n : 1) * sizeof(const char *));
    if (!items) { fputs("Clair runtime error: out of memory\n", stderr); exit(EXIT_FAILURE); }
    for (size_t i = 0; i < n; i++) {
        size_t len = texts[i].n;
        char *s = clair_rt_arena_alloc(len + 1);
        if (len) memcpy(s, texts[i].p, len);
        s[len] = 0;
        items[i] = s;
        free(texts[i].p);
    }
    free(texts);
    ClairList l = clair_rt_list_make(items, n, sizeof(const char *));
    free(items);
    return l;
}

static const char *clair_pdf_error(void) {
    size_t n = strlen(clair_pdf_err);
    char *s = clair_rt_arena_alloc(n + 1);
    memcpy(s, clair_pdf_err, n + 1);
    return s;
}
