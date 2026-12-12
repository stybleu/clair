#!/usr/bin/env python3
"""
py2clair (Clair V0.84) : traduit un programme Python en Clair.

    python3 py2clair.py jeu.py               ecrit jeu.cl, a cote
    python3 py2clair.py jeu.py -o autre.cl
    clair jeu.py                             la meme chose, puis compile jeu.cl (comme clair jeu.cl)

Le programme Clair fait la meme chose que le programme Python (la meme sortie), en plus rapide : Clair est
compile en C.  Ce que py2clair ne sait pas traduire, il le dit avec sa ligne (un yield, une valeur None, une
variable qui change de type...) au lieu d'ecrire un programme qui ferait autre chose.

How it works (the comments of the code are in English, as in the compiler):
  1. the module is read with ast;
  2. the types are found by running over the whole program until nothing changes: a variable takes the types
     of all that is put in it (an int and a float give a float), a parameter those of all its calls, an empty
     list the type of what is appended to it, a field those of all its self.x = ...;
  3. the Clair is written from the same tree, with the types: let at the first assignment (or before the block
     when the first one is inside an if), int() and float() where Python mixes them, Python's // and % (floor),
     print(a, b) as one text, the module variables read by functions as functions (constants) or as the fields
     of one object g (the others), given to the functions that need them.
"""
import ast
import os
import sys
import unicodedata

VERSION = "0.84"

# ----------------------------------------------------------------------------------------------- errors


class Untranslatable(Exception):
    """what py2clair cannot translate, with the line of the Python"""

    def __init__(self, node, message):
        self.line = getattr(node, 'lineno', 0) if not isinstance(node, int) else node
        Exception.__init__(self, message)


def fail(node, message):
    raise Untranslatable(node, message)


# ------------------------------------------------------------------------------------------------ types
#
# A type is a str ('int', 'float', 'bool', 'str', 'none', '?' for not known yet) or a tuple:
#   ('list', e), ('dict', k, v), ('set', e), ('tuple', (t1, t2...)), ('class', name), ('range',),
#   ('func', name) a function given as a value, ('lambda',)

UNK, INT, FLOAT, BOOL, STR, NONE = '?', 'int', 'float', 'bool', 'str', 'none'


def kind(t):
    return t if isinstance(t, str) else t[0]


def is_num(t):
    return t in (INT, FLOAT, BOOL)


def tname(t):
    """a type as the messages show it, as Python writes it"""
    if isinstance(t, str):
        return {'?': 'inconnu', 'none': 'None'}.get(t, t)
    k = t[0]
    if k == 'list':
        return 'list[%s]' % tname(t[1])
    if k == 'set':
        return 'set[%s]' % tname(t[1])
    if k == 'dict':
        return 'dict[%s, %s]' % (tname(t[1]), tname(t[2]))
    if k == 'tuple':
        return 'tuple[%s]' % ', '.join(tname(x) for x in t[1])
    if k == 'class':
        return t[1]
    return k


class TypeClash(Exception):
    pass


def join(a, b):
    """the type that holds both (int and float: float); TypeClash when there is none"""
    if a == UNK:
        return b
    if b == UNK or a == b:
        return a
    if {a, b} == {INT, FLOAT}:
        return FLOAT
    ka, kb = kind(a), kind(b)
    if ka != kb:
        raise TypeClash(a, b)
    if ka in ('list', 'set'):
        return (ka, join(a[1], b[1]))
    if ka == 'dict':
        return ('dict', join(a[1], b[1]), join(a[2], b[2]))
    if ka == 'tuple' and len(a[1]) == len(b[1]):
        return ('tuple', tuple(join(x, y) for x, y in zip(a[1], b[1])))
    raise TypeClash(a, b)


def known(t):
    """no '?' left inside"""
    if t == UNK:
        return False
    if isinstance(t, str):
        return True
    if t[0] in ('list', 'set'):
        return known(t[1])
    if t[0] == 'dict':
        return known(t[1]) and known(t[2])
    if t[0] == 'tuple':
        return all(known(x) for x in t[1])
    return True


def settle(t):
    """what stays unknown at the end (a list never filled): int, as good as any for an empty list"""
    if t == UNK:
        return INT
    if isinstance(t, str):
        return t
    if t[0] in ('list', 'set'):
        return (t[0], settle(t[1]))
    if t[0] == 'dict':
        return ('dict', settle(t[1]), settle(t[2]))
    if t[0] == 'tuple':
        return ('tuple', tuple(settle(x) for x in t[1]))
    return t


def elem(t):
    """what a for over a value of type t gives"""
    k = kind(t)
    if k in ('list', 'set'):
        return t[1]
    if k == 'dict':
        return t[1]
    if t == STR:
        return STR
    if k == 'range':
        return INT
    if k == 'tuple':
        r = UNK
        for x in t[1]:
            try:
                r = join(r, x)
            except TypeClash:
                return UNK
        return r
    return UNK


# ---------------------------------------------------------------------------------------------- names

# words of Clair (and its builtins) that a Python name may not be: the name gets a _ at the end
CLAIR_WORDS = set('''
let def Class return if else elif while for in and or not true false None import from as try except finally
raise lambda pass break continue del print len str int float bool range list dict tuple set matrix ptr absolue
measure string main self json math os web gui plot pdf requests nbody input write read_lines read_text
read_bytes write_file load_csv save_csv sqrt exp log log10 log2 sin cos tan asin acos atan sinh cosh tanh floor
ceil pow atan2 hypot abs min max sum sorted map filter zip enumerate seed random randint uniform gauss shuffle
choice format repr ord chr encode decode is test assert rows cols address alloc copy fill free bytes u8 u16 u32
u64 i8 i16 i32 i64 int128 int256 int512 int1024 uint128 uint256 uint512 uint1024 float32 phys astro void inf
nan g bigint bigfloat certfloat
'''.split())


def ascii_name(name):
    """été -> ete : Clair names are in ASCII"""
    if name.isascii():
        return name
    s = unicodedata.normalize('NFKD', name).encode('ascii', 'ignore').decode()
    s = ''.join(c if c.isalnum() or c == '_' else '_' for c in s)
    if not s or s[0].isdigit():
        s = 'n_' + s
    return s


# ------------------------------------------------------------------------------------------- program


class Fn:
    """a function, a method, or the module itself (kind 'main')"""

    def __init__(self, pyname, node, kind, cls=None):
        self.pyname = pyname
        self.node = node
        self.kind = kind                    # 'func', 'method', 'static', 'init', 'main'
        self.cls = cls
        self.params = []                    # Python names, without self
        self.selfname = None
        self.defaults = {}                  # name -> ast of the default value
        self.vars = {}                      # local name -> type (the parameters too)
        self.locals = set()                 # the names Python makes local (assigned, not global)
        self.globals = set()                # global x
        self.ret = UNK
        self.returns_value = False
        self.called = kind in ('main', 'method', 'init')
        self.omitted = set()                # the parameters some call leaves to their default value
        self.uses_g = False                 # reads or writes a module variable kept in g (or calls one that does)
        self.name = None                    # its Clair name


class ClassInfo:
    def __init__(self, name, node):
        self.name = name
        self.node = node
        self.fields = {}                    # name -> type, in the order of their first self.x = ...
        self.methods = {}                   # Python name -> Fn
        self.init = None
        self.statics = {}
        self.exception = False
        self.dataclass = False
        self.cname = None
        self.direct = False                 # Point(x, y) of Clair is the constructor (its __init__ only copies)
        self.consts = {}                    # VALEURS = "23456789" in the class: a constant (Carte.VALEURS, self.VALEURS)
        self.used = False


PY_BUILTINS = set('''
print len int float str bool abs min max sum sorted reversed list dict set tuple range enumerate zip map filter
any all round divmod pow chr ord hex bin oct input isinstance open iter next super repr format id hash type
Exception ValueError IndexError KeyError ZeroDivisionError TypeError RuntimeError AssertionError
ArithmeticError LookupError OverflowError FileNotFoundError OSError EOFError NotImplementedError StopIteration
PermissionError RecursionError
'''.split())

EXCEPTIONS = set('''Exception ValueError IndexError KeyError ZeroDivisionError TypeError RuntimeError
AssertionError ArithmeticError LookupError OverflowError FileNotFoundError OSError EOFError NotImplementedError
PermissionError RecursionError'''.split())

MATH_FLOAT = set('''sqrt exp log log10 log2 sin cos tan asin acos atan sinh cosh tanh atan2 hypot fabs
copysign radians degrees fsum dist'''.split())
MATH_INT = set('floor ceil trunc gcd lcm isqrt factorial comb perm prod'.split())
MATH_CONST = {'pi': 'math.pi', 'e': 'math.e', 'tau': '(2.0 * math.pi)', 'inf': 'math.inf', 'nan': 'math.nan'}


class Env:
    """where a name is read: a function, and the variables of the comprehensions and lambdas around"""

    def __init__(self, fn, cvars=None, cvars_names=None, nonneg=None, class_consts=None):
        self.fn = fn
        self.class_consts = class_consts            # the class whose constants are read (X = 2 * Y in a class)
        self.cvars = cvars or {}
        self.cvars_names = cvars_names or {}        # their names in Clair (renamed when the function has one)
        self.nonneg = nonneg or set()               # names surely >= 0 (i of range(n))

    def with_vars(self, names):
        d = dict(self.cvars)
        d.update(names)
        return Env(self.fn, d, dict(self.cvars_names), set(self.nonneg))


def names_assigned(stmts):
    """the names a function body makes local: assigned, loop variables, except ... as e, with ... as f"""
    out = set()
    glob = set()

    def target(t):
        if isinstance(t, ast.Name):
            out.add(t.id)
        elif isinstance(t, (ast.Tuple, ast.List)):
            for x in t.elts:
                target(x)
        elif isinstance(t, ast.Starred):
            target(t.value)

    def visit(node):
        if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef, ast.Lambda)):
            if isinstance(node, (ast.FunctionDef, ast.ClassDef)):
                out.add(node.name)
            return
        if isinstance(node, (ast.ListComp, ast.SetComp, ast.DictComp, ast.GeneratorExp)):
            return
        if isinstance(node, ast.Global):
            glob.update(node.names)
        elif isinstance(node, ast.Nonlocal):
            fail(node, "nonlocal n'est pas traduit")
        elif isinstance(node, ast.Assign):
            for t in node.targets:
                target(t)
        elif isinstance(node, (ast.AugAssign, ast.AnnAssign)):
            target(node.target)
        elif isinstance(node, ast.For):
            target(node.target)
        elif isinstance(node, ast.ExceptHandler) and node.name:
            out.add(node.name)
        elif isinstance(node, ast.withitem) and node.optional_vars is not None:
            target(node.optional_vars)
        elif isinstance(node, ast.NamedExpr):
            fail(node, "l'opérateur := n'est pas traduit")
        for child in ast.iter_child_nodes(node):
            visit(child)

    for s in stmts:
        visit(s)
    return out - glob, glob


class Program:
    def __init__(self, tree, path):
        self.tree = tree
        self.path = path
        self.funcs = {}                     # Python name -> Fn (top level)
        self.classes = {}                   # Python name -> ClassInfo
        self.imports = {}                   # local name -> ('module', 'math') or ('from', 'math', 'sqrt')
        self.main = Fn('<module>', tree, 'main')
        self.changed = False
        self.names = {}                     # Python name -> Clair name (functions, classes, variables)
        self.taken = set()
        self.defaultdicts = {}              # (fn id, var name) -> the default (ast) of a defaultdict / Counter
        self.uses_math = False
        self.uses_os = False

    # --- names

    def cname(self, name):
        if name in self.names:
            return self.names[name]
        base = ascii_name(name)
        if base in CLAIR_WORDS or base.startswith('py_') or base.startswith('clair'):
            base = base + '_'
        c = base
        k = 2
        while c in self.taken:
            c = '%s%d' % (base, k)
            k += 1
        self.taken.add(c)
        self.names[name] = c
        return c


# ============================================================================================ reading


def read_program(source, path):
    try:
        tree = ast.parse(source, path)
    except SyntaxError as e:
        raise Untranslatable(e.lineno or 0, "le programme Python a une erreur de syntaxe : %s" % e.msg)
    p = Program(tree, path)
    for x in ast.walk(tree):
        if isinstance(x, (ast.Yield, ast.YieldFrom)):
            fail(x, "yield (les générateurs) n'est pas traduit : rends une liste")
        if isinstance(x, (ast.Await, ast.AsyncFor, ast.AsyncWith, ast.AsyncFunctionDef)):
            fail(x, "async et await ne sont pas traduits")
        if isinstance(x, ast.Match):
            fail(x, "match / case n'est pas traduit : écris if / elif")
        if isinstance(x, ast.Starred) and not isinstance(getattr(x, 'ctx', None), ast.Store):
            pass
        if isinstance(x, ast.Lambda) and (x.args.vararg or x.args.kwarg):
            fail(x, "lambda *args n'est pas traduit")
    body = []
    for s in tree.body:
        if isinstance(s, (ast.Import, ast.ImportFrom)):
            read_import(p, s)
        elif isinstance(s, ast.FunctionDef):
            if s.decorator_list:
                fail(s, "les décorateurs (@...) ne sont pas traduits")
            fn = Fn(s.name, s, 'func')
            read_params(fn, s)
            p.funcs[s.name] = fn
        elif isinstance(s, ast.ClassDef):
            read_class(p, s)
        elif isinstance(s, ast.AsyncFunctionDef):
            fail(s, "async n'est pas traduit")
        else:
            body.append(s)
    p.main_body = body
    loc, glob = names_assigned(body)
    p.main.locals = loc
    # a name used for two variables that never meet: two names (not the module variables the functions read)
    read_by_fns = set()
    for fn in all_fns(p):
        if fn.kind != 'main':
            floc, fglob = names_assigned(fn.node.body)
            floc |= set(fn.params) | {fn.selfname}
            for st in fn.node.body:
                read_by_fns |= free_names(st, floc)
            for d in fn.defaults.values():
                read_by_fns |= free_names(d, set())
            read_by_fns |= fglob
    handlers = {h.name for x in body for h in ast.walk(x) if isinstance(h, ast.ExceptHandler) and h.name}
    apply_renames(body, split_variables(body, [], loc - read_by_fns - handlers))
    p.main.locals, glob = names_assigned(body)
    for fn in all_fns(p):
        if fn.kind != 'main':
            floc, fglob = names_assigned(fn.node.body)
            handlers = {h.name for h in ast.walk(fn.node) if isinstance(h, ast.ExceptHandler) and h.name}
            names = (floc | set(fn.params)) - fglob - handlers - {fn.selfname}
            apply_renames(fn.node.body, split_variables(fn.node.body, fn.params, names))
    for fn in all_fns(p):
        if fn.kind == 'main':
            continue
        loc, glob = names_assigned(fn.node.body)
        fn.locals = (loc | set(fn.params)) - glob
        if fn.selfname:
            fn.locals.discard(fn.selfname)
        fn.globals = glob
        for g in glob:
            p.main.locals.add(g)
        for name in fn.params:
            fn.vars[name] = UNK
        fn.returns_value = any(isinstance(x, ast.Return) and x.value is not None for x in walk_own(fn.node.body))
        nested = [x for x in ast.walk(fn.node) if x is not fn.node and isinstance(x, (ast.FunctionDef, ast.ClassDef))]
        if nested:
            fail(nested[0], "une fonction ou une classe définie dans une fonction n'est pas traduite : "
                            "mets-la au niveau du fichier")
    for name in p.funcs:
        p.cname(name)
    for name, c in p.classes.items():
        c.cname = p.cname(name)
    return p


# ------------------------------------------------------------------- one Python name, several variables
#
# x = "abc" ... x = len(x) ... : Python lets a name hold a text, then a number.  Clair does not; but most of
# the time these are two variables that never meet: what the first assignment put in x is never read after
# the second one.  The places where x is written and read are cut into "webs" (the writes that reach each
# read, as a compiler finds them); when a name has several webs, each web after the first gets its own name
# (x_2, x_3...).  A web that a function's parameter starts keeps the name.


class Flow:
    def __init__(self, names, rename_ok):
        self.names = names                  # the local names studied
        self.uses = {}                      # id(Name node) -> set of the defs that reach it
        self.defs = {}                      # id(def) -> (name, node or None)
        self.nodes = {}                     # id -> the Name node
        self.loops = []                     # [(breaks, continues)] of the loops around

    def merge(self, a, b):
        if a is None:
            return None if b is None else dict(b)
        if b is None:
            return dict(a)
        out = dict(a)
        for k, v in b.items():
            out[k] = out.get(k, frozenset()) | v
        return out

    def define(self, state, node, name):
        self.defs[id(node)] = (name, node)
        self.nodes[id(node)] = node
        state[name] = frozenset([id(node)])

    def read(self, state, e):
        """the reads of the names of e (not those of its comprehensions and lambdas)"""
        if state is None or e is None:
            return
        bound = set()
        for x in ast.walk(e):
            if isinstance(x, (ast.ListComp, ast.SetComp, ast.DictComp, ast.GeneratorExp)):
                for g in x.generators:
                    bound |= names_of_target(g.target)
            elif isinstance(x, ast.Lambda):
                bound |= {a.arg for a in x.args.args}
        for x in ast.walk(e):
            if isinstance(x, ast.Name) and isinstance(x.ctx, ast.Load) and x.id in self.names and x.id not in bound:
                self.uses.setdefault(id(x), set()).update(state.get(x.id, ()))
                self.nodes[id(x)] = x

    def target(self, state, t):
        if state is None:
            return
        if isinstance(t, ast.Name):
            if t.id in self.names:
                self.define(state, t, t.id)
        elif isinstance(t, (ast.Tuple, ast.List)):
            for x in t.elts:
                self.target(state, x)
        elif isinstance(t, ast.Starred):
            self.target(state, t.value)
        else:
            self.read(state, t)             # xs[i] = ..., obj.f = ...: reads xs, i, obj

    def block(self, stmts, state):
        for s in stmts:
            state = self.stmt(s, state)
        return state

    def stmt(self, s, state):
        if state is None:
            return None
        if isinstance(s, ast.Assign):
            self.read(state, s.value)
            for t in s.targets:
                self.target(state, t)
        elif isinstance(s, ast.AnnAssign):
            self.read(state, s.value)
            if s.value is not None:
                self.target(state, s.target)
        elif isinstance(s, ast.AugAssign):
            self.read(state, s.value)
            t = s.target
            if isinstance(t, ast.Name) and t.id in self.names:
                self.uses.setdefault(id(t), set()).update(state.get(t.id, ()))
                self.define(state, t, t.id)
            else:
                self.read(state, t)
        elif isinstance(s, ast.If):
            self.read(state, s.test)
            a = self.block(s.body, dict(state))
            b = self.block(s.orelse, dict(state))
            return self.merge(a, b)
        elif isinstance(s, (ast.While, ast.For)):
            head = dict(state)
            if isinstance(s, ast.For):
                self.read(state, s.iter)
            exit_state = None
            for _ in range(4):
                self.loops.append(([], []))
                if isinstance(s, ast.While):
                    self.read(head, s.test)
                inside = dict(head)
                if isinstance(s, ast.For):
                    self.target(inside, s.target)
                end = self.block(s.body, inside)
                breaks, continues = self.loops.pop()
                new_head = self.merge(head, end)
                for c in continues:
                    new_head = self.merge(new_head, c)
                exit_state = head
                for b in breaks:
                    exit_state = self.merge(exit_state, b)
                if new_head == head:
                    break
                head = new_head
            normal = self.block(s.orelse, dict(head))
            out = normal
            for b in breaks:
                out = self.merge(out, b)
            return out
        elif isinstance(s, ast.Break):
            if self.loops:
                self.loops[-1][0].append(dict(state))
            return None
        elif isinstance(s, ast.Continue):
            if self.loops:
                self.loops[-1][1].append(dict(state))
            return None
        elif isinstance(s, (ast.Return, ast.Raise)):
            for c in ast.iter_child_nodes(s):
                if isinstance(c, ast.expr):
                    self.read(state, c)
            return None
        elif isinstance(s, ast.Try):
            seen = dict(state)
            st = dict(state)
            for x in s.body:
                st = self.stmt(x, st)
                seen = self.merge(seen, st)
            ends = [self.block(s.orelse, st) if st is not None else None]
            for h in s.handlers:
                ends.append(self.block(h.body, dict(seen)))
            out = None
            for e in ends:
                out = self.merge(out, e)
            if s.finalbody:
                fin = self.block(s.finalbody, self.merge(seen, out) or {})
                return fin if out is not None else None
            return out
        elif isinstance(s, ast.With):
            for item in s.items:
                self.read(state, item.context_expr)
                if item.optional_vars is not None:
                    self.target(state, item.optional_vars)
            return self.block(s.body, state)
        else:
            for c in ast.iter_child_nodes(s):
                if isinstance(c, ast.expr):
                    self.read(state, c)
        return state


def split_variables(body, params, names):
    """{Name node id: new name} for the names that hold several variables (and the new names)"""
    flow = Flow(set(names), True)
    state = {}
    for prm in params:
        key = ('param', prm)
        flow.defs[id(key)] = (prm, None)
        state[prm] = frozenset([id(key)])
        flow.nodes[id(key)] = key
    param_ids = {v for vs in state.values() for v in vs}
    flow.block(body, state)
    parent = {}

    def find(x):
        while parent.get(x, x) != x:
            parent[x] = parent.get(parent[x], parent[x])
            x = parent[x]
        return x

    def union(a, b):
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[ra] = rb

    for u, ds in flow.uses.items():
        for d in ds:
            union(u, d)
    webs = {}
    for k in list(flow.defs) + list(flow.uses):
        name = flow.defs[k][0] if k in flow.defs else flow.nodes[k].id
        webs.setdefault(name, {}).setdefault(find(k), set()).add(k)
    renames = {}
    taken = set(names)
    for name, groups in webs.items():
        if len(groups) < 2:
            continue
        def first_line(g):
            if g & param_ids:
                return -1
            return min(getattr(flow.nodes[k], 'lineno', 10 ** 9) * 10000 + getattr(flow.nodes[k], 'col_offset', 0)
                       for k in g if not isinstance(flow.nodes[k], tuple))
        ordered = sorted(groups.values(), key=first_line)
        for n, g in enumerate(ordered[1:], start=2):
            new = '%s_%d' % (name, n)
            while new in taken:
                n += 100
                new = '%s_%d' % (name, n)
            taken.add(new)
            for k in g:
                node = flow.nodes[k]
                if isinstance(node, ast.Name):
                    renames[id(node)] = new
    return renames


def apply_renames(body, renames):
    for s in body:
        for x in ast.walk(s):
            if isinstance(x, ast.Name) and id(x) in renames:
                x.id = renames[id(x)]


def free_names(node, own):
    """the names read in node that are not in own, nor bound by a lambda or a comprehension around them"""
    out = set()

    def visit(n, bound):
        if isinstance(n, ast.Name):
            if n.id not in bound and n.id not in own:
                out.add(n.id)
            return
        if isinstance(n, ast.Lambda):
            inner = bound | {a.arg for a in n.args.args}
            for d in n.args.defaults:
                visit(d, bound)
            visit(n.body, inner)
            return
        if isinstance(n, (ast.ListComp, ast.SetComp, ast.DictComp, ast.GeneratorExp)):
            inner = set(bound)
            for g in n.generators:
                visit(g.iter, inner)
                inner = inner | names_of_target(g.target)
                for c in g.ifs:
                    visit(c, inner)
            for part in ('elt', 'key', 'value'):
                if hasattr(n, part):
                    visit(getattr(n, part), inner)
            return
        for c in ast.iter_child_nodes(n):
            visit(c, bound)

    visit(node, set())
    return out


def walk_own(stmts):
    """the nodes of a body, without those of the lambdas inside"""
    stack = list(stmts)
    while stack:
        n = stack.pop()
        yield n
        for c in ast.iter_child_nodes(n):
            if not isinstance(c, (ast.Lambda, ast.FunctionDef, ast.ClassDef)):
                stack.append(c)


def read_import(p, s):
    known_mods = ('math', 'random', 'time', 'sys', 'collections', 'typing', 'dataclasses', 'heapq', '__future__')
    if isinstance(s, ast.Import):
        for a in s.names:
            if a.name not in known_mods:
                fail(s, "le module %s n'est pas traduit (seulement math, random, time, sys, collections, heapq)" % a.name)
            p.imports[a.asname or a.name] = ('module', a.name)
    else:
        if s.module not in known_mods:
            fail(s, "le module %s n'est pas traduit (seulement math, random, time, sys, collections, heapq)" % s.module)
        for a in s.names:
            if a.name == '*':
                fail(s, "from %s import * n'est pas traduit : écris les noms" % s.module)
            p.imports[a.asname or a.name] = ('from', s.module, a.name)


def read_params(fn, node):
    a = node.args
    if a.vararg or a.kwarg or a.kwonlyargs or getattr(a, 'posonlyargs', []):
        fail(node, "les paramètres *args, **kwargs et les paramètres seulement nommés ne sont pas traduits")
    names = [x.arg for x in a.args]
    if fn.kind in ('method', 'init'):
        if not names:
            fail(node, "une méthode sans self")
        fn.selfname = names[0]
        names = names[1:]
    fn.params = names
    defaults = a.defaults
    for name, d in zip(names[len(names) - len(defaults):], defaults):
        fn.defaults[name] = d
    fn.annotations = {}
    for x in a.args:
        if x.annotation is not None:
            fn.annotations[x.arg] = x.annotation
    fn.ret_annotation = node.returns


def read_class(p, s):
    c = ClassInfo(s.name, s)
    for d in s.decorator_list:
        if (isinstance(d, ast.Name) and d.id == 'dataclass') or \
           (isinstance(d, ast.Attribute) and d.attr == 'dataclass'):
            c.dataclass = True
        else:
            fail(s, "les décorateurs de classe ne sont pas traduits (seulement @dataclass)")
    bases = [b.id if isinstance(b, ast.Name) else None for b in s.bases]
    if bases and all(b in EXCEPTIONS or (b in p.classes and p.classes[b].exception) for b in bases):
        c.exception = True
        p.classes[s.name] = c
        for x in s.body:
            if not (isinstance(x, ast.Pass) or (isinstance(x, ast.Expr) and isinstance(x.value, ast.Constant))):
                fail(x, "une erreur à soi (class %s(Exception)) ne peut avoir que pass" % s.name)
        return
    if bases and bases != ['object']:
        fail(s, "l'héritage de classes (class %s(%s)) n'est pas traduit" % (s.name, ast.unparse(s.bases[0])))
    p.classes[s.name] = c
    for x in s.body:
        if isinstance(x, ast.FunctionDef):
            deco = [d.id for d in x.decorator_list if isinstance(d, ast.Name)]
            if len(deco) != len(x.decorator_list) or any(d not in ('staticmethod',) for d in deco):
                fail(x, "seul le décorateur @staticmethod est traduit dans une classe")
            if deco:
                fn = Fn(x.name, x, 'static', c)
                read_params(fn, x)
                c.statics[x.name] = fn
                continue
            fn = Fn(x.name, x, 'init' if x.name == '__init__' else 'method', c)
            read_params(fn, x)
            if x.name == '__init__':
                c.init = fn
            else:
                c.methods[x.name] = fn
        elif isinstance(x, ast.AnnAssign) and isinstance(x.target, ast.Name) and c.dataclass:
            c.fields[x.target.id] = UNK
            c.dc_fields = getattr(c, 'dc_fields', []) + [(x.target.id, x.annotation, x.value)]
        elif isinstance(x, ast.Pass) or (isinstance(x, ast.Expr) and isinstance(x.value, ast.Constant)):
            pass
        elif isinstance(x, ast.Assign) and len(x.targets) == 1 and isinstance(x.targets[0], ast.Name) and \
                is_const_expr(x.value, set(c.consts), p, c):
            c.consts[x.targets[0].id] = x.value
        else:
            fail(x, "dans une classe, seules les méthodes et les constantes (X = 3, NOMS = ('a', 'b')) sont traduites")


