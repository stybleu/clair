#define _POSIX_C_SOURCE 200809L
#include "wasm_module.h"
#include "clair_module_runtime.h"
#include "clair_workers.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int module_mode = 0;

typedef struct { AstNode *fn; char *name; } Export;
static Export *exports;
static size_t export_count;

static void bad(const AstNode *at, const char *text, const char *name, const char *type) {
    fprintf(stderr, "module error: ");
    fprintf(stderr, text, name, type ? type : "");
    if (at && at->line) fprintf(stderr, " (line %zu)", at->line);
    fputc('\n', stderr);
}

int module_prepare(AstNode *program) {
    for (size_t i = 0; i < program->child_count; i++) {
        AstNode *fn = program->children[i];
        if (fn->kind != AST_FUNCTION || !fn->decorators) continue;
        AstNode *d = fn->decorators;
        for (size_t k = 0; k < d->child_count; k++) {
            AstNode *mark = d->children[k];
            if (mark->kind != AST_CALL || !mark->text || strcmp(mark->text, "export") != 0) continue;
            if (mark->child_count) { bad(fn, "@export on %s() takes nothing: write @export alone%s", fn->text, NULL); return 0; }
            Export *more = realloc(exports, (export_count + 1) * sizeof(*exports));
            char *name = malloc(strlen(fn->text) + 1);
            if (!more || !name) { fprintf(stderr, "clair: out of memory\n"); exit(EXIT_FAILURE); }
            strcpy(name, fn->text);
            exports = more;
            exports[export_count++] = (Export){ fn, name };
            ast_free(mark);
            for (size_t j = k + 1; j < d->child_count; j++) d->children[j - 1] = d->children[j];
            d->child_count--;
            k--;
        }
        if (!d->child_count && !d->text) { ast_free(d); fn->decorators = NULL; }
    }
    if (module_mode && !export_count) {
        fprintf(stderr, "module error: no function is marked @export: write @export on the line before the def the page will call\n");
        return 0;
    }
    return 1;
}

static int is_number(const char *t) {
    static const char *const known[] = { "int", "float", "float32", "bool", "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64", NULL };
    for (size_t i = 0; t && known[i]; i++) if (strcmp(known[i], t) == 0) return 1;
    return 0;
}
static int is_address(const char *t) { return t && strncmp(t, "ptr[", 4) == 0; }

int module_check(void) {
    for (size_t i = 0; i < export_count; i++) {
        const AstNode *fn = exports[i].fn;
        for (size_t k = 0; k + 1 < fn->child_count; k++) {
            const AstNode *p = fn->children[k];
            if (is_number(p->type_name) || is_address(p->type_name)) continue;
            bad(fn, "a page gives numbers and addresses (ptr[float]...): '%s' is a %s", p->text, p->type_name);
            return 0;
        }
        if (fn->type_name && strcmp(fn->type_name, "void") != 0 && !is_number(fn->type_name) && !is_address(fn->type_name)) {
            bad(fn, "a page receives a number or an address: %s() returns a %s", fn->text, fn->type_name);
            return 0;
        }
    }
    return 1;
}

/* the C type on the side of the page: a number of JavaScript, or an address */
static const char *page_type(const char *t) {
    if (!t || strcmp(t, "void") == 0) return "void";
    return is_address(t) ? "uint32_t" : strcmp(t, "bool") == 0 ? "int32_t" : "double";
}

