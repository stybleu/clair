// V0.77 : une valeur json se lit avec un texte ou un entier
import json

def main() {
    let d = json.loads("[1, 2]")
    print(d[1.5])
}