def all_fns(p):
    yield p.main
    for fn in p.funcs.values():
        yield fn
    for c in p.classes.values():
        if c.init:
            yield c.init
        for fn in c.methods.values():
            yield fn
        for fn in c.statics.values():
            yield fn


# ============================================================================================ typing


class Typer:
    """the types of the whole program, found by running over it until nothing changes"""

    def __init__(self, p):
        self.p = p

    # --- the places that hold a type

    def setv(self, fn, name, t, node):
        old = fn.vars.get(name, UNK)
        try:
            new = join(old, t)
        except TypeClash:
            fail(node, "la variable %s est un %s, puis un %s : en Clair, une variable garde son type "
                       "(utilise deux noms)" % (name, tname(old), tname(t)))
        if new != old:
            fn.vars[name] = new
            self.p.changed = True

    def setfield(self, c, name, t, node):
        old = c.fields.get(name, UNK)
        try:
            new = join(old, t)
        except TypeClash:
            fail(node, "le champ %s.%s est un %s, puis un %s" % (c.name, name, tname(old), tname(t)))
        if name not in c.fields or new != old:
            c.fields[name] = new
            self.p.changed = True

    def setret(self, fn, t, node):
        try:
            new = join(fn.ret, t)
        except TypeClash:
            fail(node, "%s rend un %s, puis un %s" % (fn.pyname, tname(fn.ret), tname(t)))
        if new != fn.ret:
            fn.ret = new
            self.p.changed = True

    # --- names

    def lookup(self, name, env, node):
        """('var', fn, name) | ('cvar', name) | ('func', Fn) | ('class', ClassInfo) | ('import', ...) | ('builtin', name)"""
        fn = env.fn
        if name in env.cvars:
            return ('cvar', name)
        if env.class_consts is not None and name in env.class_consts.consts:
            return ('classconst', env.class_consts, name)
        if fn.kind != 'main' and name in fn.locals:
            return ('var', fn, name)
        if fn.kind != 'main' and fn.selfname == name:
            return ('self',)
        if name in self.p.main.locals:
            return ('var', self.p.main, name)
        if name in self.p.funcs:
            return ('func', self.p.funcs[name])
        if name in self.p.classes:
            return ('class', self.p.classes[name])
        if name in self.p.imports:
            return ('import',) + self.p.imports[name]
        if name in PY_BUILTINS:
            return ('builtin', name)
        if name == '__name__':
            return ('builtin', name)
        fail(node, "le nom %s n'est défini nulle part" % name)

    def var_type(self, where, env):
        if where[0] == 'cvar':
            return env.cvars[where[1]]
        if where[0] == 'var':
            return where[1].vars.get(where[2], UNK)
        if where[0] == 'self':
            return ('class', env.fn.cls.name)
        return UNK

    # --- types of the expressions

    def T(self, e, env):
        m = getattr(self, 'T_' + type(e).__name__, None)
        if not m:
            fail(e, "cette expression n'est pas traduite : %s" % ast.unparse(e)[:60])
        return m(e, env)

    def T_Constant(self, e, env):
        v = e.value
        if isinstance(v, bool):
            return BOOL
        if isinstance(v, int):
            return INT
        if isinstance(v, float):
            return FLOAT
        if isinstance(v, str):
            return STR
        if v is None:
            return NONE
        fail(e, "cette valeur n'est pas traduite : %r" % (v,))

    def T_Name(self, e, env):
        w = self.lookup(e.id, env, e)
        if w[0] in ('var', 'cvar', 'self'):
            return self.var_type(w, env)
        if w[0] == 'classconst':
            return self.T(w[1].consts[w[2]], env)
        if w[0] == 'func':
            return ('func', e.id)
        return UNK

    def T_JoinedStr(self, e, env):
        return STR

    def T_FormattedValue(self, e, env):
        return STR

    def T_List(self, e, env):
        t = UNK
        for x in e.elts:
            if isinstance(x, ast.Starred):
                fail(x, "*liste dans une liste n'est pas traduit")
            try:
                t = join(t, self.T(x, env))
            except TypeClash as c:
                fail(e, "une liste de Clair a un seul type d'éléments (ici %s et %s)" % (tname(c.args[0]), tname(c.args[1])))
        return ('list', t)

    def T_Set(self, e, env):
        return ('set', self.T_List(e, env)[1])

    def T_Tuple(self, e, env):
        return ('tuple', tuple(self.T(x, env) for x in e.elts))

    def T_Dict(self, e, env):
        k = v = UNK
        for a, b in zip(e.keys, e.values):
            if a is None:
                fail(e, "**d dans un dictionnaire n'est pas traduit")
            try:
                k = join(k, self.T(a, env))
                v = join(v, self.T(b, env))
            except TypeClash as c:
                fail(e, "un dictionnaire de Clair a un seul type de clés et de valeurs (ici %s et %s) : "
                        "pour une fiche (nom, notes...), écris une classe (@dataclass)" % (tname(c.args[0]), tname(c.args[1])))
        return ('dict', k, v)

    def comp_env(self, generators, env):
        names = {}
        for g in generators:
            if g.is_async:
                fail(g, "async n'est pas traduit")
            it = self.T(g.iter, env.with_vars(names))
            self.bind(g.target, elem_of(self, g.iter, it, env.with_vars(names)), names, g)
        return env.with_vars(names)

    def bind(self, target, t, names, node):
        """the names of a for target of a comprehension or a lambda"""
        if isinstance(target, ast.Name):
            names[target.id] = t
        elif isinstance(target, (ast.Tuple, ast.List)):
            parts = t[1] if kind(t) == 'tuple' else [elem(t)] * len(target.elts) if t != UNK else [UNK] * len(target.elts)
            if len(parts) != len(target.elts):
                fail(node, "le nombre de variables ne va pas avec les valeurs")
            for x, pt in zip(target.elts, parts):
                self.bind(x, pt, names, node)
        else:
            fail(node, "cette variable de boucle n'est pas traduite")

    def T_ListComp(self, e, env):
        return ('list', self.T(e.elt, self.comp_env(e.generators, env)))

    def T_GeneratorExp(self, e, env):
        return self.T_ListComp(e, env)

    def T_SetComp(self, e, env):
        return ('set', self.T(e.elt, self.comp_env(e.generators, env)))

    def T_DictComp(self, e, env):
        ce = self.comp_env(e.generators, env)
        return ('dict', self.T(e.key, ce), self.T(e.value, ce))

    def T_BinOp(self, e, env):
        a, b = self.T(e.left, env), self.T(e.right, env)
        if kind(a) == 'class':
            m = self.dunder_method(a, e.op, e)
            return m.ret if m.returns_value else NONE
        return binop_type(e, a, b)

    def dunder_method(self, t, op, node):
        names = {ast.Add: '__add__', ast.Sub: '__sub__', ast.Mult: '__mul__', ast.Div: '__truediv__',
                 ast.FloorDiv: '__floordiv__', ast.Mod: '__mod__', ast.USub: '__neg__', ast.Eq: '__eq__',
                 ast.NotEq: '__ne__', ast.Lt: '__lt__', ast.LtE: '__le__', ast.Gt: '__gt__', ast.GtE: '__ge__'}
        c = self.p.classes[t[1]]
        name = names.get(type(op))
        m = c.methods.get(name) if name else None
        if m is None and name == '__ne__':
            m = c.methods.get('__eq__')
        if m is None:
            fail(node, "%s n'a pas de méthode %s" % (c.name, name or '?'))
        return m

    def T_UnaryOp(self, e, env):
        t = self.T(e.operand, env)
        if isinstance(e.op, ast.Not):
            return BOOL
        if isinstance(e.op, ast.Invert):
            return INT
        return INT if t == BOOL else t

    def T_BoolOp(self, e, env):
        t = UNK
        for x in e.values:
            try:
                t = join(t, self.T(x, env))
            except TypeClash as c:
                fail(e, "and / or entre un %s et un %s n'est pas traduit" % (tname(c.args[0]), tname(c.args[1])))
        return t

    def T_Compare(self, e, env):
        return BOOL

    def T_IfExp(self, e, env):
        try:
            return join(self.T(e.body, env), self.T(e.orelse, env))
        except TypeClash as c:
            fail(e, "les deux côtés de ... if ... else ... sont un %s et un %s" % (tname(c.args[0]), tname(c.args[1])))

    def T_Lambda(self, e, env):
        return ('lambda',)

    def T_Starred(self, e, env):
        fail(e, "*valeur n'est pas traduit ici")

    def T_Subscript(self, e, env):
        t = self.T(e.value, env)
        k = kind(t)
        sl = e.slice
        if isinstance(sl, ast.Slice):
            if k == 'tuple':
                lo, hi = const_int(sl.lower), const_int(sl.upper)
                if sl.step is None and (sl.lower is None or lo is not None) and (sl.upper is None or hi is not None):
                    return ('tuple', t[1][slice(lo, hi)])
                fail(e, "cette tranche d'un tuple n'est pas traduite")
            return t
        if k == 'list':
            return t[1]
        if t == STR:
            return STR
        if k == 'dict':
            return t[2]
        if k == 'tuple':
            i = const_int(sl)
            if i is None:
                r = elem(t)
                if r == UNK:
                    fail(e, "t[i] d'un tuple dont les éléments n'ont pas le même type : i doit être un nombre écrit")
                return r
            if not -len(t[1]) <= i < len(t[1]):
                fail(e, "tuple index out of range")
            return t[1][i]
        if k == 'class':
            m = self.p.classes[t[1]].methods.get('__getitem__')
            return m.ret if m else UNK
        return UNK

    def T_Attribute(self, e, env):
        base = e.value
        if isinstance(base, ast.Name):
            w = self.lookup_soft(base.id, env)
            if w and w[0] == 'import':
                mod = w[2] if w[1] == 'module' else None
                if mod == 'math':
                    if e.attr in MATH_CONST:
                        return FLOAT
                    fail(e, "math.%s n'est pas traduit" % e.attr)
                if mod == 'sys' and e.attr == 'maxsize':
                    return INT
                fail(e, "%s.%s n'est pas traduit" % (base.id, e.attr))
            if w and w[0] == 'class':
                if e.attr in w[1].consts:
                    return self.T(w[1].consts[e.attr], Env(self.p.main, class_consts=w[1]))
                fail(e, "les variables de classe (%s.%s) ne sont pas traduites (seulement les constantes)" % (base.id, e.attr))
        t = self.T(base, env)
        if kind(t) == 'class':
            c = self.p.classes[t[1]]
            if e.attr in c.fields:
                return c.fields[e.attr]
            if e.attr in c.consts:
                return self.T(c.consts[e.attr], Env(self.p.main, class_consts=c))
            if e.attr in c.methods:
                fail(e, "une méthode prise comme valeur (%s.%s sans parenthèses) n'est pas traduite" % (t[1], e.attr))
            return UNK
        if t == UNK:
            return UNK
        fail(e, "un %s n'a pas d'attribut %s (en Clair)" % (tname(t), e.attr))

    def lookup_soft(self, name, env):
        try:
            return self.lookup(name, env, None)
        except Untranslatable:
            return None

    def T_Call(self, e, env):
        return call_type(self, e, env)

    def T_NamedExpr(self, e, env):
        fail(e, "l'opérateur := n'est pas traduit")

    def T_Await(self, e, env):
        fail(e, "await n'est pas traduit")

    def T_Yield(self, e, env):
        fail(e, "yield (les générateurs) n'est pas traduit")

    T_YieldFrom = T_Yield

    # --- running over the program: every assignment, call and return gives its types

    def run(self):
        p = self.p
        for c in p.classes.values():
            if c.dataclass:
                for name, ann, _ in c.dc_fields:
                    t = annotation_type(self, ann)
                    if t != UNK:
                        self.setfield(c, name, t, ann)
        for fn in all_fns(p):
            for name, ann in getattr(fn, 'annotations', {}).items():
                if name in fn.params:
                    t = annotation_type(self, ann)
                    if t != UNK:
                        self.setv(fn, name, t, ann)
            if fn.kind != 'main' and fn.ret_annotation is not None:
                t = annotation_type(self, fn.ret_annotation)
                if t not in (UNK, NONE):
                    self.setret(fn, t, fn.ret_annotation)
        for rounds in range(60):
            p.changed = False
            self.block(p.main_body, Env(p.main))
            for fn in all_fns(p):
                if fn.kind != 'main':
                    for name, d in fn.defaults.items():
                        if name in fn.omitted:          # a default never used does not give its type
                            self.setv(fn, name, self.T(d, Env(p.main)), d)
                    self.block(fn.node.body, Env(fn))
            if not p.changed:
                return
        fail(0, "les types ne se stabilisent pas (une liste de listes de listes sans fin ?)")

    def block(self, stmts, env):
        for s in stmts:
            self.stmt(s, env)

    def stmt(self, s, env):
        fn = env.fn
        if isinstance(s, ast.Assign):
            self.expr(s.value, env)
            t = self.T(s.value, env)
            for target in s.targets:
                self.assign(target, t, s.value, env)
        elif isinstance(s, ast.AugAssign):
            self.expr(s.value, env)
            self.expr(s.target, env, store=True)
            cur = self.T(s.target, env)
            if kind(cur) == 'list' and isinstance(s.op, ast.Add):
                self.widen(s.target, self.T(s.value, env), env)
            else:
                self.assign(s.target, binop_type(s, cur, self.T(s.value, env), s.op), None, env)
        elif isinstance(s, ast.AnnAssign):
            t = annotation_type(self, s.annotation)
            if t != UNK:
                self.assign(s.target, t, None, env)
            if s.value is not None:
                self.expr(s.value, env)
                self.assign(s.target, self.T(s.value, env), s.value, env)
        elif isinstance(s, ast.For):
            self.expr(s.iter, env)
            it = self.T(s.iter, env)
            self.assign(s.target, elem_of(self, s.iter, it, env), None, env)
            self.block(s.body, env)
            self.block(s.orelse, env)
        elif isinstance(s, ast.While):
            self.expr(s.test, env)
            self.block(s.body, env)
            self.block(s.orelse, env)
        elif isinstance(s, ast.If):
            self.expr(s.test, env)
            self.block(s.body, env)
            self.block(s.orelse, env)
        elif isinstance(s, ast.Return):
            if s.value is not None:
                self.expr(s.value, env)
                t = self.T(s.value, env)
                if t == NONE:
                    fail(s, "return None n'est pas traduit (Clair n'a pas None) : rends une valeur, ou rien")
                fn.returns_value = True
                self.setret(fn, t, s)
        elif isinstance(s, ast.Expr):
            self.expr(s.value, env)
        elif isinstance(s, ast.Try):
            self.block(s.body, env)
            for h in s.handlers:
                if h.name:
                    self.setv(fn, h.name, STR, h)
                self.block(h.body, env)
            self.block(s.orelse, env)
            self.block(s.finalbody, env)
        elif isinstance(s, (ast.Raise, ast.Assert)):
            for child in ast.iter_child_nodes(s):
                if isinstance(child, ast.expr):
                    self.expr(child, env)
        elif isinstance(s, ast.Delete):
            for t in s.targets:
                self.expr(t, env)
        elif isinstance(s, ast.With):
            for item in s.items:
                self.expr(item.context_expr, env)
                if item.optional_vars is not None:
                    if not isinstance(item.optional_vars, ast.Name):
                        fail(s, "with ... as (a, b) n'est pas traduit")
                    self.setv(fn, item.optional_vars.id, ('file',), s)
            self.block(s.body, env)
        elif isinstance(s, (ast.Pass, ast.Break, ast.Continue, ast.Global, ast.Import, ast.ImportFrom)):
            pass
        elif isinstance(s, ast.FunctionDef):
            fail(s, "une fonction définie ici n'est pas traduite : mets-la au niveau du fichier")
        elif isinstance(s, ast.ClassDef):
            fail(s, "une classe définie ici n'est pas traduite : mets-la au niveau du fichier")
        elif isinstance(s, ast.Match):
            fail(s, "match / case n'est pas traduit")
        else:
            fail(s, "cette instruction n'est pas traduite : %s" % type(s).__name__)

    def assign(self, target, t, value, env):
        fn = env.fn
        if isinstance(target, ast.Name):
            w = self.lookup(target.id, env, target)
            if w[0] == 'var':
                if t == NONE:
                    fail(target, "%s = None n'est pas traduit : en Clair une variable a toujours une valeur "
                                 "(un nombre, un texte, une liste...)" % target.id)
                if t == ('lambda',):
                    fail(target, "une lambda gardée dans une variable n'est pas traduite : écris une fonction (def)")
                if kind(t) == 'func':
                    fail(target, "une fonction gardée dans une variable n'est pas traduite")
                self.setv(w[1], w[2], t, target)
                if value is not None:
                    dd = defaultdict_call(self, value, env)
                    if dd is not None:
                        self.p.defaultdicts[(id(w[1]), w[2])] = dd
                    if is_path(value) and kind(t) in ('list', 'dict', 'set'):
                        self.widen(value, w[1].vars[w[2]], env)
            elif w[0] == 'cvar':
                fail(target, "on ne change pas la variable d'une compréhension")
            else:
                fail(target, "%s ne peut pas recevoir de valeur" % target.id)
        elif isinstance(target, (ast.Tuple, ast.List)):
            if kind(t) == 'tuple':
                parts = t[1]
                if len(parts) != len(target.elts):
                    fail(target, "le nombre de variables (%d) ne va pas avec les valeurs (%d)" % (len(target.elts), len(parts)))
            elif kind(t) in ('list', 'str') or t == STR:
                parts = [elem(t)] * len(target.elts)
            elif t == UNK:
                parts = [UNK] * len(target.elts)
            else:
                fail(target, "on ne découpe pas un %s en plusieurs variables" % tname(t))
            vals = value.elts if isinstance(value, (ast.Tuple, ast.List)) and len(value.elts) == len(target.elts) else [None] * len(parts)
            for x, pt, v in zip(target.elts, parts, vals):
                if isinstance(x, ast.Starred):
                    fail(x, "*reste dans une affectation n'est pas traduit")
                self.assign(x, pt, v, env)
        elif isinstance(target, ast.Subscript):
            self.expr(target.value, env)
            if isinstance(target.slice, ast.Slice):
                fail(target, "écrire dans une tranche (xs[a:b] = ...) n'est pas traduit")
            self.expr(target.slice, env)
            base = self.T(target.value, env)
            if kind(base) == 'dict' or (base == UNK and not is_int_type(self.T(target.slice, env))):
                self.widen(target.value, ('dict', self.T(target.slice, env), t), env)
            else:
                self.widen(target.value, ('list', t), env)
        elif isinstance(target, ast.Attribute):
            self.expr(target.value, env)
            bt = self.T(target.value, env)
            if kind(bt) == 'class':
                self.setfield(self.p.classes[bt[1]], target.attr, t, target)
            elif bt != UNK:
                fail(target, "un %s n'a pas de champ %s" % (tname(bt), target.attr))
        elif isinstance(target, ast.Starred):
            fail(target, "*reste dans une affectation n'est pas traduit")
        else:
            fail(target, "on ne peut pas affecter %s" % ast.unparse(target))

    def widen(self, e, t, env):
        """e (a variable, a field, an element) holds at least a t: a list filled later, a dict given to a function"""
        if isinstance(e, ast.Name):
            w = self.lookup(e.id, env, e)
            if w[0] == 'var':
                self.setv(w[1], w[2], t, e)
            elif w[0] == 'self' and kind(t) != 'class':
                pass
        elif isinstance(e, ast.Attribute):
            bt = self.T(e.value, env)
            if kind(bt) == 'class':
                self.setfield(self.p.classes[bt[1]], e.attr, t, e)
        elif isinstance(e, ast.Subscript) and not isinstance(e.slice, ast.Slice):
            bt = self.T(e.value, env)
            if kind(bt) == 'dict':
                self.widen(e.value, ('dict', self.T(e.slice, env), t), env)
            elif kind(bt) == 'list':
                self.widen(e.value, ('list', t), env)
        elif isinstance(e, ast.Call) and isinstance(e.func, ast.Attribute) and e.func.attr == 'setdefault':
            bt = self.T(e.func.value, env)
            if kind(bt) == 'dict':
                self.widen(e.func.value, ('dict', bt[1], t), env)

    def expr(self, e, env, store=False):
        """the calls inside e give the types of the parameters; the comprehensions and lambdas have their names"""
        if isinstance(e, ast.Call):
            self.call(e, env)
            return
        if isinstance(e, ast.BinOp) and kind(self.T(e.left, env)) == 'class':
            m = self.dunder_method(self.T(e.left, env), e.op, e)
            self.expr(e.left, env)
            self.expr(e.right, env)
            if m.params:
                self.setv(m, m.params[0], self.T(e.right, env), e)
            return
        if isinstance(e, ast.Compare):
            left = e.left
            for op, right in zip(e.ops, e.comparators):
                lt = self.T(left, env)
                if kind(lt) == 'class' and not isinstance(op, (ast.In, ast.NotIn, ast.Is, ast.IsNot)):
                    m = self.dunder_method(lt, op, e)
                    if m.params:
                        self.setv(m, m.params[0], self.T(right, env), e)
                rt = self.T(right, env)
                if kind(rt) == 'class' and isinstance(op, (ast.In, ast.NotIn)):
                    m = self.p.classes[rt[1]].methods.get('__contains__')
                    if m and m.params:
                        self.setv(m, m.params[0], self.T(left, env), e)
                left = right
        if isinstance(e, ast.Subscript) and kind(self.T(e.value, env)) == 'class' and not isinstance(e.slice, ast.Slice):
            m = self.p.classes[self.T(e.value, env)[1]].methods.get('__getitem__')
            if m and m.params:
                self.setv(m, m.params[0], self.T(e.slice, env), e)
        if isinstance(e, (ast.ListComp, ast.SetComp, ast.GeneratorExp, ast.DictComp)):
            names = {}
            for g in e.generators:
                ge = env.with_vars(names)
                self.expr(g.iter, ge)
                self.bind(g.target, elem_of(self, g.iter, self.T(g.iter, ge), ge), names, g)
                for cond in g.ifs:
                    self.expr(cond, env.with_vars(names))
            ce = env.with_vars(names)
            if isinstance(e, ast.DictComp):
                self.expr(e.key, ce)
                self.expr(e.value, ce)
            else:
                self.expr(e.elt, ce)
            return
        if isinstance(e, ast.Lambda):
            return                  # its parameters are known where it is given (sorted(key=...))
        for child in ast.iter_child_nodes(e):
            if isinstance(child, ast.expr):
                self.expr(child, env)

    def lambda_body(self, lam, types, env):
        """lambda x: ... given where x is known (key=, map, filter): its calls give their types"""
        if not isinstance(lam, ast.Lambda):
            return
        names = [a.arg for a in lam.args.args]
        if len(names) != len(types):
            fail(lam, "cette lambda n'a pas le bon nombre de paramètres")
        self.expr(lam.body, env.with_vars(dict(zip(names, types))))

    def call(self, e, env):
        for a in e.args:
            self.expr(a, env)
        for k in e.keywords:
            self.expr(k.value, env)
        f = e.func
        if isinstance(f, ast.Name):
            w = self.lookup(f.id, env, f)
            if w[0] == 'func':
                self.bind_call(w[1], e, env, f.id)
            elif w[0] == 'class':
                c = w[1]
                c.used = True
                if c.init:
                    self.bind_call(c.init, e, env, c.name)
                elif c.dataclass:
                    self.bind_dataclass(c, e, env)
                elif e.args or e.keywords:
                    if not c.exception:
                        fail(e, "%s n'a pas de __init__ : on ne lui donne pas de valeurs" % c.name)
            elif w[0] == 'builtin':
                self.builtin_call(f.id, e, env)
            elif w[0] == 'import' and w[1] == 'from':
                self.module_call(w[2], w[3], e, env)
            elif w[0] in ('var', 'cvar'):
                fail(e, "appeler une variable (%s(...)) n'est pas traduit" % f.id)
        elif isinstance(f, ast.Attribute):
            if isinstance(f.value, ast.Name):
                w = self.lookup_soft(f.value.id, env)
                if w and w[0] == 'import' and w[1] == 'module':
                    self.module_call(w[2], f.attr, e, env)
                    return
                if w and w[0] == 'class':
                    st = w[1].statics.get(f.attr)
                    if not st:
                        fail(e, "%s.%s n'est pas une méthode @staticmethod" % (f.value.id, f.attr))
                    self.bind_call(st, e, env, f.attr)
                    return
            if isinstance(f.value, ast.Call) and isinstance(f.value.func, ast.Name) and f.value.func.id == 'super':
                fail(e, "super() n'est pas traduit")
            self.expr(f.value, env)
            rt = self.T(f.value, env)
            m = f.attr
            k = kind(rt)
            if rt == UNK and e.args:
                # not known yet (d[k].append(x) of a defaultdict(list)): what the method says it is
                if m in ('append', 'appendleft'):
                    self.widen(f.value, ('list', self.T(e.args[0], env)), env)
                elif m == 'insert' and len(e.args) == 2:
                    self.widen(f.value, ('list', self.T(e.args[1], env)), env)
                elif m == 'extend':
                    self.widen(f.value, ('list', elem(self.T(e.args[0], env))), env)
                elif m == 'add':
                    self.widen(f.value, ('set', self.T(e.args[0], env)), env)
                return
            if k == 'class':
                c = self.p.classes[rt[1]]
                if c.init is not None and m == '__init__':
                    fail(e, "appeler __init__ n'est pas traduit")
                meth = c.methods.get(m) or c.statics.get(m)
                if not meth:
                    fail(e, "%s n'a pas de méthode %s" % (c.name, m))
                self.bind_call(meth, e, env, m)
            elif k == 'list':
                if m in ('append', 'remove', 'index', 'count') and e.args:
                    self.widen(f.value, ('list', self.T(e.args[0], env)), env)
                elif m == 'insert' and len(e.args) == 2:
                    self.widen(f.value, ('list', self.T(e.args[1], env)), env)
                elif m == 'extend' and e.args:
                    self.widen(f.value, ('list', elem(self.T(e.args[0], env))), env)
                elif m == 'appendleft' and e.args:
                    self.widen(f.value, ('list', self.T(e.args[0], env)), env)
                elif m == 'sort':
                    for kw in e.keywords:
                        if kw.arg == 'key':
                            self.lambda_body(kw.value, [rt[1]], env)
            elif k == 'dict':
                if m == 'setdefault' and len(e.args) == 2:
                    self.widen(f.value, ('dict', self.T(e.args[0], env), self.T(e.args[1], env)), env)
                elif m == 'update' and e.args:
                    self.widen(f.value, self.T(e.args[0], env), env)
                elif m == 'get' and len(e.args) == 2:
                    self.widen(f.value, ('dict', self.T(e.args[0], env), self.T(e.args[1], env)), env)
            elif k == 'set':
                if m in ('add', 'remove', 'discard') and e.args:
                    self.widen(f.value, ('set', self.T(e.args[0], env)), env)
                elif m == 'update' and e.args:
                    self.widen(f.value, ('set', elem(self.T(e.args[0], env))), env)

    def bind_call(self, fn, e, env, shown):
        """f(a, b, n=3): the parameters of f take the types of a, b and 3, and a, b get those of the parameters"""
        fn.called = True
        params = fn.params
        if len(e.args) > len(params):
            fail(e, "%s reçoit trop de valeurs" % shown)
        given = {}
        for name, a in zip(params, e.args):
            if isinstance(a, ast.Starred):
                fail(a, "*liste dans un appel n'est pas traduit")
            given[name] = a
        for kw in e.keywords:
            if kw.arg is None:
                fail(e, "**d dans un appel n'est pas traduit")
            if kw.arg not in params:
                fail(e, "%s n'a pas de paramètre %s" % (shown, kw.arg))
            given[kw.arg] = kw.value
        for name in params:
            if name not in given and name not in fn.defaults:
                fail(e, "il manque le paramètre %s de %s" % (name, shown))
            if name not in given and name not in fn.omitted:
                fn.omitted.add(name)
                self.p.changed = True
        for name, a in given.items():
            t = self.T(a, env)
            if t == NONE:
                fail(a, "None donné à %s n'est pas traduit" % shown)
            if t == ('lambda',) or kind(t) == 'func':
                fail(a, "une fonction donnée en paramètre à une fonction à toi n'est pas traduite")
            self.setv(fn, name, t, a)
            if is_path(a):
                self.widen(a, fn.vars[name], env)

    def bind_dataclass(self, c, e, env):
        names = [x[0] for x in c.dc_fields]
        given = dict(zip(names, e.args))
        for kw in e.keywords:
            given[kw.arg] = kw.value
        for name, a in given.items():
            if name not in c.fields:
                fail(e, "%s n'a pas de champ %s" % (c.name, name))
            self.setfield(c, name, self.T(a, env), a)

    def builtin_call(self, name, e, env):
        args = e.args
        kw = {k.arg: k.value for k in e.keywords}
        if name in ('sorted', 'min', 'max') and 'key' in kw and args:
            t = self.T(args[0], env)
            et = elem(t) if len(args) == 1 else self.T(args[0], env)
            self.lambda_body(kw['key'], [et], env)
        if name in ('map', 'filter') and len(args) == 2:
            self.lambda_body(args[0], [elem(self.T(args[1], env))], env)
        if name in ('map',) and len(args) == 2 and isinstance(args[0], ast.Name):
            w = self.lookup(args[0].id, env, args[0])
            if w[0] == 'func':
                fake = ast.Call(func=args[0], args=[ast.Name(id='__elem__')], keywords=[])
                self.bind_param(w[1], 0, elem(self.T(args[1], env)), args[0])

    def bind_param(self, fn, i, t, node):
        fn.called = True
        if i < len(fn.params):
            self.setv(fn, fn.params[i], t, node)

    def module_call(self, mod, name, e, env):
        if mod == 'heapq' and name in ('heappush',) and len(e.args) == 2:
            self.widen(e.args[0], ('list', self.T(e.args[1], env)), env)
        if mod == 'random' and name == 'shuffle':
            pass


