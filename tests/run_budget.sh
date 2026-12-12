#!/data/data/com.termux/files/usr/bin/bash
# V0.79 : l'exemple exemples/budget/ (module web) : un salaire et des depenses ajoutes,
# le mois, les categories, une erreur de montant, une suppression, l'export pour un tableur ;
# V0.79.1 : un releve de compte en PDF importe (module pdf) ; V0.79.2 : le solde du compte, le report
# d'un mois sur l'autre, le controle avec le solde du releve, le bilan de l'annee.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
[ -x build/web_client ] || clang -std=c11 -O2 tests/web_client.c -o build/web_client || exit 1
rm -rf build/budget && mkdir -p build/budget
cp -r exemples/budget/templates exemples/budget/static build/budget/
./build/clair exemples/budget/budget.cl -o build/budget/budget || exit 1
cd build/budget
./budget 0 > serveur.out 2> serveur.err &
PID=$!
trap 'kill $PID 2> /dev/null' EXIT
PORT=""
for _ in $(seq 1 100); do
    PORT="$(sed -n 's|.*http://127\.0\.0\.1:\([0-9]*\)/.*|\1|p' serveur.err | head -n 1)"
    [ -n "$PORT" ] && break
    sleep 0.05
done
[ -n "$PORT" ] || { echo "budget : le serveur ne demarre pas" >&2; cat serveur.err >&2; exit 1; }
C="../web_client $PORT"
N="$(printf '\302\240')"            # l'espace insecable des montants : 1 850,00 €
F='Content-Type: application/x-www-form-urlencoded'
ajoute() { $C POST /ajouter "corps=$1" "$F" | sed -n 's/^location: //p'; }
voit() {
    printf '%s' "$PAGE" | grep -Fq -- "$1" || { echo "budget : la page n a pas : $1" >&2; exit 1; }
}
[ "$(ajoute 'nature=revenu&montant=1850&libelle=Salaire+novembre&categorie=&date=2026-12-01')" = '/?mois=2026-12' ] || exit 1
ajoute 'nature=depense&montant=650&libelle=Loyer&categorie=logement&date=2026-12-03' > /dev/null
ajoute 'nature=depense&montant=87,45&libelle=Supermarch%C3%A9+%3Cb%3E&categorie=Courses&date=2026-12-05' > /dev/null
ajoute 'nature=depense&montant=42.5&libelle=Essence&categorie=Transport&date=2026-12-05' > /dev/null
ajoute 'nature=depense&montant=30&libelle=&categorie=courses&date=2026-11-20' > /dev/null
[ "$(ajoute 'nature=depense&montant=12,345&date=2026-12-07')" = '/?mois=2026-12&erreur=montant' ] || { echo "budget : montant faux accepte" >&2; exit 1; }
[ "$(ajoute 'nature=depense&montant=1%091&date=2026-12-07')" = '/?mois=2026-12&erreur=montant' ] || exit 1
[ "$(wc -l < data/operations)" = 5 ] || { echo "budget : data/operations n a pas 5 lignes" >&2; exit 1; }

PAGE="$($C GET '/?mois=2026-12')"
voit '<h1>décembre 2026</h1>'
voit "<strong class=\"revenu\">1${N}850,00${N}€</strong>"
voit "<strong class=\"depense\">779,95${N}€</strong>"
voit "<div class=\"carte reste positif\"><span>Reste du mois</span><strong>1${N}070,05${N}€</strong>"
voit '42 % des revenus dépensés'
voit "<span>Logement</span><span>650,00${N}€ · 83 %</span>"
voit '<strong>Supermarché &lt;b&gt;</strong><small>sam. 5 · Courses</small>'
voit "<div class=\"montant\">−42,50${N}€</div>"
voit "<div class=\"montant\">+1${N}850,00${N}€</div>"
voit 'href="/?mois=2026-11"'
voit 'href="/?mois=2027-01"'
voit "<span>Report de novembre</span><strong class=\"negatif\">−30,00${N}€</strong>"      # V0.79.2 : les mois d'avant
voit "<span>Fin de décembre</span><strong class=\"positif\">1${N}040,05${N}€</strong>"
# le meme jour, la derniere ajoutee d'abord
[ "$(printf '%s' "$PAGE" | grep -o '<strong>[^<]*</strong><small>' | sed 's/<[^>]*>//g' | tr '\n' '|')" = 'Essence|Supermarché &lt;b&gt;|Loyer|Salaire novembre|' ] || { echo "budget : ordre des operations faux" >&2; exit 1; }

