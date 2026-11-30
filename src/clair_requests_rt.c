/*
 * V0.77: the module requests (src/clair_requests.cl), its C part.  Built into the
 * compiler (CMake embeds this file) and written into the program after the values of
 * json (clair_json_rt.c), which it uses.  libcurl is not linked: it is loaded (dlopen)
 * at the first request, so a program that never asks does not need it.  Its few
 * functions are declared here (the values of CURLOPT_... are those of curl/curl.h).
 */
#include <dlfcn.h>

typedef void ClairCurl;
struct clair_curl_slist;

static struct {
    void *lib;
    int (*global_init)(long);
    ClairCurl *(*easy_init)(void);
    int (*easy_setopt)(ClairCurl *, int, ...);
    int (*easy_perform)(ClairCurl *);
    int (*easy_getinfo)(ClairCurl *, int, ...);
    void (*easy_cleanup)(ClairCurl *);
    const char *(*easy_strerror)(int);
    struct clair_curl_slist *(*slist_append)(struct clair_curl_slist *, const char *);
    void (*slist_free_all)(struct clair_curl_slist *);
} clair_curl;

enum {
    CLAIR_CURLOPT_WRITEDATA = 10001, CLAIR_CURLOPT_URL = 10002, CLAIR_CURLOPT_USERPWD = 10005,
    CLAIR_CURLOPT_ERRORBUFFER = 10010, CLAIR_CURLOPT_WRITEFUNCTION = 20011, CLAIR_CURLOPT_POSTFIELDS = 10015,
    CLAIR_CURLOPT_USERAGENT = 10018, CLAIR_CURLOPT_HTTPHEADER = 10023, CLAIR_CURLOPT_HEADERDATA = 10029,
    CLAIR_CURLOPT_CUSTOMREQUEST = 10036, CLAIR_CURLOPT_NOBODY = 44, CLAIR_CURLOPT_FOLLOWLOCATION = 52,
    CLAIR_CURLOPT_MAXREDIRS = 68, CLAIR_CURLOPT_HTTP_VERSION = 84, CLAIR_CURLOPT_NOSIGNAL = 99,
    CLAIR_CURLOPT_ACCEPT_ENCODING = 10102, CLAIR_CURLOPT_HTTPAUTH = 107, CLAIR_CURLOPT_TIMEOUT_MS = 155,
    CLAIR_CURLOPT_HEADERFUNCTION = 20079, CLAIR_CURLOPT_POSTFIELDSIZE_LARGE = 30120,
    CLAIR_CURLINFO_EFFECTIVE_URL = 0x100000 + 1, CLAIR_CURLINFO_RESPONSE_CODE = 0x200000 + 2
};

/* loads libcurl (once): NULL, or why it is not there */
static const char *clair_curl_load(void) {
    if (clair_curl.lib) return NULL;
    const char *forced = getenv("CLAIR_CURL");
    if (forced && strcmp(forced, "none") == 0) return "libcurl not found";      /* the tests: as if it were not there */
    const char *prefix = getenv("PREFIX");
    static char p1[600], p2[600];
    const char *names[8] = { forced, NULL, NULL, "libcurl.so", "libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.4.dylib",
                             "libcurl.dylib" };
    if (prefix) {
        snprintf(p1, sizeof(p1), "%s/lib/libcurl.so", prefix);
        snprintf(p2, sizeof(p2), "%s/lib/libcurl.so.4", prefix);
        names[1] = p1;
        names[2] = p2;
    }
    void *lib = NULL;
    for (int i = 0; i < 8 && !lib; i++) if (names[i] && names[i][0]) lib = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
    if (!lib) return "libcurl not found";
#define CLAIR_CURL_SYM(field, name) \
    do { *(void **)&clair_curl.field = dlsym(lib, name); if (!clair_curl.field) { dlclose(lib); return "libcurl has no " name; } } while (0)
    CLAIR_CURL_SYM(global_init, "curl_global_init");
    CLAIR_CURL_SYM(easy_init, "curl_easy_init");
    CLAIR_CURL_SYM(easy_setopt, "curl_easy_setopt");
    CLAIR_CURL_SYM(easy_perform, "curl_easy_perform");
    CLAIR_CURL_SYM(easy_getinfo, "curl_easy_getinfo");
    CLAIR_CURL_SYM(easy_cleanup, "curl_easy_cleanup");
    CLAIR_CURL_SYM(easy_strerror, "curl_easy_strerror");
    CLAIR_CURL_SYM(slist_append, "curl_slist_append");
    CLAIR_CURL_SYM(slist_free_all, "curl_slist_free_all");
#undef CLAIR_CURL_SYM
    if (clair_curl.global_init(3L) != 0) { dlclose(lib); return "libcurl cannot start"; }    /* CURL_GLOBAL_ALL */
    clair_curl.lib = lib;
    return NULL;
}