def is_path(e):
    return isinstance(e, (ast.Name, ast.Attribute, ast.Subscript))


def is_int_type(t):
    return t in (INT, BOOL)


def const_int(e):
    if e is None:
        return None
    if isinstance(e, ast.Constant) and isinstance(e.value, int) and not isinstance(e.value, bool):
        return e.value
    if isinstance(e, ast.UnaryOp) and isinstance(e.op, ast.USub):
        v = const_int(e.operand)
        return -v if v is not None else None
    return None


def binop_type(e, a, b, op=None):
    op = op or e.op
    if a == UNK or b == UNK:
        if isinstance(op, ast.Div):
            return FLOAT
        if isinstance(op, ast.Mod) and a == STR:
            return STR
        return UNK
    if isinstance(op, ast.Add):
        if is_num(a) and is_num(b):
            return FLOAT if FLOAT in (a, b) else INT
        if a == STR and b == STR:
            return STR
        if kind(a) == 'list' and kind(b) == 'list':
            try:
                return join(a, b)
            except TypeClash:
                fail(e, "on n'ajoute pas une %s et une %s" % (tname(a), tname(b)))
        if kind(a) == 'tuple' and kind(b) == 'tuple':
            return ('tuple', a[1] + b[1])
    elif isinstance(op, (ast.Sub, ast.Mult, ast.FloorDiv, ast.Mod)):
        if is_num(a) and is_num(b):
            return FLOAT if FLOAT in (a, b) else INT
        if isinstance(op, ast.Mult):
            if a == STR and is_int_type(b):
                return STR
            if b == STR and is_int_type(a):
                return STR
            if kind(a) == 'list' and is_int_type(b):
                return a
            if kind(b) == 'list' and is_int_type(a):
                return b
        if isinstance(op, ast.Mod) and a == STR:
            return STR
        if isinstance(op, ast.Sub) and kind(a) == 'set' and kind(b) == 'set':
            return a
    elif isinstance(op, ast.Div):
        if is_num(a) and is_num(b):
            return FLOAT
    elif isinstance(op, ast.Pow):
        if is_num(a) and is_num(b):
            if FLOAT in (a, b):
                return FLOAT
            n = const_int(e.right) if isinstance(e, ast.BinOp) else None
            return FLOAT if n is not None and n < 0 else INT
    elif isinstance(op, (ast.BitAnd, ast.BitOr, ast.BitXor)):
        if kind(a) == 'set' and kind(b) == 'set':
            return join(a, b)
        if is_int_type(a) and is_int_type(b):
            return BOOL if a == b == BOOL else INT
    elif isinstance(op, (ast.LShift, ast.RShift)):
        if is_int_type(a) and is_int_type(b):
            return INT
    elif isinstance(op, ast.MatMult):
        fail(e, "l'opérateur @ n'est pas traduit")
    if kind(a) == 'class':
        return UNK                  # __add__..., seen by call_type through the methods
    fail(e, "l'opération %s entre un %s et un %s n'est pas traduite" % (op_text(op), tname(a), tname(b)))


def op_text(op):
    return {ast.Add: '+', ast.Sub: '-', ast.Mult: '*', ast.Div: '/', ast.FloorDiv: '//', ast.Mod: '%',
            ast.Pow: '**', ast.BitAnd: '&', ast.BitOr: '|', ast.BitXor: '^', ast.LShift: '<<',
            ast.RShift: '>>', ast.MatMult: '@'}[type(op)]


def annotation_type(ty, a):
    """int, list[int], dict[str, float], List[int] (typing)... as a type; '?' for what is not understood"""
    if a is None:
        return UNK
    if isinstance(a, ast.Constant) and a.value is None:
        return NONE
    if isinstance(a, ast.Constant) and isinstance(a.value, str):
        try:
            a = ast.parse(a.value, mode='eval').body
        except SyntaxError:
            return UNK
    if isinstance(a, ast.Name):
        return {'int': INT, 'float': FLOAT, 'bool': BOOL, 'str': STR, 'list': ('list', UNK), 'List': ('list', UNK),
                'dict': ('dict', UNK, UNK), 'Dict': ('dict', UNK, UNK), 'set': ('set', UNK), 'Set': ('set', UNK)
                }.get(a.id, ('class', a.id) if a.id in ty.p.classes else UNK)
    if isinstance(a, ast.Subscript) and isinstance(a.value, ast.Name):
        n = a.value.id
        args = a.slice.elts if isinstance(a.slice, ast.Tuple) else [a.slice]
        ts = [annotation_type(ty, x) for x in args]
        if n in ('list', 'List', 'Sequence') and len(ts) == 1:
            return ('list', ts[0])
        if n in ('set', 'Set') and len(ts) == 1:
            return ('set', ts[0])
        if n in ('dict', 'Dict') and len(ts) == 2:
            return ('dict', ts[0], ts[1])
        if n in ('tuple', 'Tuple'):
            if len(ts) == 2 and isinstance(args[1], ast.Constant) and args[1].value is Ellipsis:
                return UNK
            return ('tuple', tuple(ts))
        if n == 'Optional':
            fail(a, "Optional (une valeur ou None) n'est pas traduit")
    return UNK


def elem_of(ty, it_node, t, env):
    """what for x in it gives: also enumerate(), zip(), d.items(), reversed(), sorted()"""
    if isinstance(it_node, ast.Call):
        f = it_node.func
        if isinstance(f, ast.Name) and f.id in ('enumerate', 'zip', 'reversed', 'sorted', 'range', 'list', 'set') \
                and ty.lookup_soft(f.id, env) == ('builtin', f.id):
            a = it_node.args
            if f.id == 'enumerate' and a:
                return ('tuple', (INT, elem_of(ty, a[0], ty.T(a[0], env), env)))
            if f.id == 'zip':
                return ('tuple', tuple(elem_of(ty, x, ty.T(x, env), env) for x in a))
            if f.id in ('reversed', 'sorted', 'list', 'set') and a:
                return elem_of(ty, a[0], ty.T(a[0], env), env)
            if f.id == 'range':
                return INT
        if isinstance(f, ast.Attribute) and f.attr in ('items', 'keys', 'values') and not it_node.args:
            d = ty.T(f.value, env)
            if kind(d) == 'dict':
                return {'items': ('tuple', (d[1], d[2])), 'keys': d[1], 'values': d[2]}[f.attr]
            return UNK
    if kind(t) == 'file':
        return STR
    return elem(t)


def defaultdict_call(ty, value, env):
    """defaultdict(int), defaultdict(list), Counter(...): the factory, as a name ('int', 'list'...)"""
    if not isinstance(value, ast.Call):
        return None
    f = value.func
    name = f.id if isinstance(f, ast.Name) else f.attr if isinstance(f, ast.Attribute) else None
    w = ty.lookup_soft(f.id, env) if isinstance(f, ast.Name) else None
    if name == 'defaultdict' and (w is None or w[0] == 'import'):
        if not value.args:
            fail(value, "defaultdict() sans valeur par défaut n'est pas traduit")
        a = value.args[0]
        if isinstance(a, ast.Name) and a.id in ('int', 'float', 'str', 'list', 'set', 'bool'):
            return a.id
        if isinstance(a, ast.Lambda) and not a.args.args:
            return a.body
        fail(value, "defaultdict(%s) n'est pas traduit (seulement int, float, str, list, set, lambda: valeur)" % ast.unparse(a))
    if name == 'Counter' and (w is None or w[0] == 'import'):
        return 'int'
    return None


# ------------------------------------------------------------------------------------- calls: their type


def call_type(ty, e, env):
    f = e.func
    args = e.args
    kw = {k.arg: k.value for k in e.keywords}
    if isinstance(f, ast.Name):
        w = ty.lookup(f.id, env, f)
        if w[0] == 'func':
            return w[1].ret if w[1].returns_value or w[1].ret != UNK else NONE
        if w[0] == 'class':
            return ('class', f.id) if not w[1].exception else ('exception', f.id)
        if w[0] == 'import' and w[1] == 'from':
            return module_type(ty, w[2], w[3], e, env)
        if w[0] == 'builtin':
            return builtin_type(ty, f.id, e, env)
        fail(e, "appeler %s n'est pas traduit" % f.id)
    if isinstance(f, ast.Attribute):
        if isinstance(f.value, ast.Name):
            w = ty.lookup_soft(f.value.id, env)
            if w and w[0] == 'import' and w[1] == 'module':
                return module_type(ty, w[2], f.attr, e, env)
            if w and w[0] == 'class':
                st = w[1].statics.get(f.attr)
                if st:
                    return st.ret if st.returns_value else NONE
        rt = ty.T(f.value, env)
        return method_type(ty, rt, f.attr, e, env)
    fail(e, "cet appel n'est pas traduit : %s" % ast.unparse(e)[:60])


def builtin_type(ty, name, e, env):
    a = e.args
    T = lambda x: ty.T(x, env)
    kw = {k.arg: k.value for k in e.keywords}
    if name == 'print':
        return NONE
    if name in ('len', 'ord', 'hash', 'id'):
        return INT
    if name == 'int':
        return INT
    if name == 'float':
        return FLOAT
    if name in ('str', 'repr', 'chr', 'hex', 'bin', 'oct', 'input', 'format'):
        return STR
    if name in ('bool', 'isinstance', 'any', 'all', 'callable'):
        return BOOL
    if name == 'abs':
        t = T(a[0]) if a else UNK
        return INT if t == BOOL else t
    if name in ('min', 'max'):
        if not a:
            fail(e, "%s() sans valeur" % name)
        if len(a) == 1:
            t = elem_of(ty, a[0], T(a[0]), env)
        else:
            t = UNK
            for x in a:
                try:
                    t = join(t, T(x))
                except TypeClash:
                    fail(e, "%s() de valeurs de types différents" % name)
        if 'default' in kw:
            t = join(t, T(kw['default']))
        return t
    if name == 'sum':
        t = elem_of(ty, a[0], T(a[0]), env) if a else UNK
        if len(a) > 1:
            t = join(t, T(a[1]))
        return INT if t == BOOL else t
    if name in ('sorted', 'list'):
        if not a:
            return ('list', UNK)
        return ('list', elem_of(ty, a[0], T(a[0]), env))
    if name == 'reversed':
        return ('list', elem_of(ty, a[0], T(a[0]), env))
    if name == 'set':
        return ('set', elem_of(ty, a[0], T(a[0]), env) if a else UNK)
    if name == 'dict':
        if not a and not e.keywords:
            return ('dict', UNK, UNK)
        if a and not e.keywords:
            t = T(a[0])
            if kind(t) == 'dict':
                return t
            et = elem_of(ty, a[0], t, env)
            if kind(et) == 'tuple' and len(et[1]) == 2:
                return ('dict', et[1][0], et[1][1])
        if e.keywords and not a:
            v = UNK
            for k in e.keywords:
                v = join(v, T(k.value))
            return ('dict', STR, v)
        fail(e, "cette forme de dict(...) n'est pas traduite")
    if name == 'tuple':
        t = T(a[0]) if a else UNK
        if kind(t) == 'tuple':
            return t
        fail(e, "tuple(...) d'une liste n'est pas traduit : un tuple de Clair a une taille fixée")
    if name == 'range':
        return ('range',)
    if name == 'enumerate':
        return ('list', ('tuple', (INT, elem_of(ty, a[0], T(a[0]), env))))
    if name == 'zip':
        return ('list', ('tuple', tuple(elem_of(ty, x, T(x), env) for x in a)))
    if name == 'map':
        if len(a) != 2:
            fail(e, "map() avec plusieurs listes n'est pas traduit")
        et = elem_of(ty, a[1], T(a[1]), env)
        return ('list', apply_type(ty, a[0], [et], env, e))
    if name == 'filter':
        return ('list', elem_of(ty, a[1], T(a[1]), env))
    if name == 'round':
        if len(a) == 1:
            return INT
        return FLOAT if T(a[0]) == FLOAT else INT
    if name == 'divmod':
        t = binop_type(e, T(a[0]), T(a[1]), ast.FloorDiv())
        return ('tuple', (t, t))
    if name == 'pow':
        if len(a) == 3:
            return INT
        return binop_type(ast.BinOp(left=a[0], op=ast.Pow(), right=a[1]), T(a[0]), T(a[1]), ast.Pow())
    if name in EXCEPTIONS:
        return ('exception', name)
    if name == 'open':
        return ('file',)
    if name == 'type':
        fail(e, "type() n'est pas traduit")
    if name in ('iter', 'next'):
        fail(e, "iter() et next() ne sont pas traduits")
    if name == 'super':
        fail(e, "super() n'est pas traduit")
    fail(e, "%s() n'est pas traduit" % name)


def apply_type(ty, f, arg_types, env, where):
    """the type of f(x) where f is a lambda, a function, or a builtin like int"""
    if isinstance(f, ast.Lambda):
        names = [x.arg for x in f.args.args]
        return ty.T(f.body, env.with_vars(dict(zip(names, arg_types))))
    if isinstance(f, ast.Name):
        w = ty.lookup(f.id, env, f)
        if w[0] == 'func':
            return w[1].ret
        if w[0] == 'builtin':
            return {'int': INT, 'float': FLOAT, 'str': STR, 'len': INT, 'abs': arg_types[0], 'bool': BOOL,
                    'ord': INT, 'chr': STR}.get(f.id) or fail(where, "map(%s, ...) n'est pas traduit" % f.id)
        if w[0] == 'class':
            return ('class', f.id)
    if isinstance(f, ast.Attribute) and isinstance(f.value, ast.Name) and f.value.id == 'str':
        return method_type(ty, STR, f.attr, ast.Call(func=f, args=[], keywords=[]), env)
    fail(where, "cette fonction donnée à map() n'est pas traduite")


def module_type(ty, mod, name, e, env):
    a = e.args
    T = lambda x: ty.T(x, env)
    if mod == 'math':
        if name in MATH_FLOAT:
            return FLOAT
        if name == 'prod':
            return elem(T(a[0])) if a else INT
        if name in MATH_INT:
            return INT
        if name in ('isclose', 'isnan', 'isinf', 'isfinite'):
            return BOOL
        if name == 'pow':
            return FLOAT
        fail(e, "math.%s n'est pas traduit" % name)
    if mod == 'random':
        if name in ('random', 'uniform', 'gauss'):
            return FLOAT
        if name in ('randint', 'randrange', 'getrandbits'):
            return INT
        if name == 'choice':
            return elem(T(a[0]))
        if name in ('shuffle', 'seed'):
            return NONE
        fail(e, "random.%s n'est pas traduit" % name)
    if mod == 'time':
        if name in ('time', 'perf_counter', 'monotonic', 'process_time'):
            return FLOAT
        if name == 'sleep':
            return NONE
        fail(e, "time.%s n'est pas traduit" % name)
    if mod == 'sys':
        if name == 'exit':
            return NONE
        if name == 'setrecursionlimit':
            return NONE
        fail(e, "sys.%s n'est pas traduit" % name)
    if mod == 'collections':
        if name == 'defaultdict':
            f = a[0] if a else None
            if isinstance(f, ast.Name):
                v = {'int': INT, 'float': FLOAT, 'str': STR, 'bool': BOOL, 'list': ('list', UNK), 'set': ('set', UNK)}.get(f.id, UNK)
                return ('dict', UNK, v)
            if isinstance(f, ast.Lambda):
                return ('dict', UNK, ty.T(f.body, env))
            return ('dict', UNK, UNK)
        if name == 'Counter':
            return ('dict', elem(T(a[0])) if a else UNK, INT)
        if name == 'deque':
            return ('list', elem_of(ty, a[0], T(a[0]), env) if a else UNK)
        fail(e, "collections.%s n'est pas traduit" % name)
    if mod == 'heapq':
        if name == 'heappush':
            return NONE
        if name == 'heappop':
            return elem(T(a[0]))
        if name == 'heapify':
            return NONE
        fail(e, "heapq.%s n'est pas traduit" % name)
    if mod == 'dataclasses' and name == 'dataclass':
        return NONE
    fail(e, "%s.%s n'est pas traduit" % (mod, name))


STR_METHODS = {
    'upper': STR, 'lower': STR, 'title': STR, 'capitalize': STR, 'swapcase': STR, 'strip': STR, 'lstrip': STR,
    'rstrip': STR, 'replace': STR, 'center': STR, 'ljust': STR, 'rjust': STR, 'zfill': STR, 'join': STR,
    'removeprefix': STR, 'removesuffix': STR, 'casefold': STR,
    'split': ('list', STR), 'rsplit': ('list', STR), 'splitlines': ('list', STR),
    'find': INT, 'rfind': INT, 'index': INT, 'rindex': INT, 'count': INT,
    'startswith': BOOL, 'endswith': BOOL, 'isdigit': BOOL, 'isalpha': BOOL, 'isalnum': BOOL, 'isspace': BOOL,
    'isupper': BOOL, 'islower': BOOL, 'isnumeric': BOOL, 'isdecimal': BOOL, 'istitle': BOOL, 'isascii': BOOL,
    'partition': ('tuple', (STR, STR, STR)), 'rpartition': ('tuple', (STR, STR, STR)), 'format': STR,
}


def method_type(ty, rt, m, e, env):
    k = kind(rt)
    a = e.args
    if rt == STR:
        if m in STR_METHODS:
            return STR_METHODS[m]
        fail(e, "la méthode %s() d'un texte n'est pas traduite" % m)
    if k == 'list':
        if m in ('append', 'insert', 'extend', 'sort', 'reverse', 'clear', 'remove', 'appendleft'):
            return NONE
        if m in ('pop', 'popleft'):
            return rt[1]
        if m in ('index', 'count'):
            return INT
        if m == 'copy':
            return rt
        fail(e, "la méthode %s() d'une liste n'est pas traduite" % m)
    if k == 'dict':
        if m == 'get':
            if len(a) != 2:
                fail(e, "d.get(k) sans valeur par défaut n'est pas traduit (Clair n'a pas None) : écris d.get(k, 0)")
            try:
                return join(rt[2], ty.T(a[1], env))
            except TypeClash:
                fail(e, "la valeur par défaut de get() n'a pas le type des valeurs")
        if m in ('keys',):
            return ('list', rt[1])
        if m == 'values':
            return ('list', rt[2])
        if m == 'items':
            return ('list', ('tuple', (rt[1], rt[2])))
        if m in ('pop', 'setdefault'):
            return rt[2]
        if m in ('update', 'clear'):
            return NONE
        if m == 'copy':
            return rt
        if m == 'most_common':
            return ('list', ('tuple', (rt[1], rt[2])))
        fail(e, "la méthode %s() d'un dictionnaire n'est pas traduite" % m)
    if k == 'set':
        if m in ('add', 'remove', 'discard', 'clear', 'update'):
            return NONE
        if m in ('union', 'intersection', 'difference', 'symmetric_difference', 'copy'):
            return rt
        if m in ('issubset', 'issuperset', 'isdisjoint'):
            return BOOL
        fail(e, "la méthode %s() d'un ensemble (set) n'est pas traduite" % m)
    if k == 'class':
        c = ty.p.classes[rt[1]]
        meth = c.methods.get(m) or c.statics.get(m)
        if not meth:
            fail(e, "%s n'a pas de méthode %s" % (c.name, m))
        return meth.ret if meth.returns_value else NONE
    if k == 'file':
        if m == 'read':
            return STR
        if m == 'readlines':
            return ('list', STR)
        if m in ('write', 'close'):
            return NONE
        fail(e, "la méthode %s() d'un fichier n'est pas traduite" % m)
    if rt == UNK:
        return UNK
    fail(e, "un %s n'a pas de méthode %s()" % (tname(rt), m))


# ============================================================================================ writing