PAGE="$($C GET '/?mois=2026-11')"
voit '<strong>Courses</strong><small>ven. 20 · Courses</small>'
voit "<div class=\"carte reste negatif\"><span>Reste du mois</span><strong>−30,00${N}€</strong>"
voit 'value="2026-11-01"'
# un mois mal ecrit : le mois en cours, comme sans mois
H1="$($C GET / | grep -o '<h1>[^<]*</h1>')"
[ -n "$H1" ] || exit 1
PAGE="$($C GET '/?mois=2026-13')"
voit "$H1"
PAGE="$($C GET '/?mois=%3Cscript%3E')"
voit "$H1"
PAGE="$($C GET '/?mois=2026-12&erreur=montant')"
voit 'Le montant n&#39;est pas compris'

CODE="$(sed -n 2p data/operations | cut -f1)"
[ "$($C POST "/supprimer/$CODE" 'corps=mois=2026-12' "$F" | sed -n 's/^location: //p')" = '/?mois=2026-12' ] || exit 1
[ "$(wc -l < data/operations)" = 4 ] && ! grep -q Loyer data/operations || { echo "budget : suppression ratee" >&2; exit 1; }

PAGE="$($C tete /export.csv)"
voit 'Content-Disposition: attachment; filename="budget.csv"'
PAGE="$($C GET /export.csv)"
voit '2026-11-20;depense;"Courses";"";-30,00'
voit '2026-12-05;depense;"Courses";"Supermarché <b>";-87,45'
# V0.79.1 : un releve de compte en PDF, envoye comme par le navigateur (multipart)
envoie() {
    { printf -- '--LIMITE\r\nContent-Disposition: form-data; name="releve"; filename="r.pdf"\r\nContent-Type: application/pdf\r\n\r\n'
      cat "$1"; printf -- '\r\n--LIMITE--\r\n'; } > envoi.bin
    $C POST /importer fichier=envoi.bin 'Content-Type: multipart/form-data; boundary=LIMITE'
}
LOC="$(envoie ../../tests/pdf/releve.pdf | sed -n 's/^location: //p')"
case "$LOC" in /importer/????????????????) ;; *) echo "budget : import : $LOC" >&2; exit 1 ;; esac
PAGE="$($C GET "$LOC")"
voit '<h2>10 opérations trouvées</h2>'
voit "2 revenus (1${N}970,00${N}€) et 8 dépenses (2${N}029,41${N}€)."
voit '2 opérations sont déjà dans ton budget : elles ne sont pas cochées.'
voit 'name="garder_0" value="1"  aria-label'                    # le salaire du 1er : deja la
voit 'name="garder_1" value="1" checked aria-label'
voit '<strong>PRLV SEPA LOYER SCI LES TILLEULS</strong>'
voit '<small>jeu. 3 déc.</small>'
voit 'name="cat_1" value="Logement"'
voit 'name="cat_5" value="Abonnements"'
voit 'name="cat_6" value="Allocations"'
voit 'name="cat_8" value="Retraits"'
voit "<div class=\"montant\">−1${N}102,37${N}€</div>"
voit "Le relevé commence avec 1${N}234,56${N}€, le 30 nov. 2026 au soir."
voit 'name="regler_solde" value="1" checked'                  # pas encore de solde : propose
AVANT="$(wc -l < data/operations)"
[ "$($C POST "$LOC" 'corps=regler_solde=1&garder_1=1&garder_3=1&garder_4=1&garder_6=1&garder_7=1&garder_8=1&garder_9=1&cat_8=liquide' "$F" | sed -n 's/^location: //p')" = '/?mois=2026-12&importees=7&fin=2026-12-31&banque=117515' ] || { echo "budget : import : adresse" >&2; exit 1; }
[ "$(cat data/compte)" = "$(printf '2026-12-01\t123456')" ] || { echo "budget : data/compte faux" >&2; exit 1; }
[ "$(wc -l < data/operations)" = $((AVANT + 7)) ] || { echo "budget : import : 7 lignes attendues" >&2; exit 1; }
! ls data/import-* > /dev/null 2>&1 || { echo "budget : import : le fichier de l import reste" >&2; exit 1; }
grep -q "$(printf '\t2026-12-20\tdepense\tLiquide\tRETRAIT DAB 19/12 VILLENEUVE\t4000')" data/operations || { echo "budget : import : retrait" >&2; exit 1; }
! grep -q 'FREE MOBILE' data/operations || { echo "budget : import : une ligne decochee est entree" >&2; exit 1; }
PAGE="$($C GET '/?mois=2026-12&importees=7&fin=2026-12-31&banque=117515')"
voit '<p class="message">7 opérations importées du relevé.</p>'
voit '<span>Liquide</span>'
# le controle : il manque FREE (15,99, decochee) et le budget a une essence de plus a la main (42,50 le 5) : 26,51 d'ecart
voit "<p class=\"message ecart\">Le relevé dit 1${N}175,15${N}€ le 31 déc. 2026, ton budget 1${N}148,64${N}€ : écart de 26,51${N}€."
voit "<span>Début de décembre</span><strong class=\"positif\">1${N}234,56${N}€</strong>"
voit "<span>Fin de décembre</span><strong class=\"positif\">1${N}148,64${N}€</strong>"
voit "Le compte avait 1${N}234,56${N}€ le 30 nov. 2026 au soir."
voit "<a href=\"/bilan?annee=2026\">Bilan de l'année 2026 ›</a>"
# le mois d'avant : le solde remonte depuis le 1er decembre (les courses de 30,00 du 20 novembre)
PAGE="$($C GET '/?mois=2026-11')"
voit "<span>Début de novembre</span><strong class=\"positif\">1${N}264,56${N}€</strong>"
voit "<span>Fin de novembre</span><strong class=\"positif\">1${N}234,56${N}€</strong>"
# le meme releve une seconde fois : 9 deja la, seule la ligne laissee reste cochee ; puis Annuler
LOC="$(envoie ../../tests/pdf/releve.pdf | sed -n 's/^location: //p')"
PAGE="$($C GET "$LOC")"
voit '9 opérations sont déjà dans ton budget'
voit '<p class="accord">Ton budget dit la même chose ce jour-là.</p>'
voit 'name="regler_solde" value="1" >'                       # deja un solde : pas coche
[ "$(printf '%s' "$PAGE" | grep -c 'value="1" checked')" = 1 ] || { echo "budget : reimport : une seule case cochee attendue" >&2; exit 1; }
$C POST "$LOC/annuler" > /dev/null
! ls data/import-* > /dev/null 2>&1 || { echo "budget : annuler : le fichier reste" >&2; exit 1; }
# des releves d'autres formes
LOC="$(envoie ../../tests/pdf/releve_solde.pdf | sed -n 's/^location: //p')"
PAGE="$($C GET "$LOC")"
voit '<h2>5 opérations trouvées</h2>'
voit '<small>sam. 2 janv.</small>'
voit "1 revenu (2${N}300,00${N}€) et 4 dépenses (812,51${N}€)."
$C POST "$LOC/annuler" > /dev/null
LOC="$(envoie ../../tests/pdf/releve_signe.pdf | sed -n 's/^location: //p')"
PAGE="$($C GET "$LOC")"
voit "2 revenus (1${N}768,40${N}€) et 3 dépenses (200,30${N}€)."
voit 'name="cat_4" value="Impôts"'
$C POST "$LOC/annuler" > /dev/null
# ce qui ne se lit pas
PAGE="$(envoie ../../tests/pdf/pas_un_pdf.pdf)"
voit 'Ce fichier n&#39;est pas un PDF.'
PAGE="$(envoie ../../tests/pdf/mot_de_passe.pdf)"
voit 'Ce PDF est protégé par un mot de passe.'
PAGE="$($C POST /importer 'corps=--LIMITE--\r\n' 'Content-Type: multipart/form-data; boundary=LIMITE')"
voit 'Aucun fichier n&#39;est arrivé'
[ "$($C GET /importer/pas-un-jeton | sed -n 's/^location: //p')" = / ] || exit 1

