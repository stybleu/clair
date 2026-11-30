// V0.77 : une requete qui n'aboutit pas arrete le programme, a sa ligne (le ConnectionError de Python)
import requests

def main() {
    print("avant")
    let r = requests.get("http://127.0.0.1:1/rien")
    print(r.status_code)
}
