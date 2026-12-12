// Une fourmilière : des fourmis autonomes qui trouvent la nourriture et tracent leurs chemins
// avec des phéromones. Chaque fourmi ne connaît que ce qu'elle sent autour d'elle.
//
//   ./build/clair exemples/fourmis/fourmis.cl -o fourmis && ./fourmis
//
// La fenêtre s'ouvre dans Chrome (module gui, V0.82). Glisser le doigt : se déplacer sur la carte.
// Toucher sans glisser : poser un tas de nourriture. Les boutons : zoom, pause, vitesse, phéromones.
//
// - Les éclaireuses explorent au hasard et suivent peu les traces ; les ouvrières suivent les traces.
// - En partant du nid, une fourmi dépose la phéromone « vers le nid » ; chargée, elle dépose
//   « vers la nourriture ». Plus elle est loin de son départ, moins elle en dépose : les traces
//   montrent le chemin. Elles s'évaporent et s'étalent : un chemin utilisé se renforce, un chemin
//   abandonné s'efface.
// - Chaque tas a un stock qui s'épuise ; une ouvrière porte au plus 3 unités, une éclaireuse 1.
// - Une fourmi s'use dehors : au nid, elle mange une unité du stock ; si elle s'épuise, elle meurt.
//   Le nid fait naître une fourmi pour 10 unités quand il en a assez. Tous les 1 500 pas, un tas
//   pousse ailleurs (s'il y en a moins de 8 pleins) : sans nourriture, la colonie s'éteint.
import gui
import math

// la carte : 2 400 x 1 600 ; la grille des phéromones : 240 x 160 cases de 10 x 10

Class Tas {
    x: float
    y: float
    stock: int
}

Class Rocher {
    x: float
    y: float
    r: float
}

Class Nid {
    x: float
    y: float
    stock: int
    rapporte: int
    nees: int
    mortes: int
}

Class Fourmi {
    x: float
    y: float
    angle: float
    eclaireuse: bool
    charge: int
    capacite: int
    energie: float
    depuis: float        // les pas depuis le nid (sans charge) ou depuis la nourriture (chargée)
    vivante: bool
}

Class Monde {
    nid: Nid
    tas: list[Tas]
    rochers: list[Rocher]
    fourmis: list[Fourmi]
    vers_nid: list[float]           // phéromones déposées en partant du nid
    vers_nourriture: list[float]    // déposées en rapportant de la nourriture
    tampon: list[float]
    pas: int
}

def case_de(x: float, y: float) -> int {
    let i = int(x / 10.0)
    let j = int(y / 10.0)
    if i < 0 or j < 0 or i >= 240 or j >= 160 {
        return -1
    }
    return j * 240 + i
}

def sentir(piste: list[float], x: float, y: float) -> float {
    let k = case_de(x, y)
    if k < 0 {
        return -1.0
    }
    return piste[k]
}

def libre(m: Monde, x: float, y: float) -> bool {
    if x < 2.0 or y < 2.0 or x > 2400.0 - 2.0 or y > 1600.0 - 2.0 {
        return false
    }
    for r in m.rochers {
        let dx = x - r.x
        let dy = y - r.y
        if dx * dx + dy * dy < r.r * r.r {
            return false
        }
    }
    return true
}

def nouvelle_fourmi(nid: Nid, eclaireuse: bool) -> Fourmi {
    let capacite = 3
    if eclaireuse {
        capacite = 1
    }
    return Fourmi(nid.x, nid.y, uniform(0.0, 2.0 * math.pi), eclaireuse, 0, capacite, 1.0, 0.0, true)
}