# V0.79.2 : le bilan de l'annee (novembre : 30,00 de courses ; decembre : 1 970,00 et 2 055,92)
PAGE="$($C GET '/bilan?annee=2026')"
voit '<h1>Bilan 2026</h1>'
voit "<strong class=\"revenu\">1${N}970${N}€</strong>"
voit "<strong class=\"depense\">2${N}086${N}€</strong>"
voit "<strong>−116${N}€</strong><small>les dépenses dépassent les revenus de 6 %</small>"
voit "<tr><td><a href=\"/?mois=2026-11\">Nov.</a></td><td>0${N}€</td><td>30${N}€</td><td class=\"negatif\">−30${N}€</td><td>1${N}235${N}€</td></tr>"
voit "<tr><td><a href=\"/?mois=2026-12\">Déc.</a></td><td>1${N}970${N}€</td><td>2${N}056${N}€</td><td class=\"negatif\">−86${N}€</td><td>1${N}149${N}€</td></tr>"
voit "1er janvier : 1${N}264,56${N}€ · Fin décembre : 1${N}148,64${N}€"
voit '<svg viewBox="0 0 360 120" class="courbe"'
voit 'title="décembre : +1'
voit "<span>Courses</span><span>1${N}220${N}€"
PAGE="$($C GET '/bilan?annee=2031')"
voit 'Aucune opération en 2031.'
PAGE="$($C GET '/bilan?annee=deux')"
voit "<h1>Bilan $(date +%Y)</h1>"
# V0.79.2 : le solde donne a la main, un mauvais montant, puis plus de solde
PAGE="$($C GET /compte)"
voit "Pour l&#39;instant : 1${N}234,56${N}€ le 30 nov. 2026 au soir."
voit 'name="montant" value="1234,56"'
voit 'name="date" value="2026-11-30"'
PAGE="$($C POST /compte 'corps=montant=abc&date=2026-12-31' "$F")"
voit 'Le montant n&#39;est pas compris'
[ "$($C POST /compte 'corps=montant=-50,25&date=2026-12-31' "$F" | sed -n 's/^location: //p')" = / ] || exit 1
[ "$(cat data/compte)" = "$(printf '2027-01-01\t-5025')" ] || { echo "budget : solde a la main" >&2; exit 1; }
PAGE="$($C GET '/?mois=2026-12')"
voit "<span>Fin de décembre</span><strong class=\"negatif\">−50,25${N}€</strong>"
$C POST /compte 'corps=effacer=1' "$F" > /dev/null
[ ! -s data/compte ] || { echo "budget : effacer le solde" >&2; exit 1; }
PAGE="$($C GET '/?mois=2026-12')"
voit '<span>Report de novembre</span>'
voit 'Donner le vrai solde du compte'
! ls data/import-* > /dev/null 2>&1 || { echo "budget : un import est reste" >&2; exit 1; }

kill $PID 2> /dev/null
wait $PID 2> /dev/null
echo "budget : OK"