static void write_doors(FILE *f) {
    fputs("\n/* the doors of the page: @export */\n", f);
    for (size_t i = 0; i < export_count; i++) {
        const AstNode *fn = exports[i].fn;
        size_t n = fn->child_count ? fn->child_count - 1 : 0;
        const char *r = page_type(fn->type_name);
        fprintf(f, "__attribute__((export_name(\"%s\"))) %s clair_door_%zu(", exports[i].name, r, i);
        for (size_t k = 0; k < n; k++) fprintf(f, "%s%s a%zu", k ? ", " : "", page_type(fn->children[k]->type_name), k);
        fprintf(f, "%s) { %s", n ? "" : "void", strcmp(r, "void") == 0 ? "" : is_address(fn->type_name) ? "return (uint32_t)(uintptr_t)" : "return ");
        if (strcmp(r, "double") == 0) fputs("(double)", f);
        fprintf(f, "clair_fn_%s(", fn->text);
        for (size_t k = 0; k < n; k++) {
            const char *t = fn->children[k]->type_name;
            if (k) fputs(", ", f);
            if (is_address(t)) fprintf(f, "(void *)(uintptr_t)a%zu", k);
            else if (strcmp(t, "bool") == 0) fprintf(f, "a%zu != 0", k);
            else if (strcmp(t, "float") == 0) fprintf(f, "a%zu", k);
            else if (strcmp(t, "float32") == 0) fprintf(f, "(float)a%zu", k);
            else fprintf(f, "clair_mod_whole(a%zu)", k);
        }
        fputs("); }\n", f);
    }
    fputs("__attribute__((export_name(\"prends\"))) uint32_t clair_door_take(double octets) { return (uint32_t)(uintptr_t)malloc((size_t)octets); }\n"
          "__attribute__((export_name(\"rends\"))) void clair_door_give(uint32_t a) { free((void *)(uintptr_t)a); }\n", f);
}

static int ends(const char *s, const char *end) {
    size_t n = strlen(s), m = strlen(end);
    return n > m && strcmp(s + n - m, end) == 0;
}

/* calculs-2.js: calculs_2 */
static void module_name(const char *output, char *name, size_t size) {
    const char *slash = strrchr(output, '/');
    output = slash ? slash + 1 : output;
    size_t n = 0;
    if (*output >= '0' && *output <= '9') name[n++] = '_';
    for (; *output && *output != '.' && n + 1 < size; output++) {
        char c = *output;
        name[n++] = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ? c : '_';
    }
    name[n] = '\0';
}

static int wanted_pages(FILE *f);

static void write_base64(FILE *in, FILE *out) {
    fputc('"', out);
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned char b[3];
    size_t n;
    while ((n = fread(b, 1, 3, in)) > 0) {
        for (size_t i = n; i < 3; i++) b[i] = 0;
        char q[5] = { digits[b[0] >> 2], digits[(b[0] & 3) << 4 | b[1] >> 4], n > 1 ? digits[(b[1] & 15) << 2 | b[2] >> 6] : '=',
                      n > 2 ? digits[b[2] & 63] : '=', '\0' };
        fputs(q, out);
    }
    fputc('"', out);
}

/* Avoid embedding the same binary twice when no loop was vectorized. */
static int same_wasm(FILE *a, FILE *b) {
    unsigned char x[4096], y[4096];
    size_t n;
    int same;
    do {
        n = fread(x, 1, sizeof(x), a);
        same = n == fread(y, 1, sizeof(y), b) && !memcmp(x, y, n);
    } while (same && n == sizeof(x));
    same = same && !ferror(a) && !ferror(b);
    rewind(a);
    rewind(b);
    return same;
}