// une fourmi : ce qu'elle sent, ce qu'elle décide, un pas
def agir(m: Monde, f: Fourmi) {
    let piste = m.vers_nourriture
    if f.charge > 0 {
        piste = m.vers_nid
    }
    // trois capteurs devant elle : à gauche, au milieu, à droite
    let d = 24.0
    let g = sentir(piste, f.x + d * math.cos(f.angle - 0.55), f.y + d * math.sin(f.angle - 0.55))
    let c = sentir(piste, f.x + d * math.cos(f.angle), f.y + d * math.sin(f.angle))
    let dr = sentir(piste, f.x + d * math.cos(f.angle + 0.55), f.y + d * math.sin(f.angle + 0.55))
    // une éclaireuse suit peu les traces : elle ouvre les chemins
    let suit = true
    if f.eclaireuse and f.charge == 0 {
        suit = random() < 0.25
    }
    if suit and (g > 0.01 or dr > 0.01 or c > 0.01) {
        if g > c and g > dr {
            f.angle -= 0.35
        } elif dr > c and dr > g {
            f.angle += 0.35
        }
    }
    let hasard = 0.28
    if f.eclaireuse {
        hasard = 0.6
    }
    f.angle += (random() - 0.5) * hasard

    // ce qu'elle voit de près : la nourriture (sans charge), le nid (chargée)
    if f.charge == 0 {
        let vue = 70.0
        if f.eclaireuse {
            vue = 110.0
        }
        for t in m.tas {
            if t.stock <= 0 {
                continue
            }
            let dx = t.x - f.x
            let dy = t.y - f.y
            let dist = math.sqrt(dx * dx + dy * dy)
            if dist < vue {
                f.angle = math.atan2(dy, dx)
                if dist < 6.0 + math.sqrt(float(t.stock)) {
                    let prise = min(f.capacite, t.stock)
                    t.stock -= prise
                    f.charge = prise
                    f.angle += math.pi
                    f.depuis = 0.0
                }
                break
            }
        }
    } else {
        let dx = m.nid.x - f.x
        let dy = m.nid.y - f.y
        let dist = math.sqrt(dx * dx + dy * dy)
        if dist < 140.0 {
            f.angle = math.atan2(dy, dx)
        }
    }
    // au nid : elle pose sa charge, mange si elle en a besoin, repart
    let ndx = m.nid.x - f.x
    let ndy = m.nid.y - f.y
    if ndx * ndx + ndy * ndy < 30.0 * 30.0 {
        if f.charge > 0 {
            m.nid.stock += f.charge
            m.nid.rapporte += f.charge
            f.charge = 0
            f.angle += math.pi
        }
        if f.energie < 0.7 and m.nid.stock > 0 {
            m.nid.stock -= 1
            f.energie = 1.0
        }
        f.depuis = 0.0
    }

    // un pas ; un rocher ou le bord : elle se retourne
    let v = 1.7
    if f.eclaireuse {
        v = 2.3
    }
    let nx = f.x + v * math.cos(f.angle)
    let ny = f.y + v * math.sin(f.angle)
    if libre(m, nx, ny) {
        f.x = nx
        f.y = ny
    } else {
        f.angle += math.pi + (random() - 0.5) * 1.2
    }

    // elle dépose sa phéromone, moins à mesure qu'elle s'éloigne de son départ
    let k = case_de(f.x, f.y)
    if k >= 0 {
        let force = 0.12 * math.exp(-f.depuis / 900.0)
        if f.charge > 0 {
            let recrue = 1.0
            if f.eclaireuse {
                recrue = 2.0
            }
            m.vers_nourriture[k] = min(1.5, m.vers_nourriture[k] + force * recrue * float(f.charge) / float(f.capacite))
        } else {
            m.vers_nid[k] = min(1.5, m.vers_nid[k] + force)
        }
    }
    f.depuis += 1.0
    f.energie -= 1.0 / 8000.0
    if f.energie <= 0.0 {
        f.vivante = false
    }
}

// les phéromones s'évaporent ; tous les 4 pas, elles s'étalent un peu sur les cases voisines
def evaporer(m: Monde) {
    let n = 240 * 160
    for k in range(n) {
        m.vers_nid[k] *= 0.9965
        m.vers_nourriture[k] *= 0.995
    }
    if m.pas % 4 == 0 {
        etaler(m.vers_nid, m.tampon)
        etaler(m.vers_nourriture, m.tampon)
    }
}

def etaler(p: list[float], t: list[float]) {
    for j in range(1, 160 - 1) {
        for i in range(1, 240 - 1) {
            let k = j * 240 + i
            t[k] = 0.84 * p[k] + 0.04 * (p[k - 1] + p[k + 1] + p[k - 240] + p[k + 240])
        }
    }
    for j in range(1, 160 - 1) {
        for i in range(1, 240 - 1) {
            let k = j * 240 + i
            p[k] = t[k]
        }
    }
}

// un tas de nourriture, loin du nid et pas sur un rocher
def poser_tas(m: Monde) {
    let pose = false
    while not pose {
        let x = uniform(80.0, 2400.0 - 80.0)
        let y = uniform(80.0, 1600.0 - 80.0)
        let dx = x - m.nid.x
        let dy = y - m.nid.y
        if dx * dx + dy * dy > 350.0 * 350.0 and libre(m, x, y) {
            m.tas.append(Tas(x, y, randint(200, 700)))
            pose = true
        }
    }
}