class Writer:
    """the Clair of the program, written from the tree and the types"""

    def __init__(self, p, ty):
        self.p = p
        self.ty = ty
        self.helpers = {}                   # name -> Clair code
        self.helper_order = []
        self.tmp = 0
        self.pre = []                       # the lines to write before the statement being written
        self.in_fstring = 0

    # --- types of Clair

    def ctype(self, t, node=None):
        t = settle(t)
        if t == INT:
            return 'int'
        if t == FLOAT:
            return 'float'
        if t == BOOL:
            return 'bool'
        if t == STR:
            return 'string'
        k = kind(t)
        if k == 'list':
            return 'list[%s]' % self.ctype(t[1], node)
        if k == 'set':
            self.key_ok(t[1], node, 'un ensemble (set)')
            return 'dict[%s, bool]' % self.ctype(t[1], node)
        if k == 'dict':
            self.key_ok(t[1], node, 'une clé de dictionnaire')
            return 'dict[%s, %s]' % (self.ctype(t[1], node), self.ctype(t[2], node))
        if k == 'tuple':
            return 'tuple[%s]' % ', '.join(self.ctype(x, node) for x in t[1])
        if k == 'class':
            return self.p.classes[t[1]].cname
        fail(node or 0, "le type %s n'a pas d'équivalent en Clair" % tname(t))

    def key_ok(self, t, node, what):
        if t in (INT, STR) or (kind(t) == 'tuple' and all(x in (INT, STR) for x in t[1])):
            return
        fail(node or 0, "%s de type %s n'est pas traduit (seulement int, str, ou un tuple d'eux)" % (what, tname(t)))

    def zero(self, t, node, seen=()):
        t = settle(t)
        if t == INT:
            return '0'
        if t == FLOAT:
            return '0.0'
        if t == BOOL:
            return 'false'
        if t == STR:
            return '""'
        k = kind(t)
        if k in ('list', 'dict', 'set'):
            return '[]' if k == 'list' else '{}'
        if k == 'tuple':
            return '(%s)' % ', '.join(self.zero(x, node, seen) for x in t[1])
        if k == 'class':
            c = self.p.classes[t[1]]
            if t[1] in seen:
                fail(node, "un objet %s qui contient un %s dès sa création n'est pas traduit" % (t[1], t[1]))
            fields = [self.zero_typed(ft, node, seen + (t[1],)) for ft in c.fields.values()]
            return '%s(%s)' % (c.cname, ', '.join(fields))
        fail(node, "pas de valeur de départ pour un %s" % tname(t))

    def zero_typed(self, t, node, seen=()):
        """a zero usable as an argument: [] and {} with their type"""
        k = kind(settle(t))
        if k in ('list', 'dict', 'set'):
            return self.empty(t, node)
        return self.zero(t, node, seen)

    def empty(self, t, node):
        """an empty list or dict where Clair cannot guess its type: a helper that makes it"""
        ct = self.ctype(t, node)
        name = 'py_new_' + self.suffix(t)
        self.helper(name, 'def %s() -> %s {\n    let r: %s = %s\n    return r\n}' % (name, ct, ct, '[]' if kind(t) == 'list' else '{}'))
        return name + '()'

    def suffix(self, t):
        t = settle(t)
        if isinstance(t, str):
            return {'int': 'int', 'float': 'float', 'bool': 'bool', 'str': 'str'}[t]
        k = t[0]
        if k in ('list', 'set'):
            return k + '_' + self.suffix(t[1])
        if k == 'dict':
            return 'dict_%s_%s' % (self.suffix(t[1]), self.suffix(t[2]))
        if k == 'tuple':
            return 'tup_' + '_'.join(self.suffix(x) for x in t[1]) + '_'
        if k == 'class':
            return self.p.classes[t[1]].cname
        return k

    def helper(self, name, code):
        if name not in self.helpers:
            self.helpers[name] = code
            self.helper_order.append(name)
        return name

    def temp(self):
        self.tmp += 1
        return 'py_t%d' % self.tmp

    def T(self, e, env):
        return settle(self.ty.T(e, env)) if self.ty.T(e, env) != NONE else NONE

    # --- texts

    def lit(self, s):
        q = "'" if self.in_fstring else '"'
        out = [q]
        for ch in s:
            o = ord(ch)
            if ch == '\\':
                out.append('\\\\')
            elif ch == q:
                out.append('\\' + q)
            elif ch == '\n':
                out.append('\\n')
            elif ch == '\t':
                out.append('\\t')
            elif ch == '\r':
                out.append('\\r')
            elif o < 0x20 or o == 0x7f:
                out.append('\\x%02x' % o)
            else:
                out.append(ch)
        out.append(q)
        text = ''.join(out)
        if self.in_fstring and ('\\' in text or '{' in text or '}' in text):
            t = self.temp()
            self.in_fstring -= 1
            self.pre.append('let %s = %s' % (t, self.lit(s)))
            self.in_fstring += 1
            return t
        return text

    # --- conversions where Python mixes the types

    def conv(self, code, src, dst, node=None):
        src, dst = settle(src), settle(dst)
        if src == dst or dst == UNK:
            return code
        if src in (INT, BOOL) and dst == FLOAT:
            if code.lstrip('-').isdigit():
                return code + '.0'
            if is_float_literal(code):
                return code
            return 'float(%s)' % code
        if src == BOOL and dst == INT:
            return 'int(%s)' % code
        if kind(src) == kind(dst) == 'list' and src[1] in (INT, BOOL) and dst[1] == FLOAT:
            v = self.temp()
            return '[float(%s) for %s in %s]' % (v, v, code)
        if kind(src) == kind(dst) == 'tuple' and len(src[1]) == len(dst[1]):
            if all(a == b for a, b in zip(src[1], dst[1])):
                return code
            if code.startswith('(') and is_simple_tuple(code):
                return code
            v = self.temp()
            self.pre.append('let %s = %s' % (v, code))
            return '(%s)' % ', '.join(self.conv('%s[%d]' % (v, i), a, b, node) for i, (a, b) in enumerate(zip(src[1], dst[1])))
        if kind(src) == kind(dst) and kind(src) in ('list', 'dict', 'set'):
            return code             # an empty literal written with its expected type
        return code

    # --- names

    def var(self, where, env, node):
        """a variable read or written: local, g.x (a module variable a function reads), x() (a constant)"""
        if where[0] == 'cvar':
            return env.cvars_names.get(where[1]) or self.p.cname(where[1])
        if where[0] == 'self':
            return 'self' if env.fn.kind == 'method' else 'py_self'
        fn, name = where[1], where[2]
        if fn.kind == 'main':
            st = self.globals.get(name)
            if st == 'const':
                return '%s()' % self.const_names[name]
            if st == 'g':
                return 'g.%s' % self.p.cname(name)
        return self.local_names.get((id(fn), name)) or self.p.cname(name)

    # ======================================================================== expressions

    def expr(self, e, env, want=None):
        """the Clair of e; what must be computed before goes into self.pre"""
        m = getattr(self, 'E_' + type(e).__name__, None)
        if not m:
            fail(e, "cette expression n'est pas traduite : %s" % ast.unparse(e)[:60])
        code = m(e, env, want)
        if want is not None and want != UNK and code is not None and \
                not isinstance(e, (ast.List, ast.Dict, ast.Set, ast.Tuple, ast.ListComp, ast.DictComp, ast.SetComp)):
            code = self.conv(code, self.T(e, env), want, e)
        return code

    def E_Constant(self, e, env, want):
        v = e.value
        if isinstance(v, bool):
            return 'true' if v else 'false'
        if isinstance(v, int):
            if v > 9223372036854775807:
                fail(e, "ce nombre est trop grand pour un int de Clair (64 bits)")
            if want == FLOAT:
                return repr(float(v))
            return str(v)
        if isinstance(v, float):
            if v != v:
                return 'math.nan' if self.need_math() else 'math.nan'
            if v in (float('inf'), float('-inf')):
                self.need_math()
                return 'math.inf' if v > 0 else '(-math.inf)'
            r = repr(v)
            return r
        if isinstance(v, str):
            return self.lit(v)
        if v is None:
            fail(e, "None n'est pas traduit ici (Clair n'a pas None)")
        fail(e, "cette valeur n'est pas traduite")

    def need_math(self):
        self.p.uses_math = True
        return True

    def E_Name(self, e, env, want):
        w = self.ty.lookup(e.id, env, e)
        if w[0] in ('var', 'cvar', 'self'):
            return self.var(w, env, e)
        if w[0] == 'classconst':
            return '%s()' % self.class_const(w[1], w[2])
        if w[0] == 'func':
            fn = w[1]
            if fn.uses_g:
                fail(e, "une fonction qui lit les variables du programme, donnée comme valeur, n'est pas traduite")
            return fn.name
        if w[0] == 'builtin' and e.id == '__name__':
            return '"__main__"'
        fail(e, "%s n'est pas une valeur ici" % e.id)

    def E_JoinedStr(self, e, env, want):
        parts = []
        for v in e.values:
            if isinstance(v, ast.Constant):
                s = v.value.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\t', '\\t')
                s = s.replace('{', '{{').replace('}', '}}')
                parts.append(s)
            else:
                parts.append(self.fvalue(v, env))
        return 'f"%s"' % ''.join(parts)

    def fvalue(self, v, env):
        t = self.T(v.value, env)
        conv = {-1: '', 115: '', 114: '!r', 97: None}[v.conversion]
        if conv is None:
            fail(v, "!a dans une f-string n'est pas traduit")
        spec = ''
        if v.format_spec is not None:
            for s in v.format_spec.values:
                if isinstance(s, ast.Constant):
                    spec += s.value.replace('{', '{{').replace('}', '}}')
                else:
                    self.in_fstring += 1
                    spec += '{%s}' % self.expr(s.value, env)
                    self.in_fstring -= 1
        if self.plain_str(t) or (spec and is_num(t)) or (t == STR):
            self.in_fstring += 1
            code = self.expr(v.value, env)
            self.in_fstring -= 1
        else:
            # an object, a set...: its Python str() first, then the format of a text
            self.in_fstring += 1
            code = self.pystr(self.expr(v.value, env), t, v, repr_=(conv == '!r'))
            self.in_fstring -= 1
            conv = ''
        return '{%s%s%s}' % (code, conv, (':' + spec) if spec else '')

    def plain_str(self, t):
        """str() of Clair writes t as Python does (numbers, texts, lists, dicts, tuples of them)"""
        t = settle(t)
        if t in (INT, FLOAT, BOOL, STR):
            return True
        k = kind(t)
        if k == 'list':
            return self.plain_str(t[1])
        if k == 'dict':
            return t[1] in (INT, STR) and self.plain_str(t[2])
        if k == 'tuple':
            return all(self.plain_str(x) for x in t[1])
        return False

    def pystr(self, code, t, node, repr_=False):
        """Python's str(x) (or repr(x)) of a value of type t"""
        t = settle(t)
        if t == STR:
            return 'repr(%s)' % code if repr_ else code
        if self.plain_str(t):
            return 'str(%s)' % code
        name = 'py_%s_%s' % ('repr' if repr_ else 'str', self.suffix(t))
        if name in self.helpers:
            return '%s(%s)' % (name, code)
        k = kind(t)
        ct = self.ctype(t, node)
        if k == 'class':
            c = self.p.classes[t[1]]
            m = c.methods.get('__repr__' if repr_ else '__str__') or c.methods.get('__repr__') or c.methods.get('__str__')
            if not m:
                fail(node, "afficher un objet %s sans méthode __str__ n'est pas traduit (Python écrit son adresse)" % c.name)
            return '%s.%s()' % (code, m.name)
        self.helper(name, '')          # taken first: a list of lists of objects calls itself
        if k == 'list':
            body = ('def %s(xs: %s) -> string {\n    let parts: list[string] = []\n    for x in xs {\n'
                    '        parts.append(%s)\n    }\n    return "[" + ", ".join(parts) + "]"\n}'
                    % (name, ct, self.pystr('x', t[1], node, True)))
        elif k == 'set':
            order = 'sorted(s)' if t[1] in (INT,) else 's'
            body = ('def %s(s: %s) -> string {\n    if len(s) == 0 {\n        return "set()"\n    }\n'
                    '    let parts: list[string] = []\n    for x in %s {\n        parts.append(%s)\n    }\n'
                    '    return "{" + ", ".join(parts) + "}"\n}' % (name, ct, order, self.pystr('x', t[1], node, True)))
        elif k == 'dict':
            body = ('def %s(d: %s) -> string {\n    let parts: list[string] = []\n    for k, v in d.items() {\n'
                    '        parts.append(%s + ": " + %s)\n    }\n    return "{" + ", ".join(parts) + "}"\n}'
                    % (name, ct, self.pystr('k', t[1], node, True), self.pystr('v', t[2], node, True)))
        elif k == 'tuple':
            inner = ' + ", " + '.join(self.pystr('t[%d]' % i, x, node, True) for i, x in enumerate(t[1]))
            if len(t[1]) == 1:
                inner += ' + ","'
            body = 'def %s(t: %s) -> string {\n    return "(" + %s + ")"\n}' % (name, ct, inner)
        else:
            fail(node, "afficher un %s n'est pas traduit" % tname(t))
        self.helpers[name] = body
        return '%s(%s)' % (name, code)

    def E_List(self, e, env, want):
        t = settle(self.ty.T(e, env))
        target = want if want is not None and kind(want) == 'list' else t
        et = target[1]
        if not e.elts:
            return '[]' if want is not None else self.empty(target, e)
        return '[%s]' % ', '.join(self.expr(x, env, et) for x in e.elts)

    def E_Tuple(self, e, env, want):
        ts = want[1] if want is not None and kind(want) == 'tuple' and len(want[1]) == len(e.elts) else [None] * len(e.elts)
        if len(e.elts) == 1:
            fail(e, "un tuple d'un seul élément n'est pas traduit")
        return '(%s)' % ', '.join(self.expr(x, env, w) for x, w in zip(e.elts, ts))

    def E_Dict(self, e, env, want):
        t = settle(self.ty.T(e, env))
        target = want if want is not None and kind(want) == 'dict' else t
        if not e.keys:
            return '{}' if want is not None else self.empty(target, e)
        if kind(target[1]) == 'tuple':
            v = self.temp()
            self.pre.append('let %s: %s = {}' % (v, self.ctype(target, e)))
            for a, b in zip(e.keys, e.values):
                self.pre.append('%s[%s] = %s' % (v, self.expr(a, env, target[1]), self.expr(b, env, target[2])))
            return v
        return '{%s}' % ', '.join('%s: %s' % (self.expr(a, env, target[1]), self.expr(b, env, target[2]))
                                  for a, b in zip(e.keys, e.values))

    def E_Set(self, e, env, want):
        t = settle(self.ty.T(e, env))
        target = want if want is not None and kind(want) == 'set' else t
        if kind(target[1]) == 'tuple':
            v = self.temp()
            self.pre.append('let %s: %s = {}' % (v, self.ctype(target, e)))
            for a in e.elts:
                self.pre.append('%s[%s] = true' % (v, self.expr(a, env, target[1])))
            return v
        return '{%s}' % ', '.join('%s: true' % self.expr(a, env, target[1]) for a in e.elts)

    # --- operators

    def E_BinOp(self, e, env, want):
        a, b = self.T(e.left, env), self.T(e.right, env)
        t = self.T(e, env)
        op = e.op
        if kind(a) == 'class':
            return self.dunder(e.left, op, e.right, env, e)
        if isinstance(op, ast.Mod) and a == STR:
            return self.percent_format(e, env)
        if is_num(a) and is_num(b):
            return self.arith(op, e.left, e.right, a, b, t, env, e)
        L = self.expr(e.left, env)
        R = self.expr(e.right, env)
        if isinstance(op, ast.Add):
            if a == STR:
                return '(%s + %s)' % (L, R)
            if kind(a) == 'list':
                return self.list_concat(L, R, t, e)
            if kind(a) == 'tuple':
                l, r = self.bind_simple(L), self.bind_simple(R)
                parts = ['%s[%d]' % (l, i) for i in range(len(a[1]))] + ['%s[%d]' % (r, i) for i in range(len(b[1]))]
                return '(%s)' % ', '.join(parts)
        if isinstance(op, ast.Mult):
            if a == STR or kind(a) == 'list':
                return '(%s * %s)' % (L, self.conv(R, b, INT))
            return '(%s * %s)' % (R, self.conv(L, a, INT))
        if kind(a) == 'set':
            return self.set_op(op, L, R, t, e)
        fail(e, "cette opération n'est pas traduite")

    def bind_simple(self, code):
        if is_simple(code):
            return code
        v = self.temp()
        self.pre.append('let %s = %s' % (v, code))
        return v

    def arith(self, op, left, right, a, b, t, env, e):
        """+ - * / // % ** of numbers, as Python computes them"""
        flt = FLOAT in (a, b)
        if isinstance(op, ast.Div):
            L = self.expr(left, env, FLOAT)
            R = self.expr(right, env, FLOAT)
            if is_nonzero_literal(right):
                return '(%s / %s)' % (L, R)
            name = 'py_div' if flt else 'py_idiv'      # the message of Python: float division by zero, or not
            self.helper(name, 'def %s(a: float, b: float) -> float {\n    if b == 0.0 {\n'
                              '        raise ZeroDivisionError("%sdivision by zero")\n    }\n    return a / b\n}'
                        % (name, 'float ' if flt else ''))
            return '%s(%s, %s)' % (name, L, R)
        want = FLOAT if flt else INT
        L = self.expr(left, env, want)
        R = self.expr(right, env, want)
        if isinstance(op, (ast.Add, ast.Sub, ast.Mult)):
            return '(%s %s %s)' % (L, op_text(op), R)
        if isinstance(op, ast.FloorDiv):
            if flt:
                self.need_math()
                self.helper('py_ffdiv', 'def py_ffdiv(a: float, b: float) -> float {\n    if b == 0.0 {\n'
                                        '        raise ZeroDivisionError("float floor division by zero")\n    }\n'
                                        '    return math.floor(a / b)\n}')
                return 'py_ffdiv(%s, %s)' % (L, R)
            if self.nonneg(left, env) and is_positive_literal(right):
                return '(%s / %s)' % (L, R)
            self.helper('py_fdiv', 'def py_fdiv(a: int, b: int) -> int {\n    if b == 0 {\n'
                                   '        raise ZeroDivisionError("integer division or modulo by zero")\n    }\n    let q = a / b\n'
                                   '    if a % b != 0 and ((a < 0) != (b < 0)) {\n        q -= 1\n    }\n    return q\n}')
            return 'py_fdiv(%s, %s)' % (L, R)
        if isinstance(op, ast.Mod):
            if flt:
                self.helper('py_fmod', 'def py_fmod(a: float, b: float) -> float {\n    if b == 0.0 {\n'
                                       '        raise ZeroDivisionError("float modulo by zero")\n    }\n    let r = a % b\n'
                                       '    if r != 0.0 and ((r < 0.0) != (b < 0.0)) {\n        r += b\n    }\n    return r\n}')
                return 'py_fmod(%s, %s)' % (L, R)
            if self.nonneg(left, env) and is_positive_literal(right):
                return '(%s %% %s)' % (L, R)
            self.helper('py_mod', 'def py_mod(a: int, b: int) -> int {\n    if b == 0 {\n'
                                  '        raise ZeroDivisionError("integer modulo by zero")\n    }\n    let r = a % b\n'
                                  '    if r != 0 and ((r < 0) != (b < 0)) {\n        r += b\n    }\n    return r\n}')
            return 'py_mod(%s, %s)' % (L, R)
        if isinstance(op, ast.Pow):
            ca, cb = const_int(left), const_int(right)
            if t == INT and ca is not None and cb is not None and cb >= 0 and abs(ca) > 1 and cb * abs(ca).bit_length() > 70:
                if not -2 ** 63 <= ca ** cb < 2 ** 63:
                    fail(e, "%d ** %d est trop grand pour un int de Clair (64 bits)" % (ca, cb))
            if t == FLOAT:
                L = self.conv(L, want, FLOAT)
                R = self.conv(R, want, FLOAT)
                if isinstance(right, ast.Constant) and right.value == 2 and is_simple(L):
                    return '(%s * %s)' % (L, L)
                if isinstance(right, ast.Constant) and right.value == 0.5:
                    return 'sqrt(%s)' % L
                return 'pow(%s, %s)' % (L, R)
            self.helper('py_ipow', 'def py_ipow(a: int, b: int) -> int {\n    let r = 1\n    let x = a\n    let n = b\n'
                                   '    while n > 0 {\n        if n % 2 == 1 {\n            r *= x\n        }\n'
                                   '        x *= x\n        n = n / 2\n    }\n    return r\n}')
            if isinstance(right, ast.Constant) and right.value == 2 and is_simple(L):
                return '(%s * %s)' % (L, L)
            return 'py_ipow(%s, %s)' % (L, R)
        if isinstance(op, (ast.BitAnd, ast.BitOr, ast.BitXor, ast.LShift, ast.RShift)):
            if a == b == BOOL and isinstance(op, (ast.BitAnd, ast.BitOr)):
                return '(%s %s %s)' % (L, 'and' if isinstance(op, ast.BitAnd) else 'or', R)
            if a == b == BOOL:
                return '(%s != %s)' % (L, R)
            L = self.conv(L, a, INT)
            R = self.conv(R, b, INT)
            return '(%s %s %s)' % (L, op_text(op), R)
        fail(e, "l'opération %s n'est pas traduite" % op_text(op))

    def nonneg(self, e, env):
        """e is surely >= 0 (then // and % are those of C): len(), a positive number, i of range(n)"""
        if isinstance(e, ast.Constant) and isinstance(e.value, int):
            return e.value >= 0
        if isinstance(e, ast.Call) and isinstance(e.func, ast.Name) and e.func.id in ('len', 'abs', 'ord'):
            return True
        if isinstance(e, ast.Name) and e.id in getattr(env, 'nonneg', ()):
            return True
        if isinstance(e, ast.BinOp) and isinstance(e.op, (ast.Add, ast.Mult)):
            return self.nonneg(e.left, env) and self.nonneg(e.right, env)
        return False

    def list_concat(self, L, R, t, node):
        name = 'py_cat_' + self.suffix(t)
        ct = self.ctype(t, node)
        self.helper(name, 'def %s(a: %s, b: %s) -> %s {\n    let r = a[:]\n    for x in b {\n        r.append(x)\n'
                          '    }\n    return r\n}' % (name, ct, ct, ct))
        return '%s(%s, %s)' % (name, L, R)

    def set_op(self, op, L, R, t, node):
        ct = self.ctype(t, node)
        what = {ast.BitOr: 'union', ast.BitAnd: 'inter', ast.Sub: 'diff', ast.BitXor: 'symdiff'}.get(type(op))
        if not what:
            fail(node, "cette opération sur des ensembles n'est pas traduite")
        return self.set_helper(what, ct, t) + '(%s, %s)' % (L, R)

    def set_helper(self, what, ct, t):
        name = 'py_set_%s_%s' % (what, self.suffix(t))
        bodies = {
            'union': 'let r: %s = {}\n    for x in a {\n        r[x] = true\n    }\n    for x in b {\n        r[x] = true\n    }',
            'inter': 'let r: %s = {}\n    for x in a {\n        if x in b {\n            r[x] = true\n        }\n    }',
            'diff': 'let r: %s = {}\n    for x in a {\n        if not (x in b) {\n            r[x] = true\n        }\n    }',
            'symdiff': 'let r: %s = {}\n    for x in a {\n        if not (x in b) {\n            r[x] = true\n        }\n    }\n'
                       '    for x in b {\n        if not (x in a) {\n            r[x] = true\n        }\n    }',
        }
        self.helper(name, 'def %s(a: %s, b: %s) -> %s {\n    %s\n    return r\n}' % (name, ct, ct, ct, bodies[what] % ct))
        return name

    def dunder(self, left, op, right, env, e):
        t = self.T(left, env)
        c = self.p.classes[t[1]]
        names = {ast.Add: '__add__', ast.Sub: '__sub__', ast.Mult: '__mul__', ast.Div: '__truediv__',
                 ast.FloorDiv: '__floordiv__', ast.Mod: '__mod__'}
        m = c.methods.get(names.get(type(op), ''))
        if not m:
            fail(e, "%s n'a pas de méthode %s" % (c.name, names.get(type(op), '?')))
        return '%s.%s(%s)' % (self.expr(left, env), m.name, self.expr(right, env, m.vars.get(m.params[0], UNK)))

    def E_UnaryOp(self, e, env, want):
        t = self.T(e.operand, env)
        if isinstance(e.op, ast.Not):
            return '(not %s)' % self.truth(e.operand, env)
        if isinstance(e.op, ast.USub):
            if kind(t) == 'class':
                c = self.p.classes[t[1]]
                m = c.methods.get('__neg__')
                if not m:
                    fail(e, "%s n'a pas de méthode __neg__" % c.name)
                return '%s.%s()' % (self.expr(e.operand, env), m.name)
            code = self.expr(e.operand, env, INT if t == BOOL else None)
            if want == FLOAT and t in (INT, BOOL):
                code = self.conv(code, INT, FLOAT)
            return '(-%s)' % code
        if isinstance(e.op, ast.UAdd):
            return self.expr(e.operand, env, INT if t == BOOL else None)
        return '(~%s)' % self.expr(e.operand, env, INT)

    def truth(self, e, env):
        """the condition of Python: a number is true when it is not 0, a text or a list when it is not empty"""
        t = self.T(e, env)
        code = self.expr(e, env)
        return self.truth_of(code, t, e)

    def truth_of(self, code, t, node):
        t = settle(t)
        if t == BOOL:
            return code
        if t == INT:
            return '(%s != 0)' % code
        if t == FLOAT:
            return '(%s != 0.0)' % code
        if t == STR or kind(t) in ('list', 'dict', 'set'):
            return '(len(%s) > 0)' % code
        if kind(t) == 'tuple':
            return 'true' if t[1] else 'false'
        if kind(t) == 'class':
            c = self.p.classes[t[1]]
            if '__len__' in c.methods:
                return '(%s.%s() > 0)' % (code, c.methods['__len__'].name)
            if '__bool__' in c.methods:
                return '%s.%s()' % (code, c.methods['__bool__'].name)
            return 'true'
        fail(node, "la vérité d'un %s n'est pas traduite" % tname(t))

    def E_BoolOp(self, e, env, want):
        t = self.T(e, env)
        isand = isinstance(e.op, ast.And)
        # the parts after the first are computed only when needed: their pre must stay behind the test
        codes = []
        lazy = False
        for i, x in enumerate(e.values):
            saved = self.pre
            self.pre = []
            c = self.truth(x, env) if t == BOOL else self.expr(x, env, t)
            mine = self.pre
            self.pre = saved
            if i == 0:
                self.pre.extend(mine)
            elif mine:
                lazy = True
            codes.append((c, mine, x))
        if t == BOOL and not lazy:
            return '(%s)' % (' and ' if isand else ' or ').join(c for c, _, _ in codes)
        # a and b of values (not bools), or a part that needs lines first: a variable and ifs
        v = self.temp()
        first = codes[0][0]
        self.pre.append('let %s: %s = %s' % (v, self.ctype(t, e), first))
        lines = []
        depth = 0
        for c, mine, x in codes[1:]:
            test = self.truth_of(v, t, e)
            lines.append('    ' * depth + 'if %s {' % (test if isand else '(not %s)' % test))
            depth += 1
            for line in mine:
                lines.append('    ' * depth + line)
            lines.append('    ' * depth + '%s = %s' % (v, c))
        for d in range(depth, 0, -1):
            lines.append('    ' * (d - 1) + '}')
        self.pre.extend(lines)
        return v

    def E_Compare(self, e, env, want):
        parts = []
        left = e.left
        lcode = None
        for i, (op, right) in enumerate(zip(e.ops, e.comparators)):
            if isinstance(op, (ast.Is, ast.IsNot)) and isinstance(right, ast.Constant) and right.value is None:
                # x is None: a value of Clair is always there (None is None: true)
                same = isinstance(left, ast.Constant) and left.value is None
                parts.append('true' if same == isinstance(op, ast.Is) else 'false')
                left = right
                lcode = None
                continue
            if lcode is None:
                lcode = self.expr(left, env)
            if i < len(e.ops) - 1:
                # a < b < c: b is computed once
                saved = self.pre
                self.pre = []
                rcode = self.expr(right, env)
                mine = self.pre
                self.pre = saved
                if mine:
                    fail(e, "une comparaison enchaînée avec un calcul au milieu n'est pas traduite : coupe-la avec and")
                if not is_simple(rcode):
                    rv = self.temp()
                    self.pre.append('let %s = %s' % (rv, rcode))
                    rcode = rv
            else:
                rcode = None
            parts.append(self.compare(op, left, right, lcode, rcode, env, e))
            left = right
            lcode = rcode
        if len(parts) == 1:
            return parts[0]
        return '(%s)' % ' and '.join(parts)

    def compare(self, op, left, right, lcode, rcode, env, e):
        a, b = self.T(left, env), self.T(right, env)
        if isinstance(op, (ast.Is, ast.IsNot)):
            if isinstance(right, ast.Constant) and right.value is None:
                # x is None of a value of Clair: never (a value of Clair is always there)
                return 'false' if isinstance(op, ast.Is) else 'true'
            fail(e, "is entre deux objets n'est pas traduit (seulement x is None)")
        if isinstance(op, (ast.In, ast.NotIn)):
            neg = isinstance(op, ast.NotIn)
            if isinstance(right, ast.Call) and isinstance(right.func, ast.Name) and right.func.id == 'range' \
                    and self.ty.lookup_soft('range', env) == ('builtin', 'range') and len(right.args) <= 2:
                x = self.bind_simple(lcode)
                lo = self.expr(right.args[0], env) if len(right.args) == 2 else '0'
                hi = self.expr(right.args[-1], env)
                test = '(%s >= %s and %s < %s)' % (x, lo, x, hi)
                return '(not %s)' % test if neg else test
            if rcode is None:
                rcode = self.expr(right, env)
            bt = settle(b)
            if kind(bt) == 'class':
                c = self.p.classes[bt[1]]
                m = c.methods.get('__contains__')
                if not m:
                    fail(e, "in sur un objet %s sans __contains__" % c.name)
                test = '%s.%s(%s)' % (rcode, m.name, lcode)
            elif kind(bt) == 'tuple':
                x = self.bind_simple(lcode)
                y = self.bind_simple(rcode)
                test = '(%s)' % ' or '.join('%s == %s[%d]' % (x, y, i) for i in range(len(bt[1]))) if bt[1] else 'false'
            else:
                ek = elem(bt) if bt != STR else STR
                lcode = self.conv(lcode, a, ek)
                test = '(%s in %s)' % (lcode, rcode)
            return '(not %s)' % test if neg else test
        if rcode is None:
            rcode = self.expr(right, env)
        sym = {ast.Eq: '==', ast.NotEq: '!=', ast.Lt: '<', ast.LtE: '<=', ast.Gt: '>', ast.GtE: '>='}[type(op)]
        sa, sb = settle(a), settle(b)
        if kind(sa) == 'class':
            c = self.p.classes[sa[1]]
            names = {'==': '__eq__', '!=': '__ne__', '<': '__lt__', '<=': '__le__', '>': '__gt__', '>=': '__ge__'}
            m = c.methods.get(names[sym])
            if m:
                return '%s.%s(%s)' % (lcode, m.name, rcode)
            if sym == '!=' and '__eq__' in c.methods:
                return '(not %s.%s(%s))' % (lcode, c.methods['__eq__'].name, rcode)
            fail(e, "comparer deux objets %s (%s) sans méthode %s n'est pas traduit" % (c.name, sym, names[sym]))
        if sym in ('==', '!=') and isinstance(left, ast.BinOp) and isinstance(left.op, ast.Mod) and \
                isinstance(right, ast.Constant) and right.value == 0 and settle(self.T(left.left, env)) == INT and \
                settle(self.T(left.right, env)) == INT:
            # x % n == 0: the sign of the remainder does not matter
            return '((%s %% %s) %s 0)' % (self.expr(left.left, env), self.expr(left.right, env), sym)
        if is_num(sa) and is_num(sb):
            if sa == BOOL and sb != BOOL:
                lcode = 'int(%s)' % lcode
            if sb == BOOL and sa != BOOL:
                rcode = 'int(%s)' % rcode
            return '(%s %s %s)' % (lcode, sym, rcode)
        if kind(sa) in ('list', 'dict', 'set') and sym in ('==', '!='):
            if sa != sb and kind(sa) == kind(sb):
                try:
                    sa = join(sa, sb)
                except TypeClash:
                    return 'false' if sym == '==' else 'true'
            name = self.eq_helper(sa, e)
            test = '%s(%s, %s)' % (name, lcode, rcode)
            return test if sym == '==' else '(not %s)' % test
        if kind(sa) == 'list' and sym in ('<', '<=', '>', '>='):
            fail(e, "comparer deux listes avec %s n'est pas traduit" % sym)
        if sa != sb and not (is_num(sa) and is_num(sb)):
            if sym in ('==', '!='):
                return 'false' if sym == '==' else 'true'
        return '(%s %s %s)' % (lcode, sym, rcode)

    def eq_helper(self, t, node):
        """== of two lists, dicts, sets: as Python, element by element"""
        name = 'py_eq_' + self.suffix(t)
        if name in self.helpers:
            return name
        ct = self.ctype(t, node)
        k = kind(t)
        self.helper(name, '')
        if k == 'list':
            inner = 'a[i] == b[i]' if self.plain_eq(t[1]) else '%s(a[i], b[i])' % self.eq_helper(t[1], node)
            body = ('def %s(a: %s, b: %s) -> bool {\n    if len(a) != len(b) {\n        return false\n    }\n'
                    '    for i in range(len(a)) {\n        if not (%s) {\n            return false\n        }\n    }\n'
                    '    return true\n}' % (name, ct, ct, inner))
        elif k in ('dict', 'set'):
            vt = t[2] if k == 'dict' else BOOL
            inner = 'v == b[k]' if self.plain_eq(vt) else '%s(v, b[k])' % self.eq_helper(vt, node)
            body = ('def %s(a: %s, b: %s) -> bool {\n    if len(a) != len(b) {\n        return false\n    }\n'
                    '    for k, v in a.items() {\n        if not (k in b) {\n            return false\n        }\n'
                    '        if not (%s) {\n            return false\n        }\n    }\n    return true\n}' % (name, ct, ct, inner))
        else:
            fail(node, "== entre deux %s n'est pas traduit" % tname(t))
        self.helpers[name] = body
        return name

    def plain_eq(self, t):
        t = settle(t)
        return t in (INT, FLOAT, BOOL, STR) or (kind(t) == 'tuple' and all(self.plain_eq(x) for x in t[1]))

    def E_IfExp(self, e, env, want):
        t = self.T(e, env)
        test = self.truth(e.test, env)
        v = self.temp()
        branches = []
        for x in (e.body, e.orelse):
            saved = self.pre
            self.pre = []
            c = self.expr(x, env, t)
            branches.append((self.pre, c))
            self.pre = saved
        if not branches[0][0] and not branches[1][0] and is_simple(branches[0][1]) and is_simple(branches[1][1]) \
                and t in (INT, FLOAT, BOOL, STR):
            # both sides are values: one let, then an if
            self.pre.append('let %s = %s' % (v, branches[1][1]))
            self.pre.append('if %s {' % test)
            self.pre.append('    %s = %s' % (v, branches[0][1]))
            self.pre.append('}')
            return v
        self.pre.append('let %s: %s = %s' % (v, self.ctype(t, e), self.zero_typed(t, e)))
        self.pre.append('if %s {' % test)
        for line in branches[0][0]:
            self.pre.append('    ' + line)
        self.pre.append('    %s = %s' % (v, branches[0][1]))
        self.pre.append('} else {')
        for line in branches[1][0]:
            self.pre.append('    ' + line)
        self.pre.append('    %s = %s' % (v, branches[1][1]))
        self.pre.append('}')
        return v

    def E_Lambda(self, e, env, want):
        return self.lambda_code(e, env, want)

    def lambda_code(self, e, env, types):
        names = [a.arg for a in e.args.args]
        if e.args.defaults or e.args.vararg or e.args.kwarg:
            fail(e, "cette lambda n'est pas traduite")
        if not isinstance(types, (list, tuple)) or len(types) != len(names):
            fail(e, "une lambda n'est traduite que pour key=, map() et filter()")
        le = env.with_vars(dict(zip(names, types)))
        saved = self.pre
        self.pre = []
        body = self.expr(e.body, le)
        if self.pre:
            fail(e, "cette lambda est trop compliquée pour Clair : écris une fonction (def)")
        self.pre = saved
        return 'lambda %s: %s' % (', '.join(self.p.cname(n) for n in names), body)

    # --- comprehensions

    def E_ListComp(self, e, env, want):
        return self.comprehension(e, env, 'list')

    def E_GeneratorExp(self, e, env, want):
        return self.comprehension(e, env, 'list')

    def E_SetComp(self, e, env, want):
        return self.comprehension(e, env, 'set')

    def E_DictComp(self, e, env, want):
        return self.comprehension(e, env, 'dict')

    def comprehension(self, e, env, what):
        t = self.T(e, env)
        # [x * 2 for x in xs if x > 0] as Clair writes it, when it can
        if what == 'list' and len(e.generators) == 1 and isinstance(e.generators[0].target, ast.Name):
            g = e.generators[0]
            saved = self.pre
            self.pre = []
            it, itt = self.iterable(g.iter, env)
            if settle(itt) == STR or kind(settle(itt)) == 'tuple':
                it = self.as_list(g.iter, env) if settle(itt) == STR else it      # the characters, as a list
            names = {g.target.id: elem_of(self.ty, g.iter, self.ty.T(g.iter, env), env)}
            ce = env.with_vars(names)
            if self.range_nonneg(g.iter, env):
                ce.nonneg.add(g.target.id)
            var = self.fresh_cvar(g.target.id, env)
            ce.cvars_names[g.target.id] = var
            inner_pre = []
            conds = []
            for c in g.ifs:
                self.pre = []
                conds.append(self.truth(c, ce))
                inner_pre += self.pre
            self.pre = []
            body = self.expr(e.elt, ce, t[1])
            inner_pre += self.pre
            outer = saved
            self.pre = outer
            if not inner_pre:
                cond = (' if ' + ' and '.join(conds)) if conds else ''
                return '[%s for %s in %s%s]' % (body, var, it, cond)
        # the other ones: a loop that fills a variable
        v = self.temp()
        self.pre.append('let %s: %s = %s' % (v, self.ctype(t, e), '[]' if what == 'list' else '{}'))
        lines, ce = self.comp_loops(e.generators, env, 0)
        depth = len([l for l in lines if l.endswith('{')])
        saved = self.pre
        self.pre = []
        if what == 'dict':
            k = self.expr(e.key, ce, t[1])
            val = self.expr(e.value, ce, t[2])
            last = '%s[%s] = %s' % (v, k, val)
        elif what == 'set':
            last = '%s[%s] = true' % (v, self.expr(e.elt, ce, t[1]))
        else:
            last = '%s.append(%s)' % (v, self.expr(e.elt, ce, t[1]))
        body_pre = self.pre
        self.pre = saved
        self.pre.extend(lines)
        for line in body_pre + [last]:
            self.pre.append('    ' * depth + line)
        for d in range(depth, 0, -1):
            self.pre.append('    ' * (d - 1) + '}')
        return v

    def comp_loops(self, generators, env, depth):
        lines = []
        names = {}
        ce = env
        for g in generators:
            saved = self.pre
            self.pre = []
            it, itt = self.iterable(g.iter, ce)
            for line in self.pre:
                lines.append('    ' * depth + line)
            self.pre = saved
            et = elem_of(self.ty, g.iter, self.ty.T(g.iter, ce), ce)
            new = {}
            self.ty.bind(g.target, et, new, g)
            names.update(new)
            ce2 = ce.with_vars(new)
            target = self.for_target(g.target, ce2, cvar=True)
            lines.append('    ' * depth + 'for %s in %s {' % (target, it))
            depth += 1
            ce = ce2
            for c in g.ifs:
                saved = self.pre
                self.pre = []
                test = self.truth(c, ce)
                for line in self.pre:
                    lines.append('    ' * depth + line)
                self.pre = saved
                lines.append('    ' * depth + 'if %s {' % test)
                depth += 1
        return lines, ce

    def fresh_cvar(self, name, env):
        """the variable of a comprehension: renamed when the function already has one with this name"""
        c = self.p.cname(name)
        if name in env.fn.locals or name in self.p.main.locals or name in env.cvars:
            self.tmp += 1
            return '%s_%d' % (c, self.tmp)
        return c

    def for_target(self, target, env, cvar=False):
        if isinstance(target, ast.Name):
            if cvar:
                c = self.fresh_cvar(target.id, env)
                env.cvars_names[target.id] = c
                return c
            return self.p.cname(target.id)
        if isinstance(target, (ast.Tuple, ast.List)):
            if any(not isinstance(x, ast.Name) for x in target.elts):
                fail(target, "for (a, (b, c)) in ... n'est pas traduit")
            return ', '.join(self.for_target(x, env, cvar) for x in target.elts)
        fail(target, "cette variable de boucle n'est pas traduite")

    def range_nonneg(self, it, env):
        if isinstance(it, ast.Call) and isinstance(it.func, ast.Name) and it.func.id == 'range':
            a = it.args
            if len(a) == 1:
                return True
            if len(a) >= 2 and self.nonneg(a[0], env) and (len(a) == 2 or is_positive_literal(a[2])):
                return True
        return False

    def iterable(self, it, env):
        """what goes after for x in: range(...), a list, the keys of a dict, d.items(), enumerate()..."""
        t = settle(self.ty.T(it, env))
        if isinstance(it, ast.Call) and isinstance(it.func, ast.Name) and self.ty.lookup_soft(it.func.id, env) == ('builtin', it.func.id):
            n = it.func.id
            a = it.args
            if n == 'range':
                if not 1 <= len(a) <= 3:
                    fail(it, "range() prend 1 à 3 valeurs")
                return 'range(%s)' % ', '.join(self.expr(x, env, INT) for x in a), t
            if n == 'enumerate':
                start = None
                for k in it.keywords:
                    if k.arg == 'start':
                        start = k.value
                if len(a) == 2:
                    start = a[1]
                inner, _ = self.iterable(a[0], env)
                if start is not None:
                    # enumerate(xs, 1): Clair's enumerate counts from 0 ; zip(range(1, ...), xs) counts as Python
                    s = self.bind_simple(self.expr(start, env, INT))
                    seq = self.bind_simple(self.as_list(a[0], env))
                    v = self.temp()
                    return 'zip([%s for %s in range(%s, %s + len(%s))], %s)' % (v, v, s, s, seq, seq), t
                return 'enumerate(%s)' % self.as_list(a[0], env), t
            if n == 'zip':
                return 'zip(%s)' % ', '.join(self.as_list(x, env) for x in a), t
            if n == 'reversed':
                return '%s[::-1]' % self.as_list(a[0], env), t
            if n == 'sorted':
                return self.expr(it, env), t
        if kind(t) == 'set':
            code = self.expr(it, env)
            return ('sorted(%s)' % code if settle(t[1]) == INT else code), t
        if kind(t) == 'tuple':
            et = settle(elem(t))
            if et == UNK or not t[1]:
                fail(it, "for sur un tuple dont les éléments n'ont pas le même type n'est pas traduit")
            if isinstance(it, ast.Tuple):
                return '[%s]' % ', '.join(self.expr(x, env, et) for x in it.elts), t
            v = self.bind_simple(self.expr(it, env))
            return '[%s]' % ', '.join(self.conv('%s[%d]' % (v, i), x, et) for i, x in enumerate(t[1])), t
        if kind(t) == 'file':
            fail(it, "for ligne in fichier : écris for ligne in f.readlines()")
        return self.expr(it, env), t

    def as_list(self, e, env):
        """a value that Clair can give to zip(), enumerate(), len(): a list (a text, a range: made a list)"""
        t = settle(self.ty.T(e, env))
        if kind(t) == 'range':
            it, _ = self.iterable(e, env)
            v = self.temp()
            return '[%s for %s in %s]' % (v, v, it)
        if t == STR:
            self.helper('py_chars', 'def py_chars(s: string) -> list[string] {\n    let r: list[string] = []\n'
                                    '    for c in s {\n        r.append(c)\n    }\n    return r\n}')
            return 'py_chars(%s)' % self.expr(e, env)
        if kind(t) == 'dict':
            return '%s.keys()' % self.expr(e, env)
        if kind(t) == 'set':
            code = self.expr(e, env)
            return 'sorted(%s)' % code if settle(t[1]) == INT else '%s.keys()' % code
        if isinstance(e, ast.Call) and isinstance(e.func, ast.Name) and e.func.id in ('enumerate', 'zip', 'reversed') \
                and self.ty.lookup_soft(e.func.id, env) == ('builtin', e.func.id):
            it, _ = self.iterable(e, env)
            if e.func.id != 'enumerate' or it.startswith('zip('):
                return it
            seq = self.bind_simple(self.as_list(e.args[0], env))
            v = self.temp()
            return 'zip([%s for %s in range(len(%s))], %s)' % (v, v, seq, seq)
        return self.expr(e, env)

    # --- subscripts and attributes

    def E_Subscript(self, e, env, want):
        t = settle(self.ty.T(e.value, env))
        base = self.expr(e.value, env)
        sl = e.slice
        if kind(t) == 'class':
            c = self.p.classes[t[1]]
            m = c.methods.get('__getitem__')
            if not m:
                fail(e, "%s n'a pas de méthode __getitem__" % c.name)
            return '%s.%s(%s)' % (base, m.name, self.expr(sl, env))
        if isinstance(sl, ast.Slice):
            if kind(t) == 'tuple':
                lo, hi = const_int(sl.lower), const_int(sl.upper)
                idx = range(len(t[1]))[slice(lo, hi)]
                b = self.bind_simple(base)
                return '(%s)' % ', '.join('%s[%d]' % (b, i) for i in idx)
            parts = [self.expr(x, env, INT) if x is not None else '' for x in (sl.lower, sl.upper)]
            if sl.step is not None:
                return '%s[%s:%s:%s]' % (base, parts[0], parts[1], self.expr(sl.step, env, INT))
            return '%s[%s:%s]' % (base, parts[0], parts[1])
        if kind(t) == 'dict':
            dd = self.defaultdict_of(e.value, env)
            key = self.expr(sl, env, t[1])
            if dd is not None and isinstance(e.ctx, ast.Load):
                return self.dd_read(base, key, t, dd, e, env)
            return '%s[%s]' % (base, key)
        if kind(t) == 'tuple':
            i = const_int(sl)
            if i is None:
                code = self.expr(sl, env, INT)
                return self.tuple_index(base, code, t, e)
            return '%s[%d]' % (base, i if i >= 0 else len(t[1]) + i)
        return '%s[%s]' % (base, self.expr(sl, env, INT))

    def tuple_index(self, base, code, t, e):
        """t[i] with i computed, in a tuple whose elements have the same type"""
        b = self.bind_simple(base)
        i = self.bind_simple(code)
        v = self.temp()
        et = elem(t)
        self.pre.append('let %s = %s[0]' % (v, b))
        for k in range(1, len(t[1])):
            self.pre.append('if %s == %d or %s == %d {' % (i, k, i, k - len(t[1])))
            self.pre.append('    %s = %s[%d]' % (v, b, k))
            self.pre.append('}')
        return v

    def defaultdict_of(self, e, env):
        if isinstance(e, ast.Name):
            w = self.ty.lookup_soft(e.id, env)
            if w and w[0] == 'var':
                return self.p.defaultdicts.get((id(w[1]), w[2]))
        return None

    def dd_zero(self, dd, t, node, env):
        if isinstance(dd, str):
            if dd in ('int', 'float', 'str', 'bool'):
                return self.zero(t[2], node)
            return self.zero_typed(t[2], node)
        return self.expr(dd, env, t[2])

    def dd_read(self, base, key, t, dd, e, env):
        """d[k] of a defaultdict: the default when k is missing (put into d when it is a list or a set)"""
        if isinstance(dd, str) and dd in ('int', 'float', 'str', 'bool'):
            return '%s.get(%s, %s)' % (base, key, self.zero(t[2], e))
        k = self.bind_simple(key)
        self.pre.append('if not (%s in %s) {' % (k, base))
        self.pre.append('    %s[%s] = %s' % (base, k, self.dd_zero(dd, t, e, env)))
        self.pre.append('}')
        return '%s[%s]' % (base, k)

    def E_Attribute(self, e, env, want):
        base = e.value
        if isinstance(base, ast.Name):
            w = self.ty.lookup_soft(base.id, env)
            if w and w[0] == 'import' and w[1] == 'module':
                if w[2] == 'math' and e.attr in MATH_CONST:
                    self.need_math()
                    return MATH_CONST[e.attr]
                if w[2] == 'sys' and e.attr == 'maxsize':
                    return '9223372036854775807'
                fail(e, "%s.%s n'est pas traduit" % (base.id, e.attr))
            if w and w[0] == 'class' and e.attr in w[1].consts:
                return '%s()' % self.class_const(w[1], e.attr)
        t = settle(self.ty.T(base, env))
        if kind(t) == 'class' and e.attr not in self.p.classes[t[1]].fields and e.attr in self.p.classes[t[1]].consts:
            return '%s()' % self.class_const(self.p.classes[t[1]], e.attr)
        if kind(t) == 'class':
            return '%s.%s' % (self.expr(base, env), self.p.cname(e.attr) if False else field_name(e.attr))
        fail(e, "%s n'est pas traduit" % ast.unparse(e))

    # --- calls

    def E_Call(self, e, env, want):
        f = e.func
        if isinstance(f, ast.Name):
            w = self.ty.lookup(f.id, env, f)
            if w[0] == 'func':
                return self.user_call(w[1], e, env)
            if w[0] == 'class':
                return self.construct(w[1], e, env)
            if w[0] == 'builtin':
                return self.builtin(f.id, e, env, want)
            if w[0] == 'import' and w[1] == 'from':
                return self.module(w[2], w[3], e, env, want)
        if isinstance(f, ast.Attribute):
            if isinstance(f.value, ast.Name):
                w = self.ty.lookup_soft(f.value.id, env)
                if w and w[0] == 'import' and w[1] == 'module':
                    return self.module(w[2], f.attr, e, env, want)
                if w and w[0] == 'class' and f.attr in w[1].statics:
                    return self.user_call(w[1].statics[f.attr], e, env)
            return self.method(f.value, f.attr, e, env, want)
        fail(e, "cet appel n'est pas traduit")

    def args_for(self, fn, e, env):
        """the values of a call, in the order of the parameters, converted to their types"""
        given = {}
        for name, a in zip(fn.params, e.args):
            given[name] = a
        for k in e.keywords:
            given[k.arg] = k.value
        out = []
        missing = False
        for name in fn.params:
            if name in given:
                code = self.expr(given[name], env, settle(fn.vars.get(name, UNK)))
                if missing:
                    out.append('%s=%s' % (self.p.cname(name), code))
                else:
                    out.append(code)
            else:
                missing = True
        return out

    def user_call(self, fn, e, env):
        args = self.args_for(fn, e, env)
        if fn.uses_g:
            args = ['g'] + args
        return '%s(%s)' % (fn.name, ', '.join(args))

    def construct(self, c, e, env):
        if c.exception:
            fail(e, "une erreur se lance avec raise")
        if c.dataclass:
            names = [x[0] for x in c.dc_fields]
            given = dict(zip(names, e.args))
            for k in e.keywords:
                given[k.arg] = k.value
            vals = []
            for name, ann, dflt in c.dc_fields:
                ft = settle(c.fields[name])
                if name in given:
                    vals.append(self.expr(given[name], env, ft))
                elif dflt is not None:
                    vals.append(self.expr(dflt, Env(self.p.main), ft))
                else:
                    fail(e, "il manque le champ %s de %s" % (name, c.name))
            return '%s(%s)' % (c.cname, ', '.join(vals))
        if not c.init:
            return self.zero(('class', c.name), e)
        args = self.args_for(c.init, e, env)
        if c.direct:
            return '%s(%s)' % (c.cname, ', '.join(args))
        if c.init.uses_g:
            args = ['g'] + args
        return '%s(%s)' % (c.init.name, ', '.join(args))

    def method(self, obj, m, e, env, want):
        t = settle(self.ty.T(obj, env))
        k = kind(t)
        if k == 'class':
            c = self.p.classes[t[1]]
            meth = c.methods.get(m)
            if meth is None and m in c.statics:
                return self.user_call(c.statics[m], e, env)
            args = self.args_for(meth, e, env)
            if meth.uses_g:
                args = ['g'] + args
            return '%s.%s(%s)' % (self.expr(obj, env), meth.name, ', '.join(args))
        if t == STR:
            return self.str_method(obj, m, e, env)
        if k == 'list':
            return self.list_method(obj, m, e, env, t)
        if k == 'dict':
            return self.dict_method(obj, m, e, env, t)
        if k == 'set':
            return self.set_method(obj, m, e, env, t)
        if k == 'file':
            return self.file_method(obj, m, e, env)
        fail(e, "la méthode %s() n'est pas traduite ici" % m)

    def str_method(self, obj, m, e, env):
        s = self.expr(obj, env)
        a = e.args
        if m == 'format':
            return self.str_format(obj, e, env)
        if m == 'join':
            arg = a[0]
            at = settle(self.ty.T(arg, env))
            if elem(at) != STR:
                fail(e, "join() d'une liste qui n'est pas de textes (Python refuse aussi)")
            return '%s.join(%s)' % (s, self.as_list(arg, env))
        if m in ('startswith', 'endswith') and a and isinstance(a[0], ast.Tuple):
            x = self.bind_simple(s)
            return '(%s)' % ' or '.join('%s.%s(%s)' % (x, m, self.expr(p, env)) for p in a[0].elts)
        if m == 'casefold':
            m = 'lower'
        if m == 'split' and not a and e.keywords:
            fail(e, "split() avec des arguments nommés n'est pas traduit")
        if m == 'count' and len(a) > 1:
            fail(e, "count(x, début, fin) n'est pas traduit")
        if m == 'isdecimal':
            m = 'isdigit'
        if m == 'isascii':
            self.helper('py_isascii', 'def py_isascii(s: string) -> bool {\n    for c in s {\n        if ord(c) > 127 {\n'
                                      '            return false\n        }\n    }\n    return true\n}')
            return 'py_isascii(%s)' % s
        args = [self.expr(x, env) for x in a]
        if e.keywords:
            fail(e, "%s() avec des arguments nommés n'est pas traduit" % m)
        return '%s.%s(%s)' % (s, m, ', '.join(args))

    def list_method(self, obj, m, e, env, t):
        a = e.args
        et = t[1]
        if m in ('append', 'pop', 'clear', 'insert', 'sort'):
            if m == 'sort':
                kws = []
                for k in e.keywords:
                    if k.arg == 'key':
                        kws.append('key=%s' % self.key_func(k.value, et, env))
                    elif k.arg == 'reverse':
                        kws.append('reverse=%s' % self.truth(k.value, env))
                return '%s.sort(%s)' % (self.expr(obj, env), ', '.join(kws))
            if m == 'insert':
                return '%s.insert(%s, %s)' % (self.expr(obj, env), self.expr(a[0], env, INT), self.expr(a[1], env, et))
            args = [self.expr(x, env, et if m == 'append' else INT) for x in a]
            return '%s.%s(%s)' % (self.expr(obj, env), m, ', '.join(args))
        if m == 'popleft':
            return '%s.pop(0)' % self.expr(obj, env)
        if m == 'appendleft':
            return '%s.insert(0, %s)' % (self.expr(obj, env), self.expr(a[0], env, et))
        if m == 'copy':
            return '%s[:]' % self.expr(obj, env)
        if m == 'extend':
            return self.extend(obj, a[0], env, t)
        ct = self.ctype(t, e)
        ect = self.ctype(et, e)
        suf = self.suffix(t)
        eq = 'xs[i] == x' if self.plain_eq(et) else '%s(xs[i], x)' % self.eq_helper(et, e)
        if m == 'index':
            name = 'py_index_' + suf
            self.helper(name, 'def %s(xs: %s, x: %s) -> int {\n    for i in range(len(xs)) {\n        if %s {\n'
                              '            return i\n        }\n    }\n    raise ValueError("x not in list")\n}'
                        % (name, ct, ect, eq))
            return '%s(%s, %s)' % (name, self.expr(obj, env), self.expr(a[0], env, et))
        if m == 'count':
            name = 'py_count_' + suf
            self.helper(name, 'def %s(xs: %s, x: %s) -> int {\n    let n = 0\n    for i in range(len(xs)) {\n'
                              '        if %s {\n            n += 1\n        }\n    }\n    return n\n}' % (name, ct, ect, eq))
            return '%s(%s, %s)' % (name, self.expr(obj, env), self.expr(a[0], env, et))
        if m == 'remove':
            name = 'py_remove_' + suf
            self.helper(name, 'def %s(xs: %s, x: %s) {\n    for i in range(len(xs)) {\n        if %s {\n'
                              '            xs.pop(i)\n            return\n        }\n    }\n'
                              '    raise ValueError("list.remove(x): x not in list")\n}' % (name, ct, ect, eq))
            return '%s(%s, %s)' % (name, self.expr(obj, env), self.expr(a[0], env, et))
        if m == 'reverse':
            name = 'py_reverse_' + suf
            self.helper(name, 'def %s(xs: %s) {\n    let i = 0\n    let j = len(xs) - 1\n    while i < j {\n'
                              '        let x = xs[i]\n        xs[i] = xs[j]\n        xs[j] = x\n        i += 1\n'
                              '        j -= 1\n    }\n}' % (name, ct))
            return '%s(%s)' % (name, self.expr(obj, env))
        fail(e, "la méthode %s() d'une liste n'est pas traduite" % m)

    def extend(self, obj, other, env, t):
        """xs.extend(ys), xs += ys: a loop of appends (over a copy: xs.extend(xs) doubles xs as in Python)"""
        target = self.expr(obj, env)
        src = self.as_list(other, env)
        ot = settle(self.ty.T(other, env))
        v = self.temp()
        if is_simple(src) and kind(ot) == 'list':
            src = '%s[:]' % src
        self.pre.append('for %s in %s {' % (v, src))
        self.pre.append('    %s.append(%s)' % (target, self.conv(v, elem(ot) if ot != STR else STR, t[1])))
        self.pre.append('}')
        return None

    def dict_method(self, obj, m, e, env, t):
        a = e.args
        d = self.expr(obj, env)
        if m == 'get':
            return '%s.get(%s, %s)' % (d, self.expr(a[0], env, t[1]), self.expr(a[1], env, t[2]))
        if m in ('keys', 'values', 'items'):
            return '%s.%s()' % (d, m)
        if m == 'pop':
            if len(a) == 2:
                return '%s.pop(%s, %s)' % (d, self.expr(a[0], env, t[1]), self.expr(a[1], env, t[2]))
            return '%s.pop(%s)' % (d, self.expr(a[0], env, t[1]))
        if m == 'clear':
            return '%s.clear()' % d
        if m == 'setdefault':
            x = self.bind_simple(d)
            k = self.bind_simple(self.expr(a[0], env, t[1]))
            self.pre.append('if not (%s in %s) {' % (k, x))
            self.pre.append('    %s[%s] = %s' % (x, k, self.expr(a[1], env, t[2])))
            self.pre.append('}')
            return '%s[%s]' % (x, k)
        if m == 'update':
            x = self.bind_simple(d)
            o = self.bind_simple(self.expr(a[0], env, t))
            k, v = self.temp(), self.temp()
            self.pre.append('for %s, %s in %s.items() {' % (k, v, o))
            self.pre.append('    %s[%s] = %s' % (x, k, v))
            self.pre.append('}')
            return None
        if m == 'copy':
            name = 'py_copy_' + self.suffix(t)
            ct = self.ctype(t, e)
            self.helper(name, 'def %s(d: %s) -> %s {\n    let r: %s = {}\n    for k, v in d.items() {\n'
                              '        r[k] = v\n    }\n    return r\n}' % (name, ct, ct, ct))
            return '%s(%s)' % (name, d)
        if m == 'most_common':
            name = 'py_most_common_' + self.suffix(t)
            ct = self.ctype(t, e)
            it = self.ctype(('list', ('tuple', (t[1], t[2]))), e)
            self.helper(name, 'def %s(d: %s, n: int) -> %s {\n    let r = sorted(d.items(), key=lambda p: p[1], reverse=true)\n'
                              '    if n >= 0 and n < len(r) {\n        return r[0:n]\n    }\n    return r\n}' % (name, ct, it))
            return '%s(%s, %s)' % (name, d, self.expr(a[0], env, INT) if a else '-1')
        fail(e, "la méthode %s() d'un dictionnaire n'est pas traduite" % m)

    def set_method(self, obj, m, e, env, t):
        a = e.args
        s = self.expr(obj, env)
        et = t[1]
        if m == 'add':
            return '%s[%s] = true' % (s, self.expr(a[0], env, et))
        if m == 'remove':
            return '%s.pop(%s)' % (s, self.expr(a[0], env, et))
        if m == 'discard':
            return '%s.pop(%s, false)' % (s, self.expr(a[0], env, et))
        if m == 'clear':
            return '%s.clear()' % s
        if m == 'update':
            x = self.bind_simple(s)
            v = self.temp()
            self.pre.append('for %s in %s {' % (v, self.as_list(a[0], env)))
            self.pre.append('    %s[%s] = true' % (x, v))
            self.pre.append('}')
            return None
        ct = self.ctype(t, e)
        if m in ('union', 'intersection', 'difference', 'symmetric_difference'):
            what = {'union': 'union', 'intersection': 'inter', 'difference': 'diff', 'symmetric_difference': 'symdiff'}[m]
            other = self.expr(a[0], env, t)
            return '%s(%s, %s)' % (self.set_helper(what, ct, t), s, other)
        if m == 'copy':
            return '%s(%s, %s)' % (self.set_helper('union', ct, t), s, self.empty(t, e))
        if m in ('issubset', 'issuperset', 'isdisjoint'):
            name = 'py_set_%s_%s' % (m, self.suffix(t))
            if m == 'issubset':
                body = 'for x in a {\n        if not (x in b) {\n            return false\n        }\n    }\n    return true'
            elif m == 'issuperset':
                body = 'for x in b {\n        if not (x in a) {\n            return false\n        }\n    }\n    return true'
            else:
                body = 'for x in a {\n        if x in b {\n            return false\n        }\n    }\n    return true'
            self.helper(name, 'def %s(a: %s, b: %s) -> bool {\n    %s\n}' % (name, ct, ct, body))
            return '%s(%s, %s)' % (name, s, self.expr(a[0], env, t))
        fail(e, "la méthode %s() d'un ensemble n'est pas traduite" % m)

    def file_method(self, obj, m, e, env):
        info = self.files.get(obj.id) if isinstance(obj, ast.Name) else None
        if not info:
            fail(e, "ce fichier n'est pas traduit (seulement with open(...) as f)")
        path, mode, buf = info
        if m == 'read':
            if mode != 'r':
                fail(e, "read() d'un fichier ouvert en écriture")
            return 'read_text(%s)' % path
        if m == 'readlines':
            name = self.helper('py_readlines', 'def py_readlines(path: string) -> list[string] {\n'
                                               '    let text = read_text(path)\n    let lines: list[string] = []\n'
                                               '    let start = 0\n    for i in range(len(text)) {\n'
                                               '        if text[i] == "\\n" {\n            lines.append(text[start:i + 1])\n'
                                               '            start = i + 1\n        }\n    }\n    if start < len(text) {\n'
                                               '        lines.append(text[start:])\n    }\n    return lines\n}')
            return '%s(%s)' % (name, path)
        if m == 'write':
            if mode == 'r':
                fail(e, "write() d'un fichier ouvert en lecture")
            self.pre.append('%s = %s + %s' % (buf, buf, self.expr(e.args[0], env, STR)))
            return None
        if m == 'close':
            return None
        fail(e, "la méthode %s() d'un fichier n'est pas traduite" % m)

    def key_func(self, k, et, env):
        """key=... of sorted, sort, min, max: a lambda, a function, len, str.lower, d.get"""
        if isinstance(k, ast.Lambda):
            return self.lambda_code(k, env, [et])
        if isinstance(k, ast.Name):
            w = self.ty.lookup(k.id, env, k)
            if w[0] == 'func':
                if w[1].uses_g:
                    v = self.temp()
                    return 'lambda %s: %s(g, %s)' % (v, w[1].name, v)
                return w[1].name
            if w[0] == 'builtin' and k.id in ('len', 'abs', 'str', 'int', 'float'):
                v = self.temp()
                return 'lambda %s: %s(%s)' % (v, k.id, v)
        if isinstance(k, ast.Attribute) and isinstance(k.value, ast.Name) and k.value.id == 'str':
            v = self.temp()
            return 'lambda %s: %s.%s()' % (v, v, 'lower' if k.attr == 'casefold' else k.attr)
        if isinstance(k, ast.Attribute) and k.attr == 'get':
            dt = settle(self.ty.T(k.value, env))
            if kind(dt) == 'dict':
                v = self.temp()
                return 'lambda %s: %s[%s]' % (v, self.expr(k.value, env), v)
        fail(k, "cette fonction key= n'est pas traduite")

    def builtin(self, name, e, env, want):
        a = e.args
        kw = {k.arg: k.value for k in e.keywords}
        T = lambda x: settle(self.ty.T(x, env))
        if name == 'print':
            return self.print_call(e, env)
        if name == 'len':
            t = T(a[0])
            if kind(t) == 'tuple':
                return str(len(t[1]))
            if kind(t) == 'range':
                r = a[0]
                if len(r.args) == 1:
                    return 'max(0, %s)' % self.expr(r.args[0], env, INT)
                return 'len(%s)' % self.as_list(a[0], env)
            if kind(t) == 'class':
                c = self.p.classes[t[1]]
                m = c.methods.get('__len__')
                if not m:
                    fail(e, "len() d'un objet %s sans __len__" % c.name)
                return '%s.%s()' % (self.expr(a[0], env), m.name)
            return 'len(%s)' % self.expr(a[0], env)
        if name == 'str':
            if not a:
                return '""'
            return self.pystr(self.expr(a[0], env), T(a[0]), e)
        if name == 'repr':
            return self.pystr(self.expr(a[0], env), T(a[0]), e, repr_=True)
        if name == 'int':
            if not a:
                return '0'
            if len(a) == 2:
                return self.int_base(a, env, e)
            t = T(a[0])
            if t == INT:
                return self.expr(a[0], env)
            if t not in (FLOAT, STR, BOOL):
                fail(e, "int() d'un %s n'est pas traduit" % tname(t))
            return 'int(%s)' % self.expr(a[0], env)
        if name == 'float':
            if not a:
                return '0.0'
            t = T(a[0])
            if t == FLOAT:
                return self.expr(a[0], env)
            if t == STR and isinstance(a[0], ast.Constant):
                v = a[0].value.strip().lower()
                if v in ('inf', '+inf', 'infinity'):
                    self.need_math()
                    return 'math.inf'
                if v in ('-inf', '-infinity'):
                    self.need_math()
                    return '(-math.inf)'
            return 'float(%s)' % self.expr(a[0], env)
        if name == 'bool':
            if not a:
                return 'false'
            return self.truth(a[0], env)
        if name == 'abs':
            t = T(a[0])
            if kind(t) == 'class':
                c = self.p.classes[t[1]]
                m = c.methods.get('__abs__')
                if not m:
                    fail(e, "abs() d'un objet %s sans __abs__" % c.name)
                return '%s.%s()' % (self.expr(a[0], env), m.name)
            return 'abs(%s)' % self.expr(a[0], env, INT if t == BOOL else None)
        if name in ('min', 'max'):
            return self.minmax(name, e, env)
        if name == 'sum':
            t = self.ty.T(e, env)
            it = self.as_list(a[0], env) if not isinstance(a[0], (ast.ListComp, ast.GeneratorExp)) else self.expr(a[0], env)
            et = elem_of(self.ty, a[0], self.ty.T(a[0], env), env)
            if settle(et) == BOOL:
                v = self.temp()
                it = '[int(%s) for %s in %s]' % (v, v, it)
            if settle(et) == INT and settle(t) == FLOAT:
                v = self.temp()
                it = '[float(%s) for %s in %s]' % (v, v, it)
            code = 'sum(%s)' % it
            if len(a) > 1:
                code = '(%s + %s)' % (self.expr(a[1], env, t), code)
            return code
        if name == 'sorted':
            t = settle(self.ty.T(e, env))
            seq = self.as_list(a[0], env)
            kws = []
            for k in e.keywords:
                if k.arg == 'key':
                    kws.append('key=%s' % self.key_func(k.value, t[1], env))
                elif k.arg == 'reverse':
                    kws.append('reverse=%s' % self.truth(k.value, env))
            return 'sorted(%s)' % ', '.join([seq] + kws)
        if name == 'reversed':
            return '%s[::-1]' % self.as_list(a[0], env)
        if name == 'list':
            if not a:
                return self.empty(settle(self.ty.T(e, env)), e) if want is None else '[]'
            t = T(a[0])
            if kind(t) == 'list' and not isinstance(a[0], ast.Call):
                return '%s[:]' % self.expr(a[0], env)
            code = self.as_list(a[0], env)
            if is_simple(code) and kind(t) == 'list':
                return '%s[:]' % code
            return code
        if name == 'set':
            t = settle(self.ty.T(e, env))
            if not a:
                return self.empty(t, e) if want is None else '{}'
            v = self.temp()
            x = self.temp()
            self.pre.append('let %s: %s = {}' % (v, self.ctype(t, e)))
            self.pre.append('for %s in %s {' % (x, self.as_list(a[0], env)))
            self.pre.append('    %s[%s] = true' % (v, x))
            self.pre.append('}')
            return v
        if name == 'dict':
            t = settle(self.ty.T(e, env))
            if not a and not e.keywords:
                return self.empty(t, e) if want is None else '{}'
            v = self.temp()
            self.pre.append('let %s: %s = {}' % (v, self.ctype(t, e)))
            if e.keywords:
                for k in e.keywords:
                    self.pre.append('%s[%s] = %s' % (v, self.lit(k.arg), self.expr(k.value, env, t[2])))
                return v
            src = T(a[0])
            k1, v1 = self.temp(), self.temp()
            if kind(src) == 'dict':
                self.pre.append('for %s, %s in %s.items() {' % (k1, v1, self.expr(a[0], env)))
            else:
                self.pre.append('for %s, %s in %s {' % (k1, v1, self.as_list(a[0], env)))
            self.pre.append('    %s[%s] = %s' % (v, k1, v1))
            self.pre.append('}')
            return v
        if name == 'tuple':
            return self.expr(a[0], env)
        if name in ('enumerate', 'zip'):
            return self.as_list(e, env)
        if name == 'range':
            return self.as_list(e, env)
        if name in ('map', 'filter'):
            et = elem_of(self.ty, a[1], self.ty.T(a[1], env), env)
            seq = self.as_list(a[1], env)
            v = self.temp()
            names = {}
            if name == 'map':
                call = self.apply(a[0], v, et, env, e)
                return '[%s for %s in %s]' % (call, v, seq)
            return '[%s for %s in %s if %s]' % (v, v, seq, self.truth_of(self.apply(a[0], v, et, env, e),
                                                                           apply_type(self.ty, a[0], [et], env, e), e))
        if name in ('any', 'all'):
            seq = self.expr(a[0], env) if isinstance(a[0], (ast.ListComp, ast.GeneratorExp)) else self.as_list(a[0], env)
            et = settle(elem_of(self.ty, a[0], self.ty.T(a[0], env), env))
            v = self.temp()
            if et != BOOL:
                seq = '[%s for %s in %s]' % (self.truth_of(v, et, e), v, seq)
            if name == 'any':
                self.helper('py_any', 'def py_any(xs: list[bool]) -> bool {\n    for x in xs {\n        if x {\n'
                                      '            return true\n        }\n    }\n    return false\n}')
            else:
                self.helper('py_all', 'def py_all(xs: list[bool]) -> bool {\n    for x in xs {\n        if not x {\n'
                                      '            return false\n        }\n    }\n    return true\n}')
            return 'py_%s(%s)' % (name, seq)
        if name == 'round':
            t = T(a[0])
            if len(a) == 1 or (len(a) == 2 and isinstance(a[1], ast.Constant) and a[1].value is None):
                if t == INT:
                    return self.expr(a[0], env)
                self.need_math()
                self.helper('py_round', 'def py_round(x: float) -> int {\n    let f = math.floor(x)\n    let d = x - f\n'
                                        '    let r = int(f)\n    if d > 0.5 or (d == 0.5 and r % 2 != 0) {\n        r += 1\n    }\n'
                                        '    return r\n}')
                return 'py_round(%s)' % self.expr(a[0], env, FLOAT)
            if t == INT:
                n = const_int(a[1])
                if n is not None and n >= 0:
                    return self.expr(a[0], env)
                fail(e, "round(n, d) d'un entier avec d négatif n'est pas traduit")
            self.helper('py_round_n', 'def py_round_n(x: float, n: int) -> float {\n'
                                      '    return float(format(x, "." + str(n) + "f"))\n}')
            return 'py_round_n(%s, %s)' % (self.expr(a[0], env, FLOAT), self.expr(a[1], env, INT))
        if name == 'divmod':
            x = self.bind_simple(self.expr(a[0], env))
            y = self.bind_simple(self.expr(a[1], env))
            fake = ast.BinOp(left=ast.Name(id='__x'), op=ast.FloorDiv(), right=ast.Name(id='__y'))
            t = settle(self.ty.T(e, env))[1][0]
            ta, tb = T(a[0]), T(a[1])
            q = self.arith_codes(ast.FloorDiv(), x, y, ta, tb, t, a[0], a[1], env, e)
            r = self.arith_codes(ast.Mod(), x, y, ta, tb, t, a[0], a[1], env, e)
            return '(%s, %s)' % (q, r)
        if name == 'pow':
            if len(a) == 3:
                self.helper('py_powmod', 'def py_powmod(a: int, b: int, m: int) -> int {\n    let r = 1 % m\n'
                                         '    let x = a % m\n    if x < 0 {\n        x += m\n    }\n    let n = b\n'
                                         '    while n > 0 {\n        if n % 2 == 1 {\n            r = r * x % m\n        }\n'
                                         '        x = x * x % m\n        n = n / 2\n    }\n    return r\n}')
                return 'py_powmod(%s)' % ', '.join(self.expr(x, env, INT) for x in a)
            return self.expr(ast.copy_location(ast.BinOp(left=a[0], op=ast.Pow(), right=a[1]), e), env)
        if name in ('chr', 'ord'):
            return '%s(%s)' % (name, self.expr(a[0], env, INT if name == 'chr' else STR))
        if name in ('hex', 'bin', 'oct'):
            spec = {'hex': ('x', '0x'), 'bin': ('b', '0b'), 'oct': ('o', '0o')}[name]
            hname = 'py_' + name
            self.helper(hname, 'def %s(n: int) -> string {\n    if n < 0 {\n        return "-%s" + format(-n, "%s")\n'
                               '    }\n    return "%s" + format(n, "%s")\n}' % (hname, spec[1], spec[0], spec[1], spec[0]))
            return '%s(%s)' % (hname, self.expr(a[0], env, INT))
        if name == 'input':
            if a:
                return 'input(%s)' % self.expr(a[0], env, STR)
            return 'input()'
        if name == 'isinstance':
            t = T(a[0])
            kinds = a[1].elts if isinstance(a[1], ast.Tuple) else [a[1]]
            names = {'int': INT, 'float': FLOAT, 'str': STR, 'bool': BOOL, 'list': 'list', 'dict': 'dict',
                     'set': 'set', 'tuple': 'tuple'}
            ok = False
            for k in kinds:
                if isinstance(k, ast.Name):
                    want_t = names.get(k.id, k.id)
                    if want_t == t or want_t == kind(t) or (kind(t) == 'class' and t[1] == k.id) or \
                            (want_t == INT and t == BOOL):
                        ok = True
            return 'true' if ok else 'false'
        if name == 'format':
            if len(a) == 1:
                return self.pystr(self.expr(a[0], env), T(a[0]), e)
            return 'format(%s, %s)' % (self.expr(a[0], env), self.expr(a[1], env, STR))
        if name in EXCEPTIONS:
            fail(e, "une erreur se lance avec raise")
        if name == 'open':
            fail(e, "open() n'est traduit que dans with open(...) as f")
        fail(e, "%s() n'est pas traduit" % name)

    def arith_codes(self, op, x, y, ta, tb, t, a0, a1, env, e):
        fake_l = ast.Name(id='__x')
        fake_r = ast.Name(id='__y')
        flt = FLOAT in (ta, tb)
        X = self.conv(x, ta, FLOAT if flt else INT)
        Y = self.conv(y, tb, FLOAT if flt else INT)
        if isinstance(op, ast.FloorDiv):
            if flt:
                self.need_math()
                self.helper('py_ffdiv', 'def py_ffdiv(a: float, b: float) -> float {\n    if b == 0.0 {\n'
                                        '        raise ZeroDivisionError("float floor division by zero")\n    }\n'
                                        '    return math.floor(a / b)\n}')
                return 'py_ffdiv(%s, %s)' % (X, Y)
            self.helper('py_fdiv', 'def py_fdiv(a: int, b: int) -> int {\n    if b == 0 {\n'
                                   '        raise ZeroDivisionError("integer division or modulo by zero")\n    }\n    let q = a / b\n'
                                   '    if a % b != 0 and ((a < 0) != (b < 0)) {\n        q -= 1\n    }\n    return q\n}')
            return 'py_fdiv(%s, %s)' % (X, Y)
        if flt:
            self.helper('py_fmod', 'def py_fmod(a: float, b: float) -> float {\n    if b == 0.0 {\n'
                                   '        raise ZeroDivisionError("float modulo by zero")\n    }\n    let r = a % b\n'
                                   '    if r != 0.0 and ((r < 0.0) != (b < 0.0)) {\n        r += b\n    }\n    return r\n}')
            return 'py_fmod(%s, %s)' % (X, Y)
        self.helper('py_mod', 'def py_mod(a: int, b: int) -> int {\n    if b == 0 {\n'
                              '        raise ZeroDivisionError("integer modulo by zero")\n    }\n    let r = a % b\n'
                              '    if r != 0 and ((r < 0) != (b < 0)) {\n        r += b\n    }\n    return r\n}')
        return 'py_mod(%s, %s)' % (X, Y)

    def int_base(self, a, env, e):
        b = const_int(a[1])
        if b not in (2, 8, 16):
            fail(e, "int(texte, base) n'est traduit que pour les bases 2, 8 et 16")
        self.helper('py_int_base', 'def py_int_base(s: string, b: int) -> int {\n    let t = s.strip().lower()\n'
                                   '    let neg = false\n    if t.startswith("-") {\n        neg = true\n        t = t[1:]\n    }\n'
                                   '    if (b == 16 and t.startswith("0x")) or (b == 2 and t.startswith("0b")) or (b == 8 and t.startswith("0o")) {\n'
                                   '        t = t[2:]\n    }\n    let n = 0\n    if len(t) == 0 {\n'
                                   '        raise ValueError("invalid literal for int() with base " + str(b) + ": " + repr(s))\n    }\n'
                                   '    for c in t {\n        let d = "0123456789abcdef".find(c)\n        if d < 0 or d >= b {\n'
                                   '            raise ValueError("invalid literal for int() with base " + str(b) + ": " + repr(s))\n'
                                   '        }\n        n = n * b + d\n    }\n    if neg {\n        return -n\n    }\n    return n\n}')
        return 'py_int_base(%s, %d)' % (self.expr(a[0], env, STR), b)

    def apply(self, f, x, et, env, e):
        if isinstance(f, ast.Lambda):
            names = [a.arg for a in f.args.args]
            le = env.with_vars({names[0]: et})
            le.cvars_names[names[0]] = x
            saved = self.pre
            self.pre = []
            code = self.expr(f.body, le)
            if self.pre:
                fail(f, "cette lambda est trop compliquée pour Clair : écris une fonction (def)")
            self.pre = saved
            return code
        if isinstance(f, ast.Name):
            w = self.ty.lookup(f.id, env, f)
            if w[0] == 'func':
                return '%s(%s%s)' % (w[1].name, 'g, ' if w[1].uses_g else '', self.conv(x, et, w[1].vars.get(w[1].params[0], UNK)))
            if w[0] == 'builtin':
                if f.id in ('int', 'float', 'abs', 'len', 'chr', 'ord'):
                    if f.id == 'int' and settle(et) == INT:
                        return x
                    if f.id == 'float' and settle(et) == FLOAT:
                        return x
                    return '%s(%s)' % (f.id, x)
                if f.id == 'str':
                    return self.pystr(x, et, e)
                if f.id == 'bool':
                    return self.truth_of(x, et, e)
            if w[0] == 'class':
                return '%s(%s)' % (self.p.classes[f.id].init.name if self.p.classes[f.id].init and not self.p.classes[f.id].direct
                                   else self.p.classes[f.id].cname, x)
        if isinstance(f, ast.Attribute) and isinstance(f.value, ast.Name) and f.value.id == 'str':
            return '%s.%s()' % (x, f.attr)
        fail(e, "cette fonction donnée à map() ou filter() n'est pas traduite")

    def minmax(self, name, e, env):
        a = e.args
        kw = {k.arg: k.value for k in e.keywords}
        t = settle(self.ty.T(e, env))
        if 'default' in kw:
            seq = self.bind_simple(self.as_list(a[0], env))
            v = self.temp()
            self.pre.append('let %s = %s' % (v, self.expr(kw['default'], env, t)))
            self.pre.append('if len(%s) > 0 {' % seq)
            rest = ', key=%s' % self.key_func(kw['key'], t, env) if 'key' in kw else ''
            self.pre.append('    %s = %s(%s%s)' % (v, name, seq, rest))
            self.pre.append('}')
            return v
        if len(a) == 1:
            seq = self.as_list(a[0], env) if not isinstance(a[0], (ast.ListComp, ast.GeneratorExp)) else self.expr(a[0], env)
            if 'key' in kw:
                return '%s(%s, key=%s)' % (name, seq, self.key_func(kw['key'], t, env))
            if is_num(t) or t == STR:
                return '%s(%s)' % (name, seq)
            return '%s(%s, key=lambda py_x: py_x)' % (name, seq)
        codes = [self.expr(x, env, t) for x in a]
        if 'key' in kw:
            return '%s([%s], key=%s)' % (name, ', '.join(codes), self.key_func(kw['key'], t, env))
        if is_num(t):
            code = codes[0]
            for c in codes[1:]:
                code = '%s(%s, %s)' % (name, code, c)
            return code
        return '%s([%s])' % (name, ', '.join(codes))

    def module(self, mod, name, e, env, want=None):
        a = e.args
        if mod == 'math':
            self.need_math()
            if name in ('floor', 'ceil', 'trunc'):
                t = settle(self.ty.T(a[0], env))
                if t in (INT, BOOL):
                    return self.expr(a[0], env, INT)
                return 'int(math.%s(%s))' % (name, self.expr(a[0], env, FLOAT))
            if name in MATH_FLOAT:
                if name == 'fsum':
                    return 'sum(%s)' % self.conv(self.as_list(a[0], env), settle(self.ty.T(a[0], env)), ('list', FLOAT))
                if name == 'dist':
                    fail(e, "math.dist n'est pas traduit")
                if name == 'log' and len(a) == 2:
                    return '(math.log(%s) / math.log(%s))' % (self.expr(a[0], env, FLOAT), self.expr(a[1], env, FLOAT))
                return 'math.%s(%s)' % (name, ', '.join(self.expr(x, env, FLOAT) for x in a))
            if name == 'pow':
                return 'pow(%s, %s)' % (self.expr(a[0], env, FLOAT), self.expr(a[1], env, FLOAT))
            if name in ('gcd', 'lcm'):
                self.helper('py_gcd', 'def py_gcd(a: int, b: int) -> int {\n    let x = abs(a)\n    let y = abs(b)\n'
                                      '    while y != 0 {\n        let r = x % y\n        x = y\n        y = r\n    }\n    return x\n}')
                if name == 'lcm':
                    self.helper('py_lcm', 'def py_lcm(a: int, b: int) -> int {\n    if a == 0 or b == 0 {\n        return 0\n    }\n'
                                          '    return abs(a / py_gcd(a, b) * b)\n}')
                code = '%s(%s, %s)' % ('py_' + name, self.expr(a[0], env, INT), self.expr(a[1], env, INT))
                for x in a[2:]:
                    code = '%s(%s, %s)' % ('py_' + name, code, self.expr(x, env, INT))
                return code
            if name == 'isqrt':
                self.helper('py_isqrt', 'def py_isqrt(n: int) -> int {\n    if n < 0 {\n'
                                        '        raise ValueError("isqrt() argument must be nonnegative")\n    }\n'
                                        '    let x = int(sqrt(float(n)))\n    while x * x > n {\n        x -= 1\n    }\n'
                                        '    while (x + 1) * (x + 1) <= n {\n        x += 1\n    }\n    return x\n}')
                return 'py_isqrt(%s)' % self.expr(a[0], env, INT)
            if name == 'factorial':
                self.helper('py_factorial', 'def py_factorial(n: int) -> int {\n    if n < 0 {\n'
                                            '        raise ValueError("factorial() not defined for negative values")\n    }\n'
                                            '    let r = 1\n    for i in range(2, n + 1) {\n        r *= i\n    }\n    return r\n}')
                return 'py_factorial(%s)' % self.expr(a[0], env, INT)
            if name in ('comb', 'perm'):
                self.helper('py_' + name, 'def py_%s(n: int, k: int) -> int {\n    if k < 0 or k > n {\n        return 0\n    }\n'
                                          '    let r = 1\n    %s\n    return r\n}' % (name,
                                          'let kk = min(k, n - k)\n    for i in range(kk) {\n        r = r * (n - i) / (i + 1)\n    }'
                                          if name == 'comb' else 'for i in range(k) {\n        r *= n - i\n    }'))
                return 'py_%s(%s, %s)' % (name, self.expr(a[0], env, INT), self.expr(a[1], env, INT))
            if name == 'prod':
                t = settle(self.ty.T(e, env))
                v = self.temp()
                x = self.temp()
                self.pre.append('let %s = %s' % (v, '1' if t == INT else '1.0'))
                self.pre.append('for %s in %s {' % (x, self.as_list(a[0], env)))
                self.pre.append('    %s *= %s' % (v, x))
                self.pre.append('}')
                return v
            if name in ('isnan', 'isinf', 'isfinite'):
                x = self.bind_simple(self.expr(a[0], env, FLOAT))
                return {'isnan': '(%s != %s)' % (x, x), 'isinf': '(%s == math.inf or %s == -math.inf)' % (x, x),
                        'isfinite': '(%s == %s and %s != math.inf and %s != -math.inf)' % (x, x, x, x)}[name]
            if name == 'isclose':
                kw = {k.arg: k.value for k in e.keywords}
                rel = self.expr(kw['rel_tol'], env, FLOAT) if 'rel_tol' in kw else '1e-09'
                ab = self.expr(kw['abs_tol'], env, FLOAT) if 'abs_tol' in kw else '0.0'
                x = self.bind_simple(self.expr(a[0], env, FLOAT))
                y = self.bind_simple(self.expr(a[1], env, FLOAT))
                return '(abs(%s - %s) <= max(%s * max(abs(%s), abs(%s)), %s))' % (x, y, rel, x, y, ab)
            fail(e, "math.%s n'est pas traduit" % name)
        if mod == 'random':
            if name == 'random':
                return 'random()'
            if name == 'seed':
                if not a:
                    fail(e, "random.seed() sans valeur n'est pas traduit")
                return 'seed(%s)' % self.expr(a[0], env, INT)
            if name == 'randint':
                return 'randint(%s, %s)' % (self.expr(a[0], env, INT), self.expr(a[1], env, INT))
            if name == 'randrange':
                if len(a) == 1:
                    return 'randint(0, %s - 1)' % self.expr(a[0], env, INT)
                if len(a) == 2:
                    return 'randint(%s, %s - 1)' % (self.expr(a[0], env, INT), self.expr(a[1], env, INT))
                fail(e, "randrange(début, fin, pas) n'est pas traduit")
            if name == 'uniform':
                return 'uniform(%s, %s)' % (self.expr(a[0], env, FLOAT), self.expr(a[1], env, FLOAT))
            if name == 'gauss':
                return 'gauss(%s, %s)' % (self.expr(a[0], env, FLOAT), self.expr(a[1], env, FLOAT))
            if name == 'choice':
                return 'choice(%s)' % self.as_list(a[0], env)
            if name == 'shuffle':
                return 'shuffle(%s)' % self.expr(a[0], env)
            fail(e, "random.%s n'est pas traduit" % name)
        if mod == 'time':
            self.p.uses_os = True
            if name in ('time', 'perf_counter', 'monotonic', 'process_time'):
                return 'os.time()'
            if name == 'sleep':
                return 'os.sleep(%s)' % self.expr(a[0], env, FLOAT)
        if mod == 'sys':
            if name == 'exit':
                self.p.uses_os = True
                if not a:
                    return 'os.exit(0)'
                t = settle(self.ty.T(a[0], env))
                if t == STR:
                    self.pre.append('print(%s)' % self.expr(a[0], env))
                    return 'os.exit(1)'
                return 'os.exit(%s)' % self.expr(a[0], env, INT)
            if name == 'setrecursionlimit':
                return None
        if mod == 'collections':
            t = settle(want) if want is not None and kind(want) in ('dict', 'list') else settle(self.ty.T(e, env))
            if name == 'defaultdict':
                return self.empty(t, e)
            if name == 'Counter':
                if not a:
                    return self.empty(t, e)
                v = self.temp()
                x = self.temp()
                self.pre.append('let %s: %s = {}' % (v, self.ctype(t, e)))
                self.pre.append('for %s in %s {' % (x, self.as_list(a[0], env)))
                self.pre.append('    %s[%s] = %s.get(%s, 0) + 1' % (v, x, v, x))
                self.pre.append('}')
                return v
            if name == 'deque':
                if not a:
                    return self.empty(t, e)
                if e.keywords or len(a) > 1:
                    fail(e, "deque(..., maxlen) n'est pas traduit")
                return '%s[:]' % self.bind_simple(self.as_list(a[0], env))
        if mod == 'heapq':
            t = settle(self.ty.T(a[0], env))
            et = t[1]
            ct, ect = self.ctype(t, e), self.ctype(et, e)
            suf = self.suffix(t)
            if name == 'heappush':
                hn = 'py_heappush_' + suf
                self.helper(hn, 'def %s(h: %s, x: %s) {\n    h.append(x)\n    let i = len(h) - 1\n    while i > 0 {\n'
                                '        let p = (i - 1) / 2\n        if h[i] < h[p] {\n            let t = h[i]\n'
                                '            h[i] = h[p]\n            h[p] = t\n            i = p\n        } else {\n'
                                '            break\n        }\n    }\n}' % (hn, ct, ect))
                return '%s(%s, %s)' % (hn, self.expr(a[0], env), self.expr(a[1], env, et))
            if name in ('heappop', 'heapify'):
                sift = 'py_heapsift_' + suf
                self.helper(sift, 'def %s(h: %s, start: int) {\n    let i = start\n    let n = len(h)\n    while true {\n'
                                  '        let l = 2 * i + 1\n        let r = l + 1\n        let m = i\n'
                                  '        if l < n and h[l] < h[m] {\n            m = l\n        }\n'
                                  '        if r < n and h[r] < h[m] {\n            m = r\n        }\n        if m == i {\n'
                                  '            break\n        }\n        let t = h[i]\n        h[i] = h[m]\n        h[m] = t\n'
                                  '        i = m\n    }\n}' % (sift, ct))
                if name == 'heapify':
                    hn = 'py_heapify_' + suf
                    self.helper(hn, 'def %s(h: %s) {\n    let i = len(h) / 2 - 1\n    while i >= 0 {\n'
                                    '        %s(h, i)\n        i -= 1\n    }\n}' % (hn, ct, sift))
                    return '%s(%s)' % (hn, self.expr(a[0], env))
                hn = 'py_heappop_' + suf
                self.helper(hn, 'def %s(h: %s) -> %s {\n    if len(h) == 0 {\n        raise IndexError("index out of range")\n'
                                '    }\n    let last = h.pop()\n    if len(h) == 0 {\n        return last\n    }\n'
                                '    let top = h[0]\n    h[0] = last\n    %s(h, 0)\n    return top\n}' % (hn, ct, ect, sift))
                return '%s(%s)' % (hn, self.expr(a[0], env))
        fail(e, "%s.%s n'est pas traduit" % (mod, name))

    # --- print, % and format

    def print_call(self, e, env):
        sep, end = ' ', '\n'
        for k in e.keywords:
            if k.arg == 'sep':
                sep = k.value
            elif k.arg == 'end':
                end = k.value
            elif k.arg == 'flush':
                pass
            elif k.arg == 'file':
                pass                # stderr: written on the output too (Clair has no stderr text)
            else:
                fail(e, "print(%s=...) n'est pas traduit" % k.arg)
        parts = []
        mutable_later = len(e.args) > 1 and any(isinstance(n, ast.Call) for x in e.args[1:] for n in ast.walk(x))
        for x in e.args:
            if isinstance(x, ast.Starred):
                fail(x, "print(*liste) n'est pas traduit : écris print(' '.join(...))")
            t = self.T(x, env)
            code = self.expr(x, env)
            if mutable_later and kind(settle(t)) in ('list', 'dict', 'set', 'class'):
                code = self.bind_simple(code)
                parts.append((code, t, x))
            elif mutable_later:
                v = self.temp()
                self.pre.append('let %s = %s' % (v, code))
                parts.append((v, t, x))
            else:
                parts.append((code, t, x))
        parts = [self.pystr(c, t, x) for c, t, x in parts]
        if not isinstance(sep, str):
            sepcode = self.expr(sep, env, STR)
        else:
            sepcode = self.lit(sep)
        text = (' + %s + ' % sepcode).join(parts) if parts else '""'
        if isinstance(end, str) and end == '\n':
            return 'print(%s)' % text
        endcode = self.expr(end, env, STR) if not isinstance(end, str) else self.lit(end)
        if endcode == '""':
            return 'write(%s)' % text
        return 'write(%s + %s)' % (text, endcode)

    def percent_format(self, e, env):
        """"%d / %.2f / %s" % (a, b, c)"""
        if not isinstance(e.left, ast.Constant):
            fail(e, "texte % valeurs n'est traduit que pour un texte écrit dans le programme")
        fmt = e.left.value
        vals = e.right.elts if isinstance(e.right, ast.Tuple) else [e.right]
        out = []
        i = 0
        k = 0
        lit = ''
        while i < len(fmt):
            c = fmt[i]
            if c != '%':
                lit += c
                i += 1
                continue
            if i + 1 < len(fmt) and fmt[i + 1] == '%':
                lit += '%'
                i += 2
                continue
            j = i + 1
            while j < len(fmt) and fmt[j] in '-+ #0123456789.':
                j += 1
            if j >= len(fmt):
                fail(e, "format % mal écrit")
            conv = fmt[j]
            flags = fmt[i + 1:j]
            if lit:
                out.append(self.lit(lit))
                lit = ''
            if k >= len(vals):
                fail(e, "not enough arguments for format string")
            v = vals[k]
            k += 1
            t = self.T(v, env)
            spec = flags.replace('-', '<') if '-' in flags else flags
            if conv in 'sr':
                s = self.pystr(self.expr(v, env), t, v, repr_=(conv == 'r'))
                out.append('format(%s, "%s")' % (s, spec) if spec else s)
            elif conv in 'di':
                out.append('format(%s, "%sd")' % (self.int_of(v, t, env), spec))
            elif conv in 'feEgGxXob':
                val = self.expr(v, env, FLOAT if conv in 'feEgG' else INT)
                if conv in 'xXob' and t != INT:
                    val = 'int(%s)' % val
                out.append('format(%s, "%s%s")' % (val, spec, conv))
            elif conv == 'c':
                out.append('chr(%s)' % self.expr(v, env, INT))
            else:
                fail(e, "%%%s n'est pas traduit" % conv)
            i = j + 1
        if lit:
            out.append(self.lit(lit))
        if k != len(vals):
            fail(e, "not all arguments converted during string formatting")
        return '(%s)' % ' + '.join(out) if out else '""'

    def int_of(self, v, t, env):
        code = self.expr(v, env)
        return code if settle(t) == INT else 'int(%s)' % code

    def str_format(self, obj, e, env):
        """"{} et {:.2f}".format(a, b)"""
        import string
        if not isinstance(obj, ast.Constant):
            fail(e, "format() n'est traduit que pour un texte écrit dans le programme")
        auto = 0
        out = []
        kw = {k.arg: k.value for k in e.keywords}
        try:
            parsed = list(string.Formatter().parse(obj.value))
        except ValueError as err:
            fail(e, "format mal écrit : %s" % err)
        for lit, field, spec, conv in parsed:
            if lit:
                out.append(self.lit(lit))
            if field is None:
                continue
            if field == '':
                v = e.args[auto]
                auto += 1
            elif field.isdigit():
                v = e.args[int(field)]
            elif field in kw:
                v = kw[field]
            else:
                fail(e, "le champ {%s} de format() n'est pas traduit" % field)
            t = self.T(v, env)
            if conv in ('r', 's') or (not spec and not is_num(t)) or not self.plain_str(t):
                s = self.pystr(self.expr(v, env), t, v, repr_=(conv == 'r'))
                out.append('format(%s, "%s")' % (s, spec) if spec else s)
            elif spec:
                out.append('format(%s, %s)' % (self.expr(v, env), self.lit(spec)))
            else:
                out.append('str(%s)' % self.expr(v, env))
        return '(%s)' % ' + '.join(out) if out else '""'

    # ======================================================================== statements

    def block(self, stmts, env, depth):
        """the lines of a block, with the let of the variables that belong to it"""
        lines = []
        info = self.blocks.get(id(stmts))
        hoist = info['hoist'] if info else []
        for name in hoist:
            t = settle(env.fn.vars.get(name, UNK))
            if t == ('file',):
                continue
            c = self.local_name(env.fn, name)
            lines.append('    ' * depth + 'let %s: %s = %s' % (c, self.ctype(t, stmts[0] if stmts else 0),
                                                              self.zero_decl(t, stmts[0] if stmts else 0)))
            self.declared_names.add((id(env.fn), name))
        for s in stmts:
            lines.extend(self.stmt(s, env, depth))
        if not lines:
            lines.append('    ' * depth + 'pass')
        return lines

    def zero_decl(self, t, node):
        k = kind(settle(t))
        if k in ('list', 'dict', 'set'):
            return '[]' if k == 'list' else '{}'
        return self.zero(t, node)

    def local_name(self, fn, name):
        if fn.kind == 'main':
            return self.var(('var', fn, name), Env(fn), None)
        return self.local_names.get((id(fn), name)) or self.p.cname(name)

    def stmt(self, s, env, depth):
        saved = self.pre
        self.pre = []
        try:
            body = self.stmt_lines(s, env, depth)
        except Untranslatable as err:
            if not err.line:
                err.line = getattr(s, 'lineno', 0)
            raise
        pre = self.pre
        self.pre = saved
        ind = '    ' * depth
        return [ind + line for line in pre] + body

    def stmt_lines(self, s, env, depth):
        ind = '    ' * depth
        m = getattr(self, 'S_' + type(s).__name__, None)
        if not m:
            fail(s, "cette instruction n'est pas traduite : %s" % type(s).__name__)
        return m(s, env, depth, ind)

    def S_Pass(self, s, env, depth, ind):
        return []

    def S_Break(self, s, env, depth, ind):
        flag = self.loop_flags[-1] if self.loop_flags else None
        if flag:
            return [ind + '%s = true' % flag, ind + 'break']
        return [ind + 'break']

    def S_Continue(self, s, env, depth, ind):
        return [ind + 'continue']

    def S_Global(self, s, env, depth, ind):
        return []

    def S_Import(self, s, env, depth, ind):
        return []

    S_ImportFrom = S_Import

    def S_Expr(self, s, env, depth, ind):
        v = s.value
        if isinstance(v, ast.Constant):
            return []               # a docstring
        if isinstance(v, ast.Call):
            code = self.expr(v, env)
            return [ind + code] if code else []
        code = self.expr(v, env)
        return []                   # a value alone: Python computes it and forgets it

    def S_Return(self, s, env, depth, ind):
        fn = env.fn
        if fn.kind == 'main':
            fail(s, "return en dehors d'une fonction")
        if s.value is None:
            if fn.kind == 'init' and not self.p.classes[fn.cls.name].direct:
                return [ind + 'return py_self']
            if fn.returns_value:
                fail(s, "%s rend une valeur ailleurs, mais rien ici (Clair n'a pas None)" % fn.pyname)
            return [ind + 'return']
        if isinstance(s.value, ast.IfExp):
            # return a if c else b: if c { return a } ... return b
            v = s.value
            lines = []
            test = self.truth(v.test, env)
            saved = self.pre
            self.pre = []
            first = self.S_Return(ast.copy_location(ast.Return(value=v.body), s), env, depth + 1, ind + '    ')
            first = [ind + '    ' + l for l in self.pre] + first
            self.pre = []
            second = self.S_Return(ast.copy_location(ast.Return(value=v.orelse), s), env, depth, ind)
            second = [ind + l for l in self.pre] + second
            self.pre = saved
            return [ind + 'if %s {' % strip_parens(test)] + first + [ind + '}'] + second
        return [ind + 'return %s' % self.expr(s.value, env, settle(fn.ret))]

    def S_Assign(self, s, env, depth, ind):
        if len(s.targets) == 1 and isinstance(s.targets[0], ast.Name) and isinstance(s.value, ast.IfExp):
            w = self.ty.lookup(s.targets[0].id, env, s.targets[0])
            if w[0] == 'var' and not (w[1].kind == 'main' and self.globals.get(w[2])):
                # x = a if c else b: if c { x = a } else { x = b }
                t = settle(w[1].vars.get(w[2], UNK))
                dest = self.var(w, env, s.targets[0])
                lines = []
                if self.first_let.get(id(s.targets[0])):
                    self.declared_names.add((id(w[1]), w[2]))
                    lines.append(ind + 'let %s: %s = %s' % (dest, self.ctype(t, s), self.zero_decl(t, s)))
                test = self.truth(s.value.test, env)
                lines += [ind + l for l in self.pre]
                self.pre = []
                out = [ind + 'if %s {' % strip_parens(test)]
                for branch, last in ((s.value.body, False), (s.value.orelse, True)):
                    code = self.expr(branch, env, t)
                    out += [ind + '    ' + l for l in self.pre]
                    self.pre = []
                    out.append(ind + '    %s = %s' % (dest, code))
                    out.append(ind + ('}' if last else '} else {'))
                return lines + out
        if len(s.targets) > 1:
            t = self.T(s.value, env)
            v = self.temp()
            lines = [ind + 'let %s = %s' % (v, self.expr(s.value, env, t))]
            for target in s.targets:
                lines += self.assign(target, None, env, depth, code=v, ctype_=t)
            return lines
        return self.assign(s.targets[0], s.value, env, depth)

    def S_AnnAssign(self, s, env, depth, ind):
        if s.value is None:
            return []
        return self.assign(s.target, s.value, env, depth)

    def assign(self, target, value, env, depth, code=None, ctype_=None):
        """target = value (or = code, already computed)"""
        ind = '    ' * depth
        fn = env.fn
        if isinstance(target, ast.Name):
            w = self.ty.lookup(target.id, env, target)
            vfn, name = w[1], w[2]
            t = settle(vfn.vars.get(name, UNK))
            if t == ('file',):
                return []
            dd = self.p.defaultdicts.get((id(vfn), name))
            if vfn.kind == 'main' and self.globals.get(name) == 'const':
                return []           # a constant: its function gives it
            if code is None:
                code = self.expr(value, env, t)
                if code is None:
                    return []
            dest = self.var(w, env, target)
            first = self.first_let.get(id(target))
            if first:
                self.declared_names.add((id(vfn), name))
                if needs_annotation(value, code):
                    return [ind + 'let %s: %s = %s' % (dest, self.ctype(t, target), code)]
                return [ind + 'let %s = %s' % (dest, code)]
            return [ind + '%s = %s' % (dest, code)]
        if isinstance(target, (ast.Tuple, ast.List)):
            vt = settle(self.ty.T(value, env)) if value is not None else ctype_
            names_only = all(isinstance(x, ast.Name) for x in target.elts)
            lets = [self.first_let.get(id(x)) for x in target.elts] if names_only else []
            plain = names_only and all(self.ty.lookup(x.id, env, x)[0] == 'var' and
                                       self.globals.get(x.id) is None or self.ty.lookup(x.id, env, x)[1].kind != 'main'
                                       for x in target.elts)
            if value is not None and plain and (all(lets) or not any(lets)) and len(set(x.id for x in target.elts)) == len(target.elts):
                # a, b = b, a + b and let a, b = f(): as Clair writes them (it computes the values first)
                types = []
                for x in target.elts:
                    w_ = self.ty.lookup(x.id, env, x)
                    types.append(settle(w_[1].vars.get(w_[2], UNK)))
                if isinstance(value, ast.Tuple) and len(value.elts) == len(target.elts):
                    rhs = ', '.join(self.expr(v, env, t) for v, t in zip(value.elts, types))
                else:
                    vt = settle(self.ty.T(value, env))
                    if kind(vt) != 'tuple' or any(a != b for a, b in zip(vt[1], types)):
                        rhs = None
                    else:
                        rhs = self.expr(value, env)
                if rhs is not None:
                    names = ', '.join(self.var(self.ty.lookup(x.id, env, x), env, x) for x in target.elts)
                    if all(lets):
                        for x in target.elts:
                            w_ = self.ty.lookup(x.id, env, x)
                            self.declared_names.add((id(w_[1]), x.id))
                    return [ind + '%s%s = %s' % ('let ' if all(lets) else '', names, rhs)]
            if value is not None and isinstance(value, ast.Tuple) and len(value.elts) == len(target.elts) and names_only:
                # a, b = b, a: the values first (each one may read the others)
                vals = []
                for x, v in zip(target.elts, value.elts):
                    w = self.ty.lookup(x.id, env, x)
                    t = settle(w[1].vars.get(w[2], UNK))
                    vals.append(self.expr(v, env, t))
                tmp = self.temp()
                lines = [ind + 'let %s = (%s)' % (tmp, ', '.join(vals))]
                for i, x in enumerate(target.elts):
                    lines += self.assign(x, None, env, depth, code='%s[%d]' % (tmp, i))
                return lines
            src = code if code is not None else self.expr(value, env)
            tmp = self.temp()
            lines = [ind + 'let %s = %s' % (tmp, src)]
            n = len(target.elts)
            if kind(vt) in ('list',) or vt == STR:
                lines.append(ind + 'if len(%s) != %d {' % (tmp, n))
                lines.append(ind + '    raise ValueError("too many values to unpack (expected %d)")' % n)
                lines.append(ind + '}')
            for i, x in enumerate(target.elts):
                part = vt[1][i] if kind(vt) == 'tuple' else elem(vt) if vt != STR else STR
                lines += self.assign(x, None, env, depth, code='%s[%d]' % (tmp, i), ctype_=part)
            return lines
        if isinstance(target, ast.Subscript):
            bt = settle(self.ty.T(target.value, env))
            base = self.expr(target.value, env)
            if kind(bt) == 'dict':
                key = self.expr(target.slice, env, bt[1])
                vt = bt[2]
            elif kind(bt) == 'list':
                key = self.expr(target.slice, env, INT)
                vt = bt[1]
            else:
                fail(target, "on n'écrit pas dans un %s" % tname(bt))
            if code is None:
                code = self.expr(value, env, vt)
            return [ind + '%s[%s] = %s' % (base, key, code)]
        if isinstance(target, ast.Attribute):
            bt = settle(self.ty.T(target.value, env))
            base = self.expr(target.value, env)
            ft = self.p.classes[bt[1]].fields[target.attr]
            if code is None:
                code = self.expr(value, env, ft)
            return [ind + '%s.%s = %s' % (base, field_name(target.attr), code)]
        fail(target, "cette affectation n'est pas traduite")

    def S_AugAssign(self, s, env, depth, ind):
        target = s.target
        t = settle(self.ty.T(target, env))
        if kind(t) == 'list' and isinstance(s.op, ast.Add):
            self.extend(target, s.value, env, t)
            return []
        if isinstance(target, ast.Subscript):
            bt = settle(self.ty.T(target.value, env))
            dd = self.defaultdict_of(target.value, env)
            if kind(bt) == 'dict' and dd is not None:
                base = self.bind_simple(self.expr(target.value, env))
                key = self.bind_simple(self.expr(target.slice, env, bt[1]))
                cur = '%s.get(%s, %s)' % (base, key, self.dd_zero(dd, bt, s, env)) if isinstance(dd, str) and \
                    dd in ('int', 'float', 'str', 'bool') else None
                if cur is None:
                    cur = self.dd_read(base, key, bt, dd, s, env)
                val = self.binop_code(cur, s.op, s.value, t, env, s)
                return [ind + '%s[%s] = %s' % (base, key, val)]
        if isinstance(target, (ast.Subscript, ast.Attribute)):
            fake = ast.BinOp(left=target, op=s.op, right=s.value)
            ast.copy_location(fake, s)
            place = self.place(target, env)
            val = self.binop_code(place, s.op, s.value, t, env, s)
            return [ind + '%s = %s' % (place, val)]
        w = self.ty.lookup(target.id, env, target)
        dest = self.var(w, env, target)
        if w[0] == 'var' and w[1].kind == 'main' and self.globals.get(w[2]) == 'const':
            fail(s, "une constante ne change pas")
        val = self.binop_code(dest, s.op, s.value, t, env, s)
        simple_ops = (ast.Add, ast.Sub, ast.Mult)
        if isinstance(s.op, simple_ops) and val.startswith('(%s %s ' % (dest, op_text(s.op))) and val.endswith(')'):
            return [ind + '%s %s= %s' % (dest, op_text(s.op), val[len(dest) + 4:-1])]
        return [ind + '%s = %s' % (dest, val)]

    def place(self, target, env):
        """xs[i] or obj.f, its parts computed once"""
        if isinstance(target, ast.Attribute):
            return '%s.%s' % (self.bind_simple(self.expr(target.value, env)), field_name(target.attr))
        bt = settle(self.ty.T(target.value, env))
        base = self.bind_simple(self.expr(target.value, env))
        key = self.bind_simple(self.expr(target.slice, env, bt[1] if kind(bt) == 'dict' else INT))
        return '%s[%s]' % (base, key)

    def binop_code(self, cur, op, value, t, env, node):
        """cur op value, where cur is already Clair (x += v)"""
        vt = settle(self.ty.T(value, env))
        ct = t
        fake_l = ast.Name(id='py_cur__')
        if is_num(ct) and is_num(vt):
            res = binop_type(node, ct, vt, op)
            env2 = env.with_vars({'py_cur__': ct})
            env2.cvars_names['py_cur__'] = cur
            code = self.arith(op, ast.copy_location(fake_l, node), value, ct, vt, res, env2, node)
            return self.conv(code, res, t)
        if ct == STR and isinstance(op, ast.Add):
            return '(%s + %s)' % (cur, self.expr(value, env, STR))
        if ct == STR and isinstance(op, ast.Mult):
            return '(%s * %s)' % (cur, self.expr(value, env, INT))
        if kind(ct) == 'set':
            return self.set_op(op, cur, self.expr(value, env, ct), ct, node)
        if kind(ct) == 'class':
            c = self.p.classes[ct[1]]
            names = {ast.Add: '__iadd__', ast.Sub: '__isub__'}
            m = c.methods.get(names.get(type(op), '')) or c.methods.get({ast.Add: '__add__', ast.Sub: '__sub__',
                                                                          ast.Mult: '__mul__'}.get(type(op), ''))
            if m:
                return '%s.%s(%s)' % (cur, m.name, self.expr(value, env))
        fail(node, "cette opération (%s=) n'est pas traduite" % op_text(op))

    def S_If(self, s, env, depth, ind):
        if isinstance(s.test, ast.Compare) and len(s.test.ops) == 1 and isinstance(s.test.left, ast.Name) \
                and s.test.left.id == '__name__' and isinstance(s.test.ops[0], ast.Eq):
            return self.block(s.body, env, depth)          # always true: the program is run
        test = self.truth(s.test, env)
        lines = [ind + 'if %s {' % strip_parens(test)]
        lines += self.block(s.body, env, depth + 1)
        orelse = s.orelse
        while orelse:
            if len(orelse) == 1 and isinstance(orelse[0], ast.If) and id(orelse) not in self.blocks_with_hoist():
                elif_ = orelse[0]
                saved = self.pre
                self.pre = []
                t2 = self.truth(elif_.test, env)
                pre = self.pre
                self.pre = saved
                if pre:
                    lines.append(ind + '} else {')
                    for line in pre:
                        lines.append(ind + '    ' + line)
                    lines.append(ind + '    if %s {' % strip_parens(t2))
                    lines += self.block(elif_.body, env, depth + 2)
                    if elif_.orelse:
                        lines.append(ind + '    } else {')
                        lines += self.block(elif_.orelse, env, depth + 2)
                    lines.append(ind + '    }')
                    lines.append(ind + '}')
                    return lines
                lines.append(ind + '} elif %s {' % strip_parens(t2))
                lines += self.block(elif_.body, env, depth + 1)
                orelse = elif_.orelse
                continue
            lines.append(ind + '} else {')
            lines += self.block(orelse, env, depth + 1)
            break
        lines.append(ind + '}')
        return lines

    def blocks_with_hoist(self):
        return {k for k, v in self.blocks.items() if v['hoist']}

    def S_While(self, s, env, depth, ind):
        saved = self.pre
        self.pre = []
        test = self.truth(s.test, env)
        pre = self.pre
        self.pre = saved
        lines = []
        flag = None
        if s.orelse:
            flag = self.temp()
            lines.append(ind + 'let %s = false' % flag)
            self.loop_flags.append(flag)
        else:
            self.loop_flags.append(None)
        if pre:
            lines.append(ind + 'while true {')
            for line in pre:
                lines.append(ind + '    ' + line)
            lines.append(ind + '    if not %s {' % test)
            lines.append(ind + '        break')
            lines.append(ind + '    }')
        else:
            lines.append(ind + 'while %s {' % strip_parens(test))
        body = self.block(s.body, env, depth + 1)
        self.loop_flags.pop()
        lines += body
        lines.append(ind + '}')
        if flag:
            lines.append(ind + 'if not %s {' % flag)
            lines += self.block(s.orelse, env, depth + 1)
            lines.append(ind + '}')
        return lines

    def flag_breaks(self, body, flag, depth):
        """while ... else: a break of this loop (not of the loops inside) says that the else must not run"""
        if not flag:
            return body
        out = []
        ind = '    ' * depth
        inner = 0
        for line in body:
            stripped = line.strip()
            lead = len(line) - len(line.lstrip(' '))
            if stripped == 'break' and self.break_depth_ok(body, line):
                out.append(' ' * lead + '%s = true' % flag)
            out.append(line)
        return out

    def break_depth_ok(self, body, line):
        return True

    def S_For(self, s, env, depth, ind):
        it, itt = self.iterable(s.iter, env)
        fn = env.fn
        target = s.target
        lines = []
        info = self.for_info.get(id(s), {})
        flag = None
        if s.orelse:
            flag = self.temp()
            lines.append(ind + 'let %s = false' % flag)
        env2 = env
        if self.range_nonneg(s.iter, env) and isinstance(target, ast.Name) and not info.get('outer'):
            env2 = Env(env.fn, env.cvars, env.cvars_names, env.nonneg | {target.id})
        if isinstance(target, ast.Name):
            outer = info.get('outer')
            if outer:
                # the loop variable lives after the loop (or is changed in it): a copy each turn
                v = self.temp()
                lines.append(ind + 'for %s in %s {' % (v, it))
                inside = self.blocks.get(id(s.body))
                if inside and target.id in inside['hoist']:
                    inside['hoist'].remove(target.id)          # declared here, by the copy
                    lines.append(ind + '    let %s = %s' % (self.local_name(fn, target.id), v))
                else:
                    lines.append(ind + '    %s = %s' % (self.local_name(fn, target.id), v))
            else:
                self.declared_names.add((id(fn), target.id))
                lines.append(ind + 'for %s in %s {' % (self.local_name(fn, target.id), it))
        elif isinstance(target, (ast.Tuple, ast.List)):
            flat = all(isinstance(x, ast.Name) for x in target.elts)
            outer = info.get('outer')
            if flat and not outer:
                for x in target.elts:
                    self.declared_names.add((id(fn), x.id))
                lines.append(ind + 'for %s in %s {' % (', '.join(self.local_name(fn, x.id) for x in target.elts), it))
            else:
                v = self.temp()
                lines.append(ind + 'for %s in %s {' % (v, it))
                et = settle(elem_of(self.ty, s.iter, self.ty.T(s.iter, env), env))
                saved = self.pre
                self.pre = []
                lines += self.assign(target, None, env, depth + 1, code=v, ctype_=et)
                self.pre = saved
        else:
            fail(target, "cette variable de boucle n'est pas traduite")
        self.loop_flags.append(flag)
        body = self.block(s.body, env2, depth + 1)
        self.loop_flags.pop()
        lines += body
        lines.append(ind + '}')
        if flag:
            lines.append(ind + 'if not %s {' % flag)
            lines += self.block(s.orelse, env, depth + 1)
            lines.append(ind + '}')
        return lines

    def S_Try(self, s, env, depth, ind):
        lines = [ind + 'try {']
        lines += self.block(s.body, env, depth + 1)
        for h in s.handlers:
            if h.type is None:
                head = 'except'
            else:
                types = h.type.elts if isinstance(h.type, ast.Tuple) else [h.type]
                names = []
                for x in types:
                    if not isinstance(x, ast.Name):
                        fail(h, "except %s n'est pas traduit" % ast.unparse(x))
                    names.append(self.exc_name(x.id, h))
                head = 'except ' + (names[0] if len(names) == 1 else '(%s)' % ', '.join(names))
            if h.name:
                head += ' as %s' % self.local_name(env.fn, h.name)
                self.declared_names.add((id(env.fn), h.name))
            lines.append(ind + '} %s {' % head)
            lines += self.block(h.body, env, depth + 1)
        if s.orelse:
            lines.append(ind + '} else {')
            lines += self.block(s.orelse, env, depth + 1)
        if s.finalbody:
            lines.append(ind + '} finally {')
            lines += self.block(s.finalbody, env, depth + 1)
        lines.append(ind + '}')
        return lines

    def exc_name(self, name, node):
        if name in EXCEPTIONS:
            return name
        c = self.p.classes.get(name)
        if c and c.exception:
            return c.cname
        fail(node, "%s n'est pas une erreur connue" % name)

    def S_Raise(self, s, env, depth, ind):
        if s.exc is None:
            return [ind + 'raise']
        e = s.exc
        if isinstance(e, ast.Name):
            return [ind + 'raise %s' % self.exc_name(e.id, s)]
        if isinstance(e, ast.Call) and isinstance(e.func, ast.Name):
            name = self.exc_name(e.func.id, s)
            if not e.args:
                return [ind + 'raise %s' % name]
            t = self.T(e.args[0], env)
            return [ind + 'raise %s(%s)' % (name, self.pystr(self.expr(e.args[0], env), t, e))]
        fail(s, "ce raise n'est pas traduit")

    def S_Assert(self, s, env, depth, ind):
        test = self.truth(s.test, env)
        if s.msg is None:
            return [ind + 'assert(%s)' % strip_parens(test)]
        msg = self.pystr(self.expr(s.msg, env), self.T(s.msg, env), s)
        return [ind + 'if not %s {' % test, ind + '    raise AssertionError(%s)' % msg, ind + '}']

    def S_Delete(self, s, env, depth, ind):
        lines = []
        for t in s.targets:
            if isinstance(t, ast.Subscript) and not isinstance(t.slice, ast.Slice):
                bt = settle(self.ty.T(t.value, env))
                key = self.expr(t.slice, env, bt[1] if kind(bt) == 'dict' else INT)
                lines.append(ind + 'del %s[%s]' % (self.expr(t.value, env), key))
            elif isinstance(t, ast.Name):
                pass                # del x: the name is not read any more
            else:
                fail(s, "ce del n'est pas traduit")
        return lines

    def S_With(self, s, env, depth, ind):
        if len(s.items) != 1:
            fail(s, "with avec plusieurs valeurs n'est pas traduit")
        item = s.items[0]
        c = item.context_expr
        if not (isinstance(c, ast.Call) and isinstance(c.func, ast.Name) and c.func.id == 'open'):
            fail(s, "with n'est traduit que pour with open(...) as f")
        mode = 'r'
        if len(c.args) > 1:
            if not isinstance(c.args[1], ast.Constant):
                fail(s, "le mode de open() doit être écrit")
            mode = c.args[1].value
        for k in c.keywords:
            if k.arg == 'mode':
                mode = k.value.value
            elif k.arg not in ('encoding', 'newline'):
                fail(s, "open(%s=...) n'est pas traduit" % k.arg)
        mode = mode.replace('t', '').replace('b', '') or 'r'
        if mode not in ('r', 'w', 'a'):
            fail(s, "open(..., '%s') n'est pas traduit (seulement r, w et a)" % mode)
        path = self.bind_simple(self.expr(c.args[0], env, STR))
        lines = []
        name = item.optional_vars.id if item.optional_vars is not None else None
        buf = None
        if mode in ('w', 'a'):
            buf = self.temp()
            if mode == 'a':
                self.p.uses_os = True
                lines.append('    ' * depth + 'let %s = ""' % buf)
                lines.append('    ' * depth + 'if os.exists(%s) {' % path)
                lines.append('    ' * depth + '    %s = read_text(%s)' % (buf, path))
                lines.append('    ' * depth + '}')
            else:
                lines.append('    ' * depth + 'let %s = ""' % buf)
        if name:
            self.files[name] = (path, mode, buf)
        lines += self.block(s.body, env, depth)
        if buf:
            lines.append('    ' * depth + 'write_file(%s, %s)' % (path, buf))
        return lines

    # ======================================================================== the program

    def plan(self):
        """before writing: the module variables read by functions, the constructors, the let of each block"""
        p = self.p
        # Clair names of the functions and methods
        for fn in p.funcs.values():
            fn.name = p.cname(fn.pyname) if fn.pyname != 'main' else p.cname('main_')
        for c in p.classes.values():
            if c.init:
                c.init.name = p.cname('%s_new' % c.cname)
            for m in c.methods.values():
                m.name = method_name(m.pyname)
            for m in c.statics.values():
                m.name = p.cname('%s_%s' % (c.cname, m.pyname))
        # module variables used by functions: constants, or fields of g
        used = set()
        written = set()
        for fn in all_fns(p):
            if fn.kind == 'main':
                continue
            own = fn.locals | set(fn.params) | {fn.selfname}
            for st in fn.node.body:
                used |= {n for n in free_names(st, own) if n in p.main.locals}
            written |= fn.globals
        assign_count = {}
        for s in ast.walk(ast.Module(body=p.main_body, type_ignores=[])):
            if isinstance(s, (ast.Assign, ast.AugAssign, ast.AnnAssign, ast.For)):
                targets = s.targets if isinstance(s, ast.Assign) else [s.target]
                for t in targets:
                    for n in ast.walk(t):
                        if isinstance(n, ast.Name):
                            assign_count[n.id] = assign_count.get(n.id, 0) + (1 if not isinstance(s, (ast.AugAssign, ast.For)) else 2)
        self.globals = {}
        self.const_names = {}
        self.const_values = {}
        top_assign = {}
        for s in p.main_body:
            if isinstance(s, ast.Assign) and len(s.targets) == 1 and isinstance(s.targets[0], ast.Name):
                top_assign.setdefault(s.targets[0].id, s)
        consts_ok = set()
        changed = True
        while changed:
            changed = False
            for name in used:
                if name in consts_ok or name in written or assign_count.get(name, 0) != 1 or name not in top_assign:
                    continue
                t = settle(p.main.vars.get(name, UNK))
                if not immutable(t):
                    continue
                if is_const_expr(top_assign[name].value, consts_ok, p):
                    consts_ok.add(name)
                    changed = True
        for name in used | written:
            if name in consts_ok:
                self.globals[name] = 'const'
                self.const_names[name] = p.cname(name)
                self.const_values[name] = top_assign[name].value
            else:
                self.globals[name] = 'g'
        # the functions that need g: those that read a g field, and those that call them
        g_names = {n for n, k in self.globals.items() if k == 'g'}
        for fn in all_fns(p):
            if fn.kind == 'main':
                continue
            own = fn.locals | set(fn.params) | {fn.selfname}
            if any(free_names(st, own) & g_names for st in fn.node.body) or fn.globals & g_names:
                fn.uses_g = True
        changed = True
        while changed:
            changed = False
            for fn in all_fns(p):
                if fn.kind == 'main' or fn.uses_g:
                    continue
                for node in ast.walk(fn.node):
                    callee = self.callee_fn(node, fn)
                    if callee and callee.uses_g:
                        fn.uses_g = True
                        changed = True
                        break
        # constructors: Point(x, y) of Clair when __init__ only copies its parameters into the fields
        for c in p.classes.values():
            if c.exception or c.dataclass or not c.init:
                continue
            body = [x for x in c.init.node.body if not (isinstance(x, ast.Expr) and isinstance(x.value, ast.Constant))]
            fields = list(c.fields)
            ok = len(body) == len(fields) == len(c.init.params) and not c.init.uses_g and not c.init.defaults
            if ok:
                for x, f, prm in zip(body, fields, c.init.params):
                    if not (isinstance(x, ast.Assign) and len(x.targets) == 1 and isinstance(x.targets[0], ast.Attribute)
                            and isinstance(x.targets[0].value, ast.Name) and x.targets[0].value.id == c.init.selfname
                            and x.targets[0].attr == f and isinstance(x.value, ast.Name) and x.value.id == prm
                            and settle(c.init.vars.get(prm)) == settle(c.fields[f])):
                        ok = False
            c.direct = ok
        # the blocks: where each variable gets its let
        self.blocks = {}
        self.first_let = {}
        self.for_info = {}
        self.local_names = {}
        self.declared_names = set()
        for fn in all_fns(p):
            body = p.main_body if fn.kind == 'main' else fn.node.body
            skip = set(fn.params)
            if fn.kind == 'main':
                skip |= {n for n in self.globals}
            plan_lets(self, fn, body, skip)

    def class_const(self, c, name):
        """Carte.VALEURS: a function Carte_VALEURS() that gives it"""
        fname = 'py_%s_%s' % (c.cname, ascii_name(name))
        if fname not in self.helpers:
            value = c.consts[name]
            env = Env(self.p.main, class_consts=c)
            t = settle(self.ty.T(value, env))
            self.helper(fname, '')
            self.helpers[fname] = 'def %s() -> %s {\n    return %s\n}' % (fname, self.ctype(t, value), self.expr(value, env, t))
        return fname

    def callee_fn(self, node, fn):
        if not isinstance(node, ast.Call):
            return None
        f = node.func
        if isinstance(f, ast.Name):
            if f.id in self.p.funcs and f.id not in fn.locals:
                return self.p.funcs[f.id]
            if f.id in self.p.classes and self.p.classes[f.id].init:
                return self.p.classes[f.id].init
            if f.id in ('sorted', 'min', 'max', 'map', 'filter'):
                for a in list(node.args) + [k.value for k in node.keywords]:
                    if isinstance(a, ast.Name) and a.id in self.p.funcs:
                        return self.p.funcs[a.id]
        if isinstance(f, ast.Attribute):
            env = Env(fn)
            try:
                t = settle(self.ty.T(f.value, env))
            except Untranslatable:
                return None
            if kind(t) == 'class':
                c = self.p.classes[t[1]]
                return c.methods.get(f.attr) or c.statics.get(f.attr)
            if isinstance(f.value, ast.Name) and f.value.id in self.p.classes:
                return self.p.classes[f.value.id].statics.get(f.attr)
        return None

    def write(self):
        p = self.p
        self.files = {}
        self.loop_flags = []
        self.plan()
        out_fns = []
        # the constants
        for name, cname in self.const_names.items():
            t = settle(p.main.vars[name])
            self.tmp_save = self.tmp
            code = self.expr(self.const_values[name], Env(p.main), t)
            out_fns.append('def %s() -> %s {\n    return %s\n}' % (cname, self.ctype(t, self.const_values[name]), code))
        # the classes
        for c in p.classes.values():
            if c.exception:
                continue
            out_fns.append(self.write_class(c))
        # the functions
        for fn in p.funcs.values():
            if not fn.called:
                out_fns.append('// %s() n\'est jamais appelée : pas traduite (ses types restent inconnus)' % fn.name)
                continue
            out_fns.append(self.write_function(fn))
        for c in p.classes.values():
            for st in c.statics.values():
                if st.called:
                    out_fns.append(self.write_function(st))
            if c.init and not c.direct and c.used:
                out_fns.append(self.write_constructor(c))
        # main
        main_lines = []
        g_fields = [(n, settle(p.main.vars.get(n, UNK))) for n, k in self.globals.items() if k == 'g']
        if g_fields:
            for n, t in g_fields:
                if t == UNK:
                    fail(0, "le type de la variable %s n'est pas connu" % n)
            main_lines.append('    let g = PyGlobals(%s)' % ', '.join(self.zero_typed(t, 0) for _, t in g_fields))
        self.tmp = 0
        main_lines += self.block(p.main_body, Env(p.main), 1)
        out = ['// Traduit de %s par py2clair (Clair V%s) : le même programme, compilé.' % (os.path.basename(p.path), VERSION)]
        imports = []
        if p.uses_math:
            imports.append('import math')
        if p.uses_os:
            imports.append('import os')
        if imports:
            out.append('\n'.join(imports))
        if g_fields:
            out.append('// les variables du programme que lisent les fonctions\nClass PyGlobals {\n%s\n}' %
                       '\n'.join('    %s: %s' % (p.cname(n), self.ctype(t, 0)) for n, t in g_fields))
        helpers = [self.helpers[h] for h in self.helper_order if self.helpers[h]]
        if helpers:
            out.append('// Python, tel quel : // et % arrondis vers le bas, les méthodes que Clair n\'a pas...\n' +
                       '\n\n'.join(helpers))
        out += out_fns
        out.append('def main {\n%s\n}' % '\n'.join(main_lines))
        return '\n\n'.join(out) + '\n'

    def signature(self, fn, extra_g=True):
        params = []
        if fn.uses_g and extra_g:
            params.append('g: PyGlobals')
        for name in fn.params:
            t = settle(fn.vars.get(name, UNK))
            if fn.vars.get(name, UNK) == UNK:
                fail(fn.node, "le type du paramètre %s de %s n'est pas connu" % (name, fn.pyname))
            text = '%s: %s' % (self.p.cname(name), self.ctype(t, fn.node))
            if name in fn.defaults and name in fn.omitted:
                text += ' = %s' % self.expr(fn.defaults[name], Env(self.p.main), t)
            params.append(text)
        return ', '.join(params)

    def write_function(self, fn):
        self.check_ends(fn)
        self.tmp = 0
        sig = self.signature(fn)
        ret = ''
        if fn.returns_value:
            ret = ' -> %s' % self.ctype(fn.ret, fn.node)
        body = self.block(fn.node.body, Env(fn), 1)
        return 'def %s(%s)%s {\n%s\n}' % (fn.name, sig, ret, '\n'.join(body))

    def check_ends(self, fn):
        """a function that returns values must not reach its end (Python would give None)"""
        if fn.returns_value and not always_leaves(fn.node.body):
            fail(fn.node, "%s peut arriver à sa fin sans return (Python rendrait None, que Clair n'a pas) : "
                          "ajoute un return à la fin" % fn.pyname)

    def write_class(self, c):
        lines = ['Class %s {' % c.cname]
        for f, t in c.fields.items():
            if t == UNK:
                fail(c.node, "le type du champ %s.%s n'est pas connu" % (c.name, f))
            lines.append('    %s: %s' % (field_name(f), self.ctype(t, c.node)))
        for m in c.methods.values():
            if not m.called and not m.pyname.startswith('__'):
                pass
            self.tmp = 0
            unknown = [x for x in m.params if m.vars.get(x, UNK) == UNK]
            if unknown:
                lines.append('')
                lines.append('    // %s() n\'est jamais appelée : pas traduite' % m.name)
                continue
            self.check_ends(m)
            sig = self.signature(m)
            ret = ' -> %s' % self.ctype(m.ret, m.node) if m.returns_value else ''
            body = self.block(m.node.body, Env(m), 2)
            lines.append('')
            lines.append('    def %s(%s)%s {' % (m.name, sig, ret))
            lines += body
            lines.append('    }')
        lines.append('}')
        return '\n'.join(lines)

    def write_constructor(self, c):
        """Point(x, y) of Python: an object of Clair made with values of nothing, then __init__ on it"""
        fn = c.init
        self.tmp = 0
        sig = self.signature(fn)
        zeros = ', '.join(self.zero_typed(t, c.node) for t in c.fields.values())
        body = ['    let py_self = %s(%s)' % (c.cname, zeros)]
        body += self.block(fn.node.body, Env(fn), 1)
        body.append('    return py_self')
        return 'def %s(%s) -> %s {\n%s\n}' % (fn.name, sig, c.cname, '\n'.join(body))


