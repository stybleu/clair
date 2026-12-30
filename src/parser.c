#include "tables.h"
#include "glsl.h"
#include <ctype.h>
#include "parser.h"
#include "diagnostics.h"
#include "units.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int no_choice;       /* V0.88: 1 while reading xs in [v for v in xs if cond] */

/* V0.49: a node made now belongs to the line of the last token read */
static void next(Parser *p) {
    ast_current_line = p->current.line;
    p->previous = p->current;
    p->current = lexer_next(&p->lexer);
}

static int expect(Parser *p, TokenKind kind, const char *what) {
    if (p->current.kind == kind) { next(p); return 1; }
    fprintf(stderr, "parse error at %zu:%zu: expected %s, got %s\n",
            p->current.line, p->current.column, what, token_kind_name(p->current.kind));
    clair_diag_show(80, ast_current_file, p->current.line, p->current.column, "expected token");
    p->had_error = 1;
    return 0;
}

static AstNode *parse_expression(Parser *p);

/*
 * V0.72: pass, as in Python: a statement that does nothing, to keep the place of a
 * body not written yet (def plus_tard() { pass }, Class Moteur { pass }).  It is
 * not a keyword: a variable may still be called pass (pass = 3, pass.x, pass: int).
 */
static int at_pass(Parser *p) {
    if (p->current.kind != TOKEN_IDENTIFIER || p->current.length != 4 ||
        memcmp(p->current.start, "pass", 4) != 0) return 0;
    Lexer ahead = p->lexer;
    switch (lexer_next(&ahead).kind) {
        case TOKEN_EQUAL: case TOKEN_LPAREN: case TOKEN_DOT: case TOKEN_LBRACKET: case TOKEN_COLON:
        case TOKEN_PLUS_EQUAL: case TOKEN_MINUS_EQUAL: case TOKEN_STAR_EQUAL: case TOKEN_SLASH_EQUAL:
        case TOKEN_PERCENT_EQUAL: case TOKEN_AMP_EQUAL: case TOKEN_PIPE_EQUAL: case TOKEN_CARET_EQUAL:
        case TOKEN_SHL_EQUAL: case TOKEN_SHR_EQUAL:
            return 0;
        default:
            return 1;
    }
}

static AstNode *parse_block(Parser *p);
static AstNode *parse_function_impl(Parser *p, const char *owner, size_t owner_len);
static int parse_unit(Parser *p, AstNode *node);

/* a text written in the program: \n \t \r \\ \" \' and \xHH, like Python; another \ stays as it is */
static AstNode *string_node(const char *s, size_t length) {
    char *text = malloc(length + 1);
    if (!text) return NULL;
    size_t n = 0;
    for (size_t i = 0; i < length; i++) {
        char c = s[i], e = i + 1 < length ? s[i + 1] : '\0';
        int hex = e == 'x' && i + 3 < length && isxdigit((unsigned char)s[i + 2]) && isxdigit((unsigned char)s[i + 3]);
        if (c != '\\') text[n++] = c;
        else if (e == 'n') { text[n++] = '\n'; i++; }
        else if (e == 't') { text[n++] = '\t'; i++; }
        else if (e == 'r') { text[n++] = '\r'; i++; }
        else if (e == '\\' || e == '"' || e == '\'') { text[n++] = e; i++; }
        else if (hex && !(s[i + 2] == '0' && s[i + 3] == '0')) {
            char digits[3] = { s[i + 2], s[i + 3], '\0' };
            text[n++] = (char)strtol(digits, NULL, 16);
            i += 3;
        } else {
            text[n++] = c;
        }
    }
    AstNode *node = ast_new(AST_STRING, text, n);
    free(text);
    return node;
}

/*
 * V0.81: f-strings, as Python.  f"{nom} a {age} ans", f"{x:.2f}", f"{n:>8,}", f"{x=}", f"{s!r}",
 * f"{x:{largeur}.2f}", {{ and }} for the braces themselves.  They become
 *     @fstring(pieces): the texts (AST_STRING) and the values: @fval(x) or @fval(x, format),
 *     @fstr(x...) for !s, @frepr(x...) for !r (the format is then the format of the text)
 * checked by the semantic pass, and written in C in one go (no text made for each piece).
 */
typedef struct { const char *s; size_t line, column; } FsPlace;

static void fstring_where(const Token *t, const char *at, size_t *line, size_t *column) {
    *line = t->line;
    *column = t->column + 2;                       /* after f" */
    for (const char *q = t->start; q < at; q++) {
        if (*q == '\n') { (*line)++; *column = 1; }
        else (*column)++;
    }
}

static AstNode *fstring_fail(Parser *p, const Token *t, const char *at, const char *message) {
    size_t line, column;
    fstring_where(t, at, &line, &column);
    fprintf(stderr, "parse error at %zu:%zu: f-string: %s\n", line, column, message);
    clair_diag_show(80, ast_current_file, line, column, "f-string");
    p->had_error = 1;
    return NULL;
}

/* the end of a text in braces (its other quote), or NULL */
static const char *fstring_skip_text(const char *q, const char *end) {
    char quote = *q++;
    while (q < end && *q != quote) {
        if (*q == '\\' && q + 1 < end) q++;
        q++;
    }
    return q < end ? q + 1 : NULL;
}

static AstNode *fstring_parts(Parser *p, const Token *t, const char *s, const char *end, int in_format);

/* an expression written in braces, read by a parser of its own on its place in the file */
static AstNode *fstring_expression(Parser *p, const Token *t, const char *from, const char *to) {
    const char *a = from, *b = to;
    while (a < b && (*a == ' ' || *a == '\t')) a++;
    if (a == b) return fstring_fail(p, t, from, "valid expression required before '}'");
    size_t n = (size_t)(b - from);
    char *text = malloc(n + 1);
    if (!text) return NULL;
    memcpy(text, from, n);
    text[n] = '\0';
    size_t line, column;
    fstring_where(t, from, &line, &column);
    Parser sub;
    lexer_init(&sub.lexer, text);
    sub.lexer.line = line;
    sub.lexer.column = column;
    sub.had_error = 0;
    sub.loop_depth = 0;
    sub.hidden_count = p->hidden_count;
    sub.current.kind = TOKEN_EOF;
    next(&sub);
    AstNode *e = NULL;
    if (sub.current.kind == TOKEN_ERROR) fstring_fail(p, t, from, "a text in braces is not closed");
    else e = parse_expression(&sub);
    if (e && sub.current.kind != TOKEN_EOF) {
        fprintf(stderr, "parse error at %zu:%zu: f-string: expected '}' after the expression, got %s\n",
                sub.current.line, sub.current.column, token_kind_name(sub.current.kind));
        clair_diag_show(80, ast_current_file, sub.current.line, sub.current.column, "f-string");
        ast_free(e);
        e = NULL;
    }
    p->hidden_count = sub.hidden_count;
    if (!e || sub.had_error) { p->had_error = 1; ast_free(e); e = NULL; }
    free(text);
    ast_current_line = t->line;
    return e;
}

static int fstring_add(AstNode *call, AstNode *piece) {
    if (!piece) return 0;
    if (!ast_add_child(call, piece)) { ast_free(piece); return 0; }
    return 1;
}

/* the text from lit to at: an AST_STRING piece, {{ and }} once */
static int fstring_text(AstNode *call, const char *lit, const char *at) {
    if (lit == at) return 1;
    char *raw = malloc((size_t)(at - lit) + 1);
    if (!raw) return 0;
    size_t n = 0;
    for (const char *q = lit; q < at; q++) {
        raw[n++] = *q;
        if ((*q == '{' || *q == '}') && q + 1 < at && q[1] == *q) q++;
    }
    AstNode *piece = string_node(raw, n);
    free(raw);
    return fstring_add(call, piece);
}

static AstNode *fstring_parts(Parser *p, const Token *t, const char *s, const char *end, int in_format) {
    AstNode *call = ast_new(AST_CALL, "@fstring", 8);
    if (!call) return NULL;
    const char *lit = s, *q = s;
    while (q < end) {
        if (*q == '\\' && q + 1 < end) { q += 2; continue; }
        if (*q == '}') {
            if (q + 1 < end && q[1] == '}' && !in_format) { q += 2; continue; }
            ast_free(call);
            return fstring_fail(p, t, q, "single '}' is not allowed (write }} for a brace)");
        }
        if (*q != '{') { q++; continue; }
        if (q + 1 < end && q[1] == '{' && !in_format) { q += 2; continue; }
        if (!fstring_text(call, lit, q)) { ast_free(call); return NULL; }
        /* the expression: up to ! : = or } outside brackets and texts */
        const char *e = q + 1, *debug_end = NULL;
        int depth = 0;
        while (e < end) {
            char c = *e;
            if (c == '"' || c == '\'') {
                const char *after = fstring_skip_text(e, end);
                if (!after) { ast_free(call); return fstring_fail(p, t, e, "a text in braces is not closed"); }
                e = after;
                continue;
            }
            if (c == '(' || c == '[' || c == '{') depth++;
            else if (c == ')' || c == ']' || (c == '}' && depth > 0)) depth--;
            else if (depth == 0 && (c == '}' || c == ':' || (c == '!' && (e + 1 >= end || e[1] != '=')))) break;
            else if (depth == 0 && c == '=' && (e + 1 >= end || e[1] != '=') &&
                     !(e > q + 1 && strchr("=!<>", e[-1]))) {
                const char *w = e + 1;
                while (w < end && (*w == ' ' || *w == '\t')) w++;
                if (w < end && (*w == '}' || *w == '!' || *w == ':')) { debug_end = w; break; }
            }
            e++;
        }
        if (e >= end) { ast_free(call); return fstring_fail(p, t, q, "expecting '}'"); }
        AstNode *value = fstring_expression(p, t, q + 1, debug_end ? e : e);
        if (!value) { ast_free(call); return NULL; }
        if (debug_end) {                                   /* f"{x=}": x= then repr(x) */
            AstNode *text = ast_new(AST_STRING, q + 1, (size_t)(debug_end - (q + 1)));
            if (!fstring_add(call, text)) { ast_free(value); ast_free(call); return NULL; }
            e = debug_end;
        }
        char conversion = 0;
        if (*e == '!') {
            conversion = e + 1 < end ? e[1] : 0;
            if (conversion == 'a') {
                ast_free(value); ast_free(call);
                return fstring_fail(p, t, e, "!a is not in Clair: !r gives the repr (with its quotes)");
            }
            if ((conversion != 'r' && conversion != 's') || e + 2 >= end || (e[2] != '}' && e[2] != ':')) {
                ast_free(value); ast_free(call);
                return fstring_fail(p, t, e, "invalid conversion character: expected 's' or 'r'");
            }
            e += 2;
        }
        AstNode *format = NULL;
        if (*e == ':') {
            const char *f = e + 1;
            int level = 0;
            while (f < end) {
                if (*f == '{') level++;
                else if (*f == '}') { if (level == 0) break; level--; }
                f++;
            }
            if (f >= end) { ast_free(value); ast_free(call); return fstring_fail(p, t, e, "expecting '}'"); }
            format = fstring_parts(p, t, e + 1, f, 1);
            if (!format) { ast_free(value); ast_free(call); return NULL; }
            e = f;
        }
        if (debug_end && !conversion && !format) conversion = 'r';
        const char *name = conversion == 'r' ? "@frepr" : conversion == 's' ? "@fstr" : "@fval";
        AstNode *piece = ast_new(AST_CALL, name, strlen(name));
        if (!piece || !ast_add_child(piece, value)) { ast_free(piece); ast_free(value); ast_free(format); ast_free(call); return NULL; }
        if (format && !ast_add_child(piece, format)) { ast_free(format); ast_free(piece); ast_free(call); return NULL; }
        if (!fstring_add(call, piece)) { ast_free(call); return NULL; }
        q = e + 1;
        lit = q;
    }
    if (!fstring_text(call, lit, end)) { ast_free(call); return NULL; }
    if (call->child_count == 0) {                          /* f"" */
        ast_free(call);
        return ast_new(AST_STRING, "", 0);
    }
    if (call->child_count == 1 && call->children[0]->kind == AST_STRING) {   /* f"no braces" */
        AstNode *only = call->children[0];
        call->child_count = 0;
        ast_free(call);
        return only;
    }
    return call;
}

static AstNode *parse_fstring(Parser *p, Token t) {
    size_t saved = ast_current_line;
    ast_current_line = t.line;
    AstNode *n = fstring_parts(p, &t, t.start, t.start + t.length, 0);
    ast_current_line = saved;
    return n;
}

static AstNode *make_binary(Token op, AstNode *left, AstNode *right) {
    AstNode *bin = ast_new(AST_BINARY, op.start, op.length);
    if (!bin) {
        ast_free(left);
        ast_free(right);
        return NULL;
    }
    bin->op_column = op.column;
    if (!ast_add_child(bin, left)) {
        ast_free(bin);
        ast_free(left);
        ast_free(right);
        return NULL;
    }
    if (!ast_add_child(bin, right)) {
        ast_free(bin);
        ast_free(right);
        return NULL;
    }
    return bin;
}

static AstNode *parse_call_after_name(Parser *p, Token name) {
    AstNode *call = ast_new(AST_CALL, name.start, name.length);
    if (!call) return NULL;

    if (!expect(p, TOKEN_LPAREN, "'('") ) { ast_free(call); return NULL; }
    const char *args_from = p->current.start;

    if (p->current.kind != TOKEN_RPAREN) {
        for (;;) {
            /* V0.75: key=f, reverse=true (sorted, sort, min, max) */
            AstNode *arg = NULL;
            if (p->current.kind == TOKEN_IDENTIFIER) {
                Lexer ahead = p->lexer;
                if (lexer_next(&ahead).kind == TOKEN_EQUAL) {
                    Token name = p->current;
                    next(p);
                    next(p);
                    AstNode *value = parse_expression(p);
                    arg = value ? ast_new(AST_KWARG, name.start, name.length) : NULL;
                    if (!arg || !ast_add_child(arg, value)) { ast_free(arg); ast_free(value); ast_free(call); return NULL; }
                }
            }
            if (!arg) arg = parse_expression(p);
            if (!arg) { ast_free(call); return NULL; }
            if (!ast_add_child(call, arg)) { ast_free(arg); ast_free(call); return NULL; }

            if (p->current.kind != TOKEN_COMMA) break;
            next(p);
        }
    }

    /* V0.59: assert(x == 3) says "assertion failed: x == 3" when it fails */
    if (p->current.kind == TOKEN_RPAREN && call->text &&
        (strcmp(call->text, "assert") == 0 || strcmp(call->text, "assert_equal") == 0)) {
        size_t n = (size_t)(p->current.start - args_from);
        call->src_text = malloc(n + 1);
        if (call->src_text) {
            size_t w = 0;
            for (size_t i = 0; i < n; i++) {                  /* on one line, spaces kept single */
                char c = args_from[i] == '\n' || args_from[i] == '\t' || args_from[i] == '\r' ? ' ' : args_from[i];
                if (c == ' ' && w > 0 && call->src_text[w - 1] == ' ') continue;
                call->src_text[w++] = c;
            }
            while (w > 0 && call->src_text[w - 1] == ' ') w--;
            call->src_text[w] = '\0';
        }
    }

    if (!expect(p, TOKEN_RPAREN, "')'")) { ast_free(call); return NULL; }
    return call;
}

