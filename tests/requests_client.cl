// V0.77 : le module requests, contre le serveur de tests/requests/serveur.cl (son port dans PORT) ;
// requests_client.expected est la sortie du meme programme en Python avec requests (tests/requests_client.py).
import requests
import json
import os

def main() {
    let base = "http://127.0.0.1:" + os.env("PORT", "0")

    // get, avec params et headers
    let r = requests.get(base + "/echo", params={"q": "clair web", "n": 2, "liste": [1, 2], "e": "été"}, headers={"X-Test": "oui"})
    print(r.status_code)
    print(r.ok)
    print(r.reason)
    print(r.url.replace(base, "BASE"))
    print(r.headers["content-type"])
    print(r.headers["Content-Type"])
    let d = r.json()
    print(d["methode"])
    print(d["args"])
    print(d["x"])

    // post : json, formulaire, texte
    r = requests.post(base + "/echo", json={"a": 1, "b": [true, json.loads("null")], "c": "é"})
    d = r.json()
    print(d["methode"])
    print(d["type"])
    print(d["corps"])
    print(json.loads(d["corps"])["b"])
    r = requests.post(base + "/echo", data={"nom": "Ada Lovelace", "x": "été & co"})
    d = r.json()
    print(d["type"])
    print(d["form"])
    r = requests.post(base + "/echo", data="du texte brut", headers={"Content-Type": "text/plain"})
    print(r.json()["corps"])
    print(r.json()["type"])

    // put, patch, delete, head
    print(requests.put(base + "/echo", json=[1, 2, 3]).json()["corps"])
    print(requests.patch(base + "/echo", data={"k": "v"}).json()["form"])
    print(requests.delete(base + "/echo").json()["methode"])
    let h = requests.head(base + "/echo")
    print(h.status_code)
    print(len(h.text))
    print(requests.request("GET", base + "/echo", params={"via": "request"}).json()["args"])

    // auth, redirections, statut, en-tetes de la reponse
    print(requests.get(base + "/echo", auth=("ada", "secret")).json()["auth"])
    r = requests.get(base + "/redirige")
    print(r.status_code)
    print(r.url.replace(base, "BASE"))
    print(r.json()["args"])
    r = requests.get(base + "/redirige", allow_redirects=false)
    print(r.status_code)
    print(r.headers["location"])
    r = requests.get(base + "/statut/404")
    print(r.status_code)
    print(r.ok)
    print(r.reason)
    r = requests.get(base + "/entetes", timeout=5)
    print(r.text)
    print(r.headers["x-clair"])
    print("x-clair" in r.headers)
    print("x-autre" in r.headers)

    // raise_for_status : rien pour 200, arret pour 404 (comme l'exception de Python)
    requests.get(base + "/echo").raise_for_status()
    print("fin")
    requests.get(base + "/statut/404").raise_for_status()
    print("jamais")
}
