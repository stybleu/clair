// V0.77 : une valeur json a les methodes get, keys, values, items, append et celles d'un texte
import json

def main() {
    let d = json.loads("{\"a\": 1}")
    print(d.pop("a"))
}