static AstNode *parse_atom(Parser *p) {
    Token t = p->current;

    if (t.kind == TOKEN_INTEGER) {
        /* 1_000, 0xFF, 0b1010, 0o17: kept as plain decimal digits */
        char digits[400];
        if (!clair_integer_to_decimal(t.start, t.length, digits, sizeof(digits))) {
            fprintf(stderr, "parse error at %zu:%zu: invalid number %.*s\n", t.line, t.column, (int)t.length, t.start);
            p->had_error = 1;
            return NULL;
        }
        next(p);
        if (p->current.kind == TOKEN_LBRACKET) {
            /* V0.48: 400000[m] is the float 400000.0[m] */
            if (strlen(digits) + 3 > sizeof(digits)) {
                fprintf(stderr, "parse error at %zu:%zu: number too long for a unit\n", t.line, t.column);
                p->had_error = 1;
                return NULL;
            }
            strcat(digits, ".0");
            AstNode *num = ast_new(AST_FLOAT, digits, strlen(digits));
            if (!num || !parse_unit(p, num)) { ast_free(num); return NULL; }
            return num;
        }
        return ast_new(AST_INTEGER, digits, strlen(digits));
    }

    if (t.kind == TOKEN_FLOAT_LITERAL) {
        /* 1_000.5: the underscores only help reading */
        next(p);
        AstNode *num = ast_new(AST_FLOAT, t.start, t.length);
        if (!num) return NULL;
        size_t n = 0;
        for (size_t i = 0; i < t.length; i++) {
            if (t.start[i] != '_') num->text[n++] = t.start[i];
        }
        num->text[n] = '\0';
        if (p->current.kind == TOKEN_LBRACKET && !parse_unit(p, num)) {   /* V0.48: 9.81[m/s^2] */
            ast_free(num);
            return NULL;
        }
        return num;
    }

    if (t.kind == TOKEN_TRUE || t.kind == TOKEN_FALSE) {
        next(p);
        return ast_new(AST_BOOL, t.start, t.length);
    }

    if (t.kind == TOKEN_STRING) {
        next(p);
        return string_node(t.start, t.length);
    }

    if (t.kind == TOKEN_FSTRING) {                          /* V0.81 */
        next(p);
        return parse_fstring(p, t);
    }

    if (t.kind == TOKEN_LBRACKET) {
        next(p);
        AstNode *list = ast_new(AST_LIST, NULL, 0);
        if (!list) return NULL;

        if (p->current.kind != TOKEN_RBRACKET) {
            for (;;) {
                AstNode *item = parse_expression(p);
                if (!item) { ast_free(list); return NULL; }
                if (list->child_count == 0 && p->current.kind == TOKEN_FOR) {
                    /*
                     * [expr for v in xs if cond]: @comprehension(v, expr, xs, cond),
                     * turned into a small function by the semantic pass
                     */
                    ast_free(list);
                    next(p);
                    Token var = p->current;
                    AstNode *comp = ast_new(AST_CALL, "@comprehension", strlen("@comprehension"));
                    AstNode *name = var.kind == TOKEN_IDENTIFIER ? ast_new(AST_IDENTIFIER, var.start, var.length) : NULL;
                    if (!comp || !name || !ast_add_child(comp, name) || !ast_add_child(comp, item)) {
                        if (var.kind != TOKEN_IDENTIFIER)
                            fprintf(stderr, "parse error at %zu:%zu: expected a variable after 'for'\n", var.line, var.column);
                        p->had_error = 1;
                        ast_free(comp);
                        return NULL;
                    }
                    next(p);
                    if (!expect(p, TOKEN_IN, "in")) { ast_free(comp); return NULL; }
                    AstNode *iterable = NULL;
                    if (p->current.kind == TOKEN_RANGE) {
                        /* range(a, b, step): kept as a call, the semantic pass makes it a for loop */
                        next(p);
                        iterable = ast_new(AST_CALL, "range", 5);
                        if (!iterable || !expect(p, TOKEN_LPAREN, "'('")) { ast_free(iterable); ast_free(comp); return NULL; }
                        while (p->current.kind != TOKEN_RPAREN) {
                            AstNode *arg = parse_expression(p);
                            if (!arg || !ast_add_child(iterable, arg)) { ast_free(arg); ast_free(iterable); ast_free(comp); return NULL; }
                            if (p->current.kind != TOKEN_COMMA) break;
                            next(p);
                        }
                        if (!expect(p, TOKEN_RPAREN, "')'")) { ast_free(iterable); ast_free(comp); return NULL; }
                    } else {
                        no_choice = 1;             /* for v in xs if cond: this if belongs to the for */
                        iterable = parse_expression(p);
                        no_choice = 0;
                    }
                    if (!iterable || !ast_add_child(comp, iterable)) { ast_free(iterable); ast_free(comp); return NULL; }
                    if (p->current.kind == TOKEN_IF) {
                        next(p);
                        AstNode *cond = parse_expression(p);
                        if (!cond || !ast_add_child(comp, cond)) { ast_free(cond); ast_free(comp); return NULL; }
                    }
                    if (!expect(p, TOKEN_RBRACKET, "']'")) { ast_free(comp); return NULL; }
                    return comp;
                }
                if (!ast_add_child(list, item)) { ast_free(item); ast_free(list); return NULL; }
                if (p->current.kind != TOKEN_COMMA) break;
                next(p);
                if (p->current.kind == TOKEN_RBRACKET) break;          /* V0.91: [1, 2,] as in Python */
            }
        }

        if (!expect(p, TOKEN_RBRACKET, "']'")) { ast_free(list); return NULL; }
        return list;
    }

    if (t.kind == TOKEN_LBRACE) {
        next(p);
        AstNode *dict = ast_new(AST_DICT, NULL, 0);
        if (!dict) return NULL;

        if (p->current.kind != TOKEN_RBRACE) {
            for (;;) {
                AstNode *key = parse_expression(p);
                if (!key) { ast_free(dict); return NULL; }
                if (!expect(p, TOKEN_COLON, "':'")) {
                    ast_free(key);
                    ast_free(dict);
                    return NULL;
                }

                AstNode *value = parse_expression(p);
                if (!value) {
                    ast_free(key);
                    ast_free(dict);
                    return NULL;
                }

                if (!ast_add_child(dict, key)) {
                    ast_free(key);
                    ast_free(value);
                    ast_free(dict);
                    return NULL;
                }
                if (!ast_add_child(dict, value)) {
                    ast_free(value);
                    ast_free(dict);
                    return NULL;
                }

                if (p->current.kind != TOKEN_COMMA) break;
                next(p);
            }
        }

        if (!expect(p, TOKEN_RBRACE, "'}'")) { ast_free(dict); return NULL; }
        return dict;
    }

    if (t.kind == TOKEN_IDENTIFIER) {
        next(p);
        if (p->current.kind == TOKEN_LPAREN) return parse_call_after_name(p, t);
        return ast_new(AST_IDENTIFIER, t.start, t.length);
    }

    /* conversions int(x) and float(x) ; V0.77: bool(x), its truth as in Python */
    if (t.kind == TOKEN_INT || t.kind == TOKEN_FLOAT || t.kind == TOKEN_BOOL) {
        next(p);
        if (p->current.kind == TOKEN_LPAREN) return parse_call_after_name(p, t);
        fprintf(stderr, "parse error at %zu:%zu: expected '(' after %s\n",
                t.line, t.column, token_kind_name(t.kind));
        p->had_error = 1;
        return NULL;
    }

    if (t.kind == TOKEN_LPAREN) {
        next(p);
        if (p->current.kind == TOKEN_RPAREN) {
            fprintf(stderr, "parse error at %zu:%zu: an empty tuple () is not supported\n", t.line, t.column);
            p->had_error = 1;
            return NULL;
        }
        AstNode *e = parse_expression(p);
        if (!e) return NULL;
        if (p->current.kind == TOKEN_COMMA) {
            /* V0.76: (a, b), (x,) : a tuple */
            AstNode *tuple = ast_new(AST_TUPLE, NULL, 0);
            if (!tuple || !ast_add_child(tuple, e)) { ast_free(tuple); ast_free(e); return NULL; }
            tuple->line = t.line;
            while (p->current.kind == TOKEN_COMMA) {
                next(p);
                if (p->current.kind == TOKEN_RPAREN) break;
                AstNode *x = parse_expression(p);
                if (!x || !ast_add_child(tuple, x)) { ast_free(x); ast_free(tuple); return NULL; }
            }
            if (!expect(p, TOKEN_RPAREN, "')'")) { ast_free(tuple); return NULL; }
            return tuple;
        }
        if (!expect(p, TOKEN_RPAREN, "')'")) { ast_free(e); return NULL; }
        return e;
    }

    /* V0.81: "abc or f"{x without its end */
    if (t.kind == TOKEN_ERROR && t.start > p->lexer.source && (t.start[-1] == '"' || t.start[-1] == '\'')) {
        int fs = t.start - 1 > p->lexer.source && (t.start[-2] == 'f' || t.start[-2] == 'F');
        fprintf(stderr, "parse error at %zu:%zu: %s\n", t.line, t.column,
                fs ? "f-string: a { has no } before the end of the line, or the text has no closing quote"
                   : "a text has no closing quote");
        clair_diag_show(80, ast_current_file, t.line, t.column, fs ? "f-string" : "text");
        p->had_error = 1;
        return NULL;
    }
    Token location = t;
    if (t.line > p->previous.line && (p->previous.kind == TOKEN_STAR || p->previous.kind == TOKEN_PLUS || p->previous.kind == TOKEN_MINUS || p->previous.kind == TOKEN_SLASH)) location = p->previous;
    clair_diag_show(80, ast_current_file, location.line, location.column, "expected expression");
    fprintf(stderr, "parse error at %zu:%zu: expected expression, got %s\n",
            t.line, t.column, token_kind_name(t.kind));
    p->had_error = 1;
    return NULL;
}

/*
 * xs[a:b], xs[:b], xs[a:], xs[::c] ...  (after '[' and the optional first
 * bound): the call @slice<s><e><c> whose children are the list, then the
 * bounds that are written, <s><e><c> being 1 for a written part, 0 otherwise.
 */
static AstNode *parse_slice_after(Parser *p, AstNode *base, AstNode *start) {
    AstNode *parts[3] = { start, NULL, NULL };
    if (p->current.kind != TOKEN_COLON) {
        fprintf(stderr, "parse error at %zu:%zu: expected an index or a slice between [ and ]\n",
                p->current.line, p->current.column);
        p->had_error = 1;
        ast_free(start);
        ast_free(base);
        return NULL;
    }
    next(p);
    for (int k = 1; k < 3; k++) {
        if (p->current.kind != TOKEN_COLON && p->current.kind != TOKEN_RBRACKET) {
            parts[k] = parse_expression(p);
            if (!parts[k]) {
                for (int j = 0; j < 3; j++) ast_free(parts[j]);
                ast_free(base);
                return NULL;
            }
        }
        if (k == 1 && p->current.kind == TOKEN_COLON) next(p);
        else break;
    }
    if (!expect(p, TOKEN_RBRACKET, "']'")) {
        for (int j = 0; j < 3; j++) ast_free(parts[j]);
        ast_free(base);
        return NULL;
    }
    char name[16];
    snprintf(name, sizeof(name), "@slice%d%d%d", parts[0] != NULL, parts[1] != NULL, parts[2] != NULL);
    AstNode *call = ast_new(AST_CALL, name, strlen(name));
    int ok = call && ast_add_child(call, base);
    if (!ok) ast_free(base);
    for (int k = 0; k < 3; k++) {
        if (!parts[k]) continue;
        if (ok && ast_add_child(call, parts[k])) continue;
        ok = 0;
        ast_free(parts[k]);
    }
    if (!ok) {
        ast_free(call);
        return NULL;
    }
    return call;
}

static AstNode *parse_primary(Parser *p) {
    AstNode *base = parse_atom(p);
    if (!base) return NULL;

    for (;;) {
        /* V0.75: ops[i](x), ajouteur(3)(4): a call of the value just read (on the same line) */
        if (p->current.kind == TOKEN_LPAREN && p->current.line == p->previous.line) {
            Token marker = { TOKEN_IDENTIFIER, "@call", 5, p->current.line, p->current.column };
            AstNode *call = parse_call_after_name(p, marker);
            if (!call) { ast_free(base); return NULL; }
            if (!ast_add_child(call, base)) { ast_free(call); ast_free(base); return NULL; }
            for (size_t i = call->child_count - 1; i > 0; i--) call->children[i] = call->children[i - 1];
            call->children[0] = base;
            base = call;
            continue;
        }
        if (p->current.kind == TOKEN_LBRACKET) {
            next(p);
            if (p->current.kind == TOKEN_COLON || p->current.kind == TOKEN_RBRACKET) {
                base = parse_slice_after(p, base, NULL);
                if (!base) return NULL;
                continue;
            }
            AstNode *index = parse_expression(p);
            if (!index) { ast_free(base); return NULL; }
            if (p->current.kind == TOKEN_COLON) {
                base = parse_slice_after(p, base, index);
                if (!base) return NULL;
                continue;
            }
            if (!expect(p, TOKEN_RBRACKET, "']'")) {
                ast_free(index);
                ast_free(base);
                return NULL;
            }

            AstNode *node = ast_new(AST_INDEX, NULL, 0);
            if (!node) {
                ast_free(base);
                ast_free(index);
                return NULL;
            }
            if (!ast_add_child(node, base)) {
                ast_free(node);
                ast_free(base);
                ast_free(index);
                return NULL;
            }
            if (!ast_add_child(node, index)) {
                ast_free(node);
                ast_free(index);
                return NULL;
            }
            base = node;
            continue;
        }

        if (p->current.kind == TOKEN_DOT) {
            next(p);
            Token field = p->current;
            if (!expect(p, TOKEN_IDENTIFIER, "field name")) {
                ast_free(base);
                return NULL;
            }

            /* receiver.method(args): children are [receiver, arg1, arg2, ...] */
            if (p->current.kind == TOKEN_LPAREN) {
                AstNode *call = parse_call_after_name(p, field);
                if (!call) {
                    ast_free(base);
                    return NULL;
                }

                AstNode *method = ast_new(AST_METHOD_CALL, field.start, field.length);
                if (!method) {
                    ast_free(call);
                    ast_free(base);
                    return NULL;
                }
                if (!ast_add_child(method, base)) {
                    ast_free(method);
                    ast_free(call);
                    ast_free(base);
                    return NULL;
                }
                for (size_t i = 0; i < call->child_count; i++) {
                    if (!ast_add_child(method, call->children[i])) {
                        for (size_t j = i; j < call->child_count; j++) ast_free(call->children[j]);
                        call->child_count = 0;
                        ast_free(call);
                        ast_free(method);
                        return NULL;
                    }
                }
                call->child_count = 0;
                ast_free(call);
                base = method;
                continue;
            }

            AstNode *node = ast_new(AST_MEMBER, field.start, field.length);
            if (!node) {
                ast_free(base);
                return NULL;
            }
            if (!ast_add_child(node, base)) {
                ast_free(node);
                ast_free(base);
                return NULL;
            }
            base = node;
            continue;
        }

        break;
    }

    return base;
}

static AstNode *parse_unary(Parser *p) {
    if (p->current.kind == TOKEN_MINUS || p->current.kind == TOKEN_TILDE) {
        Token op = p->current;
        next(p);

        AstNode *operand = parse_unary(p);
        if (!operand) return NULL;

        AstNode *unary = ast_new(AST_UNARY, op.start, op.length);
        if (!unary || !ast_add_child(unary, operand)) {
            ast_free(unary);
            ast_free(operand);
            return NULL;
        }
        return unary;
    }

    return parse_primary(p);
}

static AstNode *parse_factor(Parser *p) {
    AstNode *left = parse_unary(p);
    if (!left) return NULL;

    while (p->current.kind == TOKEN_STAR || p->current.kind == TOKEN_SLASH ||
           p->current.kind == TOKEN_PERCENT) {
        Token op = p->current;
        next(p);

        AstNode *right = parse_unary(p);
        if (!right) { ast_free(left); return NULL; }
        left = make_binary(op, left, right);
        if (!left) return NULL;
    }

    return left;
}

static AstNode *parse_additive(Parser *p) {
    AstNode *left = parse_factor(p);
    if (!left) return NULL;

    while (p->current.kind == TOKEN_PLUS || p->current.kind == TOKEN_MINUS) {
        Token op = p->current;
        next(p);

        AstNode *right = parse_factor(p);
        if (!right) { ast_free(left); return NULL; }
        left = make_binary(op, left, right);
        if (!left) return NULL;
    }

    return left;
}