static int64_t clair_rq_line(void) { return 0; }        /* written by the compiler as the line of the call */

static ClairJson clair_rq_none(void) { return clair_js_null(); }

static ClairJson clair_rq_json(const char *text, int64_t line) { return clair_json_loads(text, line); }

static const char *clair_rq_reason_of(long code) {
    switch (code) {
        case 100: return "Continue"; case 101: return "Switching Protocols"; case 200: return "OK";
        case 201: return "Created"; case 202: return "Accepted"; case 204: return "No Content";
        case 206: return "Partial Content"; case 301: return "Moved Permanently"; case 302: return "Found";
        case 303: return "See Other"; case 304: return "Not Modified"; case 307: return "Temporary Redirect";
        case 308: return "Permanent Redirect"; case 400: return "Bad Request"; case 401: return "Unauthorized";
        case 403: return "Forbidden"; case 404: return "Not Found"; case 405: return "Method Not Allowed";
        case 406: return "Not Acceptable"; case 408: return "Request Timeout"; case 409: return "Conflict";
        case 410: return "Gone"; case 413: return "Payload Too Large"; case 415: return "Unsupported Media Type";
        case 418: return "I'm a Teapot"; case 422: return "Unprocessable Entity"; case 429: return "Too Many Requests";
        case 500: return "Internal Server Error"; case 501: return "Not Implemented"; case 502: return "Bad Gateway";
        case 503: return "Service Unavailable"; case 504: return "Gateway Timeout";
        default: return "";
    }
}

/* r.raise_for_status(): Python's HTTPError, which stops the program */
static int64_t clair_rq_check(int64_t code, const char *reason, const char *url, int64_t line) {
    if (code >= 400 && code < 600)
        clair_js_fail(line, "requests HTTPError: %lld %s Error: %s for url: %s", (long long)code,
                      code < 500 ? "Client" : "Server", reason, url);
    return 0;
}

/* a value of params or of a form, as Python's str() writes it */
static void clair_rq_quote(ClairJsBuf *b, const char *s) {
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *u = (const unsigned char *)s; *u; u++) {
        unsigned char c = *u;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
            c == '-' || c == '~') clair_js_addc(b, (char)c);
        else if (c == ' ') clair_js_addc(b, '+');
        else {
            char e[3] = { '%', hex[c >> 4], hex[c & 15] };
            clair_js_add(b, e, 3);
        }
    }
}

/* {"q": "clair web", "n": 2, "t": [1, 2]} -> q=clair+web&n=2&t=1&t=2, as Python's urlencode in requests */
static void clair_rq_form(ClairJsBuf *b, ClairJson d, int64_t line, const char *what) {
    if (d->kind != CLAIR_JS_DICT) clair_js_fail(line, "requests: %s must be a dict, got %s", what, clair_js_type(d));
    for (size_t k = 0; k < d->len; k++) {
        ClairJson v = d->items[k];
        size_t n = v->kind == CLAIR_JS_LIST ? v->len : 1;
        for (size_t j = 0; j < n; j++) {
            ClairJson x = v->kind == CLAIR_JS_LIST ? v->items[j] : v;
            if (x->kind == CLAIR_JS_NULL) continue;                 /* None: left out, as in Python */
            if (b->len && b->p[b->len - 1] != '?' && b->p[b->len - 1] != '&' ) clair_js_addc(b, '&');
            clair_rq_quote(b, d->keys[k]);
            clair_js_addc(b, '=');
            clair_rq_quote(b, clair_js_str(x));
        }
    }
}

typedef struct { ClairJsBuf body; ClairJson headers; char reason[128]; } ClairRqAnswer;

static size_t clair_rq_body(char *data, size_t size, size_t count, void *user) {
    ClairRqAnswer *a = user;
    clair_js_add(&a->body, data, size * count);
    return size * count;
}