def always_leaves(stmts):
    """the block never reaches its end: a return or a raise on every way (while True without break too)"""
    for s in stmts:
        if isinstance(s, (ast.Return, ast.Raise)):
            return True
        if isinstance(s, ast.If) and always_leaves(s.body) and always_leaves(s.orelse):
            return True
        if isinstance(s, ast.While) and isinstance(s.test, ast.Constant) and s.test.value is True and \
                not any(isinstance(x, ast.Break) for x in walk_loop_breaks(s.body)):
            return True
        if isinstance(s, ast.Try):
            if s.finalbody and always_leaves(s.finalbody):
                return True
            body_ok = always_leaves(s.body) or (s.orelse and always_leaves(s.orelse))
            if body_ok and all(always_leaves(h.body) for h in s.handlers):
                return True
        if isinstance(s, ast.With) and always_leaves(s.body):
            return True
    return False


def walk_loop_breaks(stmts):
    """the break statements of this loop (not those of the loops inside)"""
    for s in stmts:
        if isinstance(s, ast.Break):
            yield s
        elif isinstance(s, (ast.For, ast.While)):
            continue
        else:
            for field in ('body', 'orelse', 'finalbody'):
                yield from walk_loop_breaks(getattr(s, field, []) or [])
            for h in getattr(s, 'handlers', []):
                yield from walk_loop_breaks(h.body)


