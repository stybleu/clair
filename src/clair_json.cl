// V0.77: the module json (import json), as in Python, built into the compiler.
// A json value (the type json) is read like a value of Python: d["key"], xs[0], for, in, len(), d.get().
// The work is done in C (clair_json_rt.c) through the __json_... functions, which only this file can call.

// the value written in the text s: json.loads('{"a": [1, 2]}')
def loads(s: string, __line: int = __json_line()) -> json {
    return __json_loads(s, __line)
}

// the text of a value, as Python writes it: json.dumps(d), json.dumps(d, indent=2, sort_keys=true)
// (indent -1 is Python's None: all on one line)
def dumps(obj: json, indent: int = -1, ensure_ascii: bool = true, sort_keys: bool = false) -> string {
    return __json_dumps(obj, indent, ensure_ascii, sort_keys)
}