/* V0.53: value ± uncertainty, below + and - (x + 1.0 ± 0.1 is (x + 1.0) ± 0.1), written once */
static AstNode *parse_plusminus(Parser *p) {
    AstNode *left = parse_additive(p);
    if (!left || p->current.kind != TOKEN_PLUSMINUS) return left;
    Token op = p->current;
    next(p);
    AstNode *right = parse_additive(p);
    if (!right) { ast_free(left); return NULL; }
    op.start = "\xc2\xb1";                  /* +/- is written ± in the tree */
    op.length = 2;
    return make_binary(op, left, right);
}

static int is_comparison(TokenKind kind) {
    return kind == TOKEN_EQUAL_EQUAL || kind == TOKEN_BANG_EQUAL ||
           kind == TOKEN_LESS || kind == TOKEN_LESS_EQUAL ||
           kind == TOKEN_GREATER || kind == TOKEN_GREATER_EQUAL;
}

/*
 * Bit operators, with Python's priorities (not C's): below + and -, above the
 * comparisons, so a & b == c means (a & b) == c.
 *   shift: << >>   then &   then ^   then |
 */
static AstNode *parse_binary_level(Parser *p, int level);

static AstNode *parse_binary_level(Parser *p, int level) {
    static const TokenKind ops[4][2] = {
        { TOKEN_SHL, TOKEN_SHR }, { TOKEN_AMP, TOKEN_AMP }, { TOKEN_CARET, TOKEN_CARET }, { TOKEN_PIPE, TOKEN_PIPE },
    };
    AstNode *left = level == 0 ? parse_plusminus(p) : parse_binary_level(p, level - 1);
    if (!left) return NULL;
    while (p->current.kind == ops[level][0] || p->current.kind == ops[level][1]) {
        Token op = p->current;
        next(p);
        AstNode *right = level == 0 ? parse_plusminus(p) : parse_binary_level(p, level - 1);
        if (!right) { ast_free(left); return NULL; }
        left = make_binary(op, left, right);
        if (!left) return NULL;
    }
    return left;
}

static AstNode *parse_bitor(Parser *p) { return parse_binary_level(p, 3); }

static AstNode *parse_comparison(Parser *p) {
    AstNode *left = parse_bitor(p);
    if (!left) return NULL;

    if (is_comparison(p->current.kind)) {
        Token op = p->current;
        next(p);

        AstNode *right = parse_bitor(p);
        if (!right) { ast_free(left); return NULL; }
        left = make_binary(op, left, right);
        if (!left) return NULL;
    } else if (p->current.kind == TOKEN_IDENTIFIER && p->current.length == 2 && strncmp(p->current.start, "is", 2) == 0) {
        /* V0.80: x is None, x is not None */
        Token op = p->current;
        next(p);
        int negated = p->current.kind == TOKEN_NOT;
        if (negated) next(p);
        AstNode *right = parse_bitor(p);
        if (!right) { ast_free(left); return NULL; }
        Token text = op;
        text.start = negated ? "is not" : "is";
        text.length = negated ? 6 : 2;
        left = make_binary(text, left, right);
        if (!left) return NULL;
    } else if (p->current.kind == TOKEN_IN || p->current.kind == TOKEN_NOT) {
        /* x in xs, x not in xs: like Python, at the level of the comparisons */
        Token op = p->current;
        int negated = op.kind == TOKEN_NOT;
        next(p);
        if (negated && !expect(p, TOKEN_IN, "in")) { ast_free(left); return NULL; }
        AstNode *right = parse_bitor(p);
        if (!right) { ast_free(left); return NULL; }
        Token text = op;
        text.start = negated ? "not in" : "in";
        text.length = negated ? 6 : 2;
        left = make_binary(text, left, right);
        if (!left) return NULL;
    }

    return left;
}

static AstNode *parse_not(Parser *p) {
    if (p->current.kind == TOKEN_NOT) {
        Token op = p->current;
        next(p);

        AstNode *operand = parse_not(p);
        if (!operand) return NULL;

        AstNode *unary = ast_new(AST_UNARY, op.start, op.length);
        if (!unary || !ast_add_child(unary, operand)) {
            ast_free(unary);
            ast_free(operand);
            return NULL;
        }
        return unary;
    }

    return parse_comparison(p);
}

static AstNode *parse_and(Parser *p) {
    AstNode *left = parse_not(p);
    if (!left) return NULL;

    while (p->current.kind == TOKEN_AND) {
        Token op = p->current;
        next(p);

        AstNode *right = parse_not(p);
        if (!right) { ast_free(left); return NULL; }
        left = make_binary(op, left, right);
        if (!left) return NULL;
    }

    return left;
}

static AstNode *parse_or(Parser *p) {
    AstNode *left = parse_and(p);
    if (!left) return NULL;

    while (p->current.kind == TOKEN_OR) {
        Token op = p->current;
        next(p);

        AstNode *right = parse_and(p);
        if (!right) { ast_free(left); return NULL; }
        left = make_binary(op, left, right);
        if (!left) return NULL;
    }

    return left;
}

/*
 * V0.75: lambda x, y: x + y, as in Python.  The types of x and y come from where
 * the lambda goes (sorted(xs, key=lambda p: p.x), a parameter def(float) -> float).
 * "lambda" is not a reserved word: lambda followed by a name or ':' starts one.
 */
static int at_lambda(Parser *p) {
    if (p->current.kind != TOKEN_IDENTIFIER || p->current.length != 6 || memcmp(p->current.start, "lambda", 6) != 0)
        return 0;
    Lexer ahead = p->lexer;
    TokenKind k = lexer_next(&ahead).kind;
    return k == TOKEN_IDENTIFIER || k == TOKEN_COLON;
}

static AstNode *parse_lambda(Parser *p) {
    next(p);
    AstNode *n = ast_new(AST_LAMBDA, NULL, 0);
    if (!n) return NULL;
    while (p->current.kind == TOKEN_IDENTIFIER) {
        AstNode *param = ast_new(AST_PARAM, p->current.start, p->current.length);
        if (!param || !ast_add_child(n, param)) { ast_free(param); ast_free(n); return NULL; }
        next(p);
        if (p->current.kind != TOKEN_COMMA) break;
        next(p);
    }
    if (!expect(p, TOKEN_COLON, "':' after the parameters of lambda")) { ast_free(n); return NULL; }
    AstNode *body = parse_expression(p);
    if (!body || !ast_add_child(n, body)) { ast_free(body); ast_free(n); return NULL; }
    return n;
}

/*
 * V0.87: a if c else b, as in Python, in the shaders (clair --glsl): the call @if(c, a, b) ; V0.88: everywhere.
 * On the same line only: an if on the next line starts a statement.
 */
static AstNode *parse_choice(Parser *p, AstNode *yes) {
    int kept = no_choice;
    no_choice = 0;
    AstNode *n = ast_new(AST_CALL, "@if", 3);
    next(p);
    AstNode *cond = n ? parse_or(p) : NULL;
    AstNode *no = NULL;
    if (cond && expect(p, TOKEN_ELSE, "else (a if c else b)")) no = parse_expression(p);
    no_choice = kept;
    if (!no) { ast_free(n); ast_free(cond); ast_free(yes); return NULL; }
    if (!ast_add_child(n, cond) || !ast_add_child(n, yes) || !ast_add_child(n, no)) {
        fprintf(stderr, "clair: out of memory\n");
        exit(EXIT_FAILURE);
    }
    return n;
}

static AstNode *parse_expression(Parser *p) {
    if (at_lambda(p)) return parse_lambda(p);
    AstNode *value = parse_or(p);
    if (value && !no_choice && p->current.kind == TOKEN_IF && p->current.line == p->previous.line) return parse_choice(p, value);
    return value;
}

static AstNode *parse_if_statement(Parser *p) {
    if (!expect(p, TOKEN_IF, "if")) return NULL;

    AstNode *condition = parse_expression(p);
    if (!condition) return NULL;

    if (!expect(p, TOKEN_LBRACE, "'{'")) {
        ast_free(condition);
        return NULL;
    }

    AstNode *then_block = parse_block(p);
    if (!then_block) {
        ast_free(condition);
        return NULL;
    }

    if (!expect(p, TOKEN_RBRACE, "'}'")) {
        ast_free(condition);
        ast_free(then_block);
        return NULL;
    }

    AstNode *n = ast_new(AST_IF, NULL, 0);
    if (!n) {
        ast_free(condition);
        ast_free(then_block);
        return NULL;
    }

    if (!ast_add_child(n, condition)) {
        ast_free(n);
        ast_free(condition);
        ast_free(then_block);
        return NULL;
    }
    if (!ast_add_child(n, then_block)) {
        ast_free(n);
        ast_free(then_block);
        return NULL;
    }

    /* V0.82: elif c { }, as Python: the same as else if c { } */
    int elif = p->current.kind == TOKEN_IDENTIFIER && p->current.length == 4 && strncmp(p->current.start, "elif", 4) == 0;
    if (elif) p->current.kind = TOKEN_IF;
    if (p->current.kind == TOKEN_ELSE || elif) {
        if (!elif) next(p);
        if (p->current.kind == TOKEN_IF) {
            /* V0.72: else if c { } (elif in Python): an else block holding that if */
            AstNode *inner = parse_if_statement(p);
            AstNode *else_block = inner ? ast_new(AST_BLOCK, NULL, 0) : NULL;
            if (!else_block || !ast_add_child(else_block, inner)) {
                ast_free(else_block);
                ast_free(inner);
                ast_free(n);
                return NULL;
            }
            if (!ast_add_child(n, else_block)) {
                ast_free(else_block);
                ast_free(n);
                return NULL;
            }
            return n;
        }
        if (!expect(p, TOKEN_LBRACE, "'{'")) {
            ast_free(n);
            return NULL;
        }

        AstNode *else_block = parse_block(p);
        if (!else_block) {
            ast_free(n);
            return NULL;
        }

        if (!expect(p, TOKEN_RBRACE, "'}'")) {
            ast_free(else_block);
            ast_free(n);
            return NULL;
        }

        if (!ast_add_child(n, else_block)) {
            ast_free(else_block);
            ast_free(n);
            return NULL;
        }
    }

    return n;
}

static AstNode *parse_while_statement(Parser *p) {
    if (!expect(p, TOKEN_WHILE, "while")) return NULL;

    AstNode *condition = parse_expression(p);
    if (!condition) return NULL;

    if (!expect(p, TOKEN_LBRACE, "'{'") ) {
        ast_free(condition);
        return NULL;
    }

    p->loop_depth++;
    AstNode *body = parse_block(p);
    p->loop_depth--;
    if (!body) {
        ast_free(condition);
        return NULL;
    }

    if (!expect(p, TOKEN_RBRACE, "'}'")) {
        ast_free(condition);
        ast_free(body);
        return NULL;
    }

    AstNode *n = ast_new(AST_WHILE, NULL, 0);
    if (!n) {
        ast_free(condition);
        ast_free(body);
        return NULL;
    }

    if (!ast_add_child(n, condition)) {
        ast_free(n);
        ast_free(condition);
        ast_free(body);
        return NULL;
    }
    if (!ast_add_child(n, body)) {
        ast_free(n);
        ast_free(body);
        return NULL;
    }

    return n;
}

static AstNode *parse_for_statement(Parser *p);

static AstNode *identifier_node(const char *name) { return ast_new(AST_IDENTIFIER, name, strlen(name)); }

/* V0.76: return a, b ; let t = a, b ; x, y = y, x : after the first value, the others (on the same line) */
static AstNode *parse_tuple_rest(Parser *p, AstNode *first) {
    if (p->current.kind != TOKEN_COMMA) return first;
    AstNode *tuple = ast_new(AST_TUPLE, NULL, 0);
    if (!tuple || !ast_add_child(tuple, first)) { ast_free(tuple); ast_free(first); return NULL; }
    tuple->line = first->line;
    while (p->current.kind == TOKEN_COMMA) {
        size_t line = p->current.line;
        next(p);
        if (p->current.kind == TOKEN_RBRACE || p->current.kind == TOKEN_EOF || p->current.line != line) break;
        AstNode *x = parse_expression(p);
        if (!x || !ast_add_child(tuple, x)) { ast_free(x); ast_free(tuple); return NULL; }
    }
    return tuple;
}

/* hidden[k] : the k-th element of a hidden tuple (V0.76) */
static AstNode *hidden_element(const char *hidden, size_t k) {
    char digits[24];
    snprintf(digits, sizeof(digits), "%zu", k);
    AstNode *index = ast_new(AST_INDEX, NULL, 0), *base = identifier_node(hidden),
            *number = ast_new(AST_INTEGER, digits, strlen(digits));
    if (!index || !base || !number || !ast_add_child(index, base) || !ast_add_child(index, number)) {
        fprintf(stderr, "clair: out of memory\n");
        exit(EXIT_FAILURE);
    }
    return index;
}

/* let a = hidden[k] (V0.76) */
static AstNode *let_element(Token name, const char *hidden, size_t k) {
    AstNode *let = ast_new(AST_LET, name.start, name.length);
    if (!let || !ast_add_child(let, hidden_element(hidden, k))) {
        fprintf(stderr, "clair: out of memory\n");
        exit(EXIT_FAILURE);
    }
    let->line = name.line;
    return let;
}

static int is_underscore(Token t) { return t.kind == TOKEN_IDENTIFIER && t.length == 1 && t.start[0] == '_'; }

/* the loop body reads this name (as a variable, or calls it: a function kept in it) */
static int body_uses(const AstNode *n, Token name) {
    if (!n) return 0;
    if (n->text && strlen(n->text) == name.length && strncmp(n->text, name.start, name.length) == 0 &&
        (n->kind == AST_IDENTIFIER || n->kind == AST_CALL || n->kind == AST_ASSIGN || n->kind == AST_INDEX_ASSIGN ||
         n->kind == AST_MATRIX_SET || n->kind == AST_LIST_APPEND)) return 1;
    for (size_t i = 0; i < n->child_count; i++) if (body_uses(n->children[i], name)) return 1;
    return 0;
}

/*
 * V0.76: for a, b in pairs { body } is
 *   for @eltN in pairs { let a = @eltN[0] ; let b = @eltN[1] ; body }
 */
static AstNode *parse_unpack_for(Parser *p, const Token *names, size_t count) {
    AstNode *iterable = parse_expression(p);
    if (!iterable) return NULL;
    if (!expect(p, TOKEN_LBRACE, "'{'")) { ast_free(iterable); return NULL; }
    p->loop_depth++;
    AstNode *body = parse_block(p);
    p->loop_depth--;
    if (!body || !expect(p, TOKEN_RBRACE, "'}'")) { ast_free(iterable); ast_free(body); return NULL; }
    char hidden[48];
    snprintf(hidden, sizeof(hidden), "@elt%zun%zu", ++p->hidden_count, count);   /* checked: a tuple of count elements */
    AstNode *loop = ast_new(AST_FOR_EACH, hidden, strlen(hidden)), *inner = ast_new(AST_BLOCK, NULL, 0);
    int ok = loop && inner;
    for (size_t k = 0; ok && k < count; k++)               /* a name the body never reads: no variable */
        if (!is_underscore(names[k]) && body_uses(body, names[k])) ok = ast_add_child(inner, let_element(names[k], hidden, k));
    for (size_t k = 0; ok && k < body->child_count; k++) ok = ast_add_child(inner, body->children[k]);
    if (ok) body->child_count = 0;
    ast_free(body);
    ok = ok && ast_add_child(loop, iterable) && ast_add_child(loop, inner);
    if (!ok) {
        fprintf(stderr, "clair: out of memory\n");
        exit(EXIT_FAILURE);
    }
    loop->line = names[0].line;
    return loop;
}

/*
 *   for i, v in enumerate(xs, start) { body }
 * is read as (start evaluated once, 0 when absent):
 *   let @enumN: int = start
 *   for v in xs { let i: int = @enumN ; @enumN = @enumN + 1 ; body }
 * returned as a block marked "@splice": its statements go straight into the
 * enclosing block.  The hidden name becomes clair_h_enumN in C.
 */