def method_name(name):
    if name.startswith('__') and name.endswith('__'):
        return 'py_' + name.strip('_')
    c = ascii_name(name)
    return c + '_' if c in CLAIR_WORDS else c


def field_name(name):
    c = ascii_name(name)
    return c + '_' if c in CLAIR_WORDS else c


def needs_annotation(value, code):
    return code in ('[]', '{}') or isinstance(value, (ast.List, ast.Dict, ast.Set))


def strip_parens(code):
    if code.startswith('(') and code.endswith(')'):
        depth = 0
        for i, c in enumerate(code):
            if c == '(':
                depth += 1
            elif c == ')':
                depth -= 1
                if depth == 0 and i != len(code) - 1:
                    return code
        return code[1:-1]
    return code


def is_simple(code):
    return code.replace('_', 'a').replace('.', 'a').isalnum() or (code.startswith('"') and code.count('"') == 2) \
        or code.lstrip('-').replace('.', '', 1).isdigit()


def is_simple_tuple(code):
    return True


def is_float_literal(code):
    try:
        float(code.strip('()'))
        return '.' in code or 'e' in code
    except ValueError:
        return False


def is_nonzero_literal(e):
    if isinstance(e, ast.Constant) and isinstance(e.value, (int, float)) and not isinstance(e.value, bool):
        return e.value != 0
    if isinstance(e, ast.UnaryOp) and isinstance(e.op, ast.USub):
        return is_nonzero_literal(e.operand)
    return False


