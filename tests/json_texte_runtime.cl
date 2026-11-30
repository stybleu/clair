// V0.77 : un texte qui n'est pas du json arrete le programme a sa ligne, avec le message de Python
import json

def main() {
    print("debut")
    let d = json.loads("{\"a\": 1,\n \"b\" 2}")
    print(d)
}