/* name (as a variable) somewhere in n */
static int mentions_name(const AstNode *n, const char *name, size_t len) {
    if (!n) return 0;
    if (n->text && strlen(n->text) == len && strncmp(n->text, name, len) == 0 &&
        (n->kind == AST_IDENTIFIER || n->kind == AST_ASSIGN || n->kind == AST_INDEX_ASSIGN ||
         n->kind == AST_MATRIX_SET || n->kind == AST_LIST_APPEND)) return 1;
    for (size_t i = 0; i < n->child_count; i++) {
        if (mentions_name(n->children[i], name, len)) return 1;
    }
    return 0;
}

/* 1, -1: nothing to evaluate */
static int is_plain_literal(const AstNode *n) {
    if (n->kind == AST_INTEGER) return 1;
    return n->kind == AST_UNARY && n->child_count == 1 && n->children[0]->kind == AST_INTEGER;
}

static AstNode *parse_enumerate_after(Parser *p, Token index) {
    Token names[16];
    size_t count = 1;
    names[0] = index;
    while (p->current.kind == TOKEN_COMMA) {                    /* , */
        next(p);
        if (count == 16) {
            fprintf(stderr, "parse error at %zu:%zu: too many loop variables\n", p->current.line, p->current.column);
            p->had_error = 1;
            return NULL;
        }
        names[count] = p->current;
        if (!expect(p, TOKEN_IDENTIFIER, "loop variable")) return NULL;
        count++;
    }
    Token value = names[1];
    if (!expect(p, TOKEN_IN, "in")) return NULL;
    if (count != 2 || p->current.kind != TOKEN_IDENTIFIER || p->current.length != 9 ||
        strncmp(p->current.start, "enumerate", 9) != 0) {
        /* V0.76: for a, b in pairs, for k, v in d.items(), for x, y in zip(xs, ys) */
        return parse_unpack_for(p, names, count);
    }
    next(p);
    if (!expect(p, TOKEN_LPAREN, "'('")) return NULL;
    AstNode *list = parse_expression(p);
    if (!list) return NULL;
    AstNode *start = NULL;
    if (p->current.kind == TOKEN_COMMA) {
        next(p);
        start = parse_expression(p);
        if (!start) { ast_free(list); return NULL; }
    }
    if (!expect(p, TOKEN_RPAREN, "')'") || !expect(p, TOKEN_LBRACE, "'{'")) {
        ast_free(list);
        ast_free(start);
        return NULL;
    }
    p->loop_depth++;
    AstNode *body = parse_block(p);
    p->loop_depth--;
    if (!body || !expect(p, TOKEN_RBRACE, "'}'")) {
        ast_free(list);
        ast_free(start);
        ast_free(body);
        return NULL;
    }
    if (!mentions_name(body, index.start, index.length)) {
        /* the index is not used: an ordinary for v in xs (a start written as a number changes nothing) */
        if (!start || is_plain_literal(start)) {
            ast_free(start);
            AstNode *loop = ast_new(AST_FOR_EACH, value.start, value.length);
            if (!loop || !ast_add_child(loop, list) || !ast_add_child(loop, body)) {
                fprintf(stderr, "clair: out of memory\n");
                exit(EXIT_FAILURE);
            }
            return loop;
        }
    }
    if (!start) start = ast_new(AST_INTEGER, "0", 1);

    char hidden[32];
    snprintf(hidden, sizeof(hidden), "@enum%zu", ++p->hidden_count);
    AstNode *counter = ast_new(AST_LET, hidden, strlen(hidden));
    AstNode *loop = ast_new(AST_FOR_EACH, value.start, value.length);
    AstNode *let_index = ast_new(AST_LET, index.start, index.length);
    AstNode *read = identifier_node(hidden);
    AstNode *step = ast_new(AST_ASSIGN, hidden, strlen(hidden));
    AstNode *plus = ast_new(AST_BINARY, "+", 1);
    AstNode *old = identifier_node(hidden);
    AstNode *one = ast_new(AST_INTEGER, "1", 1);
    AstNode *block = ast_new(AST_BLOCK, "@splice", 7);
    AstNode *inner = ast_new(AST_BLOCK, NULL, 0);
    AstNode *all[] = { counter, loop, let_index, read, step, plus, old, one, block, inner, start };
    int ok = 1;
    for (size_t k = 0; k < sizeof(all) / sizeof(all[0]); k++) ok = ok && all[k];
    ok = ok && ast_set_type(counter, "int", 3) && ast_set_type(let_index, "int", 3) &&
         ast_add_child(counter, start) && ast_add_child(let_index, read) &&
         ast_add_child(plus, old) && ast_add_child(plus, one) && ast_add_child(step, plus) &&
         ast_add_child(inner, let_index) && ast_add_child(inner, step);
    for (size_t k = 0; ok && k < body->child_count; k++) ok = ast_add_child(inner, body->children[k]);
    if (ok) body->child_count = 0;
    ok = ok && ast_add_child(loop, list) && ast_add_child(loop, inner) &&
         ast_add_child(block, counter) && ast_add_child(block, loop);
    ast_free(body);
    if (!ok) {
        /* allocation failure: give up (the pieces may be partly linked) */
        fprintf(stderr, "clair: out of memory\n");
        exit(EXIT_FAILURE);
    }
    return block;
}

static AstNode *parse_for_statement(Parser *p) {
    if (!expect(p, TOKEN_FOR, "for")) return NULL;

    Token name = p->current;
    if (!expect(p, TOKEN_IDENTIFIER, "loop variable")) return NULL;
    if (p->current.kind == TOKEN_COMMA) return parse_enumerate_after(p, name);
    if (!expect(p, TOKEN_IN, "in")) return NULL;

    if (p->current.kind != TOKEN_RANGE) {
        /* for v in list { ... } : the list expression is evaluated once */
        AstNode *iterable = parse_expression(p);
        if (!iterable) return NULL;
        if (!expect(p, TOKEN_LBRACE, "'{'")) {
            ast_free(iterable);
            return NULL;
        }
        p->loop_depth++;
        AstNode *body = parse_block(p);
        p->loop_depth--;
        if (!body) {
            ast_free(iterable);
            return NULL;
        }
        if (!expect(p, TOKEN_RBRACE, "'}'")) {
            ast_free(iterable);
            ast_free(body);
            return NULL;
        }
        AstNode *n = ast_new(AST_FOR_EACH, name.start, name.length);
        if (!n) {
            ast_free(iterable);
            ast_free(body);
            return NULL;
        }
        if (!ast_add_child(n, iterable)) {
            ast_free(iterable);
            ast_free(body);
            ast_free(n);
            return NULL;
        }
        if (!ast_add_child(n, body)) {
            ast_free(body);
            ast_free(n);
            return NULL;
        }
        return n;
    }

    if (!expect(p, TOKEN_RANGE, "range")) return NULL;
    if (!expect(p, TOKEN_LPAREN, "'('") ) return NULL;

    AstNode *range_args[3] = { NULL, NULL, NULL };
    size_t arg_count = 0;

    if (p->current.kind == TOKEN_RPAREN) {
        fprintf(stderr, "parse error at %zu:%zu: range() expects 1 to 3 arguments\n",
                p->current.line, p->current.column);
        p->had_error = 1;
        return NULL;
    }

    for (;;) {
        if (arg_count == 3) {
            fprintf(stderr, "parse error at %zu:%zu: range() accepts at most 3 arguments\n",
                    p->current.line, p->current.column);
            p->had_error = 1;
            for (size_t i = 0; i < arg_count; i++) ast_free(range_args[i]);
            return NULL;
        }

        AstNode *arg = parse_expression(p);
        if (!arg) {
            for (size_t i = 0; i < arg_count; i++) ast_free(range_args[i]);
            return NULL;
        }
        range_args[arg_count++] = arg;

        if (p->current.kind != TOKEN_COMMA) break;
        next(p);
    }

    if (!expect(p, TOKEN_RPAREN, "')'")) {
        for (size_t i = 0; i < arg_count; i++) ast_free(range_args[i]);
        return NULL;
    }

    if (!expect(p, TOKEN_LBRACE, "'{'") ) {
        for (size_t i = 0; i < arg_count; i++) ast_free(range_args[i]);
        return NULL;
    }

    p->loop_depth++;
    AstNode *body = parse_block(p);
    p->loop_depth--;
    if (!body) {
        for (size_t i = 0; i < arg_count; i++) ast_free(range_args[i]);
        return NULL;
    }

    if (!expect(p, TOKEN_RBRACE, "'}'")) {
        for (size_t i = 0; i < arg_count; i++) ast_free(range_args[i]);
        ast_free(body);
        return NULL;
    }

    AstNode *n = ast_new(AST_FOR, name.start, name.length);
    if (!n) {
        for (size_t i = 0; i < arg_count; i++) ast_free(range_args[i]);
        ast_free(body);
        return NULL;
    }

    for (size_t i = 0; i < arg_count; i++) {
        if (!ast_add_child(n, range_args[i])) {
            for (size_t j = i; j < arg_count; j++) ast_free(range_args[j]);
            ast_free(body);
            ast_free(n);
            return NULL;
        }
    }

    if (!ast_add_child(n, body)) {
        ast_free(body);
        ast_free(n);
        return NULL;
    }

    return n;
}

/* float32 is an ordinary identifier outside types */
static int is_float32_token(Token t) {
    return t.kind == TOKEN_IDENTIFIER && t.length == 7 && strncmp(t.start, "float32", 7) == 0;
}

/* machine integers u8 .. u64, i8 .. i32 (i64 is int): their name, or NULL */
static const char *machine_type_token(Token t) {
    static const char *const names[] = { "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64", NULL };
    if (t.kind != TOKEN_IDENTIFIER) return NULL;
    for (size_t i = 0; names[i]; i++) {
        if (t.length == strlen(names[i]) && strncmp(t.start, names[i], t.length) == 0) {
            return strcmp(names[i], "i64") == 0 ? "int" : names[i];
        }
    }
    return NULL;
}

/*
 * V0.48: [m/s^2] after float, float32 or a number: the unit, kept in canonical
 * form in node->unit.  The tokens between the brackets are put back together
 * and read by units_normalize.
 */
static int parse_unit(Parser *p, AstNode *node) {
    Token open = p->current;
    next(p);                                         /* [ */
    char text[512];
    size_t n = 0;
    int depth = 0;
    while (!(p->current.kind == TOKEN_RBRACKET && depth == 0)) {
        if (p->current.kind == TOKEN_EOF || p->current.kind == TOKEN_ERROR ||
            p->current.kind == TOKEN_LBRACE || n + p->current.length + 2 >= sizeof(text)) {
            fprintf(stderr, "parse error at %zu:%zu: unit not closed by ']'\n", open.line, open.column);
            p->had_error = 1;
            return 0;
        }
        if (p->current.kind == TOKEN_LPAREN) depth++;
        if (p->current.kind == TOKEN_RPAREN) depth--;
        memcpy(text + n, p->current.start, p->current.length);
        n += p->current.length;
        text[n++] = ' ';
        next(p);
    }
    text[n] = '\0';
    next(p);                                         /* ] */
    char err[160];
    char *canon = units_normalize(text, err, sizeof(err));
    if (!canon) {
        fprintf(stderr, "parse error at %zu:%zu: %s\n", open.line, open.column, err);
        p->had_error = 1;
        return 0;
    }
    free(node->unit);
    node->unit = canon;
    return 1;
}

static int parse_and_set_type(Parser *p, AstNode *node);

/*
 * V0.74: the element of list[...] or the value of dict[..., ...] when it is an
 * object, a list or a dictionary: list[Point], list[list[int]], dict[string,list[int]].
 * Its type name goes into out; 0 on a parse error.
 */
static int parse_inner_type(Parser *p, char *out, size_t size) {
    AstNode *tmp = ast_new(AST_PARAM, "@type", 5);
    if (!tmp) return 0;
    if (!parse_and_set_type(p, tmp)) { ast_free(tmp); return 0; }
    if (tmp->unit) {
        fprintf(stderr, "parse error at %zu:%zu: a unit inside a list of lists or a dictionary is not supported\n",
                p->current.line, p->current.column);
        p->had_error = 1;
        ast_free(tmp);
        return 0;
    }
    int ok = tmp->type_name && strlen(tmp->type_name) < size;
    if (ok) strcpy(out, tmp->type_name);
    ast_free(tmp);
    return ok;
}

/* V0.87: the types of a shader: vec3, vec4[16], uniform[vec3], out[vec4[2]] ; 0 when it is none (nothing read) */
static int parse_shader_type(Parser *p, char *out, size_t size, int inside) {
    Token t = p->current;
    int way = !inside && t.kind == TOKEN_IDENTIFIER &&
              ((t.length == 7 && strncmp(t.start, "uniform", 7) == 0) || (t.length == 3 && strncmp(t.start, "out", 3) == 0) ||
               (t.length == 6 && strncmp(t.start, "buffer", 6) == 0));          /* V0.92: buffer[float], for @compute */
    if (t.kind != TOKEN_IDENTIFIER && t.kind != TOKEN_INT && t.kind != TOKEN_FLOAT && t.kind != TOKEN_BOOL) return 0;
    Lexer ahead = p->lexer;
    int array = p->lexer.source && lexer_next(&ahead).kind == TOKEN_LBRACKET && lexer_next(&ahead).kind == TOKEN_INTEGER &&
                lexer_next(&ahead).kind == TOKEN_RBRACKET;
    if (!way && !array) {
        if (!inside) return 0;                           /* an ordinary name: read below */
        next(p);
        return snprintf(out, size, "%.*s", (int)t.length, t.start) < (int)size;
    }
    next(p);
    if (!expect(p, TOKEN_LBRACKET, way ? "[ (uniform[vec3], out[vec3])" : "[")) return -1;
    if (way) {
        char inner[64];
        if (parse_shader_type(p, inner, sizeof(inner), 1) != 1) {
            if (!p->had_error) fprintf(stderr, "parse error at %zu:%zu: expected a type, like %.*s[vec3]\n", p->current.line,
                                       p->current.column, (int)t.length, t.start);
            p->had_error = 1;
            return -1;
        }
        snprintf(out, size, "%.*s[%s]", (int)t.length, t.start, inner);
    } else {
        snprintf(out, size, "%.*s[%.*s]", (int)t.length, t.start, (int)p->current.length, p->current.start);
        next(p);
    }
    return expect(p, TOKEN_RBRACKET, "']'") ? 1 : -1;
}

