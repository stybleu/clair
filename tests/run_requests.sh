#!/data/data/com.termux/files/usr/bin/bash
# V0.77 : le module requests.  Lance tests/requests/serveur.cl (un serveur web de Clair), puis
# tests/requests_client.cl, et compare sa sortie a tests/requests_client.expected (la sortie du meme
# programme en Python avec requests).  Affiche "SAUTE" quand libcurl n'est pas la.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

./build/clair tests/requests_connexion_runtime.cl -o build/test_requests_connexion || exit 1
if ./build/test_requests_connexion > build/requests_connexion.out 2> build/requests_connexion.err; then
    echo "requests_connexion_runtime.cl : aurait du s'arreter" >&2
    exit 1
fi
if grep -q 'requests needs libcurl' build/requests_connexion.err; then
    echo "SAUTE : libcurl absente"
    exit 0
fi
grep -Fq 'Clair runtime error: requests ConnectionError: ' build/requests_connexion.err || { cat build/requests_connexion.err >&2; exit 1; }
grep -Fq 'for url: http://127.0.0.1:1/rien (line 6)' build/requests_connexion.err || { cat build/requests_connexion.err >&2; exit 1; }
[ "$(cat build/requests_connexion.out)" = "avant" ] || exit 1
CLAIR_CURL=none ./build/test_requests_connexion > /dev/null 2> build/requests_sans.err
grep -Fq 'requests needs libcurl (libcurl not found): on Termux, pkg install libcurl' build/requests_sans.err || exit 1

rm -rf build/requests_site
mkdir -p build/requests_site
./build/clair tests/requests/serveur.cl -o build/requests_site/serveur || exit 1
./build/clair tests/requests_client.cl -o build/requests_site/client || exit 1
cd build/requests_site
echo 0 | ./serveur > serveur.out 2> serveur.err &
PID=$!
trap 'kill $PID 2> /dev/null' EXIT
PORT=""
for _ in $(seq 1 100); do
    PORT="$(sed -n 's|.*http://127\.0\.0\.1:\([0-9]*\)/.*|\1|p' serveur.err | head -n 1)"
    [ -n "$PORT" ] && break
    sleep 0.05
done
if [ -z "$PORT" ]; then
    echo "le serveur ne demarre pas :" >&2
    cat serveur.err >&2
    exit 1
fi
if PORT="$PORT" ./client > client.out 2> client.err; then
    echo "requests_client.cl : aurait du s'arreter sur raise_for_status()" >&2
    exit 1
fi
if ! cmp -s client.out ../../tests/requests_client.expected; then
    diff ../../tests/requests_client.expected client.out | head -n 10 >&2
    exit 1
fi
grep -Fq "Clair runtime error: requests HTTPError: 404 Client Error: Not Found for url: http://127.0.0.1:$PORT/statut/404 (line 69)" client.err ||
    { cat client.err >&2; exit 1; }
echo "requests : OK"