def is_positive_literal(e):
    return isinstance(e, ast.Constant) and isinstance(e.value, int) and not isinstance(e.value, bool) and e.value > 0


def immutable(t):
    t = settle(t)
    if t in (INT, FLOAT, BOOL, STR):
        return True
    if kind(t) == 'tuple':
        return all(immutable(x) for x in t[1])
    return False


def is_const_expr(e, consts, p, cls=None):
    """a value made of numbers, texts and other constants: written once, in a function of its own"""
    if isinstance(e, ast.Constant):
        return e.value is not None
    if isinstance(e, ast.Name):
        return e.id in consts
    if isinstance(e, ast.Tuple):
        return all(is_const_expr(x, consts, p, cls) for x in e.elts)
    if isinstance(e, ast.BinOp):
        return is_const_expr(e.left, consts, p, cls) and is_const_expr(e.right, consts, p, cls)
    if isinstance(e, ast.UnaryOp):
        return is_const_expr(e.operand, consts, p, cls)
    if isinstance(e, ast.Attribute) and isinstance(e.value, ast.Name) and p.imports.get(e.value.id) == ('module', 'math'):
        return e.attr in MATH_CONST
    return False


# ------------------------------------------------------------------------------- where each let goes


def plan_lets(w, fn, body, skip):
    """
    Python's variables belong to the function; Clair's to the block where they are declared.  Each variable
    gets its let in the deepest block that holds all its uses: at its first assignment when it is a plain
    x = ... of that block, else at the top of that block (with a value of nothing).  A variable used only in
    loops that have it as their for variable is the variable of each for of Clair.
    """
    occ = {}                    # name -> [(block path, index of the statement in the block; -1: a for variable)]
    blocks = {}

    def note(name, path, i):
        if name in skip or name not in fn.locals:
            return
        occ.setdefault(name, []).append((path, i))

    def own(node, path, i):
        inner = set()
        for x in ast.walk(node):
            if isinstance(x, (ast.ListComp, ast.SetComp, ast.DictComp, ast.GeneratorExp)):
                for g in x.generators:
                    inner |= names_of_target(g.target)
            elif isinstance(x, ast.Lambda):
                inner |= {a.arg for a in x.args.args}
        for x in ast.walk(node):
            if isinstance(x, ast.Name) and x.id not in inner:
                note(x.id, path, i)

    def walk(stmts, path):
        blocks[path] = stmts
        for i, s in enumerate(stmts):
            if isinstance(s, (ast.If, ast.While)):
                own(s.test, path, i)
                walk(s.body, path + ((i, 'body'),))
                walk(s.orelse, path + ((i, 'else'),))
            elif isinstance(s, ast.For):
                own(s.iter, path, i)
                inner = path + ((i, 'body'),)
                for n in names_of_target(s.target):
                    note(n, inner, -1)
                walk(s.body, inner)
                walk(s.orelse, path + ((i, 'else'),))
            elif isinstance(s, ast.Try):
                walk(s.body, path + ((i, 'try'),))
                for k, h in enumerate(s.handlers):
                    hp = path + ((i, 'h%d' % k),)
                    if h.name:
                        note(h.name, hp, -1)
                    walk(h.body, hp)
                walk(s.orelse, path + ((i, 'else'),))
                walk(s.finalbody, path + ((i, 'fin'),))
            elif isinstance(s, ast.With):
                for item in s.items:
                    own(item.context_expr, path, i)
                walk(s.body, path + ((i, 'with'),))
            else:
                own(s, path, i)

    walk(body, ())

    def owner_for(path, name):
        for k in range(len(path), 0, -1):
            if path[k - 1][1] == 'body':
                st = get_stmt(blocks, path[:k])
                if isinstance(st, ast.For) and name in names_of_target(st.target):
                    return st
        return None

    def written_in_loop(loop, name):
        for y in ast.walk(ast.Module(body=loop.body, type_ignores=[])):
            ts = y.targets if isinstance(y, ast.Assign) else [y.target] if isinstance(y, (ast.AugAssign, ast.AnnAssign, ast.For)) else []
            if any(name in assigned_names(t) for t in ts):
                return True
        return False

    for name, places in occ.items():
        owners = [owner_for(pp, name) for pp, _ in places]
        handler_only = all(ii == -1 and pp and pp[-1][1].startswith('h') for pp, ii in places[:1]) and \
            all(pp[:len(places[0][0])] == places[0][0] for pp, _ in places) and places[0][0] and \
            places[0][0][-1][1].startswith('h') and places[0][1] == -1
        if all(owners) and not any(written_in_loop(o, name) for o in owners):
            continue                # each for declares it
        if handler_only:
            continue                # except ... as e, used in its except only
        paths = [merge_with(pp) for pp, _ in places]
        common = paths[0]
        for pp in paths[1:]:
            k = 0
            while k < len(common) and k < len(pp) and common[k] == pp[k]:
                k += 1
            common = common[:k]
        stmts = blocks.get(common, body)
        firsts = sorted(((pp[len(common)][0] if len(pp) > len(common) else ii), len(pp), ii, pp)
                        for (orig, ii), pp in zip(places, paths))
        first_index, plen, first_i, first_path = firsts[0]
        decl = None
        if plen == len(common) and first_i >= 0:
            st = stmts[first_i]
            if isinstance(st, (ast.Assign, ast.AnnAssign)) and plain_target(st, name) and not reads_before(st, name):
                decl = st
            elif isinstance(st, ast.Assign) and len(st.targets) == 1 and isinstance(st.targets[0], ast.Tuple) and \
                    all(isinstance(x, ast.Name) for x in st.targets[0].elts) and not reads_before(st, name):
                for x in st.targets[0].elts:
                    if x.id == name:
                        w.first_let[id(x)] = True
                        decl = 'tuple'
        if decl == 'tuple':
            pass
        elif decl is not None:
            target = decl.targets[0] if isinstance(decl, ast.Assign) else decl.target
            w.first_let[id(target)] = True
        else:
            info = w.blocks.setdefault(id(stmts), {'hoist': []})
            if name not in info['hoist']:
                info['hoist'].append(name)
        for o in owners:
            if o is not None:
                w.for_info.setdefault(id(o), {})['outer'] = True


