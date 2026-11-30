// V0.77 : une valeur json du mauvais type pour une variable de Clair arrete le programme a sa ligne
import json

def main() {
    let d = json.loads("{\"age\": \"36\"}")
    let age: int = d["age"]
    print(age)
}