static int write_js(const char *output, const char *scalar_path, const char *simd_path, int workers) {
    FILE *scalar = scalar_path ? fopen(scalar_path, "rb") : NULL;
    FILE *simd = simd_path ? fopen(simd_path, "rb") : NULL;
    FILE *out = NULL;
    int ok = 0;
    if ((scalar_path && !scalar) || (simd_path && !simd)) goto done;
    if (scalar && simd && same_wasm(scalar, simd)) {
        fclose(simd);
        simd = NULL;
    }
    out = fopen(output, "w");
    if (!out) goto done;
    char name[128];
    module_name(output, name, sizeof(name));
    fprintf(out, "/* Module de calcul ecrit par Clair (clair --module) : ne pas modifier a la main. const m = await %s.ouvre() ; m.nom(...) */\n"
                 "const %s = (() => {\n", name, name);
    /* Workers can copy just wasm and ouvre.toString(). Select before ouvre
       and inline a memory size that covers either variant. */
    int pages = scalar ? wanted_pages(scalar) : 0;
    if (simd) {
        int n = wanted_pages(simd);
        if (n > pages) pages = n;
    }
    if (scalar && simd) {
        fputs("  // (module (func (result v128) i32.const 0 i8x16.splat))\n"
              "  const simd = typeof WebAssembly === 'object' && typeof WebAssembly.validate === 'function' &&\n"
              "    WebAssembly.validate(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,123,3,2,1,0,10,8,1,6,0,65,0,253,15,11]));\n"
              "  const wasm = simd ? ", out);
        write_base64(simd, out);
        fputs(" : ", out);
        write_base64(scalar, out);
    } else {
        fprintf(out, "  const simd = %s;\n  const wasm = ", simd ? "true" : "false");
        write_base64(simd ? simd : scalar, out);
    }
    fprintf(out, ";\n"
        "  /* options : memoire (une WebAssembly.Memory a partager), ecris(texte, erreur) (sinon la console), stop(code) */\n"
        "  const ouvre = async (options = {}) => {\n"
        "    const memory = options.memoire || new WebAssembly.Memory({ initial: %d }), octets = () => new Uint8Array(memory.buffer);\n", pages + 16);
    fputs(
        "    let ligne = ['', ''];\n"
        "    const ecris = options.ecris || ((t, e) => { ligne[e] += t; const l = ligne[e].split('\\n'); ligne[e] = l.pop(); for (const x of l) console[e ? 'error' : 'log'](x); });\n"
        "    const nombre = (x, p, k) => {\n"
        "      if (x !== x) return 'nan'; if (x === Infinity) return 'inf'; if (k === 102) return x.toFixed(Math.min(p, 100));\n"
        "      const e2 = s => s.replace(/e([+-])(\\d)$/, 'e$10$2'); if (k === 101) return e2(x.toExponential(Math.min(p, 100))); if (!x) return '0'; p = Math.max(1, Math.min(p, 100));\n"
        "      const t = x.toExponential(p - 1), e = +t.slice(t.indexOf('e') + 1), court = s => s.includes('.') ? s.replace(/0+$/, '').replace(/\\.$/, '') : s;\n"
        "      return e < -4 || e >= p ? court(t.slice(0, t.indexOf('e'))) + e2(t.slice(t.indexOf('e'))) : court(x.toFixed(Math.min(100, Math.max(0, p - 1 - e))));\n"
        "    };\n"
        "    const env = { memory, fmod: (a, b) => a % b };\n"
        "    for (const f of ['sin', 'cos', 'tan', 'asin', 'acos', 'atan', 'atan2', 'exp', 'log', 'log2', 'log10', 'pow', 'sinh', 'cosh', 'tanh', 'cbrt', 'asinh', 'acosh', 'atanh', 'expm1', 'log1p']) env[f] = Math[f];\n"
        "    env.clair_page_write = (a, n, e) => ecris(new TextDecoder().decode(octets().slice(a, a + n)), e);\n"
        "    env.clair_page_stop = c => { if (options.stop) options.stop(c); throw new Error('Clair : le calcul s\\'est arrete (' + c + ')'); };\n"
        "    env.clair_page_number = (x, p, k, a) => { const t = nombre(x, p, k).slice(0, 399), o = octets(); for (let i = 0; i < t.length; i++) o[a + i] = t.charCodeAt(i); return t.length; };\n"
        "    env.clair_page_read = (a, u) => { const o = octets(); let t = ''; for (let i = a; o[i] && t.length < 400; i++) t += String.fromCharCode(o[i]); const m = /^\\s*[+-]?(\\d+\\.?\\d*([eE][+-]?\\d+)?|\\.\\d+([eE][+-]?\\d+)?|inf|nan)/.exec(t); new DataView(memory.buffer).setInt32(u, m ? m[0].length : 0, true); return m ? m[1] === 'inf' ? (/-/.test(m[0]) ? -Infinity : Infinity) : m[1] === 'nan' ? NaN : +m[0] : 0; };\n", out);
    if (workers)
        fputs("    const X = options.module ? (await WebAssembly.instantiate(options.module, { env })).exports :\n"
              "      (await WebAssembly.instantiate(Uint8Array.from(atob(wasm), c => c.charCodeAt(0)), { env })).instance.exports;\n", out);
    else
        fputs("    const r = await WebAssembly.instantiate(Uint8Array.from(atob(wasm), c => c.charCodeAt(0)), { env }), X = r.instance.exports;\n", out);
    fputs(
        "    /* une zone de n nombres dans la memoire du module, a donner a un ptr ; elle se relit par zone.vue() */\n"
        "    const zone = (n, T = Float64Array) => { const a = X.prends(Math.max(1, n) * T.BYTES_PER_ELEMENT); if (!a) throw new Error('Clair : plus de memoire'); return { adresse: a, vue: () => new T(memory.buffer, a, n), rends: () => X.rends(a), valueOf: () => a }; };\n"
        "    return { ...X, memoire: memory, zone };\n"
        "  };\n", out);
    if (workers) {
        fputs((const char *)clair_workers_text, out);
        fputs("  return { wasm, ouvre, simd, equipe };\n", out);
    } else {
        fputs("  return { wasm, ouvre, simd };\n", out);
    }
    fputs(
        "})();\n"
        "if (typeof module === 'object' && module.exports) module.exports = ", out);
    fprintf(out, "%s;\n", name);
    ok = (!scalar || !ferror(scalar)) && (!simd || !ferror(simd)) && !ferror(out);
done:
    if (scalar) fclose(scalar);
    if (simd) fclose(simd);
    if (out && fclose(out) != 0) ok = 0;
    if (!ok) fprintf(stderr, "clair: cannot write %s\n", output);
    return !ok;
}

