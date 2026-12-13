// V0.82 : la fenetre du module gui dans le navigateur ; tests/gui_web_client.c joue le role de la page
// (tests/run_tests.sh) : une page de 412 x 860, un clic sur OK, la touche espace, un texte tape,
// une page tournee (500 x 700), des pixels lus (7, 8, 9 partout), une copie relue comme image.
import gui

def couleur(c: Color) -> string {
    return f"{c.r},{c.g},{c.b}"
}

def main() -> int {
    let w: Window = gui.open("Essai web", 0, 0)
    print(f"taille {w.width()} x {w.height()}")
    let images = 0
    let clics = 0
    let espaces = 0
    let texte = ""
    let grille: list[float] = [0.0, 0.5, 1.0, 0.25]
    let couleurs: matrix[u32] = matrix(2, 3)             // V0.85 : w.pixels(), 3 x 2 cases
    couleurs[0][0] = 0xFF8000
    couleurs[1][2] = 0x0000FF
    let photos: list[Image] = []
    while w.running() {
        for i in range(w.event_count()) {
            let e: Event = w.event(i)
            if e.kind == "text" {
                texte += e.text
            } elif e.kind == "resize" {
                print(f"nouvelle taille {int(e.x)} x {int(e.y)} : {w.width()} x {w.height()}")
            } elif e.kind == "key_down" {
                print("touche " + e.key)
            } elif e.kind == "mouse_down" {
                print(f"appui {int(e.x)} {int(e.y)} bouton {e.button}")
            }
        }
        w.clear(gui.color("noir"))
        w.rect(10.0, 10.0, 30.0, 20.0, gui.color("rouge"))
        w.frame(5.0, 5.0, 60.0, 40.0, gui.color("blanc"))
        w.circle(100.0, 60.0, 20.0, gui.hex("#ffcc00"))
        w.ring(100.0, 60.0, 26.0, gui.rgb(0, 200, 0))
        w.lines([120.0, 140.0, 160.0], [100.0, 90.0, 100.0], gui.color("ciel"))
        w.point(3.0, 3.0, gui.color("blanc"))
        w.field(grille, 2, 2, 200.0, 10.0, 40.0, 40.0, gui.color("vert"))
        w.pixels(couleurs, 250.0, 10.0, 30.0, 20.0)
        w.text("Été", 150.0, 10.0, 16.0, gui.color("blanc"))
        if w.button("OK", 10.0, 80.0, 60.0, 30.0) {
            clics += 1
        }
        if w.key_pressed("espace") {
            espaces += 1
        }
        if images == 5 {
            print("pixel " + couleur(w.pixel(3, 4)))
            print("copie " + str(w.screenshot("gui_web.png")) + " " + str(w.screenshot("gui_web.bmp")))
        }
        if images == 7 {
            photos.append(gui.image("gui_web.png"))
            photos.append(gui.image("gui_web.bmp"))
            print(f"image PNG {photos[0].width} x {photos[0].height}, BMP {photos[1].width} x {photos[1].height}")
        }
        for p in photos {
            w.draw_rotated(p, 300.0, 300.0, 80.0, 60.0, 30.0)
        }
        images += 1
        w.present()
    }
    print(f"images {images}, clics {clics}, espace {espaces}, texte {texte}")
    w.close()
    return 0
}
