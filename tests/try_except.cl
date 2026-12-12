// V0.80 : try / except / else / finally, raise, et None pour les valeurs json
import json
import os

def lire(s: string) -> int {
    try {
        return int(s)
    } except ValueError {
        return -1
    }
}

def divise(a: int, b: int) -> int {
    return a / b
}

// une erreur dans une fonction qui a ses grands nombres : leur pile est remise en place
def fact(n: int) -> bigint {
    let r = bigint(1)
    for i in range(1, n + 1) {
        r = r * i
    }
    if n == 13 {
        raise ValueError("treize")
    }
    return r
}

// le finally passe avant le return, et après l'except
def liste(n: int) -> list[int] {
    let xs: list[int] = []
    try {
        for i in range(n) {
            xs.append(i * i)
        }
        if n > 3 {
            raise OverflowError("trop")
        }
        return xs
    } except OverflowError {
        return [0]
    } finally {
        xs.append(-1)
    }
}

def produit(a: matrix[float], b: matrix[float], c: matrix[float]) -> int {
    for i in range(rows(a)) {
        for k in range(cols(a)) {
            let aik: float = a[i][k]
            for j in range(cols(b)) {
                c[i][j] = c[i][j] + aik * b[k][j]
            }
        }
    }
    return 0
}

def main() {
    // les erreurs de Clair, avec leur famille
    print(lire("42"))
    print(lire("abc"))
    try {
        let xs = [1, 2, 3]
        print(xs[10])
    } except IndexError as e {
        print("IndexError : " + e)
    }
    try {
        print(divise(1, 0))
    } except ArithmeticError as e {
        print("ArithmeticError : " + e)
    }
    let d = {"a": 1}
    try {
        print(d["b"])
    } except (ValueError, KeyError) as e {
        print("KeyError : " + e)
    }
    try {
        print(float("x1"))
    } except LookupError {
        print("pas moi")
    } except ValueError as e {
        print("ValueError : " + e)
    }
    try {
        let vide: list[int] = []
        print(max(vide))
    } except Exception as e {
        print("Exception : " + e)
    }
    try {
        print(ord("ab"))
    } except TypeError as e {
        print("TypeError : " + e)
    }

    // une variable changée dans le try garde sa valeur ; finally passe toujours
    let n = 0
    try {
        n = 5
        n = n + int("x")
    } except Exception as e {
        print("n vaut " + str(n) + " : " + e)
    } finally {
        print("finally")
    }

    // raise, else
    try {
        raise ValueError("mauvais montant")
    } except ValueError as e {
        print("attrape : " + e)
    } else {
        print("pas d'erreur")
    }
    try {
        print("rien")
    } except {
        print("jamais")
    } else {
        print("else")
    }

    // break et continue sortent du try par son finally
    for i in range(5) {
        try {
            if i == 1 {
                continue
            }
            if i == 3 {
                break
            }
            print("tour " + str(i))
        } finally {
            print("fin du tour " + str(i))
        }
    }

    // un try dans un try ; une erreur qui n'est pas pour l'except du dedans va dehors, après son finally
    try {
        try {
            raise KeyError("dedans")
        } except ValueError {
            print("pas moi")
        } finally {
            print("finally dedans")
        }
    } except LookupError as e {
        print("dehors : " + e)
    }

    // raise seul : la même erreur, plus loin
    try {
        try {
            let z = 1 / 0
            print(z)
        } except ZeroDivisionError {
            print("je relance")
            raise
        }
    } except Exception as e {
        print("relancee : " + e)
    }

    // une erreur dans un except, avec un finally
    try {
        try {
            raise ValueError("un")
        } except ValueError {
            raise RuntimeError("deux")
        } finally {
            print("finally avant deux")
        }
    } except RuntimeError as e {
        print("dehors : " + e)
    }

    // les grands nombres, les listes, les lambdas
    let total = bigint(0)
    for k in range(10, 16) {
        try {
            total = total + fact(k)
        } except ValueError as e {
            print("saute " + e)
        }
    }
    print(total)
    print(len(liste(2)))
    print(len(liste(5)))
    let f: def(int) -> int = lambda x: 100 / x
    try {
        print(f(0))
    } except ZeroDivisionError as e {
        print("lambda : " + e)
    }

    // les messages gardés dans une liste vivent après l'except
    let erreurs: list[string] = []
    for s in ["1", "deux", "3", "quatre"] {
        try {
            let v = int(s)
            print(v)
        } except ValueError as e {
            erreurs.append(e)
        }
    }
    print(len(erreurs))
    print(erreurs[1])

    // un produit de matrices sur plusieurs coeurs, dans un try
    let a: matrix[float] = matrix(64, 64)
    let b: matrix[float] = matrix(64, 64)
    let c: matrix[float] = matrix(64, 64)
    for i in range(64) {
        for j in range(64) {
            a[i][j] = float(i + j)
            b[i][j] = float(i - j)
        }
    }
    try {
        produit(a, b, c)
        print(c[3][5])
        print(c[64][0])
    } except IndexError {
        print("matrice : IndexError")
    }

    // les erreurs des modules : json dit déjà le nom de la sienne
    try {
        let v = json.loads("{oops")
        print(v)
    } except JSONDecodeError as e {
        print("JSONDecodeError : " + e)
    }
    try {
        let v = json.loads("[1, 2]")
        print(v["a"])
    } except LookupError {
        print("pas moi")
    } except TypeError as e {
        print("TypeError : " + e)
    }

    // None : les valeurs json
    let p = json.loads("{\"nom\": \"Ada\", \"age\": null}")
    print(p.get("nom") is None)
    print(p.get("ville") is None)
    print(p["age"] is None)
    print(p["age"] is not None)
    let rien = None
    print(rien)
    print(json.dumps({"a": None, "b": [1, None]}))

    // os.exit dans un try n'est pas une erreur : le programme s'arrête
    try {
        if len(os.args()) > 0 {
            os.exit(3)
        }
    } except Exception {
        print("jamais")
    }

    // une erreur qui n'est pas attrapée arrête le programme, comme avant
    raise SoldeError("le solde est faux")
}
