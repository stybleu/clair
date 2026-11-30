// V0.77 : un parametre sans valeur par defaut doit etre donne
def salue(nom: string, fin: string = "!") -> string {
    return "Salut " + nom + fin
}

def main() {
    print(salue(fin="?"))
}
