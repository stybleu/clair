// V0.77 : le serveur que tests/run_requests.sh lance pour essayer le module requests
// (le client Clair, tests/requests_client.cl, et le meme en Python l'interrogent)
import web
import json

@web.route("/echo", "GET POST PUT PATCH DELETE")
def echo(req: Request) -> Response {
    let d: json = {"methode": req.method, "chemin": req.path, "args": req.args, "form": req.form, "corps": req.body}
    d["type"] = req.header("Content-Type")
    d["x"] = req.header("X-Test")
    d["auth"] = req.header("Authorization")
    return web.json(json.dumps(d, sort_keys=true))
}

@web.route("/statut/<n>")
def statut(n: int) -> Response {
    return web.error(n, "statut " + str(n))
}

@web.route("/redirige")
def redirige() -> Response {
    return web.redirect("/echo?depuis=redirection")
}

@web.route("/entetes")
def entetes() -> Response {
    return web.with_header(web.text("été"), "X-Clair", "oui")
}

def main() -> int {
    web.run(int(input()))
    return 0
}
