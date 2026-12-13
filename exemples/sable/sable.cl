// V0.85 : premier essai de sable, l'etape 1 du "Powder Toy" de Clair.
// La grille est une matrix[u8] (ce qu'il y a dans chaque case), l'image une matrix[u32] (la couleur
// de chaque case), dessinee d'un coup par w.pixels(). Le doigt verse l'element choisi avec les
// boutons du bas : du sable, de l'eau, un mur, ou la gomme.
//     clair exemples/sable/sable.cl -o sable && ./sable          (la fenetre s'ouvre dans Chrome)
//     clair --test exemples/sable/sable.cl -o t && ./t           (les tests de la physique)
import gui

// Une case : l'element dans les 4 bits du bas (0 vide, 1 sable, 2 eau, 3 mur) ; le bit 16 : le
// sens ou coule l'eau (1 : vers la droite) ; les 3 bits du haut : une nuance qui suit le grain.

def rgb(r: int, g: int, b: int) -> u32 {
    return u32(r) << 16 | u32(g) << 8 | u32(b)
}

// la couleur de chacune des 256 valeurs d'une case, calculee une fois
def couleurs() -> list[u32] {
    let p: list[u32] = []
    for v in range(256) {
        let e: int = v & 15
        let n: int = (v >> 5) * 2
        let c: u32 = rgb(10, 10, 18)
        if e == 1 {
            c = rgb(206 + n * 2, 176 + n * 2, 96 + n)
        } else if e == 2 {
            c = rgb(28 + n, 92 + n * 2, 196 + n * 2)
        } else if e == 3 {
            c = rgb(96 + n, 96 + n, 108 + n)
        }
        p.append(c)
    }
    return p
}

// le hasard, rapide (xorshift) : rend la graine suivante
def suivant(h: u32) -> u32 {
    let x: u32 = h
    x ^= x << 13
    x ^= x >> 17
    x ^= x << 5
    return x
}

// le grain de (y, x) passe en (y2, x2) si la case est vide ; le sable passe aussi sous l'eau
def essayer(g: matrix[u8], y: int, x: int, y2: int, x2: int, cols: int) -> bool {
    if x2 < 0 or x2 >= cols {
        return false
    }
    let v: u8 = g[y][x]
    let cible: u8 = g[y2][x2]
    let c: u8 = cible & 15
    if c == 0 or (c == 2 and v & 15 == 1) {
        g[y2][x2] = v
        g[y][x] = cible
        return true
    }
    return false
}

// une image de la simulation ; rend la graine du hasard.
// Les lignes vont du bas vers le haut : un grain qui tombe arrive dans une ligne deja faite et ne
// bouge pas deux fois. Chaque ligne se parcourt dans un sens tire au hasard, pour que rien ne
// glisse toujours du meme cote.
def avancer(g: matrix[u8], lignes: int, cols: int, graine: u32) -> u32 {
    let h: u32 = graine
    for k in range(lignes - 1) {
        let y: int = lignes - 2 - k
        h = suivant(h)
        let vers_droite: bool = h & 1 == 1
        let i: int = 0
        while i < cols {
            let x: int = i
            if not vers_droite {
                x = cols - 1 - i
            }
            let v: u8 = g[y][x]
            let e: u8 = v & 15
            if e == 1 or e == 2 {
                // le sable tire son cote au hasard, l'eau garde son sens
                h = suivant(h)
                let d: int = 1
                if (e == 1 and h & 2 == 0) or (e == 2 and v & 16 == 0) {
                    d = -1
                }
                // tout droit, sinon en biais d'un cote puis de l'autre
                let bouge: bool = essayer(g, y, x, y + 1, x, cols)
                if not bouge {
                    bouge = essayer(g, y, x, y + 1, x + d, cols)
                }
                if not bouge {
                    bouge = essayer(g, y, x, y + 1, x - d, cols)
                }
                // l'eau qui ne peut pas descendre coule sur le cote, jusqu'a 3 cases, dans son sens ;
                // bloquee, elle fait demi-tour. Ainsi elle s'etale vite et finit a plat.
                if not bouge and e == 2 {
                    let pos: int = x
                    let n: int = 0
                    while n < 3 and essayer(g, y, pos, y, pos + d, cols) {
                        pos += d
                        n += 1
                    }
                    if n == 0 {
                        d = -d
                        g[y][x] = v ^ 16
                        while n < 3 and essayer(g, y, pos, y, pos + d, cols) {
                            pos += d
                            n += 1
                        }
                    }
                    // partie dans le sens du parcours : on saute les cases qu'elle a passees
                    if (vers_droite and d > 0) or (not vers_droite and d < 0) {
                        i += n
                    }
                }
            }
            i += 1
        }
    }
    return h
}

