// V0.77: the module requests (import requests), as in Python, built into the compiler.
// It talks to the web through libcurl, loaded when the program runs (on Termux, the one pkg uses).
// The work is done in C (clair_requests_rt.c) through the __rq_... functions, which only this file can call.

// what the server answered
Class HttpResponse {
    status_code: int
    reason: string
    text: string
    url: string
    headers: json
    ok: bool

    // the text of the answer, read as json: r.json()
    def json(__line: int = __rq_line()) -> json {
        return __rq_json(self.text, __line)
    }

    // stops the program when the answer is an error (4xx or 5xx), as Python's raise_for_status()
    def raise_for_status(__line: int = __rq_line()) {
        __rq_check(self.status_code, self.reason, self.url, __line)
    }
}

// a request of any method: requests.request("PUT", url, json={"a": 1})
//   params: added to the url (?a=1&b=2)   data: a text, or a dict sent as a form
//   json: sent as json                     headers: a dict of texts
//   timeout: in seconds (0: no limit)      auth: ("user", "password")
def request(method: string, url: string, params: json = {}, data: json = __rq_none(), json: json = __rq_none(),
            headers: json = {}, timeout: float = 0.0, auth: json = [], allow_redirects: bool = true,
            __line: int = __rq_line()) -> HttpResponse {
    let r = __rq_send(method, url, params, data, json, headers, timeout, auth, allow_redirects, __line)
    return HttpResponse(int(r["status"]), str(r["reason"]), str(r["text"]), str(r["url"]), r["headers"], bool(r["ok"]))
}

def get(url: string, params: json = {}, data: json = __rq_none(), json: json = __rq_none(), headers: json = {},
        timeout: float = 0.0, auth: json = [], allow_redirects: bool = true, __line: int = __rq_line()) -> HttpResponse {
    return request("GET", url, params, data, json, headers, timeout, auth, allow_redirects, __line)
}

def post(url: string, params: json = {}, data: json = __rq_none(), json: json = __rq_none(), headers: json = {},
         timeout: float = 0.0, auth: json = [], allow_redirects: bool = true, __line: int = __rq_line()) -> HttpResponse {
    return request("POST", url, params, data, json, headers, timeout, auth, allow_redirects, __line)
}

def put(url: string, params: json = {}, data: json = __rq_none(), json: json = __rq_none(), headers: json = {},
        timeout: float = 0.0, auth: json = [], allow_redirects: bool = true, __line: int = __rq_line()) -> HttpResponse {
    return request("PUT", url, params, data, json, headers, timeout, auth, allow_redirects, __line)
}

def patch(url: string, params: json = {}, data: json = __rq_none(), json: json = __rq_none(), headers: json = {},
          timeout: float = 0.0, auth: json = [], allow_redirects: bool = true, __line: int = __rq_line()) -> HttpResponse {
    return request("PATCH", url, params, data, json, headers, timeout, auth, allow_redirects, __line)
}

def delete(url: string, params: json = {}, data: json = __rq_none(), json: json = __rq_none(), headers: json = {},
           timeout: float = 0.0, auth: json = [], allow_redirects: bool = true, __line: int = __rq_line()) -> HttpResponse {
    return request("DELETE", url, params, data, json, headers, timeout, auth, allow_redirects, __line)
}

// head does not follow redirections, as in Python
def head(url: string, params: json = {}, headers: json = {}, timeout: float = 0.0, auth: json = [],
         allow_redirects: bool = false, __line: int = __rq_line()) -> HttpResponse {
    return request("HEAD", url, params, __rq_none(), __rq_none(), headers, timeout, auth, allow_redirects, __line)
}