def simuler(m: Monde) {
    for f in m.fourmis {
        agir(m, f)
    }
    evaporer(m)
    m.pas += 1
    // les mortes s'en vont ; le nid fait naître une fourmi pour 10 unités (jusqu'à 300)
    if m.pas % 50 == 0 {
        let restent: list[Fourmi] = []
        for f in m.fourmis {
            if f.vivante {
                restent.append(f)
            } else {
                m.nid.mortes += 1
            }
        }
        m.fourmis = restent
        while m.nid.stock >= 30 and len(m.fourmis) < 300 {
            m.nid.stock -= 10
            m.fourmis.append(nouvelle_fourmi(m.nid, random() < 0.15))
            m.nid.nees += 1
        }
    }
    // de la nourriture pousse ailleurs, de temps en temps (au plus 8 tas pleins)
    if m.pas % 1500 == 0 {
        let pleins = 0
        for t in m.tas {
            if t.stock > 0 {
                pleins += 1
            }
        }
        if pleins < 8 {
            poser_tas(m)
        }
    }
}

def creer_monde() -> Monde {
    let nid = Nid(2400.0 / 2.0, 1600.0 / 2.0, 20, 0, 0, 0)
    let tas: list[Tas] = []
    let rochers: list[Rocher] = []
    let m = Monde(nid, tas, rochers, [], [], [], [], 0)
    for k in range(10) {
        let x = uniform(100.0, 2400.0 - 100.0)
        let y = uniform(100.0, 1600.0 - 100.0)
        let dx = x - nid.x
        let dy = y - nid.y
        if dx * dx + dy * dy > 250.0 * 250.0 {
            m.rochers.append(Rocher(x, y, uniform(30.0, 90.0)))
        }
    }
    for k in range(7) {
        poser_tas(m)
    }
    for k in range(240 * 160) {
        m.vers_nid.append(0.0)
        m.vers_nourriture.append(0.0)
        m.tampon.append(0.0)
    }
    for k in range(120) {
        m.fourmis.append(nouvelle_fourmi(nid, k % 6 == 0))
    }
    return m
}