// pose l'element e (0 : la gomme) dans un disque de rayon r autour de la case (cy, cx).
// Le sable et l'eau tombent en pluie (une case vide sur trois), le mur et la gomme couvrent tout.
def peindre(g: matrix[u8], lignes: int, cols: int, cy: int, cx: int, r: int, e: int, graine: u32) -> u32 {
    let h: u32 = graine
    for dy in range(-r, r + 1) {
        for dx in range(-r, r + 1) {
            let y: int = cy + dy
            let x: int = cx + dx
            if dx * dx + dy * dy <= r * r and y >= 0 and y < lignes and x >= 0 and x < cols {
                h = suivant(h)
                let nuance: u8 = u8((h >> 8) & 15) << 4
                if e == 0 {
                    g[y][x] = 0
                } else if e == 3 {
                    g[y][x] = u8(e) | nuance
                } else if g[y][x] & 15 == 0 and h % 3 == 0 {
                    g[y][x] = u8(e) | nuance
                }
            }
        }
    }
    return h
}

def compter(g: matrix[u8], lignes: int, cols: int, e: int) -> int {
    let n: int = 0
    for y in range(lignes) {
        for x in range(cols) {
            if int(g[y][x] & 15) == e {
                n += 1
            }
        }
    }
    return n
}

def main() -> int {
    if not gui.available() {
        print("pas de fenetre : lancer le programme dans Termux (Chrome), ou installer SDL3")
        return 1
    }
    let w: Window = gui.open("Sable", 0, 0)
    let taille: int = 4                      // pixels de l'ecran par case
    let barre: int = 140                     // la hauteur de la barre des boutons, en bas
    let cols: int = w.width() / taille
    let lignes: int = (w.height() - barre) / taille
    let g: matrix[u8] = matrix(lignes, cols)
    let img: matrix[u32] = matrix(lignes, cols)
    let palette: list[u32] = couleurs()
    let noms: list[string] = ["Sable", "Eau", "Mur", "Gomme"]
    let elements: list[int] = [1, 2, 3, 0]
    let choix: int = 0
    let graine: u32 = 2463534242
    let avant_x: float = -1.0
    let avant_y: float = -1.0
    let bas: float = float(lignes * taille)
    while w.running() {
        // le doigt verse l'element choisi, tout le long du trait depuis l'image d'avant
        if w.mouse_down(1) and w.mouse_y() < bas {
            let mx: float = w.mouse_x()
            let my: float = w.mouse_y()
            if avant_x < 0.0 {
                avant_x = mx
                avant_y = my
            }
            let pas: int = int(max(abs(mx - avant_x), abs(my - avant_y)) / float(taille * 3)) + 1
            for s in range(1, pas + 1) {
                let t: float = float(s) / float(pas)
                let px: int = int(avant_x + (mx - avant_x) * t)
                let py: int = int(avant_y + (my - avant_y) * t)
                graine = peindre(g, lignes, cols, py / taille, px / taille, 6, elements[choix], graine)
            }
            avant_x = mx
            avant_y = my
        } else {
            avant_x = -1.0
        }
        graine = avancer(g, lignes, cols, graine)
        for y in range(lignes) {
            for x in range(cols) {
                img[y][x] = palette[g[y][x]]
            }
        }
        w.clear(gui.rgb(20, 20, 28))
        w.pixels(img, 0.0, 0.0, float(cols * taille), bas)
        let bw: float = float(w.width()) / 5.0
        let by: float = bas + 30.0
        for k in range(4) {
            if w.button(noms[k], float(k) * bw + 8.0, by, bw - 16.0, 80.0) {
                choix = k
            }
            if k == choix {
                w.frame(float(k) * bw + 3.0, by - 5.0, bw - 6.0, 90.0, gui.color("jaune"))
            }
        }
        if w.button("Vider", 4.0 * bw + 8.0, by, bw - 16.0, 80.0) {
            for y in range(lignes) {
                for x in range(cols) {
                    g[y][x] = 0
                }
            }
        }
        w.text(format(w.fps(), ".0f") + " images/s", 12.0, 12.0, 24.0, gui.color("blanc"))
        w.present()
    }
    print(f"sable {compter(g, lignes, cols, 1)}, eau {compter(g, lignes, cols, 2)}, mur {compter(g, lignes, cols, 3)}")
    return 0
}

