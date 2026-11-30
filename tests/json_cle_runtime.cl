// V0.77 : une cle qui manque arrete le programme a sa ligne, comme le KeyError de Python
import json

def main() {
    let d = json.loads("{\"a\": 1}")
    print(d["a"])
    print(d["b"])
}