def main() -> int {
    seed(7)
    let m = creer_monde()
    let w: Window = gui.open("Fourmilière", 0, 0)
    let W = float(w.width())
    let H = float(w.height())
    // la caméra : le coin en haut à gauche (sur la carte) et le zoom ; au début, toute la carte
    let zoom = min(W / 2400.0, (H - 120.0) / 1600.0)
    let cam_x = (2400.0 - W / zoom) / 2.0
    let cam_y = (1600.0 - H / zoom) / 2.0
    let pause = false
    let vitesse = 2
    let pheromones = true
    let appui_x = 0.0
    let appui_y = 0.0
    let glisse = false
    let fond = gui.rgb(46, 36, 28)
    while w.running() {
        W = float(w.width())
        H = float(w.height())
        let bas = H - 56.0
        // le doigt : glisser déplace la carte, toucher pose de la nourriture
        if w.mouse_pressed(1) {
            appui_x = w.mouse_x()
            appui_y = w.mouse_y()
            glisse = false
        }
        if w.mouse_down(1) and appui_y < bas {
            let dx = w.mouse_x() - appui_x
            let dy = w.mouse_y() - appui_y
            if glisse or dx * dx + dy * dy > 64.0 {
                cam_x -= dx / zoom
                cam_y -= dy / zoom
                appui_x = w.mouse_x()
                appui_y = w.mouse_y()
                glisse = true
            }
        }
        if w.clicked() and not glisse and appui_y < bas and w.mouse_y() < bas {
            let x = cam_x + w.mouse_x() / zoom
            let y = cam_y + w.mouse_y() / zoom
            if libre(m, x, y) {
                m.tas.append(Tas(x, y, 300))
            }
        }

        if not pause {
            for k in range(vitesse) {
                simuler(m)
            }
        }

        // la carte
        w.clear(gui.rgb(20, 16, 12))
        w.rect(-cam_x * zoom, -cam_y * zoom, 2400.0 * zoom, 1600.0 * zoom, fond)
        if pheromones {
            w.field(m.vers_nid, 240, 160, -cam_x * zoom, -cam_y * zoom, 2400.0 * zoom, 1600.0 * zoom, gui.rgba(70, 140, 255, 200))
            w.field(m.vers_nourriture, 240, 160, -cam_x * zoom, -cam_y * zoom, 2400.0 * zoom, 1600.0 * zoom, gui.rgba(120, 255, 90, 230))
        }
        for r in m.rochers {
            w.circle((r.x - cam_x) * zoom, (r.y - cam_y) * zoom, r.r * zoom, gui.rgb(112, 108, 100))
        }
        let reste = 0
        for t in m.tas {
            if t.stock > 0 {
                reste += t.stock
                let rayon = (4.0 + math.sqrt(float(t.stock))) * zoom
                w.circle((t.x - cam_x) * zoom, (t.y - cam_y) * zoom, max(rayon, 3.0), gui.rgb(90, 200, 60))
                if zoom > 0.5 {
                    w.text(str(t.stock), (t.x - cam_x) * zoom - 12.0, (t.y - cam_y) * zoom - rayon - 14.0, 10.0, gui.color("blanc"))
                }
            }
        }
        let nid_x = (m.nid.x - cam_x) * zoom
        let nid_y = (m.nid.y - cam_y) * zoom
        w.circle(nid_x, nid_y, max(30.0 * zoom, 5.0), gui.rgb(150, 90, 40))
        w.ring(nid_x, nid_y, max(30.0 * zoom, 5.0), gui.rgb(220, 160, 90))
        // les fourmis : un petit triangle dans le sens de leur marche
        let taille = max(5.0 * zoom, 2.5)
        let ouvriere = gui.rgb(235, 210, 170)
        let eclaireuse = gui.rgb(255, 110, 60)
        let charge = gui.rgb(120, 255, 90)
        for f in m.fourmis {
            let sx = (f.x - cam_x) * zoom
            let sy = (f.y - cam_y) * zoom
            if sx < -10.0 or sy < -10.0 or sx > W + 10.0 or sy > H + 10.0 {
                continue
            }
            let ca = math.cos(f.angle)
            let sa = math.sin(f.angle)
            let couleur = ouvriere
            if f.eclaireuse {
                couleur = eclaireuse
            }
            w.triangle(sx + ca * taille * 1.4, sy + sa * taille * 1.4, sx - ca * taille + sa * taille * 0.7,
                       sy - sa * taille - ca * taille * 0.7, sx - ca * taille - sa * taille * 0.7,
                       sy - sa * taille + ca * taille * 0.7, couleur)
            if f.charge > 0 {
                w.circle(sx + ca * taille * 1.6, sy + sa * taille * 1.6, max(taille * 0.5, 1.5), charge)
            }
        }

        // ce que fait la colonie
        let eclaireuses = 0
        for f in m.fourmis {
            if f.eclaireuse {
                eclaireuses += 1
            }
        }
        let l1 = f"{len(m.fourmis)} fourmis : {len(m.fourmis) - eclaireuses} ouvrières, {eclaireuses} éclaireuses"
        let l2 = f"Nid {m.nid.stock} · rapporté {m.nid.rapporte} · dehors {reste}"
        let l3 = f"nées {m.nid.nees} · mortes {m.nid.mortes} · {w.fps():.0f} i/s"
        let ts = min(13.0, (W - 16.0) / float(max(len(l1), len(l2))))
        w.rect(0.0, 0.0, W, ts * 3.0 + 22.0, gui.rgba(0, 0, 0, 150))
        w.text(l1, 8.0, 6.0, ts, gui.color("blanc"))
        w.text(l2, 8.0, 12.0 + ts, ts, gui.rgb(150, 230, 120))
        w.text(l3, 8.0, 18.0 + 2.0 * ts, ts, gui.rgb(170, 175, 190))

        // les boutons
        let bw = W / 5.0
        if w.button("-", 4.0, bas + 6.0, bw - 8.0, 44.0) {
            let cx = cam_x + W / 2.0 / zoom
            let cy = cam_y + H / 2.0 / zoom
            zoom = max(zoom / 1.5, 0.05)
            cam_x = cx - W / 2.0 / zoom
            cam_y = cy - H / 2.0 / zoom
        }
        if w.button("+", bw + 4.0, bas + 6.0, bw - 8.0, 44.0) {
            let cx = cam_x + W / 2.0 / zoom
            let cy = cam_y + H / 2.0 / zoom
            zoom = min(zoom * 1.5, 4.0)
            cam_x = cx - W / 2.0 / zoom
            cam_y = cy - H / 2.0 / zoom
        }
        let mot_pause = "Pause"
        if pause {
            mot_pause = "Lecture"
        }
        if w.button(mot_pause, 2.0 * bw + 4.0, bas + 6.0, bw - 8.0, 44.0) {
            pause = not pause
        }
        if w.button(f"x{vitesse}", 3.0 * bw + 4.0, bas + 6.0, bw - 8.0, 44.0) {
            vitesse = vitesse * 2
            if vitesse > 16 {
                vitesse = 1
            }
        }
        if w.button("Traces", 4.0 * bw + 4.0, bas + 6.0, bw - 8.0, 44.0) {
            pheromones = not pheromones
        }
        w.present()
    }
    print(f"pas {m.pas}, tas {len(m.tas)}, fourmis {len(m.fourmis)}, rapporté {m.nid.rapporte}, nid {m.nid.stock}, nées {m.nid.nees}, mortes {m.nid.mortes}")
    return 0
}