/* the pages of 64 KB the module asks for at least: read in its import section */
static int wanted_pages(FILE *f) {
    unsigned char b[65536];
    size_t n = fread(b, 1, sizeof(b), f), p = 8;
    rewind(f);
    int pages = 32;
#define LEB(v) do { unsigned s_ = 0; v = 0; while (p < n) { unsigned c_ = b[p++]; v |= (c_ & 127) << s_; s_ += 7; if (!(c_ & 128)) break; } } while (0)
    while (p < n) {
        unsigned id = b[p++], size, count, x;
        LEB(size);
        size_t end = p + size;
        if (id == 2) {
            LEB(count);
            for (unsigned i = 0; i < count && p < n; i++) {
                LEB(x); p += x;
                LEB(x); p += x;
                unsigned kind = p < n ? b[p++] : 0;
                if (kind == 0) LEB(x);
                else if (kind == 2) { unsigned flags; LEB(flags); LEB(x); if (flags & 1) LEB(flags); pages = (int)x; }
                else break;
            }
            break;
        }
        p = end;
    }
#undef LEB
    return pages;
}

static int run(char *const args[]) {
    pid_t pid = fork();
    if (pid < 0) { perror("clair: fork"); return 1; }
    if (pid == 0) { execvp(args[0], args); perror("clair: clang"); _exit(127); }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) { perror("clair: waitpid"); return 1; }
    return !WIFEXITED(status) || WEXITSTATUS(status) != 0;
}

/* clang alone does not link for a page: it asks wasm-ld, which comes with lld */
static int has_tools(void) {
    char line[1024] = "";
    FILE *f = popen("clang --target=wasm32 -print-prog-name=wasm-ld 2>/dev/null", "r");
    if (f) { if (!fgets(line, sizeof(line), f)) line[0] = 0; pclose(f); }
    line[strcspn(line, "\n")] = 0;
    if (line[0] == '/' && access(line, X_OK) == 0) return 1;
    fprintf(stderr, line[0] ? "clair: a module needs wasm-ld, which comes with lld (Termux: pkg install lld ; Debian, Ubuntu: apt install lld)\n"
                            : "clair: a module needs clang and lld (Termux: pkg install clang lld ; Debian, Ubuntu: apt install clang lld)\n");
    return 0;
}

