# V0.77 : le meme programme que tests/requests_client.cl, en Python avec requests
# (il donne requests_client.expected ; les booleens sont ecrits int(...), comme Clair les ecrit encore)
import json
import os
import requests


def main():
    base = "http://127.0.0.1:" + os.environ.get("PORT", "0")

    r = requests.get(base + "/echo", params={"q": "clair web", "n": 2, "liste": [1, 2], "e": "été"}, headers={"X-Test": "oui"})
    print(r.status_code)
    print(int(r.ok))
    print(r.reason)
    print(r.url.replace(base, "BASE"))
    print(r.headers["content-type"])
    print(r.headers["Content-Type"])
    d = r.json()
    print(d["methode"])
    print(d["args"])
    print(d["x"])

    r = requests.post(base + "/echo", json={"a": 1, "b": [True, None], "c": "é"})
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

    print(requests.put(base + "/echo", json=[1, 2, 3]).json()["corps"])
    print(requests.patch(base + "/echo", data={"k": "v"}).json()["form"])
    print(requests.delete(base + "/echo").json()["methode"])
    h = requests.head(base + "/echo")
    print(h.status_code)
    print(len(h.text))
    print(requests.request("GET", base + "/echo", params={"via": "request"}).json()["args"])

    print(requests.get(base + "/echo", auth=("ada", "secret")).json()["auth"])
    r = requests.get(base + "/redirige")
    print(r.status_code)
    print(r.url.replace(base, "BASE"))
    print(r.json()["args"])
    r = requests.get(base + "/redirige", allow_redirects=False)
    print(r.status_code)
    print(r.headers["location"])
    r = requests.get(base + "/statut/404")
    print(r.status_code)
    print(int(r.ok))
    print(r.reason)
    r = requests.get(base + "/entetes", timeout=5)
    print(r.text)
    print(r.headers["x-clair"])
    print(int("x-clair" in r.headers))
    print(int("x-autre" in r.headers))

    requests.get(base + "/echo").raise_for_status()
    print("fin")
    requests.get(base + "/statut/404").raise_for_status()
    print("jamais")


main()