static int parse_and_set_type(Parser *p, AstNode *node) {
    Token t = p->current;

    if (glsl_mode) {
        char type[96];
        int read = parse_shader_type(p, type, sizeof(type), 0);
        if (read) return read > 0 && ast_set_type(node, type, strlen(type));
    }

    /* V0.75: def(float, int) -> float, the type of a function given as a value; def(int): gives nothing */
    if (t.kind == TOKEN_DEF) {
        next(p);
        if (!expect(p, TOKEN_LPAREN, "'(' after def in a type")) return 0;
        char full[512];
        size_t used = (size_t)snprintf(full, sizeof(full), "def(");
        int first = 1;
        while (p->current.kind != TOKEN_RPAREN) {
            char inner[400];
            if (!first && !expect(p, TOKEN_COMMA, "','")) return 0;
            if (!parse_inner_type(p, inner, sizeof(inner))) return 0;
            used += (size_t)snprintf(full + used, used < sizeof(full) ? sizeof(full) - used : 0, "%s%s", first ? "" : ",", inner);
            first = 0;
            if (used >= sizeof(full)) break;
        }
        if (!expect(p, TOKEN_RPAREN, "')'")) return 0;
        char result[400] = "void";
        if (p->current.kind == TOKEN_ARROW) {
            next(p);
            if (!parse_inner_type(p, result, sizeof(result))) return 0;
        }
        used += (size_t)snprintf(full + used, used < sizeof(full) ? sizeof(full) - used : 0, ")->%s", result);
        if (used >= sizeof(full)) {
            fprintf(stderr, "parse error at %zu:%zu: function type too long\n", t.line, t.column);
            p->had_error = 1;
            return 0;
        }
        return ast_set_type(node, full, strlen(full));
    }

    /* V0.76: tuple[int, string], tuple[float, float, float] */
    if (t.kind == TOKEN_IDENTIFIER && t.length == 5 && strncmp(t.start, "tuple", 5) == 0) {
        next(p);
        if (p->current.kind != TOKEN_LBRACKET) return ast_set_type(node, t.start, t.length);   /* a class named tuple */
        next(p);
        char full[512];
        size_t used = (size_t)snprintf(full, sizeof(full), "tuple[");
        int first = 1;
        do {
            char inner[400];
            if (!first) next(p);                                                  /* , */
            if (!parse_inner_type(p, inner, sizeof(inner))) return 0;
            used += (size_t)snprintf(full + used, used < sizeof(full) ? sizeof(full) - used : 0, "%s%s", first ? "" : ",", inner);
            first = 0;
        } while (p->current.kind == TOKEN_COMMA && used < sizeof(full));
        if (!expect(p, TOKEN_RBRACKET, "']'")) return 0;
        used += (size_t)snprintf(full + used, used < sizeof(full) ? sizeof(full) - used : 0, "]");
        if (used >= sizeof(full)) {
            fprintf(stderr, "parse error at %zu:%zu: tuple type too long\n", t.line, t.column);
            p->had_error = 1;
            return 0;
        }
        return ast_set_type(node, full, strlen(full));
    }

    /* ptr[float32]: the address of numbers in memory (only inside absolue blocks) */
    if (t.kind == TOKEN_IDENTIFIER && t.length == 3 && strncmp(t.start, "ptr", 3) == 0) {
        next(p);
        if (p->current.kind != TOKEN_LBRACKET) return ast_set_type(node, t.start, t.length);
        next(p);
        const char *element = p->current.kind == TOKEN_FLOAT ? "float" : p->current.kind == TOKEN_INT ? "int"
                            : is_float32_token(p->current) ? "float32" : machine_type_token(p->current);
        if (!element) {
            fprintf(stderr, "parse error at %zu:%zu: ptr element type must be int, float, float32 or u8 ... u64, i8 ... i32\n",
                    p->current.line, p->current.column);
            p->had_error = 1;
            return 0;
        }
        next(p);
        if (!expect(p, TOKEN_RBRACKET, "']'")) return 0;
        char type[32];
        snprintf(type, sizeof(type), "ptr[%s]", element);
        return ast_set_type(node, type, strlen(type));
    }

    /* matrix[float] / matrix[int]: "matrix" stays an ordinary identifier elsewhere */
    if (t.kind == TOKEN_IDENTIFIER && t.length == 6 && strncmp(t.start, "matrix", 6) == 0) {
        next(p);
        if (p->current.kind == TOKEN_LBRACKET) {
            next(p);
            const char *matrix_type = NULL;
            if (p->current.kind == TOKEN_FLOAT) matrix_type = "matrix[float]";
            else if (p->current.kind == TOKEN_INT) matrix_type = "matrix[int]";
            else if (is_float32_token(p->current)) matrix_type = "matrix[float32]";
            else if (machine_type_token(p->current)) {
                static char machine_matrix[32];
                snprintf(machine_matrix, sizeof(machine_matrix), "matrix[%s]", machine_type_token(p->current));
                matrix_type = machine_matrix;
            }
            else {
                fprintf(stderr, "parse error at %zu:%zu: matrix element type must be float, float32, int or u8 ... u64, i8 ... i32\n",
                        p->current.line, p->current.column);
                p->had_error = 1;
                return 0;
            }
            next(p);
            if (!expect(p, TOKEN_RBRACKET, "']'")) return 0;
            return ast_set_type(node, matrix_type, strlen(matrix_type));
        }
        return ast_set_type(node, t.start, t.length);  /* a class named matrix */
    }

    if (machine_type_token(t)) {
        const char *name = machine_type_token(t);
        next(p);
        return ast_set_type(node, name, strlen(name));
    }

    if (t.kind == TOKEN_INT || t.kind == TOKEN_FLOAT ||
        t.kind == TOKEN_BOOL || t.kind == TOKEN_STRING_TYPE ||
        t.kind == TOKEN_IDENTIFIER) {
        next(p);
        if (p->current.kind == TOKEN_LBRACKET) {
            /* V0.48: float[m/s] ; V0.53: measure[m/s] */
            int measure = t.kind == TOKEN_IDENTIFIER && t.length == 7 && strncmp(t.start, "measure", 7) == 0;
            if (t.kind != TOKEN_FLOAT && !is_float32_token(t) && !measure) {
                if ((t.length == 7 && strncmp(t.start, "uniform", 7) == 0) || (t.length == 3 && strncmp(t.start, "out", 3) == 0)) {
                    fprintf(stderr, "parse error at %zu:%zu: %.*s[...] is for the shaders: clair file.cl --glsl -o shaders.js\n",
                            t.line, t.column, (int)t.length, t.start);
                    p->had_error = 1;
                    return 0;
                }
                fprintf(stderr, "parse error at %zu:%zu: a unit goes with float, float32 or measure, not %.*s\n",
                        p->current.line, p->current.column, (int)t.length, t.start);
                p->had_error = 1;
                return 0;
            }
            if (!parse_unit(p, node)) return 0;
        }
        return ast_set_type(node, t.start, t.length);
    }

    if (t.kind == TOKEN_LIST) {
        next(p);
        if (!expect(p, TOKEN_LBRACKET, "'['")) return 0;

        /* V0.74: list[Point], list[list[int]], list[dict[string,int]] */
        if (p->current.kind == TOKEN_LIST || p->current.kind == TOKEN_DICT || p->current.kind == TOKEN_DEF ||   /* V0.75 */
            (p->current.kind == TOKEN_IDENTIFIER && !is_float32_token(p->current) && !machine_type_token(p->current))) {
            char inner[480], full[512];
            if (!parse_inner_type(p, inner, sizeof(inner))) return 0;
            if (!expect(p, TOKEN_RBRACKET, "']'")) return 0;
            snprintf(full, sizeof(full), "list[%s]", inner);
            return ast_set_type(node, full, strlen(full));
        }

        const char *list_type = NULL;
        size_t list_type_len = 0;
        switch (p->current.kind) {
            case TOKEN_INT:         list_type = "list[int]";    list_type_len = 9;  break;
            case TOKEN_FLOAT:       list_type = "list[float]";  list_type_len = 11; break;
            case TOKEN_BOOL:        list_type = "list[bool]";   list_type_len = 10; break;
            case TOKEN_STRING_TYPE: list_type = "list[string]"; list_type_len = 12; break;
            default:
                if (is_float32_token(p->current)) {
                    list_type = "list[float32]";
                    list_type_len = 13;
                    break;
                }
                if (machine_type_token(p->current)) {
                    static char machine_list[32];
                    snprintf(machine_list, sizeof(machine_list), "list[%s]", machine_type_token(p->current));
                    list_type = machine_list;
                    list_type_len = strlen(machine_list);
                    break;
                }
                fprintf(stderr,
                        "parse error at %zu:%zu: list element type must be int, float, float32, bool, string, u8 ... u64, i8 ... i32, a class, a list or a dictionary\n",
                        p->current.line, p->current.column);
                p->had_error = 1;
                return 0;
        }

        Token element = p->current;
        next(p);
        if (p->current.kind == TOKEN_LBRACKET) {
            /* V0.48: list[float[m]] */
            if (element.kind != TOKEN_FLOAT && !is_float32_token(element)) {
                fprintf(stderr, "parse error at %zu:%zu: a unit goes with float or float32\n",
                        p->current.line, p->current.column);
                p->had_error = 1;
                return 0;
            }
            if (!parse_unit(p, node)) return 0;
        }
        if (!expect(p, TOKEN_RBRACKET, "']'")) return 0;
        return ast_set_type(node, list_type, list_type_len);
    }

    if (t.kind == TOKEN_DICT) {
        next(p);
        if (!expect(p, TOKEN_LBRACKET, "'['")) return 0;

        /* V0.74: int keys too, dict[int, string] ; V0.76: tuple keys, dict[tuple[int, int], float] */
        char tuple_key[400];
        const char *key = NULL;
        if (p->current.kind == TOKEN_IDENTIFIER && p->current.length == 5 && strncmp(p->current.start, "tuple", 5) == 0) {
            Token at = p->current;
            if (!parse_inner_type(p, tuple_key, sizeof(tuple_key))) return 0;
            /* the key is kept as a text "x,y": numbers int and booleans only */
            for (const char *q = tuple_key; *q; ) {
                if (strncmp(q, "tuple[", 6) == 0) { q += 6; continue; }
                if (*q == ',' || *q == ']') { q++; continue; }
                if (strncmp(q, "int", 3) == 0 && (q[3] == ',' || q[3] == ']')) { q += 3; continue; }
                if (strncmp(q, "bool", 4) == 0 && (q[4] == ',' || q[4] == ']')) { q += 4; continue; }
                fprintf(stderr, "parse error at %zu:%zu: a tuple key of a dictionary holds int and bool only, "
                                "like (x, y); got %s\n", at.line, at.column, tuple_key);
                p->had_error = 1;
                return 0;
            }
            key = tuple_key;
        } else if (p->current.kind != TOKEN_STRING_TYPE && p->current.kind != TOKEN_INT) {
            fprintf(stderr,
                    "parse error at %zu:%zu: dictionary key type must be string, int or a tuple of int\n",
                    p->current.line, p->current.column);
            p->had_error = 1;
            return 0;
        } else {
            key = p->current.kind == TOKEN_INT ? "int" : "string";
            next(p);
        }

        if (!expect(p, TOKEN_COMMA, "','")) return 0;

        /* V0.74: the values may be objects, lists or dictionaries: dict[string, Point], dict[int, list[int]] */
        if (strcmp(key, "string") != 0 || p->current.kind == TOKEN_LIST || p->current.kind == TOKEN_DICT ||
            p->current.kind == TOKEN_IDENTIFIER || p->current.kind == TOKEN_DEF) {          /* V0.75: functions */
            char inner[480], full[1024];
            if (!parse_inner_type(p, inner, sizeof(inner))) return 0;
            if (!expect(p, TOKEN_RBRACKET, "']'")) return 0;
            if ((size_t)snprintf(full, sizeof(full), "dict[%s,%s]", key, inner) >= sizeof(full)) {
                fprintf(stderr, "parse error at %zu:%zu: dictionary type too long\n", t.line, t.column);
                p->had_error = 1;
                return 0;
            }
            return ast_set_type(node, full, strlen(full));
        }

        const char *dict_type = NULL;
        size_t dict_type_len = 0;
        switch (p->current.kind) {
            case TOKEN_INT:         dict_type = "dict[string,int]";    dict_type_len = 16; break;
            case TOKEN_FLOAT:       dict_type = "dict[string,float]";  dict_type_len = 18; break;
            case TOKEN_BOOL:        dict_type = "dict[string,bool]";   dict_type_len = 17; break;
            case TOKEN_STRING_TYPE: dict_type = "dict[string,string]"; dict_type_len = 19; break;
            default:
                fprintf(stderr,
                        "parse error at %zu:%zu: dictionary value type must be int, float, bool, string, a class, a list or a dictionary\n",
                        p->current.line, p->current.column);
                p->had_error = 1;
                return 0;
        }

        next(p);
        if (!expect(p, TOKEN_RBRACKET, "']'")) return 0;
        return ast_set_type(node, dict_type, dict_type_len);
    }

    fprintf(stderr, "parse error at %zu:%zu: expected a Clair type, got %s\n",
            p->current.line, p->current.column, token_kind_name(p->current.kind));
    p->had_error = 1;
    return 0;
}

/* Builds a node and adopts `a` and `b` (either may be NULL); frees them on failure. */
static AstNode *make_node(AstKind kind, const char *text, AstNode *a, AstNode *b) {
    AstNode *n = ast_new(kind, text, text ? strlen(text) : 0);
    if (!n) {
        ast_free(a);
        ast_free(b);
        return NULL;
    }
    if (a && !ast_add_child(n, a)) {
        ast_free(a);
        ast_free(b);
        ast_free(n);
        return NULL;
    }
    if (b && !ast_add_child(n, b)) {
        ast_free(b);
        ast_free(n);
        return NULL;
    }
    return n;
}

/* Detaches a child so it can be reused; ast_free() ignores the NULL left behind. */
static AstNode *take_child(AstNode *node, size_t index) {
    AstNode *child = node->children[index];
    node->children[index] = NULL;
    return child;
}

/* obj.field or obj.a.b: a pure field chain that can be the target of a write */
static int is_field_chain(const AstNode *n) {
    if (!n || n->kind != AST_MEMBER || n->child_count != 1) return 0;
    const AstNode *base = n->children[0];
    return base->kind == AST_IDENTIFIER || is_field_chain(base);
}

/* V0.74: grid[i][j][k] = v, noeuds[0].enfants[1] = v: a place made of fields and indexes */
static int is_place(const AstNode *n) {
    if (!n) return 0;
    if (n->kind == AST_IDENTIFIER) return 1;
    if (n->kind == AST_MEMBER && n->child_count == 1) return is_place(n->children[0]);
    if (n->kind == AST_INDEX && n->child_count == 2) return is_place(n->children[0]);
    return 0;
}

/*
 * Builds a write whose target is either a variable (stored in `text`) or a
 * field chain (stored as an extra last child, `text` left NULL).
 */
static AstNode *make_write(AstKind kind, AstNode *target, AstNode **children, size_t count) {
    int is_var = target->kind == AST_IDENTIFIER;
    AstNode *n = ast_new(kind, is_var ? target->text : NULL, is_var ? strlen(target->text) : 0);
    if (!n) return NULL;
    for (size_t i = 0; i < count; i++) {
        if (!ast_add_child(n, children[i])) { ast_free(n); return NULL; }
        children[i] = NULL;
    }
    return n;
}

/* "+" for +=, ... ; NULL for any other token */
static const char *compound_operator(TokenKind kind) {
    switch (kind) {
        case TOKEN_PLUS_EQUAL: return "+";
        case TOKEN_MINUS_EQUAL: return "-";
        case TOKEN_STAR_EQUAL: return "*";
        case TOKEN_SLASH_EQUAL: return "/";
        case TOKEN_PERCENT_EQUAL: return "%";
        case TOKEN_AMP_EQUAL: return "&";
        case TOKEN_PIPE_EQUAL: return "|";
        case TOKEN_CARET_EQUAL: return "^";
        case TOKEN_SHL_EQUAL: return "<<";
        case TOKEN_SHR_EQUAL: return ">>";
        default: return NULL;
    }
}

/*
 * A call inside the target of x[...] += v, which would run twice (read, then
 * write).  len, rows, cols, abs, min, max, int and float only compute.
 */
static const AstNode *target_call(const AstNode *n) {
    if (!n) return NULL;
    if (n->kind == AST_METHOD_CALL) return n;
    if (n->kind == AST_CALL && n->text) {
        static const char *const pure[] = { "len", "rows", "cols", "abs", "min", "max", "int", "float", NULL };
        int known = 0;
        for (size_t i = 0; pure[i]; i++) known |= strcmp(n->text, pure[i]) == 0;
        if (!known) return n;
    }
    for (size_t i = 0; i < n->child_count; i++) {
        const AstNode *call = target_call(n->children[i]);
        if (call) return call;
    }
    return NULL;
}

/*
 * Statements that start with an identifier.  The left-hand side is parsed
 * as an ordinary expression, then its shape decides the statement:
 *
 *   name = value                 assignment (also +=, -=, *=, /=, %=)
 *   name[index] = value          indexed assignment
 *   a.b.field = value            field assignment (any object expression)
 *   name.append(value)           list append
 *   f(args) / a.b.method(args)   call used as a statement
 */