static int compile_wasm(const char *cpath, char *dir, const char *wasm, int simd) {
    char *const args[] = {
        "clang", "--target=wasm32", "-O3", "-mbulk-memory", simd ? "-msimd128" : "-mno-simd128",
        "-std=c11", "-fwrapv", "-ffp-contract=off", "-fno-math-errno",
        "-ffunction-sections", "-fno-builtin-printf", "-fno-builtin-strlen", "-fno-builtin-wcslen", "-nostdlib", "-w", "-I", dir, "-Dmain=clair_program_main",
        "-Wl,--no-entry", "-Wl,--gc-sections", "-Wl,--import-memory", "-Wl,-z,stack-size=131072", "-Wl,--stack-first",
        "-Wl,--strip-all", (char *)cpath, "-o", (char *)wasm, NULL };
    int rc = run(args);
    if (rc) fprintf(stderr, "clair: this module could not be compiled: it uses something a page does not have yet (files, threads, a window...)\n");
    return rc;
}

int module_build(const char *cpath, const char *output, ModuleSimd simd, int workers) {
    if (!has_tools()) return 1;
    static const char *const HEADERS[] = { "inttypes.h", "math.h", "stdio.h", "stdlib.h", "string.h", "errno.h", "limits.h", NULL };
    size_t size = strlen(output) + 64;
    char *dir = malloc(size), *path = malloc(size), *scalar = malloc(size), *vector = malloc(size);
    int rc = 1;
    if (!dir || !path || !scalar || !vector) { fprintf(stderr, "clair: out of memory\n"); goto done; }
    snprintf(dir, size, "%s.entetes.XXXXXX", output);
    if (!mkdtemp(dir)) { perror("clair: cannot create module directory"); goto done; }
    rc = 0;
    for (size_t i = 0; HEADERS[i] && !rc; i++) {
        snprintf(path, size, "%s/%s", dir, HEADERS[i]);
        FILE *f = fopen(path, "w");
        if (!f) { fprintf(stderr, "clair: cannot write %s\n", path); rc = 1; break; }
        fputs(strcmp(HEADERS[i], "limits.h") == 0 ? "#pragma once\n#include_next <limits.h>\n" : "#include \"clair_module_rt.h\"\n", f);
        fclose(f);
    }
    snprintf(path, size, "%s/clair_module_rt.h", dir);
    FILE *f = rc ? NULL : fopen(path, "w");
    if (f) {
        fputs((const char *)clair_module_runtime_text, f);
        fclose(f);
    } else rc = 1;
    f = rc ? NULL : fopen(cpath, "a");
    if (f) { write_doors(f); fclose(f); } else rc = 1;
    if (!rc && ends(output, ".wasm")) {
        rc = compile_wasm(cpath, dir, output, simd == MODULE_SIMD_ON);
    } else if (!rc) {
        snprintf(scalar, size, "%s/scalar.wasm", dir);
        snprintf(vector, size, "%s/simd.wasm", dir);
        if (simd != MODULE_SIMD_ON) rc = compile_wasm(cpath, dir, scalar, 0);
        if (!rc && simd != MODULE_SIMD_OFF) rc = compile_wasm(cpath, dir, vector, 1);
        if (!rc) rc = write_js(output, simd == MODULE_SIMD_ON ? NULL : scalar, simd == MODULE_SIMD_OFF ? NULL : vector, workers);
        remove(scalar);
        remove(vector);
    }
    for (size_t i = 0; HEADERS[i]; i++) { snprintf(path, size, "%s/%s", dir, HEADERS[i]); remove(path); }
    snprintf(path, size, "%s/clair_module_rt.h", dir);
    remove(path);
    rmdir(dir);
done:
    free(dir); free(path); free(scalar); free(vector);
    return rc;
}