/* each line of the headers: a new status line (after a redirection) starts them again */
static size_t clair_rq_header(char *data, size_t size, size_t count, void *user) {
    ClairRqAnswer *a = user;
    size_t n = size * count, end = n;
    while (end > 0 && (data[end - 1] == '\r' || data[end - 1] == '\n')) end--;
    if (end >= 5 && memcmp(data, "HTTP/", 5) == 0) {
        a->headers = clair_js_new_dict(0);
        a->headers->nocase = 1;                 /* r.headers["content-type"] finds Content-Type, as in Python */
        a->reason[0] = '\0';
        size_t i = 0, spaces = 0;
        while (i < end && spaces < 2) { if (data[i] == ' ') spaces++; i++; }
        if (spaces == 2 && end > i) {
            size_t len = end - i < sizeof(a->reason) - 1 ? end - i : sizeof(a->reason) - 1;
            memcpy(a->reason, data + i, len);
            a->reason[len] = '\0';
        }
        return n;
    }
    const char *colon = memchr(data, ':', end);
    if (!colon || !a->headers) return n;
    size_t klen = (size_t)(colon - data), vstart = klen + 1;
    while (vstart < end && (data[vstart] == ' ' || data[vstart] == '\t')) vstart++;
    ClairJson key = clair_js_of_bytes(data, klen), value = clair_js_of_bytes(data + vstart, end - vstart);
    int64_t at = clair_js_find(a->headers, key->s);
    if (at >= 0) {                                   /* the same header twice: a, b (as Python) */
        ClairJson old = a->headers->items[at];
        ClairJsBuf joined = { NULL, 0, 0 };
        clair_js_add(&joined, old->s, old->slen);
        clair_js_adds(&joined, ", ");
        clair_js_add(&joined, value->s, value->slen);
        const char *s = clair_js_done(&joined);
        value = clair_js_of_str(s);
    }
    clair_js_put(a->headers, key->s, value);
    return n;
}