/* lhs = value as a statement: x = v, xs[i] = v, m[i][j] = v, obj.f = v ... (lhs is freed) */
static AstNode *make_assignment(Parser *p, Token start, AstNode *lhs, AstNode *value) {
    AstNode *n = NULL;
    switch (lhs->kind) {
        case AST_IDENTIFIER:
            n = make_node(AST_ASSIGN, lhs->text, value, NULL);
            break;

        case AST_INDEX:
            if (lhs->children[0]->kind == AST_INDEX &&
                (lhs->children[0]->children[0]->kind == AST_IDENTIFIER ||
                 is_field_chain(lhs->children[0]->children[0]))) {
                /* m[i][j] = value  or  obj.m[i][j] = value */
                AstNode *row = lhs->children[0];
                AstNode *target = row->children[0];
                AstNode *kids[4] = { take_child(row, 1), take_child(lhs, 1), value, NULL };
                size_t count = 3;
                if (target->kind != AST_IDENTIFIER) { kids[3] = take_child(row, 0); count = 4; }
                n = make_write(AST_MATRIX_SET, kids[3] ? kids[3] : target, kids, count);
                for (size_t i = 0; i < 4; i++) ast_free(kids[i]);
                break;
            }
            if (is_field_chain(lhs->children[0]) ||
                (lhs->children[0]->kind != AST_IDENTIFIER && is_place(lhs->children[0]))) {
                /* obj.items[i] = value ; V0.74: grid[i][j][k] = value, noeuds[0].enfants[1] = value */
                AstNode *kids[3] = { take_child(lhs, 1), value, take_child(lhs, 0) };
                n = make_write(AST_INDEX_ASSIGN, kids[2], kids, 3);
                for (size_t i = 0; i < 3; i++) ast_free(kids[i]);
                break;
            }
            if (lhs->children[0]->kind != AST_IDENTIFIER) {
                fprintf(stderr,
                        "parse error at %zu:%zu: indexed assignment target must be a variable or a field\n",
                        start.line, start.column);
                p->had_error = 1;
                ast_free(value);
                ast_free(lhs);
                return NULL;
            }
            n = make_node(AST_INDEX_ASSIGN, lhs->children[0]->text,
                          take_child(lhs, 1), value);
            break;

        case AST_MEMBER:
            n = make_node(AST_MEMBER_ASSIGN, lhs->text, take_child(lhs, 0), value);
            break;

        default:
            if (lhs->kind == AST_CALL && lhs->text && strncmp(lhs->text, "@slice", 6) == 0) {
                fprintf(stderr, "parse error at %zu:%zu: a slice xs[a:b] cannot be assigned: "
                                "change the elements one by one\n", start.line, start.column);
                p->had_error = 1;
                ast_free(value);
                ast_free(lhs);
                return NULL;
            }
            fprintf(stderr, "parse error at %zu:%zu: invalid assignment target\n",
                    start.line, start.column);
            p->had_error = 1;
            ast_free(value);
            ast_free(lhs);
            return NULL;
    }
    ast_free(lhs);
    return n;
}

/* V0.84: the word del, followed by what it removes (del xs[i], del d[k]); del = 3 stays an assignment */
static int at_del(Parser *p) {
    if (p->current.kind != TOKEN_IDENTIFIER || p->current.length != 3 || memcmp(p->current.start, "del", 3) != 0)
        return 0;
    Lexer ahead = p->lexer;
    return lexer_next(&ahead).kind == TOKEN_IDENTIFIER;
}

static AstNode *parse_identifier_statement(Parser *p) {
    Token start = p->current;
    if (at_del(p)) {
        /* V0.84: del xs[i] is xs.pop(i), del d[k] is d.pop(k), as statements */
        next(p);
        AstNode *target = parse_primary(p);
        if (!target) return NULL;
        if (target->kind != AST_INDEX || target->child_count != 2) {
            fprintf(stderr, "parse error at %zu:%zu: del removes one element: del xs[i] or del d[k]\n",
                    start.line, start.column);
            p->had_error = 1;
            ast_free(target);
            return NULL;
        }
        AstNode *call = ast_new(AST_METHOD_CALL, "pop", 3);
        AstNode *base = take_child(target, 0), *key = take_child(target, 1);
        ast_free(target);
        if (!call || !ast_add_child(call, base) || !ast_add_child(call, key)) {
            fprintf(stderr, "clair: out of memory\n");
            exit(EXIT_FAILURE);
        }
        call->line = start.line;
        return make_node(AST_EXPR_STMT, NULL, call, NULL);
    }
    AstNode *lhs = parse_primary(p);
    if (!lhs) return NULL;

    if (lhs->kind == AST_METHOD_CALL && lhs->text && strcmp(lhs->text, "insert") == 0 && lhs->child_count == 3 &&
        (lhs->children[0]->kind == AST_IDENTIFIER || is_field_chain(lhs->children[0]) || is_place(lhs->children[0]))) {
        /*
         * V0.84: xs.insert(i, v) is
         *     let @insN = i ; xs.append(v) ; xs.@rotate(@insN)
         * the append keeps v as any append does (texts of a loop, a full list), then @rotate moves it to i
         */
        char hidden[48];
        snprintf(hidden, sizeof(hidden), "@ins%zu", ++p->hidden_count);
        AstNode *block = ast_new(AST_BLOCK, "@splice", 7), *let = ast_new(AST_LET, hidden, strlen(hidden));
        AstNode *receiver = ast_clone(lhs->children[0]);
        AstNode *rotate = ast_new(AST_METHOD_CALL, "@rotate", 7), *where = identifier_node(hidden);
        if (!block || !let || !receiver || !rotate || !where) {
            fprintf(stderr, "clair: out of memory\n");
            exit(EXIT_FAILURE);
        }
        let->line = start.line;
        rotate->line = start.line;
        AstNode *index = take_child(lhs, 1);
        if (!ast_add_child(let, index) || !ast_add_child(block, let)) {
            fprintf(stderr, "clair: out of memory\n");
            exit(EXIT_FAILURE);
        }
        AstNode *target = lhs->children[0];
        AstNode *kids[2] = { take_child(lhs, 2), NULL };     /* the value (the index went first) */
        size_t count = 1;
        if (target->kind != AST_IDENTIFIER) { kids[1] = take_child(lhs, 0); count = 2; }
        AstNode *append = make_write(AST_LIST_APPEND, kids[1] ? kids[1] : target, kids, count);
        for (size_t i = 0; i < 2; i++) ast_free(kids[i]);
        ast_free(lhs);
        if (!append || !ast_add_child(block, append) || !ast_add_child(rotate, receiver) || !ast_add_child(rotate, where) ||
            !ast_add_child(block, make_node(AST_EXPR_STMT, NULL, rotate, NULL))) {
            fprintf(stderr, "clair: out of memory\n");
            exit(EXIT_FAILURE);
        }
        append->line = start.line;
        return block;
    }

    if (lhs->kind == AST_METHOD_CALL && lhs->text && strcmp(lhs->text, "append") == 0 &&
        (lhs->children[0]->kind == AST_IDENTIFIER || is_field_chain(lhs->children[0]) ||
         is_place(lhs->children[0]))) {                     /* V0.74: grid[i].append(v) */
        if (lhs->child_count != 2) {
            fprintf(stderr, "parse error at %zu:%zu: append() expects exactly 1 argument\n",
                    start.line, start.column);
            p->had_error = 1;
            ast_free(lhs);
            return NULL;
        }
        AstNode *target = lhs->children[0];
        AstNode *kids[2] = { take_child(lhs, 1), NULL };
        size_t count = 1;
        if (target->kind != AST_IDENTIFIER) { kids[1] = take_child(lhs, 0); count = 2; }
        AstNode *n = make_write(AST_LIST_APPEND, kids[1] ? kids[1] : target, kids, count);
        for (size_t i = 0; i < 2; i++) ast_free(kids[i]);
        ast_free(lhs);
        return n;
    }

    if (p->current.kind == TOKEN_COMMA) {
        /* V0.76: a, b = b, a ; xs[i], xs[j] = xs[j], xs[i] : let @tupN = (b, a) ; a = @tupN[0] ; b = @tupN[1] */
        AstNode *targets[16];
        size_t count = 1;
        targets[0] = lhs;
        while (p->current.kind == TOKEN_COMMA && count < 16) {
            next(p);
            targets[count] = parse_primary(p);
            if (!targets[count]) break;
            count++;
        }
        if (p->current.kind == TOKEN_COMMA || !expect(p, TOKEN_EQUAL, "'='")) {
            if (p->current.kind == TOKEN_COMMA) {
                fprintf(stderr, "parse error at %zu:%zu: too many targets\n", p->current.line, p->current.column);
                p->had_error = 1;
            }
            for (size_t k = 0; k < count; k++) ast_free(targets[k]);
            return NULL;
        }
        AstNode *value = parse_expression(p);
        if (value) value = parse_tuple_rest(p, value);
        if (!value) {
            for (size_t k = 0; k < count; k++) ast_free(targets[k]);
            return NULL;
        }
        char hidden[48];
        snprintf(hidden, sizeof(hidden), "@tup%zun%zu", ++p->hidden_count, count);
        AstNode *block = ast_new(AST_BLOCK, "@splice", 7), *let = ast_new(AST_LET, hidden, strlen(hidden));
        if (!block || !let || !ast_add_child(let, value) || !ast_add_child(block, let)) {
            fprintf(stderr, "clair: out of memory\n");
            exit(EXIT_FAILURE);
        }
        let->line = start.line;
        for (size_t k = 0; k < count; k++) {
            if (targets[k]->kind == AST_IDENTIFIER && strcmp(targets[k]->text, "_") == 0) {
                ast_free(targets[k]);
                continue;
            }
            AstNode *one = make_assignment(p, start, targets[k], hidden_element(hidden, k));
            if (!one) {
                for (size_t j = k + 1; j < count; j++) ast_free(targets[j]);
                ast_free(block);
                return NULL;
            }
            if (!ast_add_child(block, one)) {
                fprintf(stderr, "clair: out of memory\n");
                exit(EXIT_FAILURE);
            }
        }
        return block;
    }

    const char *compound = compound_operator(p->current.kind);
    if (p->current.kind == TOKEN_EQUAL || compound) {
        Token op = p->current;
        next(p);
        AstNode *value = parse_expression(p);
        if (value && !compound) value = parse_tuple_rest(p, value);     /* V0.76: t = a, b */
        if (!value) {
            ast_free(lhs);
            return NULL;
        }
        if (compound) {
            /* x += v is x = x + v: same code, same fast loops (s += w[i] * x[i]) */
            if (lhs->kind != AST_IDENTIFIER && lhs->kind != AST_INDEX && lhs->kind != AST_MEMBER) {
                fprintf(stderr, "parse error at %zu:%zu: invalid target for '%s'\n",
                        start.line, start.column, token_kind_name(op.kind));
                p->had_error = 1;
                ast_free(value);
                ast_free(lhs);
                return NULL;
            }
            const AstNode *call = target_call(lhs);
            if (call) {
                fprintf(stderr, "parse error at %zu:%zu: '%s' would call %s() twice: "
                                "put its result in a variable first\n",
                        op.line, op.column, token_kind_name(op.kind), call->text);
                p->had_error = 1;
                ast_free(value);
                ast_free(lhs);
                return NULL;
            }
            AstNode *current = ast_clone(lhs);
            AstNode *bin = current ? ast_new(AST_BINARY, compound, strlen(compound)) : NULL;
            if (!bin || !ast_add_child(bin, current)) {
                ast_free(bin);
                ast_free(current);
                ast_free(value);
                ast_free(lhs);
                return NULL;
            }
            if (!ast_add_child(bin, value)) {
                ast_free(bin);
                ast_free(value);
                ast_free(lhs);
                return NULL;
            }
            value = bin;
        }

        return make_assignment(p, start, lhs, value);
    }

    if (lhs->kind == AST_CALL || lhs->kind == AST_METHOD_CALL) {
        return make_node(AST_EXPR_STMT, NULL, lhs, NULL);
    }

    expect(p, TOKEN_EQUAL, "'='");
    ast_free(lhs);
    return NULL;
}

/* V0.80: the current token is the word w (try, except, finally, raise are not reserved: they are names elsewhere) */
static int at_word(Parser *p, const char *w) {
    size_t n = strlen(w);
    return p->current.kind == TOKEN_IDENTIFIER && p->current.length == n && strncmp(p->current.start, w, n) == 0;
}

/* V0.80: { ... } after try, except, else, finally */
static AstNode *parse_braced_block(Parser *p) {
    if (!expect(p, TOKEN_LBRACE, "'{'")) return NULL;
    AstNode *block = parse_block(p);
    if (!block) return NULL;
    if (!expect(p, TOKEN_RBRACE, "'}'")) { ast_free(block); return NULL; }
    return block;
}

/* V0.80: except ValueError { }, except (KeyError, IndexError) as e { }, except { }, else { }, finally { } */
static AstNode *parse_except_part(Parser *p, const char *kind) {
    AstNode *part = ast_new(AST_EXCEPT, NULL, 0);
    if (!part) return NULL;
    if (kind) {
        if (!ast_set_type(part, kind, strlen(kind))) { ast_free(part); return NULL; }
    } else if (p->current.kind == TOKEN_IDENTIFIER || p->current.kind == TOKEN_LPAREN) {
        int paren = p->current.kind == TOKEN_LPAREN;
        if (paren) next(p);
        char names[512];
        size_t len = 0;
        for (;;) {
            Token name = p->current;
            if (!expect(p, TOKEN_IDENTIFIER, "the name of an error (ValueError, KeyError...)")) { ast_free(part); return NULL; }
            if (len + name.length + 2 > sizeof(names)) {
                fprintf(stderr, "parse error at %zu:%zu: too many errors in one except\n", name.line, name.column);
                p->had_error = 1;
                ast_free(part);
                return NULL;
            }
            if (len) names[len++] = ',';
            memcpy(names + len, name.start, name.length);
            len += name.length;
            if (!paren || p->current.kind != TOKEN_COMMA) break;
            next(p);
        }
        if (paren && !expect(p, TOKEN_RPAREN, "')'")) { ast_free(part); return NULL; }
        if (!ast_set_type(part, names, len)) { ast_free(part); return NULL; }
        if (p->current.kind == TOKEN_AS) {
            next(p);
            Token var = p->current;
            if (!expect(p, TOKEN_IDENTIFIER, "a name after as")) { ast_free(part); return NULL; }
            free(part->text);
            part->text = malloc(var.length + 1);
            if (!part->text) { ast_free(part); return NULL; }
            memcpy(part->text, var.start, var.length);
            part->text[var.length] = '\0';
        }
    } else if (p->current.kind == TOKEN_AS) {
        fprintf(stderr, "parse error at %zu:%zu: write except Exception as e (every error), or except ValueError as e\n",
                p->current.line, p->current.column);
        p->had_error = 1;
        ast_free(part);
        return NULL;
    }
    AstNode *block = parse_braced_block(p);
    if (!block || !ast_add_child(part, block)) { ast_free(block); ast_free(part); return NULL; }
    return part;
}

/* V0.80: try { } then except parts, an else, a finally */
static AstNode *parse_try_statement(Parser *p) {
    Token at = p->current;
    next(p);                                                    /* try */
    AstNode *n = ast_new(AST_TRY, NULL, 0);
    AstNode *body = n ? parse_braced_block(p) : NULL;
    if (!body || !ast_add_child(n, body)) { ast_free(body); ast_free(n); return NULL; }
    n->line = at.line;
    int excepts = 0, has_else = 0, has_finally = 0;
    for (;;) {
        const char *kind = NULL;
        if (at_word(p, "except")) {
            if (has_else || has_finally) {
                fprintf(stderr, "parse error at %zu:%zu: except goes before else and finally\n", p->current.line, p->current.column);
                p->had_error = 1;
                ast_free(n);
                return NULL;
            }
            excepts++;
        } else if (p->current.kind == TOKEN_ELSE && excepts && !has_else && !has_finally) {
            kind = "@else";
            has_else = 1;
        } else if (at_word(p, "finally") && !has_finally) {
            kind = "@finally";
            has_finally = 1;
        } else {
            break;
        }
        next(p);
        AstNode *part = parse_except_part(p, kind);
        if (!part || !ast_add_child(n, part)) { ast_free(part); ast_free(n); return NULL; }
    }
    if (!excepts && !has_finally) {
        fprintf(stderr, "parse error at %zu:%zu: a try needs an except { } or a finally { } after it\n", at.line, at.column);
        clair_diag_show(80, ast_current_file, at.line, at.column, "try without except");
        p->had_error = 1;
        ast_free(n);
        return NULL;
    }
    return n;
}

