// V0.77 : un objet ne devient pas une valeur json (Python : Object of type Point is not JSON serializable)
import json

Class Point {
    x: int
    y: int
}

def main() {
    let v: json = Point(1, 2)
    print(v)
}
