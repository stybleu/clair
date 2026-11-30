// V0.77 : les fonctions du programme prennent des arguments nommes, mais seulement ceux de leurs parametres
def aire(largeur: float, hauteur: float = 1.0) -> float {
    return largeur * hauteur
}

def main() {
    print(aire(largeur=2.0, profondeur=3.0))
}