def find_block(body, node):
    for x in ast.walk(ast.Module(body=body, type_ignores=[])):
        for field in ('body', 'orelse', 'finalbody'):
            stmts = getattr(x, field, None)
            if isinstance(stmts, list) and node in stmts:
                return stmts
        if isinstance(x, ast.Try):
            for h in x.handlers:
                if node in h.body:
                    return h.body
    return body


def merge_with(path, blocks=None):
    out = []
    for step in path:
        if step[1] == 'with':
            continue
        out.append(step)
    return tuple(out)


def get_stmt(blocks, path):
    parent = blocks.get(path[:-1])
    if parent is None:
        parent = blocks.get(merge_with(path[:-1], blocks))
    return parent[path[-1][0]] if parent is not None else None


def assigned_names(t):
    """the variables an assignment writes (not those of xs[i] = ..., which only reads i)"""
    if isinstance(t, ast.Name):
        return {t.id}
    if isinstance(t, (ast.Tuple, ast.List)):
        out = set()
        for x in t.elts:
            out |= assigned_names(x)
        return out
    if isinstance(t, ast.Starred):
        return assigned_names(t.value)
    return set()


def names_of_target(t):
    return {n.id for n in ast.walk(t) if isinstance(n, ast.Name)}


def is_for_target_first(s, name):
    return name in names_of_target(s.target)


def plain_target(s, name):
    t = s.targets[0] if isinstance(s, ast.Assign) else s.target
    if isinstance(s, ast.Assign) and len(s.targets) != 1:
        return False
    return isinstance(t, ast.Name) and t.id == name and (not isinstance(s, ast.AnnAssign) or s.value is not None)


def reads_before(s, name):
    return any(isinstance(n, ast.Name) and n.id == name for n in ast.walk(s.value))


# ============================================================================================= main


def translate(source, path):
    p = read_program(source, path)
    ty = Typer(p)
    ty.run()
    for name, t in p.main.vars.items():
        pass
    w = Writer(p, ty)
    return w.write()


def main(argv):
    if len(argv) < 2 or argv[1] in ('-h', '--help'):
        print("py2clair (Clair V%s) : traduit un programme Python en Clair\n"
              "    python3 py2clair.py jeu.py            écrit jeu.cl\n"
              "    python3 py2clair.py jeu.py -o x.cl" % VERSION)
        return 0 if len(argv) >= 2 else 2
    src = argv[1]
    out = os.path.splitext(src)[0] + '.cl'
    if len(argv) >= 4 and argv[2] == '-o':
        out = argv[3]
    try:
        with open(src, encoding='utf-8') as f:
            source = f.read()
    except OSError as e:
        print("py2clair: %s : %s" % (src, e.strerror), file=sys.stderr)
        return 1
    try:
        code = translate(source, src)
    except Untranslatable as e:
        where = '%s:%d' % (src, e.line) if e.line else src
        print("py2clair: %s : %s" % (where, e), file=sys.stderr)
        if e.line:
            lines = source.splitlines()
            if 0 < e.line <= len(lines):
                print("    %s" % lines[e.line - 1].strip(), file=sys.stderr)
        return 1
    except RecursionError:
        print("py2clair: %s : programme trop imbriqué" % src, file=sys.stderr)
        return 1
    with open(out, 'w', encoding='utf-8') as f:
        f.write(code)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
