Class Pile {
    items: list[string]

    def depiler() -> string {
        return self.items.pop()
    }
}

def vider(xs: list[int]) {
    xs.clear()
}

def main {
    let xs = [1, 2, 3, 4, 5]
    print(xs.pop())
    print(xs.pop(0))
    print(str(xs))
    xs.insert(1, 9)
    xs.insert(0, 7)
    xs.insert(100, 8)
    xs.insert(-1, 6)
    print(str(xs))
    del xs[2]
    print(str(xs))
    let noms = ["a", "b"]
    for i in range(3) {
        noms.insert(0, "x" + str(i))
    }
    print(str(noms))
    let p = Pile(["un", "deux"])
    print(p.depiler())
    print(str(p.items))
    vider(xs)
    print(str(len(xs)))
    try {
        xs.pop()
    } except IndexError as e {
        print("IndexError: " + e)
    }
    let d = {"a": 1, "b": 2, "c": 3}
    print(str(d.pop("b")))
    print(str(d.pop("z", 0)))
    del d["a"]
    print(str(d))
    try {
        d.pop("zz")
    } except KeyError as e {
        print("KeyError")
    }
    let g: dict[int, string] = {}
    for i in range(20) {
        g[i] = "v" + str(i)
    }
    for i in range(0, 20, 2) {
        del g[i]
    }
    print(str(len(g)))
    print(g[7])
    print(str(7 in g))
    print(str(8 in g))
    g.clear()
    print(str(len(g)))
    g[3] = "t"
    print(str(g))
    let pile: list[list[int]] = [[1], [2, 3]]
    let dernier = pile.pop()
    print(str(dernier))
    let q = [1.5, 2.5]
    q.insert(1, 9.0)
    print(str(q))
    let n = 0
    let file = [0]
    while len(file) > 0 {
        let v = file.pop(0)
        n += 1
        if v < 50 {
            file.append(v * 2 + 1)
            file.append(v * 2 + 2)
        }
    }
    print(str(n))
    ecrire()
}

// V0.84: str() of a dict[int, ...] and of the tuples in a list, as Python writes them
def ecrire() {
    let d: dict[int, string] = {}
    d[3] = "t"
    print(str(d))
    let ps = [(2, "b"), (1, "z")]
    print(str(sorted(ps)))
    print(f"{ps}")
    let h = {"a": (1, 2.5)}
    print(str(h))
}