static ClairJson clair_rq_send(const char *method, const char *url, ClairJson params, ClairJson data, ClairJson body_json,
                               ClairJson headers, double timeout, ClairJson auth, bool redirects, int64_t line) {
    if (!strstr(url, "://"))
        clair_js_fail(line, "requests MissingSchema: Invalid URL '%s': No scheme supplied. Perhaps you meant https://%s?", url, url);
    const char *why = clair_curl_load();
    if (why)
        clair_js_fail(line, "requests needs libcurl (%s): on Termux, pkg install libcurl; elsewhere, install libcurl", why);
    ClairJsBuf full = { NULL, 0, 0 };
    clair_js_adds(&full, url);
    if (params->kind != CLAIR_JS_NULL && !(params->kind == CLAIR_JS_DICT && params->len == 0)) {
        clair_js_addc(&full, strchr(url, '?') ? '&' : '?');
        clair_rq_form(&full, params, line, "params");
        if (full.p[full.len - 1] == '?' || full.p[full.len - 1] == '&') full.p[--full.len] = '\0';
    }
    ClairJsBuf body = { NULL, 0, 0 };
    const char *content_type = NULL;
    int has_body = 0;
    if (data->kind == CLAIR_JS_STR) { clair_js_add(&body, data->s, data->slen); has_body = 1; }
    else if (data->kind == CLAIR_JS_DICT || data->kind == CLAIR_JS_LIST) {
        if (data->len) {
            clair_rq_form(&body, data, line, "data");
            content_type = "Content-Type: application/x-www-form-urlencoded";
            has_body = 1;
        }
    } else if (data->kind != CLAIR_JS_NULL) clair_js_fail(line, "requests: data must be a text or a dict, got %s", clair_js_type(data));
    if (!has_body && body_json->kind != CLAIR_JS_NULL) {
        clair_js_adds(&body, clair_json_dumps(body_json, -1, true, false));
        content_type = "Content-Type: application/json";
        has_body = 1;
    }
    ClairCurl *c = clair_curl.easy_init();
    if (!c) clair_js_fail(line, "requests: libcurl cannot start a request");
    char error[256] = "";
    ClairRqAnswer answer = { { NULL, 0, 0 }, NULL, "" };
    clair_curl.easy_setopt(c, CLAIR_CURLOPT_URL, full.p);
    clair_curl.easy_setopt(c, CLAIR_CURLOPT_ERRORBUFFER, error);
    clair_curl.easy_setopt(c, CLAIR_CURLOPT_NOSIGNAL, 1L);
    clair_curl.easy_setopt(c, CLAIR_CURLOPT_HTTP_VERSION, 2L);                       /* HTTP/1.1, as Python's requests */
    clair_curl.easy_setopt(c, CLAIR_CURLOPT_USERAGENT, "clair-requests/0.77");
    clair_curl.easy_setopt(c, CLAIR_CURLOPT_ACCEPT_ENCODING, "");                    /* gzip, deflate... read for us */
    clair_curl.easy_setopt(c, CLAIR_CURLOPT_FOLLOWLOCATION, redirects ? 1L : 0L);
    clair_curl.easy_setopt(c, CLAIR_CURLOPT_MAXREDIRS, 30L);
    clair_curl.easy_setopt(c, CLAIR_CURLOPT_WRITEFUNCTION, clair_rq_body);
    clair_curl.easy_setopt(c, CLAIR_CURLOPT_WRITEDATA, &answer);
    clair_curl.easy_setopt(c, CLAIR_CURLOPT_HEADERFUNCTION, clair_rq_header);
    clair_curl.easy_setopt(c, CLAIR_CURLOPT_HEADERDATA, &answer);
    if (timeout > 0) clair_curl.easy_setopt(c, CLAIR_CURLOPT_TIMEOUT_MS, (long)(timeout * 1000.0 + 0.5));
    if (strcmp(method, "HEAD") == 0) clair_curl.easy_setopt(c, CLAIR_CURLOPT_NOBODY, 1L);
    else if (strcmp(method, "GET") != 0 || has_body) clair_curl.easy_setopt(c, CLAIR_CURLOPT_CUSTOMREQUEST, method);
    if (has_body) {
        clair_curl.easy_setopt(c, CLAIR_CURLOPT_POSTFIELDS, body.p ? body.p : "");
        clair_curl.easy_setopt(c, CLAIR_CURLOPT_POSTFIELDSIZE_LARGE, (int64_t)body.len);
    }
    struct clair_curl_slist *list = NULL;
    int typed = 0;
    if (headers->kind == CLAIR_JS_DICT) {
        for (size_t k = 0; k < headers->len; k++) {
            ClairJsBuf h = { NULL, 0, 0 };
            clair_js_adds(&h, headers->keys[k]);
            clair_js_adds(&h, ": ");
            clair_js_adds(&h, clair_js_str(headers->items[k]));
            list = clair_curl.slist_append(list, h.p);
            typed |= clair_js_same_key(headers->keys[k], "Content-Type", 1);
            free(h.p);
        }
    } else if (headers->kind != CLAIR_JS_NULL) clair_js_fail(line, "requests: headers must be a dict, got %s", clair_js_type(headers));
    if (content_type && !typed) list = clair_curl.slist_append(list, content_type);
    if (list) clair_curl.easy_setopt(c, CLAIR_CURLOPT_HTTPHEADER, list);
    ClairJsBuf userpwd = { NULL, 0, 0 };
    if (auth->kind == CLAIR_JS_LIST && auth->len == 2) {
        clair_js_adds(&userpwd, clair_js_str(auth->items[0]));
        clair_js_addc(&userpwd, ':');
        clair_js_adds(&userpwd, clair_js_str(auth->items[1]));
        clair_curl.easy_setopt(c, CLAIR_CURLOPT_HTTPAUTH, 1L);                           /* Basic */
        clair_curl.easy_setopt(c, CLAIR_CURLOPT_USERPWD, userpwd.p);
    } else if (!(auth->kind == CLAIR_JS_LIST && auth->len == 0) && auth->kind != CLAIR_JS_NULL)
        clair_js_fail(line, "requests: auth is (user, password)");
    fflush(stdout);
    int rc = clair_curl.easy_perform(c);
    long code = 0;
    char *effective = NULL;
    clair_curl.easy_getinfo(c, CLAIR_CURLINFO_RESPONSE_CODE, &code);
    clair_curl.easy_getinfo(c, CLAIR_CURLINFO_EFFECTIVE_URL, &effective);
    ClairJson final_url = clair_js_of_str(effective ? clair_js_of_bytes(effective, strlen(effective))->s : full.p);
    if (rc != 0) {
        const char *kind = rc == 28 ? "Timeout" : rc == 1 || rc == 3 ? "InvalidURL" : rc == 47 ? "TooManyRedirects"
                         : rc == 60 || rc == 35 || rc == 58 || rc == 77 ? "SSLError" : "ConnectionError";
        clair_js_fail(line, "requests %s: %s for url: %s", kind, error[0] ? error : clair_curl.easy_strerror(rc), final_url->s);
    }
    if (list) clair_curl.slist_free_all(list);
    clair_curl.easy_cleanup(c);
    free(full.p);
    free(body.p);
    free(userpwd.p);
    ClairJson r = clair_js_new_dict(6);
    clair_js_put(r, "status", clair_js_of_int(code));
    clair_js_put(r, "reason", clair_js_of_str(answer.reason[0] ? clair_js_of_bytes(answer.reason, strlen(answer.reason))->s
                                                                 : clair_rq_reason_of(code)));
    clair_js_put(r, "text", answer.body.p ? clair_js_of_str(clair_js_done(&answer.body)) : clair_js_of_str(""));
    clair_js_put(r, "url", final_url);
    if (!answer.headers) { answer.headers = clair_js_new_dict(0); answer.headers->nocase = 1; }
    clair_js_put(r, "headers", answer.headers);
    clair_js_put(r, "ok", clair_js_of_bool(code < 400));
    return r;
}