test "un grain de sable tombe jusqu'en bas" {
    let g: matrix[u8] = matrix(10, 5)
    g[0][2] = 1
    let h: u32 = 7
    for k in range(20) {
        h = avancer(g, 10, 5, h)
    }
    assert_equal(int(g[9][2]), 1)
    assert_equal(compter(g, 10, 5, 1), 1)
}

test "le sable fait un tas, sans rien perdre" {
    let g: matrix[u8] = matrix(30, 41)
    let h: u32 = 12345
    let verse: int = 0
    for k in range(300) {
        if verse < 100 and g[0][20] == 0 {
            g[0][20] = 1
            verse += 1
        }
        h = avancer(g, 30, 41, h)
    }
    assert_equal(verse, 100)
    assert_equal(compter(g, 30, 41, 1), 100)
    // un tas : plus haut au milieu que sur les bords
    let milieu: int = 0
    let bord: int = 0
    for y in range(30) {
        milieu += int(g[y][20] & 15)
        bord += int(g[y][8] & 15)
    }
    assert(milieu > bord + 2)
}

test "l'eau s'etale a plat et le sable coule dessous" {
    let g: matrix[u8] = matrix(12, 30)
    let h: u32 = 99
    let verse: int = 0
    for k in range(600) {
        if verse < 60 and g[0][15] == 0 {
            g[0][15] = 2
            verse += 1
        }
        h = avancer(g, 12, 30, h)
    }
    assert_equal(verse, 60)
    assert_equal(compter(g, 12, 30, 2), 60)
    // 60 gouttes sur 30 colonnes : deux lignes d'eau pleines, rien au-dessus
    assert_equal(compter(g, 10, 30, 2), 0)
    g[0][5] = 1
    for k in range(30) {
        h = avancer(g, 12, 30, h)
    }
    assert_equal(int(g[11][5] & 15), 1)
    assert_equal(compter(g, 12, 30, 2), 60)
}

test "un mur arrete le sable" {
    let g: matrix[u8] = matrix(10, 5)
    let h: u32 = 1
    h = peindre(g, 10, 5, 5, 2, 9, 3, h)
    for y in range(6) {
        for x in range(5) {
            g[y][x] = 0
        }
    }
    g[0][2] = 1
    for k in range(20) {
        h = avancer(g, 10, 5, h)
    }
    assert_equal(int(g[5][2] & 15), 1)
    assert_equal(int(g[6][2] & 15), 3)
}

test "les couleurs" {
    let p: list[u32] = couleurs()
    assert_equal(len(p), 256)
    assert_equal(p[0], rgb(10, 10, 18))
    assert_equal(p[1], rgb(206, 176, 96))
    assert_equal(p[0x52], rgb(32, 100, 204))
}