/* V0.80: raise ValueError("..."), raise ValueError, raise (alone: the error of the except, again) */
static AstNode *parse_raise_statement(Parser *p) {
    Token at = p->current;
    next(p);                                                    /* raise */
    AstNode *n = ast_new(AST_RAISE, NULL, 0);
    if (!n) return NULL;
    n->line = at.line;
    if (p->current.kind != TOKEN_IDENTIFIER || p->current.line != at.line) return n;
    Token name = p->current;
    next(p);
    n->text = malloc(name.length + 1);
    if (!n->text) { ast_free(n); return NULL; }
    memcpy(n->text, name.start, name.length);
    n->text[name.length] = '\0';
    if (p->current.kind == TOKEN_LPAREN) {
        next(p);
        if (p->current.kind != TOKEN_RPAREN) {
            AstNode *message = parse_expression(p);
            if (!message || !ast_add_child(n, message)) { ast_free(message); ast_free(n); return NULL; }
        }
        if (!expect(p, TOKEN_RPAREN, "')'")) { ast_free(n); return NULL; }
    }
    return n;
}

static AstNode *parse_statement(Parser *p) {
    if (at_word(p, "try")) {                                    /* V0.80 */
        Lexer ahead = p->lexer;
        if (lexer_next(&ahead).kind == TOKEN_LBRACE) return parse_try_statement(p);
    }
    if (at_word(p, "raise")) {                                  /* V0.80 */
        Lexer ahead = p->lexer;
        Token after = lexer_next(&ahead);
        if (after.kind == TOKEN_IDENTIFIER || after.kind == TOKEN_RBRACE || after.line != p->current.line)
            return parse_raise_statement(p);
    }
    if (at_word(p, "except") || at_word(p, "finally")) {
        fprintf(stderr, "parse error at %zu:%zu: %.*s goes right after the } of a try\n", p->current.line, p->current.column,
                (int)p->current.length, p->current.start);
        p->had_error = 1;
        return NULL;
    }
    if (p->current.kind == TOKEN_IDENTIFIER && p->current.length == 4 && strncmp(p->current.start, "test", 4) == 0) {
        Lexer ahead = p->lexer;
        if (lexer_next(&ahead).kind == TOKEN_STRING) {
            /* V0.59: a test is a block of the file, like a function */
            fprintf(stderr, "parse error at %zu:%zu: a test \"...\" { } block goes outside the functions, like a def\n",
                    p->current.line, p->current.column);
            clair_diag_show(80, ast_current_file, p->current.line, p->current.column, "test inside a function");
            p->had_error = 1;
            return NULL;
        }
    }
    if (p->current.kind == TOKEN_ABSOLUE) {
        /* absolue { ... }: kept as `if true { ... }` whose block is marked "absolue" */
        Token at = p->current;
        next(p);
        if (!expect(p, TOKEN_LBRACE, "'{'")) return NULL;
        AstNode *block = parse_block(p);
        if (!block) return NULL;
        if (!expect(p, TOKEN_RBRACE, "'}'")) { ast_free(block); return NULL; }
        free(block->text);
        block->text = malloc(sizeof("absolue"));
        AstNode *test = ast_new(AST_IF, NULL, 0), *yes = ast_new(AST_BOOL, "true", 4);
        if (!block->text || !test || !yes || !ast_add_child(test, yes)) {
            ast_free(block); ast_free(test); ast_free(yes);
            return NULL;
        }
        strcpy(block->text, "absolue");
        if (!ast_add_child(test, block)) { ast_free(block); ast_free(test); return NULL; }
        (void)at;
        return test;
    }
    if (p->current.kind == TOKEN_LET) {
        next(p);
        int paren = p->current.kind == TOKEN_LPAREN;
        Lexer ahead = p->lexer;
        if (paren || (p->current.kind == TOKEN_IDENTIFIER && lexer_next(&ahead).kind == TOKEN_COMMA)) {
            /* V0.76: let a, b = f() and let (a, b) = f() : let @tupN = f() ; let a = @tupN[0] ; let b = @tupN[1] */
            Token names[16];
            size_t count = 0;
            if (paren) next(p);
            for (;;) {
                if (count == 16) {
                    fprintf(stderr, "parse error at %zu:%zu: too many names\n", p->current.line, p->current.column);
                    p->had_error = 1;
                    return NULL;
                }
                names[count] = p->current;
                if (!expect(p, TOKEN_IDENTIFIER, "variable name")) return NULL;
                count++;
                if (p->current.kind != TOKEN_COMMA) break;
                next(p);
                if (paren && p->current.kind == TOKEN_RPAREN) break;
            }
            if (paren && !expect(p, TOKEN_RPAREN, "')'")) return NULL;
            if (p->current.kind == TOKEN_COLON) {
                fprintf(stderr, "parse error at %zu:%zu: let a, b = ... takes the types of the values: "
                                "no type here (or let t: tuple[int, float] = ...)\n", p->current.line, p->current.column);
                p->had_error = 1;
                return NULL;
            }
            if (!expect(p, TOKEN_EQUAL, "'='")) return NULL;
            AstNode *value = parse_expression(p);
            if (value) value = parse_tuple_rest(p, value);
            if (!value) return NULL;
            char hidden[48];
            snprintf(hidden, sizeof(hidden), "@tup%zun%zu", ++p->hidden_count, count);
            AstNode *block = ast_new(AST_BLOCK, "@splice", 7), *let = ast_new(AST_LET, hidden, strlen(hidden));
            int ok = block && let && ast_add_child(let, value) && ast_add_child(block, let);
            if (let) let->line = names[0].line;
            for (size_t k = 0; ok && k < count; k++)
                if (!is_underscore(names[k])) ok = ast_add_child(block, let_element(names[k], hidden, k));
            if (!ok) {
                fprintf(stderr, "clair: out of memory\n");
                exit(EXIT_FAILURE);
            }
            return block;
        }
        Token name = p->current;
        if (!expect(p, TOKEN_IDENTIFIER, "variable name")) return NULL;
        /* V0.73: let x = 5, the type is the value's, as in Python */
        int typed = p->current.kind != TOKEN_EQUAL;
        if (typed && !expect(p, TOKEN_COLON, "':' or '='")) return NULL;
        AstNode *n = ast_new(AST_LET, name.start, name.length);
        if (!n) return NULL;
        if (typed && !parse_and_set_type(p, n)) { ast_free(n); return NULL; }
        if (!expect(p, TOKEN_EQUAL, "'='")) { ast_free(n); return NULL; }

        AstNode *value = parse_expression(p);
        if (value) value = parse_tuple_rest(p, value);          /* V0.76: let t = 1, 2 */
        if (!value) { ast_free(n); return NULL; }

        if (!ast_add_child(n, value)) {
            ast_free(n);
            ast_free(value);
            return NULL;
        }
        return n;
    }

    if (at_pass(p)) {
        /* nothing: an empty @splice, which parse_block leaves out */
        next(p);
        return ast_new(AST_BLOCK, "@splice", 7);
    }

    if (p->current.kind == TOKEN_IDENTIFIER) {
        return parse_identifier_statement(p);
    }

    if (p->current.kind == TOKEN_RETURN) {
        Token ret = p->current;
        next(p);
        /* V0.72: return alone (the end of the line or of the block), in a function without -> type */
        if (p->current.kind == TOKEN_RBRACE || p->current.kind == TOKEN_EOF || p->current.line != ret.line) {
            return ast_new(AST_RETURN, NULL, 0);
        }
        AstNode *value = parse_expression(p);
        if (value) value = parse_tuple_rest(p, value);          /* V0.76: return a, b */
        if (!value) return NULL;

        AstNode *n = ast_new(AST_RETURN, NULL, 0);
        if (!n || !ast_add_child(n, value)) {
            ast_free(n);
            ast_free(value);
            return NULL;
        }
        return n;
    }

    if (p->current.kind == TOKEN_PRINT) {
        next(p);
        if (!expect(p, TOKEN_LPAREN, "'('") ) return NULL;

        AstNode *value = parse_expression(p);
        if (!value) return NULL;

        if (!expect(p, TOKEN_RPAREN, "')'")) {
            ast_free(value);
            return NULL;
        }

        AstNode *n = ast_new(AST_PRINT, NULL, 0);
        if (!n || !ast_add_child(n, value)) {
            ast_free(n);
            ast_free(value);
            return NULL;
        }
        return n;
    }

    if (p->current.kind == TOKEN_IF) {
        return parse_if_statement(p);
    }

    if (p->current.kind == TOKEN_WHILE) {
        return parse_while_statement(p);
    }

    if (p->current.kind == TOKEN_FOR) {
        return parse_for_statement(p);
    }

    if (p->current.kind == TOKEN_BREAK || p->current.kind == TOKEN_CONTINUE) {
        Token keyword = p->current;
        AstKind kind = keyword.kind == TOKEN_BREAK ? AST_BREAK : AST_CONTINUE;

        if (p->loop_depth == 0) {
            fprintf(stderr, "parse error at %zu:%zu: '%s' is only valid inside a loop\n",
                    keyword.line, keyword.column, token_kind_name(keyword.kind));
            p->had_error = 1;
            return NULL;
        }

        next(p);
        return ast_new(kind, NULL, 0);
    }

    clair_diag_show(80, ast_current_file, p->current.line, p->current.column, "unexpected token");
    fprintf(stderr, "parse error at %zu:%zu: unexpected token %s in block\n",
            p->current.line, p->current.column, token_kind_name(p->current.kind));
    p->had_error = 1;
    return NULL;
}

static AstNode *parse_block(Parser *p) {
    AstNode *block = ast_new(AST_BLOCK, NULL, 0);
    if (!block) return NULL;

    while (p->current.kind != TOKEN_RBRACE && p->current.kind != TOKEN_EOF) {
        AstNode *stmt = parse_statement(p);
        if (!stmt) { ast_free(block); return NULL; }
        if (stmt->kind == AST_BLOCK && stmt->text && strcmp(stmt->text, "@splice") == 0) {
            /* several statements made from one (enumerate) */
            for (size_t i = 0; i < stmt->child_count; i++) {
                if (!ast_add_child(block, stmt->children[i])) {
                    ast_free(stmt);
                    ast_free(block);
                    return NULL;
                }
                stmt->children[i] = NULL;
            }
            ast_free(stmt);
            continue;
        }
        if (!ast_add_child(block, stmt)) {
            ast_free(stmt);
            ast_free(block);
            return NULL;
        }
    }

    return block;
}

/*
 * Parses a class.  Fields become children of the class node.  Methods are
 * appended to `program` as top-level functions named `Class__method` (see
 * parse_function_impl), so the rest of the compiler needs no special case
 * for them beyond resolving `value.method(...)` calls.
 */
static AstNode *parse_class(Parser *p, AstNode *program) {
    if (!expect(p, TOKEN_CLASS, "Class")) return NULL;

    Token name = p->current;
    if (!expect(p, TOKEN_IDENTIFIER, "class name")) return NULL;
    if (!expect(p, TOKEN_LBRACE, "'{'")) return NULL;

    AstNode *cls = ast_new(AST_CLASS, name.start, name.length);
    if (!cls) return NULL;

    size_t first_method = program->child_count;
    size_t prefix_len = strlen(cls->text) + 2;

    while (p->current.kind != TOKEN_RBRACE && p->current.kind != TOKEN_EOF) {
        if (at_pass(p)) {               /* V0.72: Class Moteur { pass } */
            next(p);
            continue;
        }
        if (p->current.kind == TOKEN_DEF) {
            Token def_token = p->current;
            AstNode *method = parse_function_impl(p, cls->text, strlen(cls->text));
            if (!method) {
                ast_free(cls);
                return NULL;
            }

            for (size_t i = first_method; i < program->child_count; i++) {
                if (strcmp(program->children[i]->text, method->text) == 0) {
                    fprintf(stderr, "parse error at %zu:%zu: duplicate method '%s.%s'\n",
                            def_token.line, def_token.column,
                            cls->text, method->text + prefix_len);
                    p->had_error = 1;
                    ast_free(method);
                    ast_free(cls);
                    return NULL;
                }
            }

            if (!ast_add_child(program, method)) {
                ast_free(method);
                ast_free(cls);
                return NULL;
            }
            continue;
        }

        Token field_name = p->current;
        if (!expect(p, TOKEN_IDENTIFIER, "field name")) {
            ast_free(cls);
            return NULL;
        }
        if (!expect(p, TOKEN_COLON, "':'")) {
            ast_free(cls);
            return NULL;
        }

        AstNode *field = ast_new(AST_FIELD, field_name.start, field_name.length);
        if (!field) {
            ast_free(cls);
            return NULL;
        }
        if (!parse_and_set_type(p, field)) {
            ast_free(field);
            ast_free(cls);
            return NULL;
        }
        if (!ast_add_child(cls, field)) {
            ast_free(field);
            ast_free(cls);
            return NULL;
        }
    }

    if (!expect(p, TOKEN_RBRACE, "'}'")) {
        ast_free(cls);
        return NULL;
    }

    for (size_t m = first_method; m < program->child_count; m++) {
        const char *method_name = program->children[m]->text + prefix_len;
        for (size_t j = 0; j < cls->child_count; j++) {
            if (strcmp(cls->children[j]->text, method_name) == 0) {
                fprintf(stderr,
                        "parse error: method '%s.%s' conflicts with a field of the same name\n",
                        cls->text, method_name);
                p->had_error = 1;
                ast_free(cls);
                return NULL;
            }
        }
    }

    return cls;
}

/* V0.72: def main { }: return alone gives 0 (main is still main() -> int for C) */
static int main_returns_zero(AstNode *n) {
    if (!n) return 1;
    if (n->kind == AST_RETURN && n->child_count == 0) {
        AstNode *zero = ast_new(AST_INTEGER, "0", 1);
        if (!zero) return 0;
        zero->line = n->line;
        if (!ast_add_child(n, zero)) { ast_free(zero); return 0; }
        return 1;
    }
    for (size_t i = 0; i < n->child_count; i++) {
        if (!main_returns_zero(n->children[i])) return 0;
    }
    return 1;
}

/*
 * Parses `def name(params) -> type { body }`.
 *
 * With owner == NULL this is an ordinary function.  With an owner class
 * it is a method: it becomes the top-level function `Owner__name` whose
 * first parameter is the implicit `self: Owner`.  Calls written
 * `value.name(args)` are resolved to it by the semantic pass.
 */
static AstNode *parse_function_impl(Parser *p, const char *owner, size_t owner_len) {
    if (!expect(p, TOKEN_DEF, "def")) return NULL;

    Token name = p->current;
    if (!expect(p, TOKEN_IDENTIFIER, "function name")) return NULL;
    /* V0.72: without parameters, the parentheses may be left out: def main { } */
    int parens = p->current.kind != TOKEN_LBRACE && p->current.kind != TOKEN_ARROW;
    if (parens && !expect(p, TOKEN_LPAREN, "'('") ) return NULL;

    AstNode *fn = NULL;
    if (owner) {
        size_t len = owner_len + 2 + name.length;
        char *mangled = malloc(len + 1);
        if (!mangled) return NULL;
        memcpy(mangled, owner, owner_len);
        memcpy(mangled + owner_len, "__", 2);
        memcpy(mangled + owner_len + 2, name.start, name.length);
        mangled[len] = '\0';
        fn = ast_new(AST_FUNCTION, mangled, len);
        free(mangled);
    } else {
        fn = ast_new(AST_FUNCTION, name.start, name.length);
    }
    if (!fn) return NULL;

    if (owner) {
        AstNode *self = ast_new(AST_PARAM, "self", 4);
        if (!self || !ast_set_type(self, owner, owner_len) || !ast_add_child(fn, self)) {
            ast_free(self);
            ast_free(fn);
            return NULL;
        }
    }

    if (parens && p->current.kind != TOKEN_RPAREN) {
        int defaults = 0;
        for (;;) {
            Token param_name = p->current;
            if (!expect(p, TOKEN_IDENTIFIER, "parameter name")) { ast_free(fn); return NULL; }
            if (!expect(p, TOKEN_COLON, "':'")) { ast_free(fn); return NULL; }
            AstNode *param = ast_new(AST_PARAM, param_name.start, param_name.length);
            if (!param) { ast_free(fn); return NULL; }
            if (!parse_and_set_type(p, param)) { ast_free(param); ast_free(fn); return NULL; }
            /* V0.77: def f(x: int, n: int = 2), its value when the call does not give it, as in Python */
            if (p->current.kind == TOKEN_EQUAL) {
                next(p);
                AstNode *value = parse_expression(p);
                if (!value || !ast_add_child(param, value)) { ast_free(value); ast_free(param); ast_free(fn); return NULL; }
                defaults = 1;
            } else if (defaults) {
                fprintf(stderr, "parse error at %zu:%zu: parameter %.*s needs a default value: it follows one that has "
                        "one, as in Python\n", param_name.line, param_name.column, (int)param_name.length, param_name.start);
                p->had_error = 1;
                ast_free(param);
                ast_free(fn);
                return NULL;
            }

            if (!ast_add_child(fn, param)) {
                ast_free(param);
                ast_free(fn);
                return NULL;
            }

            if (p->current.kind != TOKEN_COMMA) break;
            next(p);
        }
    }

    if (parens && !expect(p, TOKEN_RPAREN, "')'")) { ast_free(fn); return NULL; }
    /*
     * V0.72: without -> type, a function gives back what its return statements give
     * (V0.73: the semantic pass guesses it, "@infer" until then), or nothing (void),
     * as in Python.  main without a type is main() -> int, ending with 0.
     */
    int is_main = !owner && name.length == 4 && memcmp(name.start, "main", 4) == 0;
    int typed = p->current.kind == TOKEN_ARROW;
    if (typed) {
        next(p);
        if (!parse_and_set_type(p, fn)) { ast_free(fn); return NULL; }
    } else if (!(is_main ? ast_set_type(fn, "int", 3) : ast_set_type(fn, "@infer", 6))) {
        ast_free(fn);
        return NULL;
    }
    if (!expect(p, TOKEN_LBRACE, "'{'")) { ast_free(fn); return NULL; }

    AstNode *body = parse_block(p);
    if (!body) { ast_free(fn); return NULL; }

    if (!expect(p, TOKEN_RBRACE, "'}'")) {
        ast_free(body);
        ast_free(fn);
        return NULL;
    }
    if (is_main && !typed && !main_returns_zero(body)) {
        ast_free(body);
        ast_free(fn);
        return NULL;
    }

    if (!ast_add_child(fn, body)) {
        ast_free(body);
        ast_free(fn);
        return NULL;
    }

    return fn;
}

static AstNode *parse_function(Parser *p) {
    return parse_function_impl(p, NULL, 0);
}

void parser_init(Parser *p, const char *source) {
    lexer_init(&p->lexer, source);
    p->had_error = 0;
    p->loop_depth = 0;
    p->hidden_count = 0;
    p->current.line = 1;
    p->current.column = 1;
    p->current.kind = TOKEN_EOF;
    next(p);
}

/* V0.47: a name, optionally followed by `as alias` (the alias becomes its child) */
static AstNode *parse_import_name(Parser *p) {
    Token name = p->current;
    if (!expect(p, TOKEN_IDENTIFIER, "a module or a name")) return NULL;
    AstNode *node = ast_new(AST_IDENTIFIER, name.start, name.length);
    if (!node) return NULL;
    if (p->current.kind == TOKEN_AS) {
        next(p);
        Token alias = p->current;
        if (!expect(p, TOKEN_IDENTIFIER, "a name after 'as'")) { ast_free(node); return NULL; }
        AstNode *a = ast_new(AST_IDENTIFIER, alias.start, alias.length);
        if (!a || !ast_add_child(node, a)) { ast_free(a); ast_free(node); return NULL; }
    }
    return node;
}

/*
 * import math as m, orbite      -> two AST_IMPORT nodes (text: module, child: alias if any)
 * from astro import GM_mars, UA -> one AST_IMPORT node, type_name "from", children: the names
 */
static int parse_import(Parser *p, AstNode *program) {
    if (p->current.kind == TOKEN_FROM) {
        next(p);
        AstNode *module = parse_import_name(p);
        if (!module) return 0;
        if (module->child_count) {
            fprintf(stderr, "parse error at %zu:%zu: write 'import %s as ...' to rename a module, not 'from'\n",
                    p->current.line, p->current.column, module->text);
            p->had_error = 1;
            ast_free(module);
            return 0;
        }
        AstNode *imp = ast_new(AST_IMPORT, module->text, strlen(module->text));
        ast_free(module);
        if (!imp || !ast_set_type(imp, "from", 4)) { ast_free(imp); return 0; }
        if (!expect(p, TOKEN_IMPORT, "'import'")) { ast_free(imp); return 0; }
        for (;;) {
            AstNode *name = parse_import_name(p);
            if (!name || !ast_add_child(imp, name)) { ast_free(name); ast_free(imp); return 0; }
            if (p->current.kind != TOKEN_COMMA) break;
            next(p);
        }
        if (!ast_add_child(program, imp)) { ast_free(imp); return 0; }
        return 1;
    }
    next(p);                                   /* import */
    for (;;) {
        AstNode *module = parse_import_name(p);
        if (!module) return 0;
        AstNode *imp = ast_new(AST_IMPORT, module->text, strlen(module->text));
        if (!imp) { ast_free(module); return 0; }
        if (module->child_count) {
            AstNode *alias = module->children[0];
            module->child_count = 0;
            if (!ast_add_child(imp, alias)) { ast_free(alias); ast_free(module); ast_free(imp); return 0; }
        }
        ast_free(module);
        if (!ast_add_child(program, imp)) { ast_free(imp); return 0; }
        if (p->current.kind != TOKEN_COMMA) break;
        next(p);
    }
    return 1;
}

AstNode *parser_parse_program(Parser *p) {
    AstNode *program = ast_new(AST_PROGRAM, NULL, 0);
    if (!program) return NULL;

    while (p->current.kind != TOKEN_EOF) {
        if (p->current.kind == TOKEN_ERROR) {
            fprintf(stderr, "lex error at %zu:%zu\n", p->current.line, p->current.column);
            p->had_error = 1;
            ast_free(program);
            return NULL;
        }

        AstNode *decl = NULL;
        AstNode *decorators = NULL;
        /* V0.55: @web.route("/x") before a def, one or more */
        while (p->current.kind == TOKEN_AT) {
            size_t at_line = p->current.line, at_column = p->current.column;
            next(p);
            if (!decorators) decorators = ast_new(AST_BLOCK, NULL, 0);
            /* V0.87: @fragment and @vertex, without parentheses ; V0.92: @compute, @compute(64), @compute(8, 8) */
            int compute = p->current.kind == TOKEN_IDENTIFIER && p->current.length == 7 && strncmp(p->current.start, "compute", 7) == 0;
            int shader = compute || (p->current.kind == TOKEN_IDENTIFIER &&
                         ((p->current.length == 8 && strncmp(p->current.start, "fragment", 8) == 0) ||
                          (p->current.length == 6 && strncmp(p->current.start, "vertex", 6) == 0)));
            if (shader && !glsl_mode) {
                fprintf(stderr, "parse error at %zu:%zu: @%.*s is a shader, for the GPU: translate it with "
                                "clair file.cl %s -o shaders.js\n", at_line, at_column, (int)p->current.length, p->current.start,
                                compute ? "--wgsl" : "--glsl");
                ast_free(decorators);
                p->had_error = 1;
                ast_free(program);
                return NULL;
            }
            AstNode *call = NULL;
            /* V0.88: @export, a function the page calls (clair --module) */
            int door = p->current.kind == TOKEN_IDENTIFIER && p->current.length == 6 && strncmp(p->current.start, "export", 6) == 0;
            if (shader || door) {
                call = ast_new(AST_CALL, p->current.start, p->current.length);
                next(p);
                /* V0.92: @compute(8, 8): the size of a group of the GPU, whole numbers written as such */
                if (compute && call && p->current.kind == TOKEN_LPAREN) {
                    next(p);
                    while (call && p->current.kind == TOKEN_INTEGER) {
                        AstNode *size = ast_new(AST_INTEGER, p->current.start, p->current.length);
                        if (!size || !ast_add_child(call, size)) { ast_free(size); ast_free(call); call = NULL; break; }
                        size->line = p->current.line;
                        next(p);
                        if (p->current.kind != TOKEN_COMMA) break;
                        next(p);
                    }
                    if (call && (call->child_count < 1 || call->child_count > 3 || p->current.kind != TOKEN_RPAREN)) {
                        fprintf(stderr, "parse error at %zu:%zu: @compute takes 1 to 3 whole numbers, like @compute(64) or @compute(8, 8)\n",
                                p->current.line, p->current.column);
                        ast_free(call);
                        ast_free(decorators);
                        p->had_error = 1;
                        ast_free(program);
                        return NULL;
                    }
                    if (call) next(p);
                }
            } else if (decorators) call = parse_expression(p);
            if (!call || (call->kind != AST_CALL && call->kind != AST_METHOD_CALL)) {
                if (call) fprintf(stderr, "parse error at %zu:%zu: write a call after @, like @web.route(\"/\")\n", at_line, at_column);
                ast_free(call);
                ast_free(decorators);
                p->had_error = 1;
                ast_free(program);
                return NULL;
            }
            if (!ast_add_child(decorators, call)) {
                ast_free(call);
                ast_free(decorators);
                ast_free(program);
                return NULL;
            }
            if (p->current.kind != TOKEN_AT && p->current.kind != TOKEN_DEF && !(door && p->current.kind == TOKEN_ABSOLUE)) {
                fprintf(stderr, "parse error at %zu:%zu: a def must follow @%s(...), got %s\n", p->current.line,
                        p->current.column, call->text ? call->text : "", token_kind_name(p->current.kind));
                ast_free(decorators);
                p->had_error = 1;
                ast_free(program);
                return NULL;
            }
        }
        if (decorators) {
            int low = p->current.kind == TOKEN_ABSOLUE;
            if (low) next(p);
            decl = parse_function(p);
            if (decl && low && decl->child_count > 0) {
                AstNode *body = decl->children[decl->child_count - 1];
                free(body->text);
                body->text = malloc(sizeof("absolue"));
                if (body->text) strcpy(body->text, "absolue");
            }
            if (!decl) {
                ast_free(decorators);
                ast_free(program);
                return NULL;
            }
            decl->decorators = decorators;
            if (!ast_add_child(program, decl)) {
                ast_free(decl);
                ast_free(program);
                return NULL;
            }
            continue;
        }
        /* V0.59: test "name" { ... }: a function __test_N, kept only by clair --test */
        if (p->current.kind == TOKEN_IDENTIFIER && p->current.length == 4 && strncmp(p->current.start, "test", 4) == 0) {
            Lexer ahead = p->lexer;
            Token after = lexer_next(&ahead);
            if (after.kind == TOKEN_STRING) {
                static int test_count = 0;
                next(p);
                AstNode *name = parse_atom(p);
                char fname[32];
                snprintf(fname, sizeof(fname), "__test_%d", ++test_count);
                AstNode *fn = ast_new(AST_FUNCTION, fname, strlen(fname));
                AstNode *marks = ast_new(AST_BLOCK, NULL, 0);
                if (!name || name->kind != AST_STRING || !fn || !marks || !ast_set_type(fn, "int", 3) ||
                    !ast_add_child(marks, name)) {
                    ast_free(name); ast_free(fn); ast_free(marks); ast_free(program);
                    return NULL;
                }
                fn->decorators = marks;
                if (!expect(p, TOKEN_LBRACE, "'{' after the name of the test")) { ast_free(fn); ast_free(program); return NULL; }
                AstNode *body = parse_block(p);
                if (!body || !expect(p, TOKEN_RBRACE, "'}'")) { ast_free(body); ast_free(fn); ast_free(program); return NULL; }
                AstNode *ret = ast_new(AST_RETURN, NULL, 0), *zero = ast_new(AST_INTEGER, "0", 1);
                if (!ret || !zero || !ast_add_child(ret, zero) || !ast_add_child(body, ret) || !ast_add_child(fn, body) ||
                    !ast_add_child(program, fn)) {
                    ast_free(ret); ast_free(zero); ast_free(fn); ast_free(program);
                    return NULL;
                }
                continue;
            }
        }
        /* V0.91: table NAME: float = [...] */
        if (p->current.kind == TOKEN_IDENTIFIER && p->current.length == 5 && strncmp(p->current.start, "table", 5) == 0) {
            Lexer ahead = p->lexer;
            Token after = lexer_next(&ahead);
            if (after.kind == TOKEN_IDENTIFIER) {
                size_t line = p->current.line, column = p->current.column;
                next(p);
                AstNode *name = ast_new(AST_IDENTIFIER, p->current.start, p->current.length), *list = NULL, *fn = NULL;
                char type[16] = "", why[200] = "write table NAME: float = [1.0, 2.0]";
                next(p);
                if (name && p->current.kind == TOKEN_COLON) {
                    next(p);
                    snprintf(type, sizeof(type), "%.*s", (int)p->current.length, p->current.start);
                    next(p);
                    if (p->current.kind == TOKEN_EQUAL) {
                        next(p);
                        list = parse_expression(p);
                        if (list) fn = table_make(name, type, list, why, sizeof(why));
                    }
                }
                ast_free(list);
                if (fn) { fn->line = line; fn->file = ast_current_file; }
                if (!fn || !ast_add_child(program, fn)) {
                    fprintf(stderr, "parse error at %zu:%zu: table %s: %s\n", line, column, name ? name->text : "?", why);
                    p->had_error = 1;
                    ast_free(name);
                    ast_free(fn);
                    ast_free(program);
                    return NULL;
                }
                ast_free(name);
                continue;
            }
        }
        if (p->current.kind == TOKEN_IMPORT || p->current.kind == TOKEN_FROM) {
            if (!parse_import(p, program)) {
                p->had_error = 1;
                ast_free(program);
                return NULL;
            }
            continue;
        }
        if (p->current.kind == TOKEN_CLASS) {
            decl = parse_class(p, program);
        } else if (p->current.kind == TOKEN_DEF) {
            decl = parse_function(p);
        } else if (p->current.kind == TOKEN_ABSOLUE) {
            /* absolue def f(...): its whole body is an absolue block */
            next(p);
            decl = parse_function(p);
            if (decl && decl->child_count > 0) {
                AstNode *body = decl->children[decl->child_count - 1];
                free(body->text);
                body->text = malloc(sizeof("absolue"));
                if (body->text) strcpy(body->text, "absolue");
            }
        } else {
            clair_diag_show(80, ast_current_file, p->current.line, p->current.column, "expected Class");
            fprintf(stderr, "parse error at %zu:%zu: expected Class, def, import or @, got %s\n",
                    p->current.line, p->current.column, token_kind_name(p->current.kind));
            p->had_error = 1;
            ast_free(program);
            return NULL;
        }

        if (!decl) {
            ast_free(program);
            return NULL;
        }

        if (!ast_add_child(program, decl)) {
            ast_free(decl);
            ast_free(program);
            return NULL;
        }
    }

    return program;
}
