// Mon budget : le salaire et les dépenses de chaque mois, dans le navigateur du téléphone (V0.79).
//   cd ~/clair/exemples/budget && ../../build/clair budget.cl -o budget && ./budget
// puis, dans le navigateur : http://127.0.0.1:8080/
// Les opérations sont gardées dans data/operations : une ligne par opération, ses colonnes
// séparées par des tabulations (web.add_row, web.rows). Les montants sont en centimes :
// un nombre entier ne fait jamais d'erreur d'arrondi, un nombre à virgule si.
// V0.79.1 : un relevé de compte en PDF s'importe (module pdf) : ses opérations sont trouvées,
// montrées, puis enregistrées d'un coup.
import web
import os
import pdf

Class Operation {
    code: string        // un nom tiré au hasard, pour la supprimer
    date: string        // 2026-12-08
    nature: string      // "revenu" ou "depense"
    categorie: string
    libelle: string
    centimes: int       // toujours positif
}

// ---- les montants ----

// "12,5", "12.50", "1 200 €" : en centimes (1250...), ou -1 si ce n'est pas un montant
def lire_montant(texte: string) -> int {
    let s = texte.replace(" ", "").replace("€", "").replace(",", ".")
    if s == "" or s == "." {
        return -1
    }
    let euros = 0
    let centimes = 0
    let apres = -1                  // chiffres lus après la virgule (-1 : pas de virgule)
    for c in s {
        if c == "." {
            if apres >= 0 {
                return -1
            }
            apres = 0
        } else if c.isdigit() {
            if apres < 0 {
                euros = euros * 10 + int(c)
                if euros > 100000000 {
                    return -1
                }
            } else {
                apres += 1
                if apres == 1 {
                    centimes = int(c) * 10
                } else if apres == 2 {
                    centimes += int(c)
                } else {
                    return -1
                }
            }
        } else {
            return -1
        }
    }
    return euros * 100 + centimes
}

// 1234567 : "1 234 567", les chiffres par trois, avec des espaces insécables (chr(160)) :
// un montant n'est jamais coupé en fin de ligne
def par_trois(n: int) -> string {
    let chiffres = str(n)
    let groupes = ""
    for i, c in enumerate(chiffres) {
        if i > 0 and (len(chiffres) - i) % 3 == 0 {
            groupes = groupes + chr(160)
        }
        groupes = groupes + c
    }
    return groupes
}

// 123456 : "1 234,56 €"
def euros(centimes: int) -> string {
    let n = abs(centimes)
    let signe = ""
    if centimes < 0 {
        signe = "−"
    }
    return signe + par_trois(n / 100) + "," + str(n % 100).zfill(2) + chr(160) + "€"
}

// 123456 : "1 235 €", arrondi à l'euro (pour les tableaux du bilan)
def euros_ronds(centimes: int) -> string {
    let e = (abs(centimes) + 50) / 100
    let signe = ""
    if centimes < 0 and e > 0 {
        signe = "−"
    }
    return signe + par_trois(e) + chr(160) + "€"
}

// -123456 : "-1234,56", pour remplir un formulaire
def somme_texte(centimes: int) -> string {
    let n = abs(centimes)
    let signe = ""
    if centimes < 0 {
        signe = "-"
    }
    return signe + str(n / 100) + "," + str(n % 100).zfill(2)
}

// la part de a dans b, en pour cent arrondis : pourcent(1, 3) donne 33
def pourcent(a: int, b: int) -> int {
    return (a * 200 + b) / (2 * b)
}

// ---- les dates ----

def que_des_chiffres(s: string) -> bool {
    if s == "" {
        return false
    }
    for c in s {
        if not c.isdigit() {
            return false
        }
    }
    return true
}

// "2026-12"
def mois_valide(m: string) -> bool {
    if len(m) != 7 or m[4] != "-" or not que_des_chiffres(m[0:4]) or not que_des_chiffres(m[5:7]) {
        return false
    }
    let n = int(m[5:7])
    return n >= 1 and n <= 12
}

// "2026-12-08"
def date_valide(d: string) -> bool {
    if len(d) != 10 or d[7] != "-" or not mois_valide(d[0:7]) or not que_des_chiffres(d[8:10]) {
        return false
    }
    let j = int(d[8:10])
    return j >= 1 and j <= jours_du_mois(int(d[0:4]), int(d[5:7]))
}

// "2026-12" : "décembre 2026"
def nom_du_mois(m: string) -> string {
    let noms = ["janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août",
                "septembre", "octobre", "novembre", "décembre"]
    return noms[int(m[5:7]) - 1] + " " + m[0:4]
}

// le mois d'avant (pas = -1) ou d'après (pas = 1)
def mois_voisin(m: string, pas: int) -> string {
    let annee = int(m[0:4])
    let numero = int(m[5:7]) + pas
    if numero == 0 {
        numero = 12
        annee -= 1
    } else if numero == 13 {
        numero = 1
        annee += 1
    }
    return str(annee) + "-" + str(numero).zfill(2)
}

def bissextile(a: int) -> bool {
    return (a % 4 == 0 and a % 100 != 0) or a % 400 == 0
}

def jours_du_mois(a: int, m: int) -> int {
    let jours = [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31]
    if m == 2 and bissextile(a) {
        return 29
    }
    return jours[m - 1]
}

def ecrire_date(a: int, m: int, j: int) -> string {
    return str(a) + "-" + str(m).zfill(2) + "-" + str(j).zfill(2)
}

// le jour d'après (pas = 1) ou d'avant (pas = -1)
def jour_voisin(d: string, pas: int) -> string {
    let a = int(d[0:4])
    let m = int(d[5:7])
    let j = int(d[8:10]) + pas
    if j > jours_du_mois(a, m) {
        j = 1
        m += 1
        if m == 13 {
            m = 1
            a += 1
        }
    } else if j < 1 {
        m -= 1
        if m == 0 {
            m = 12
            a -= 1
        }
        j = jours_du_mois(a, m)
    }
    return ecrire_date(a, m, j)
}

def mois_court(m: int) -> string {
    let noms = ["janv.", "févr.", "mars", "avr.", "mai", "juin", "juil.", "août", "sept.", "oct.", "nov.", "déc."]
    return noms[m - 1]
}

// "2026-11-30" : "30 nov. 2026"
def date_longue(d: string) -> string {
    return str(int(d[8:10])) + " " + mois_court(int(d[5:7])) + " " + d[0:4]
}

// "2026-12-08" : "lun. 8"
def jour_court(d: string) -> string {
    // le jour de la semaine, calculé par Clair (méthode de Sakamoto)
    let decalages = [0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4]
    let a = int(d[0:4])
    let m = int(d[5:7])
    let j = int(d[8:10])
    if m < 3 {
        a -= 1
    }
    let k = (a + a / 4 - a / 100 + a / 400 + decalages[m - 1] + j) % 7
    let jours = ["dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam."]
    return jours[k] + " " + str(j)
}

// ---- les opérations, gardées dans data/operations ----

def operations() -> list[Operation] {
    let ops: list[Operation] = []
    for r in web.rows("operations") {
        if len(r) == 6 and que_des_chiffres(r[5]) {
            ops.append(Operation(r[0], r[1], r[2], r[3], r[4], int(r[5])))
        }
    }
    return ops
}

// ---- le solde du compte ----

// le solde de départ, gardé dans data/compte : le solde du matin de ce jour (avant ses opérations)
Class Compte {
    date: string        // "" : pas de solde de départ, le budget part de la première opération
    centimes: int
}

def entier_valide(s: string) -> bool {
    if s.startswith("-") {
        return que_des_chiffres(s[1:])
    }
    return que_des_chiffres(s)
}

def le_compte() -> Compte {
    for r in web.rows("compte") {
        if len(r) == 2 and date_valide(r[0]) and entier_valide(r[1]) {
            return Compte(r[0], int(r[1]))
        }
    }
    return Compte("", 0)
}

def signe_de(o: Operation) -> int {
    if o.nature == "revenu" {
        return o.centimes
    }
    return -o.centimes
}

// le solde le matin du jour d : le solde de départ, plus ce qui est arrivé depuis (ou moins ce qui
// est arrivé entre d et lui, quand d est avant) ; sans solde de départ, tout ce qui est avant d
def solde_au(ops: list[Operation], c: Compte, d: string) -> int {
    let s = c.centimes
    for o in ops {
        if c.date == "" or o.date >= c.date {
            if o.date < d {
                s += signe_de(o)
            }
        } else if o.date >= d {
            s -= signe_de(o)
        }
    }
    return s
}

Class Somme {
    ok: bool
    centimes: int
}

// "-120,50", "+1 234,56", "1500" : en centimes, avec leur signe
def lire_somme(texte: string) -> Somme {
    let t = texte.strip()
    let signe = 1
    if t.startswith("-") or t.startswith("−") {
        signe = -1
        t = t[1:]
    } else if t.startswith("+") {
        t = t[1:]
    }
    let c = lire_montant(t)
    if c < 0 {
        return Somme(false, 0)
    }
    return Somme(true, signe * c)
}

// un texte tapé dans le formulaire : sans espaces autour, et pas trop long
def propre(s: string, longueur: int) -> string {
    let t = s.strip()
    if len(t) > longueur {
        t = t[0:longueur].strip()
    }
    return t
}

// ---- lire un relevé de compte en PDF ----

// le nombre de chiffres qui se suivent à partir de i
def nb_chiffres(l: string, i: int) -> int {
    let k = i
    while k < len(l) and l[k].isdigit() {
        k += 1
    }
    return k - i
}

Class Montant {
    debut: int          // sa colonne dans la ligne (son signe compris)
    fin: int
    centimes: int
    signe: int          // -1 : écrit avec un moins, 1 : avec un plus, 0 : sans signe
}

// un montant qui commence en i : 87,45   1 234,56   1.102,37   12.50   -42,50   87,45-
// (debut -1 s'il n'y en a pas)
def montant_en(l: string, i: int) -> Montant {
    let rien = Montant(-1, 0, 0, 0)
    let n = len(l)
    let j = i + nb_chiffres(l, i)
    let entier = l[i:j]
    if entier == "" or len(entier) > 9 {
        return rien
    }
    if len(entier) <= 3 {                 // des groupes de trois chiffres : 1 234,56 ou 1.234,56
        while j + 4 <= n and (l[j] == " " or l[j] == ".") and nb_chiffres(l, j + 1) == 3 and len(entier) <= 6 {
            entier = entier + l[j + 1:j + 4]
            j += 4
        }
    }
    if j + 3 > n or (l[j] != "," and l[j] != ".") or nb_chiffres(l, j + 1) != 2 {
        return rien
    }
    let fin = j + 3
    if fin < n and (l[fin].isdigit() or ((l[fin] == "." or l[fin] == ",") and nb_chiffres(l, fin + 1) > 0)) {
        return rien                       // 12,345 ou 28.12.26 : pas un montant
    }
    let debut = i
    let signe = 0
    let k = i - 1
    if k >= 0 and l[k] == " " {
        k -= 1
    }
    if k >= 0 and (l[k] == "-" or l[k] == "−") {
        signe = -1
        debut = k
    } else if k >= 0 and l[k] == "+" {
        signe = 1
        debut = k
    } else if fin < n and l[fin] == "-" {
        signe = -1
        fin += 1
    }
    return Montant(debut, fin, int(entier) * 100 + int(l[j + 1:j + 3]), signe)
}

// les montants d'une ligne, de gauche à droite
def montants(l: string) -> list[Montant] {
    let out: list[Montant] = []
    let i = 0
    while i < len(l) {
        let avant = " "
        if i > 0 {
            avant = l[i - 1]
        }
        if l[i].isdigit() and not avant.isdigit() and not avant.isalpha() and avant != "/" and avant != "." and avant != "," {
            let d = date_en(l, i)
            if d.longueur > 0 {           // une date (28.12.26) n'est pas un montant
                i += d.longueur
                continue
            }
            let m = montant_en(l, i)
            if m.debut >= 0 {
                out.append(m)
                i = m.fin
                continue
            }
        }
        i += 1
    }
    return out
}

Class DateLue {
    longueur: int       // 0 : pas de date ici
    jour: int
    mois: int
    annee: int          // 0 quand elle n'est pas écrite
}

// une date en i : 03/12, 03/12/2026, 03.12.26, 03-12-2026
def date_en(s: string, i: int) -> DateLue {
    let rien = DateLue(0, 0, 0, 0)
    if nb_chiffres(s, i) != 2 or i + 5 > len(s) {
        return rien
    }
    let sep = s[i + 2]
    if (sep != "/" and sep != "." and sep != "-") or nb_chiffres(s, i + 3) != 2 {
        return rien
    }
    let jour = int(s[i:i + 2])
    let mois = int(s[i + 3:i + 5])
    if jour < 1 or jour > 31 or mois < 1 or mois > 12 {
        return rien
    }
    let k = i + 5
    let annee = 0
    if k < len(s) and s[k] == sep {
        let nc = nb_chiffres(s, k + 1)
        if nc == 4 {
            annee = int(s[k + 1:k + 5])
            k += 5
        } else if nc == 2 {
            annee = 2000 + int(s[k + 1:k + 3])
            k += 3
        }
    }
    if k < len(s) and (s[k].isdigit() or s[k].isalpha()) {
        return rien
    }
    return DateLue(k - i, jour, mois, annee)
}

def sans_accents(s: string) -> string {
    let t = s.lower()
    for a, b in [("é", "e"), ("è", "e"), ("ê", "e"), ("ë", "e"), ("à", "a"), ("â", "a"), ("î", "i"), ("ï", "i"),
                 ("ô", "o"), ("ù", "u"), ("û", "u"), ("ü", "u"), ("ç", "c")] {
        t = t.replace(a, b)
    }
    return t
}

Class Colonnes {
    debit: int          // le milieu de chaque titre de colonne, -1 s'il n'y en a pas
    credit: int
    solde: int
}

// le milieu du premier de ces mots dans la ligne, ou -1
def milieu_du_mot(s: string, mots: list[string]) -> int {
    for m in mots {
        let p = s.find(m)
        if p >= 0 {
            return p + len(m) / 2
        }
    }
    return -1
}

// la ligne des titres du tableau : Débit et Crédit (ou Sorties et Entrées...), et Solde
def entete(l: string) -> Colonnes {
    let s = sans_accents(l)
    let d = milieu_du_mot(s, ["debit", "sortie", "depense", "paiement", "retrait"])
    let c = milieu_du_mot(s, ["credit", "entree", "recette", "versement", "depot"])
    if d < 0 or c < 0 {
        return Colonnes(-1, -1, -1)
    }
    return Colonnes(d, c, milieu_du_mot(s, ["solde"]))
}

// le libellé, avec des espaces autour, en majuscules sans accents : " PRLV SEPA EDF "
def cle(libelle: string) -> string {
    let t = " " + sans_accents(libelle).upper() + " "
    for c in [".", ",", "*", "/", "-", "'", ":"] {
        t = t.replace(c, " ")
    }
    return t
}

def contient(t: string, mots: list[string]) -> bool {
    for m in mots {
        if m in t {
            return true
        }
    }
    return false
}

// sans colonnes Débit et Crédit ni signe : ce que dit le libellé
def nature_devinee(libelle: string) -> string {
    let t = cle(libelle)
    if contient(t, [" SALAIRE", " PAIE ", " VIR RECU", " VIREMENT RECU", " VIR SEPA RECU", " REMBOURSEMENT", " REMB ",
                    " CAF ", " ALLOCATION", " REMISE CHEQUE", " REMISE CHQ", " VERSEMENT", " INTERETS", " POLE EMPLOI",
                    " FRANCE TRAVAIL", " PENSION", " AVOIR "]) {
        return "revenu"
    }
    return "depense"
}

// la catégorie d'après le libellé : la première règle qui va gagne
def categorie_devinee(libelle: string, nature: string) -> string {
    let t = cle(libelle)
    if nature == "revenu" {
        if contient(t, [" SALAIRE", " PAIE ", " EMPLOYEUR"]) {
            return "Salaire"
        }
        if contient(t, [" CAF ", " ALLOCATION"]) {
            return "Allocations"
        }
        if contient(t, [" REMB", " CPAM", " AMELI", " SECURITE SOCIALE", " MUTUELLE"]) {
            return "Remboursements"
        }
        return "Autre revenu"
    }
    let regles = [
        ("Logement", [" LOYER", " SCI ", " IMMO", " HABITAT", " FONCIA", " NEXITY", " SYNDIC", " BAILLEUR"]),
        ("Courses", [" CARREFOUR", " LECLERC", " LIDL", " ALDI", " AUCHAN", " INTERMARCHE", " MONOPRIX", " FRANPRIX",
                     " CASINO", " SUPER U", " HYPER U", " U EXPRESS", " NETTO", " LEADER PRICE", " PICARD", " BIOCOOP",
                     " GRAND FRAIS", " SUPERMARCHE", " BOULANGERIE", " MARKET"]),
        ("Transport", [" STATION", " ESSENCE", " CARBURANT", " ESSO", " SHELL", " AVIA ", " SNCF", " RATP", " UBER",
                       " BLABLACAR", " PEAGE", " AUTOROUTE", " APRR", " SANEF", " PARKING", " TOTAL "]),
        ("Factures", [" EDF", " ENGIE", " TOTALENERGIES", " VEOLIA", " SUEZ", " SAUR ", " EAU ", " GAZ "]),
        ("Abonnements", [" FREE", " SFR", " ORANGE", " BOUYGUES", " SOSH", " RED BY", " NETFLIX", " SPOTIFY", " DEEZER",
                         " CANAL", " DISNEY", " AMAZON PRIME", " PRIME VIDEO", " APPLE COM", " ABONNEMENT"]),
        ("Assurances", [" ASSURANCE", " AXA", " MAAF", " MACIF", " MAIF", " MATMUT", " GMF", " ALLIANZ", " GROUPAMA", " MUTUELLE"]),
        ("Santé", [" PHARMACIE", " MEDECIN", " DOCTEUR", " DR ", " DENTISTE", " HOPITAL", " CLINIQUE", " LABO", " OPTIC",
                   " KINE", " INFIRMIER"]),
        ("Impôts", [" DGFIP", " IMPOT", " TRESOR PUBLIC", " FINANCES PUBLIQUES"]),
        ("Retraits", [" RETRAIT", " DAB ", " GAB "]),
        ("Épargne", [" LIVRET", " EPARGNE", " PEL ", " ASSURANCE VIE"]),
        ("Frais bancaires", [" FRAIS", " COTISATION", " COMMISSION", " AGIOS"]),
        ("Loisirs", [" RESTAURANT", " RESTO", " CINEMA", " FNAC", " DECATHLON", " MCDO", " MC DONALD", " BURGER", " KFC",
                     " CAFE", " THEATRE", " STEAM", " PLAYSTATION", " CULTURA"])
    ]
    for nom, mots in regles {
        if contient(t, mots) {
            return nom
        }
    }
    return "Autre"
}

Class Trouvee {
    date: string        // 2026-12-03
    nature: string
    categorie: string
    libelle: string
    centimes: int
}

Class Releve {
    ops: list[Trouvee]
    debut_date: string  // le solde du début : celui du matin de ce jour ("" s'il n'est pas écrit)
    debut: int
    fin_date: string    // le solde de la fin : celui du soir de ce jour ("" s'il n'est pas écrit)
    fin: int
}

// les mots de l[a:b], sans les dates du début (la date de valeur)
def libelle_entre(l: string, a: int, b: int) -> string {
    let mots: list[string] = []
    for w in l[a:b].split(" ") {
        if w != "" and not (len(mots) == 0 and date_en(w, 0).longueur == len(w)) {
            mots.append(w)
        }
    }
    return " ".join(mots)
}

// une date lue, en 2026-12-03 : sans année, celle du relevé (décembre d'un relevé qui finit en janvier : l'année d'avant)
def date_iso(d: DateLue, annee: int, mois_fin: int) -> string {
    let a = d.annee
    if a == 0 {
        a = annee
        if d.mois > mois_fin {
            a -= 1
        }
    }
    return ecrire_date(a, d.mois, d.jour)
}

// la dernière date avec son année écrite dans la ligne (SOLDE AU 30/11/2026), ou ""
def derniere_date_complete(l: string) -> string {
    let out = ""
    for i in range(len(l)) {
        if l[i].isdigit() and (i == 0 or not l[i - 1].isdigit()) {
            let d = date_en(l, i)
            if d.longueur > 0 and d.annee > 1990 and d.annee < 2100 {
                out = ecrire_date(d.annee, d.mois, d.jour)
            }
        }
    }
    return out
}

// le montant d'une ligne de solde, négatif quand le compte est à découvert (colonne Débit, signe moins, DEBITEUR)
def solde_lu(l: string, ms: list[Montant], cols: Colonnes) -> int {
    let m = ms[len(ms) - 1]
    let negatif = m.signe < 0 or " DEBITEUR" in cle(l)
    if cols.debit >= 0 and m.signe == 0 {
        let centre = (m.debut + m.fin) / 2
        let dd = abs(centre - cols.debit)
        let dc = abs(centre - cols.credit)
        let ds = 1000000
        if cols.solde >= 0 {
            ds = abs(centre - cols.solde)
        }
        if dd < dc and dd < ds {
            negatif = true
        }
    }
    if negatif {
        return -m.centimes
    }
    return m.centimes
}

// les opérations d'un relevé (une ligne qui commence par une date et a un montant),
// et ses soldes du début et de la fin (SOLDE PRECEDENT, NOUVEAU SOLDE...)
def lire_releve(pages: list[string], aujourdhui: string) -> Releve {
    // l'année des dates écrites sans elle : celle de la dernière date complète du relevé
    let annee = int(aujourdhui[0:4])
    let mois_fin = 12
    let derniere = 0
    for p in pages {
        for l in p.split("\n") {
            for i in range(len(l)) {
                if l[i].isdigit() and (i == 0 or not l[i - 1].isdigit()) {
                    let d = date_en(l, i)
                    if d.longueur > 0 and d.annee > 1990 and d.annee < 2100 {
                        derniere = max(derniere, d.annee * 10000 + d.mois * 100 + d.jour)
                    }
                }
            }
        }
    }
    if derniere > 0 {
        annee = derniere / 10000
        mois_fin = (derniere / 100) % 100
    }
    let out: list[Trouvee] = []
    let a_debut = false
    let debut_date = ""
    let debut = 0
    let a_fin = false
    let fin_date = ""
    let fin = 0
    let fin_apres = 0                     // les opérations trouvées avant le solde de la fin
    for p in pages {
        let cols = Colonnes(-1, -1, -1)
        for l in p.split("\n") {
            let debut_ligne = 0
            while debut_ligne < len(l) and l[debut_ligne] == " " {
                debut_ligne += 1
            }
            let d = date_en(l, debut_ligne)
            let ms = montants(l)
            if len(ms) == 0 {
                if d.longueur == 0 {
                    let e = entete(l)
                    if e.debit >= 0 {
                        cols = e
                    }
                }
                continue
            }
            let apres_date = debut_ligne + d.longueur
            let libelle = libelle_entre(l, apres_date, ms[0].debut)
            let haut = cle(libelle)
            if haut.startswith(" TOTAL") {
                continue
            }
            // une ligne de solde : celui du début (avant la première opération) ou celui de la fin
            if haut.startswith(" SOLDE") or haut.startswith(" NOUVEAU SOLDE") or haut.startswith(" ANCIEN SOLDE") or haut.startswith(" REPORT") {
                let v = solde_lu(l, ms, cols)
                let ecrite = derniere_date_complete(l)
                let du_jour = ""
                if d.longueur > 0 {
                    du_jour = date_iso(d, annee, mois_fin)
                }
                let est_fin = contient(haut, [" NOUVEAU SOLDE", " SOLDE FINAL", " SOLDE FIN ", " SOLDE EN FIN", " A REPORTER"])
                let est_debut = not est_fin and contient(haut, [" PRECEDENT", " ANCIEN SOLDE", " SOLDE INITIAL", " REPORT", " SOLDE DEBUT", " SOLDE EN DEBUT"])
                if not est_debut and not est_fin {
                    est_debut = len(out) == 0
                    est_fin = len(out) > 0
                }
                if est_debut and not a_debut and len(out) == 0 {
                    a_debut = true
                    debut = v
                    debut_date = du_jour
                    if ecrite != "" {
                        debut_date = jour_voisin(ecrite, 1)        // le solde du 30/11 au soir : celui du 1er au matin
                    }
                } else if est_fin {
                    a_fin = true
                    fin = v
                    fin_apres = len(out)
                    fin_date = du_jour
                    if ecrite != "" {
                        fin_date = ecrite
                    }
                }
                continue
            }
            if d.longueur == 0 or libelle == "" {
                continue
            }
            // le montant et son sens : la colonne Débit ou Crédit la plus proche (pas celle du solde)
            let choisi = -1
            let nature = ""
            if cols.debit >= 0 {
                for k, m in enumerate(ms) {
                    let centre = (m.debut + m.fin) / 2
                    let dd = abs(centre - cols.debit)
                    let dc = abs(centre - cols.credit)
                    let ds = 1000000
                    if cols.solde >= 0 {
                        ds = abs(centre - cols.solde)
                    }
                    if choisi < 0 and not (ds < dd and ds < dc) {
                        choisi = k
                        nature = "depense"
                        if dc < dd {
                            nature = "revenu"
                        }
                    }
                }
            }
            if choisi < 0 {
                choisi = 0
                nature = nature_devinee(libelle)
                if ms[0].signe < 0 {
                    nature = "depense"
                } else if ms[0].signe > 0 {
                    nature = "revenu"
                }
            }
            if ms[choisi].centimes == 0 {
                continue
            }
            out.append(Trouvee(date_iso(d, annee, mois_fin), nature, categorie_devinee(libelle, nature), propre(libelle, 80), ms[choisi].centimes))
            if len(out) >= 2000 {
                break
            }
        }
    }
    // le solde de la fin n'en est pas un si des opérations le suivent (un « solde à reporter » en bas de page)
    if a_fin and fin_apres != len(out) {
        a_fin = false
    }
    if len(out) > 0 {
        let premiere = min(map(lambda o: o.date, out))
        let derniere_op = max(map(lambda o: o.date, out))
        if a_debut and debut_date == "" {
            debut_date = premiere
        }
        if a_fin and fin_date == "" {
            fin_date = derniere_op
        }
    }
    if not a_debut {
        debut_date = ""
    }
    if not a_fin {
        fin_date = ""
    }
    return Releve(out, debut_date, debut, fin_date, fin)
}

// ---- les pages ----

@web.route("/")
def accueil(req: Request) -> Response {
    let aujourdhui = os.strftime("%Y-%m-%d")
    let mois = req.arg("mois", "")
    if not mois_valide(mois) {
        mois = aujourdhui[0:7]
    }
    let revenus = 0
    let depenses = 0
    let par_categorie: dict[string, int] = {}
    let du_mois: list[Operation] = []
    let ops = operations()
    for o in ops {
        if o.date[0:7] == mois {
            du_mois.append(o)
            if o.nature == "revenu" {
                revenus += o.centimes
            } else {
                depenses += o.centimes
                par_categorie[o.categorie] = par_categorie.get(o.categorie, 0) + o.centimes
            }
        }
    }

    // les plus récentes d'abord ; le même jour, la dernière ajoutée d'abord (le tri garde l'ordre)
    let lignes: list[list[string]] = []
    for o in sorted(du_mois[::-1], key=lambda o: o.date, reverse=true) {
        let montant = "+" + euros(o.centimes)
        if o.nature == "depense" {
            montant = "−" + euros(o.centimes)
        }
        let libelle = o.libelle
        if libelle == "" {
            libelle = o.categorie
        }
        lignes.append([o.code, jour_court(o.date), o.nature, o.categorie, libelle, montant])
    }

    // les catégories de dépenses, la plus grosse d'abord, avec leur part
    let categories: list[list[string]] = []
    let noms = sorted(par_categorie.keys(), key=lambda c: par_categorie[c], reverse=true)
    for c in noms {
        categories.append([c, euros(par_categorie[c]), str(pourcent(par_categorie[c], depenses))])
    }

    // la part des revenus déjà dépensée
    let part = ""
    let largeur = "0"
    let classe = "ok"
    if revenus > 0 {
        let p = pourcent(depenses, revenus)
        part = str(p)
        largeur = str(min(p, 100))
        if p > 100 {
            classe = "trop"
        } else if p >= 80 {
            classe = "attention"
        }
    }

    let date_defaut = aujourdhui
    if mois != aujourdhui[0:7] {
        date_defaut = mois + "-01"
    }
    let autre_mois = ""
    if mois != aujourdhui[0:7] {
        autre_mois = "oui"
    }
    let erreur = ""
    if req.arg("erreur", "") == "montant" {
        erreur = "Le montant n'est pas compris : écris par exemple 1500 ou 12,50."
    }
    let message = ""
    let importees = req.arg("importees", "")
    if que_des_chiffres(importees) {
        message = importees + " opérations importées du relevé."
        if importees == "1" {
            message = "1 opération importée du relevé."
        }
    }
    let solde_classe = "positif"
    if revenus - depenses < 0 {
        solde_classe = "negatif"
    }

    // le compte : son solde au début du mois (ce que les mois d'avant ont laissé) et à la fin
    let c = le_compte()
    let debut_mois = solde_au(ops, c, mois + "-01")
    let fin_mois = debut_mois + revenus - depenses
    let noms_mois = ["janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août", "septembre", "octobre", "novembre", "décembre"]
    let numero = int(mois[5:7])
    let debut_label = "Report de " + noms_mois[(numero + 10) % 12]
    let compte_aide = "La somme de tes opérations depuis la première."
    let compte_lien = "Donner le vrai solde du compte"
    if c.date != "" {
        let d = "de "
        if "aeiouyé".find(noms_mois[numero - 1][0:1]) >= 0 {
            d = "d'"
        }
        debut_label = "Début " + d + noms_mois[numero - 1]
        compte_aide = "Le compte avait " + euros(c.centimes) + " le " + date_longue(jour_voisin(c.date, -1)) + " au soir."
        compte_lien = "Modifier"
    }
    let d2 = "de "
    if "aeiouyé".find(noms_mois[numero - 1][0:1]) >= 0 {
        d2 = "d'"
    }
    let debut_classe = "positif"
    if debut_mois < 0 {
        debut_classe = "negatif"
    }
    let fin_classe = "positif"
    if fin_mois < 0 {
        fin_classe = "negatif"
    }

    // après un import : le solde de la fin du relevé, comparé à celui du budget
    let verif = ""
    let verif_classe = ""
    let fin_banque = req.arg("fin", "")
    let banque = req.arg("banque", "")
    if date_valide(fin_banque) and entier_valide(banque) and c.date != "" {
        let le_notre = solde_au(ops, c, jour_voisin(fin_banque, 1))
        let b = int(banque)
        if le_notre == b {
            verif = "Le solde du " + date_longue(fin_banque) + " est celui du relevé : " + euros(b) + "."
            verif_classe = "accord"
        } else {
            verif = "Le relevé dit " + euros(b) + " le " + date_longue(fin_banque) + ", ton budget " + euros(le_notre) +
                    " : écart de " + euros(abs(b - le_notre)) + ". Une opération manque peut-être, ou n'a pas été cochée."
            verif_classe = "ecart"
        }
    }

    let page = web.page("accueil.html", {
        "mois": mois,
        "mois_nom": nom_du_mois(mois),
        "mois_avant": mois_voisin(mois, -1),
        "mois_apres": mois_voisin(mois, 1),
        "autre_mois": autre_mois,
        "revenus": euros(revenus),
        "depenses": euros(depenses),
        "solde": euros(revenus - depenses),
        "solde_classe": solde_classe,
        "part": part,
        "part_largeur": largeur,
        "part_classe": classe,
        "date_defaut": date_defaut,
        "erreur": erreur,
        "message": message,
        "operations": web.table(lignes),
        "categories": web.table(categories),
        "debut_label": debut_label,
        "debut_mois": euros(debut_mois),
        "debut_classe": debut_classe,
        "fin_label": "Fin " + d2 + noms_mois[numero - 1],
        "fin_mois": euros(fin_mois),
        "fin_classe": fin_classe,
        "compte_aide": compte_aide,
        "compte_lien": compte_lien,
        "verif": verif,
        "verif_classe": verif_classe,
        "annee": mois[0:4]
    })
    return web.html(page)
}

// le formulaire envoie ici, puis on revient au mois de l'opération
@web.route("/ajouter", "POST")
def ajouter(req: Request) -> Response {
    let nature = "depense"
    if req.field("nature", "") == "revenu" {
        nature = "revenu"
    }
    let date = req.field("date", "").strip()
    if not date_valide(date) {
        date = os.strftime("%Y-%m-%d")
    }
    let centimes = lire_montant(req.field("montant", ""))
    if centimes <= 0 {
        return web.redirect("/?mois=" + date[0:7] + "&erreur=montant")
    }
    let categorie = propre(req.field("categorie", ""), 40)
    if categorie == "" {
        categorie = "Autre"
        if nature == "revenu" {
            categorie = "Salaire"
        }
    }
    categorie = categorie[0:1].upper() + categorie[1:]      // "courses" et "Courses" vont ensemble
    let libelle = propre(req.field("libelle", ""), 80)
    web.add_row("operations", [web.random_token(6), date, nature, categorie, libelle, str(centimes)])
    return web.redirect("/?mois=" + date[0:7])
}

@web.route("/supprimer/<code>", "POST")
def supprimer(code: string, req: Request) -> Response {
    let garde: list[list[string]] = []
    for r in web.rows("operations") {
        if r[0] != code {
            garde.append(r)
        }
    }
    web.save_rows("operations", garde)
    let mois = req.field("mois", "")
    if not mois_valide(mois) {
        return web.redirect("/")
    }
    return web.redirect("/?mois=" + mois)
}

// ---- importer un relevé de compte en PDF ----

// "2026-12-03" : "jeu. 3 déc."
def jour_et_mois(d: string) -> string {
    return jour_court(d) + " " + mois_court(int(d[5:7]))
}

// "1 revenu", "3 dépenses"
def nombre(n: int, mot: string) -> string {
    if n > 1 {
        return str(n) + " " + mot + "s"
    }
    return str(n) + " " + mot
}

// le nom d'un import : 16 chiffres hexadécimaux (web.random_token(8))
def jeton_valide(j: string) -> bool {
    if len(j) != 16 {
        return false
    }
    for c in j {
        if not c.isdigit() and "abcdef".find(c) < 0 {
            return false
        }
    }
    return true
}

// les imports jamais enregistrés, vieux d'un jour : effacés
def nettoyer_imports() {
    for nom in os.listdir("data") {
        if nom.startswith("import-") and os.time() - float(os.modified("data/" + nom)) > 86400.0 {
            os.remove("data/" + nom)
        }
    }
}

def page_import(valeurs: dict[string, string]) -> Response {
    return web.html(web.page("importer.html", valeurs))
}

// le formulaire envoie le PDF ici : ses opérations sont gardées dans data/import-<jeton>, puis montrées
@web.route("/importer", "POST")
def importer(req: Request) -> Response {
    let fichier = ""
    if "releve" in req.files {
        fichier = req.files["releve"]
    }
    if fichier == "" {
        return page_import({"erreur": "Aucun fichier n'est arrivé : choisis le PDF du relevé, puis touche « Lire le relevé »."})
    }
    let pages = pdf.pages(fichier)
    if len(pages) == 0 {
        let raison = pdf.error()
        let texte = "Ce fichier n'a pas pu être lu (" + raison + ")."
        if raison.endswith("is not a PDF") {
            texte = "Ce fichier n'est pas un PDF."
        } else if "password" in raison {
            texte = "Ce PDF est protégé par un mot de passe. Ouvre-le sur le téléphone, puis enregistre-le sans mot de passe (Imprimer, puis Enregistrer en PDF) et importe ce nouveau fichier."
        }
        return page_import({"erreur": texte})
    }
    let releve = lire_releve(pages, os.strftime("%Y-%m-%d"))
    let ops = releve.ops
    if len(ops) == 0 {
        if "".join(pages).strip() == "" {
            return page_import({"erreur": "Ce PDF ne contient que des images (un relevé scanné ou photographié) : il n'a pas de texte à lire. Télécharge plutôt le relevé depuis le site de ta banque."})
        }
        return page_import({"erreur": "Aucune opération trouvée dans ce PDF. Une opération est une ligne qui commence par une date (03/12 ou 03/12/2026) et qui a un montant (87,45)."})
    }
    // ce qui est déjà enregistré (même jour, même sens, même montant) ne sera pas coché
    let deja: dict[string, int] = {}
    for o in operations() {
        deja[o.date + " " + o.nature + " " + str(o.centimes)] = 1
    }
    let lignes: list[list[string]] = []
    for o in ops {
        let marque = ""
        if (o.date + " " + o.nature + " " + str(o.centimes)) in deja {
            marque = "oui"
        }
        lignes.append([o.date, o.nature, o.categorie, o.libelle, str(o.centimes), marque])
    }
    nettoyer_imports()
    let jeton = web.random_token(8)
    web.save_rows("import-" + jeton, lignes)
    // les soldes écrits sur le relevé, à côté
    let soldes: list[list[string]] = []
    if releve.debut_date != "" {
        soldes.append(["debut", releve.debut_date, str(releve.debut)])
    }
    if releve.fin_date != "" {
        soldes.append(["fin", releve.fin_date, str(releve.fin)])
    }
    web.save_rows("import-" + jeton + ".soldes", soldes)
    return web.redirect("/importer/" + jeton)
}

// les opérations trouvées, cochées ; le bouton enregistre celles qui le sont
@web.route("/importer/<jeton>", "GET POST")
def import_voir(jeton: string, req: Request) -> Response {
    if not jeton_valide(jeton) or not os.exists("data/import-" + jeton) {
        return web.redirect("/")
    }
    let rangs = web.rows("import-" + jeton)
    // les soldes écrits sur le relevé
    let a_debut = false
    let debut_date = ""
    let debut = 0
    let fin_date = ""
    let fin = 0
    for r in web.rows("import-" + jeton + ".soldes") {
        if len(r) == 3 and date_valide(r[1]) and entier_valide(r[2]) {
            if r[0] == "debut" {
                a_debut = true
                debut_date = r[1]
                debut = int(r[2])
            } else if r[0] == "fin" {
                fin_date = r[1]
                fin = int(r[2])
            }
        }
    }
    if req.method == "POST" {
        if a_debut and req.field("regler_solde", "") == "1" {
            web.save_rows("compte", [[debut_date, str(debut)]])
        }
        let par_mois: dict[string, int] = {}
        let n = 0
        for i, r in enumerate(rangs) {
            if len(r) == 6 and req.field("garder_" + str(i), "") == "1" {
                let categorie = propre(req.field("cat_" + str(i), r[2]), 40)
                if categorie == "" {
                    categorie = r[2]
                }
                categorie = categorie[0:1].upper() + categorie[1:]
                web.add_row("operations", [web.random_token(6), r[0], r[1], categorie, r[3], r[4]])
                par_mois[r[0][0:7]] = par_mois.get(r[0][0:7], 0) + 1
                n += 1
            }
        }
        os.remove("data/import-" + jeton)
        os.remove("data/import-" + jeton + ".soldes")
        if n == 0 {
            return web.redirect("/")
        }
        // on arrive sur le mois qui a le plus d'opérations importées ; le solde de la fin du relevé y est comparé
        let mois = sorted(par_mois.keys(), key=lambda m: par_mois[m], reverse=true)[0]
        let adresse = "/?mois=" + mois + "&importees=" + str(n)
        if fin_date != "" {
            adresse = adresse + "&fin=" + fin_date + "&banque=" + str(fin)
        }
        return web.redirect(adresse)
    }
    let lignes: list[list[string]] = []
    let revenus = 0
    let depenses = 0
    let nb_revenus = 0
    let nb_depenses = 0
    let nb_deja = 0
    for i, r in enumerate(rangs) {
        if len(r) != 6 or not que_des_chiffres(r[4]) {
            continue
        }
        let c = int(r[4])
        let montant = "+" + euros(c)
        if r[1] == "revenu" {
            revenus += c
            nb_revenus += 1
        } else {
            montant = "−" + euros(c)
            depenses += c
            nb_depenses += 1
        }
        let coche = "checked"
        let note = ""
        if r[5] == "oui" {
            coche = ""
            note = "déjà enregistrée"
            nb_deja += 1
        }
        lignes.append([str(i), coche, jour_et_mois(r[0]), r[1], r[3], montant, r[2], note])
    }
    let resume = nombre(nb_revenus, "revenu") + " (" + euros(revenus) + ") et " + nombre(nb_depenses, "dépense") + " (" + euros(depenses) + ")."
    let deja = ""
    if nb_deja == 1 {
        deja = "1 opération est déjà dans ton budget : elle n'est pas cochée."
    } else if nb_deja > 1 {
        deja = str(nb_deja) + " opérations sont déjà dans ton budget : elles ne sont pas cochées."
    }
    // le solde du début du relevé : comparé à celui du budget, et proposé comme point de départ
    let solde_releve = ""
    let comparaison = ""
    let comparaison_classe = ""
    let regler = ""
    let c = le_compte()
    if a_debut {
        solde_releve = "Le relevé commence avec " + euros(debut) + ", le " + date_longue(jour_voisin(debut_date, -1)) + " au soir."
        if c.date == "" {
            regler = "checked"
        } else {
            let le_notre = solde_au(operations(), c, debut_date)
            if le_notre == debut {
                comparaison = "Ton budget dit la même chose ce jour-là."
                comparaison_classe = "accord"
            } else {
                comparaison = "Ton budget dit " + euros(le_notre) + " ce jour-là (écart de " + euros(abs(le_notre - debut)) + ")."
                comparaison_classe = "ecart"
            }
        }
    }
    return page_import({"jeton": jeton, "nombre": str(len(lignes)), "resume": resume, "deja": deja, "lignes": web.table(lignes),
                        "solde_releve": solde_releve, "comparaison": comparaison, "comparaison_classe": comparaison_classe, "regler": regler})
}

@web.route("/importer/<jeton>/annuler", "POST")
def import_annuler(jeton: string) -> Response {
    if jeton_valide(jeton) {
        os.remove("data/import-" + jeton)
        os.remove("data/import-" + jeton + ".soldes")
    }
    return web.redirect("/")
}

// ---- le solde réel du compte, donné à la main ----

@web.route("/compte", "GET POST")
def reglage_compte(req: Request) -> Response {
    let aujourdhui = os.strftime("%Y-%m-%d")
    let c = le_compte()
    let erreur = ""
    let montant = ""
    let date = aujourdhui
    if c.date != "" {
        montant = somme_texte(c.centimes)
        date = jour_voisin(c.date, -1)
    }
    if req.method == "POST" {
        if req.field("effacer", "") == "1" {
            let vide: list[list[string]] = []
            web.save_rows("compte", vide)
            return web.redirect("/")
        }
        montant = req.field("montant", "")
        date = req.field("date", "").strip()
        let somme = lire_somme(montant)
        if not somme.ok {
            erreur = "Le montant n'est pas compris : écris par exemple 1 234,56, ou -50 pour un découvert."
        } else if not date_valide(date) {
            erreur = "La date n'est pas comprise."
        } else {
            web.save_rows("compte", [[jour_voisin(date, 1), str(somme.centimes)]])
            return web.redirect("/")
        }
    }
    let actuel = ""
    if c.date != "" {
        actuel = "Pour l'instant : " + euros(c.centimes) + " le " + date_longue(jour_voisin(c.date, -1)) + " au soir."
    }
    let budget = euros(solde_au(operations(), c, jour_voisin(aujourdhui, 1)))
    return web.html(web.page("compte.html", {"montant": montant, "date": date, "erreur": erreur, "actuel": actuel, "budget": budget}))
}

// ---- le bilan de l'année ----

@web.route("/bilan")
def bilan(req: Request) -> Response {
    let aujourdhui = os.strftime("%Y-%m-%d")
    let a_txt = req.arg("annee", aujourdhui[0:4])
    if len(a_txt) != 4 or not que_des_chiffres(a_txt) {
        a_txt = aujourdhui[0:4]
    }
    let annee = int(a_txt)
    let ops = operations()
    let c = le_compte()
    let rev = [0] * 12
    let dep = [0] * 12
    let par_cat: dict[string, int] = {}
    for o in ops {
        if o.date[0:4] == a_txt {
            let m = int(o.date[5:7]) - 1
            if o.nature == "revenu" {
                rev[m] = rev[m] + o.centimes
            } else {
                dep[m] = dep[m] + o.centimes
                par_cat[o.categorie] = par_cat.get(o.categorie, 0) + o.centimes
            }
        }
    }
    // les mois montrés : ceux qui sont passés, et ceux qui ont déjà des opérations
    let courant = int(aujourdhui[0:4]) * 12 + int(aujourdhui[5:7]) - 1
    let montres: list[int] = []
    let passes = 0
    for m in range(12) {
        if annee * 12 + m <= courant or rev[m] + dep[m] > 0 {
            montres.append(m)
        }
        if annee * 12 + m <= courant and rev[m] + dep[m] > 0 {
            passes += 1
        }
    }
    let noms = ["janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août", "septembre", "octobre", "novembre", "décembre"]
    let lettres = ["J", "F", "M", "A", "M", "J", "J", "A", "S", "O", "N", "D"]

    // les barres : revenus et dépenses de chaque mois
    let maxi = 1
    for m in range(12) {
        maxi = max(maxi, max(rev[m], dep[m]))
    }
    let barres: list[list[string]] = []
    for m in range(12) {
        let titre = noms[m] + " : +" + euros_ronds(rev[m]) + ", −" + euros_ronds(dep[m])
        barres.append(["/?mois=" + a_txt + "-" + str(m + 1).zfill(2), lettres[m], str(rev[m] * 100 / maxi), str(dep[m] * 100 / maxi), titre])
    }

    // le solde du compte à la fin de chaque mois, et sa courbe
    let solde = solde_au(ops, c, a_txt + "-01-01")
    let solde_janvier = solde
    let fins = [0] * 12
    for m in range(12) {
        solde = solde + rev[m] - dep[m]
        fins[m] = solde
    }
    let courbe = ""
    let derniere_fin = ""
    if len(montres) > 0 {
        let lo = 0
        let hi = 0
        for m in montres {
            lo = min(lo, fins[m])
            hi = max(hi, fins[m])
        }
        if hi == lo {
            hi = lo + 100
        }
        let zero = 8 + hi * 104 / (hi - lo)
        let points = ""
        let ronds = ""
        for m in montres {
            let x = 15 + m * 30
            let y = 8 + (hi - fins[m]) * 104 / (hi - lo)
            points = points + str(x) + "," + str(y) + " "
            ronds = ronds + "<circle cx=\"" + str(x) + "\" cy=\"" + str(y) + "\" r=\"3.5\"><title>Fin " + noms[m] + " : " + euros(fins[m]) + "</title></circle>"
        }
        courbe = "<svg viewBox=\"0 0 360 120\" class=\"courbe\" role=\"img\" aria-label=\"Le solde à la fin de chaque mois\">" +
                 "<line x1=\"0\" x2=\"360\" y1=\"" + str(zero) + "\" y2=\"" + str(zero) + "\" class=\"zero\"/>" +
                 "<polyline points=\"" + points.strip() + "\"/>" + ronds + "</svg>"
        derniere_fin = "Fin " + noms[montres[len(montres) - 1]] + " : " + euros(fins[montres[len(montres) - 1]])
    }

    // le tableau des mois
    let lignes: list[list[string]] = []
    let total_rev = 0
    let total_dep = 0
    for m in range(12) {
        total_rev += rev[m]
        total_dep += dep[m]
    }
    for m in montres {
        let reste = rev[m] - dep[m]
        let reste_txt = euros_ronds(reste)
        let classe = "negatif"
        if reste >= 0 {
            reste_txt = "+" + reste_txt
            classe = "positif"
        }
        let nom = mois_court(m + 1)
        lignes.append(["/?mois=" + a_txt + "-" + str(m + 1).zfill(2), nom[0:1].upper() + nom[1:], euros_ronds(rev[m]), euros_ronds(dep[m]),
                       reste_txt, classe, euros_ronds(fins[m])])
    }

    // l'épargne de l'année, et les dépenses par catégorie avec leur moyenne par mois
    let epargne = total_rev - total_dep
    let epargne_classe = "positif"
    let taux = ""
    if epargne < 0 {
        epargne_classe = "negatif"
    }
    if total_rev > 0 and epargne >= 0 {
        taux = str(pourcent(epargne, total_rev)) + " % des revenus mis de côté"
    } else if total_rev > 0 {
        taux = "les dépenses dépassent les revenus de " + str(pourcent(-epargne, total_rev)) + " %"
    }
    let n = max(passes, 1)
    let categories: list[list[string]] = []
    for nom in sorted(par_cat.keys(), key=lambda k: par_cat[k], reverse=true) {
        categories.append([nom, euros_ronds(par_cat[nom]), euros_ronds(par_cat[nom] / n), str(pourcent(par_cat[nom], max(total_dep, 1)))])
    }
    let vide = ""
    if total_rev + total_dep == 0 {
        vide = "oui"
    }
    let par_mois = "par mois"
    if n > 1 {
        par_mois = "par mois, sur " + str(n) + " mois"
    }
    return web.html(web.page("bilan.html", {
        "annee": a_txt,
        "avant": str(annee - 1),
        "apres": str(annee + 1),
        "vide": vide,
        "revenus": euros_ronds(total_rev),
        "depenses": euros_ronds(total_dep),
        "epargne": euros_ronds(epargne),
        "epargne_classe": epargne_classe,
        "taux": taux,
        "moyenne": euros_ronds(total_dep / n),
        "par_mois": par_mois,
        "barres": web.table(barres),
        "courbe": courbe,
        "debut_annee": "1er janvier : " + euros(solde_janvier),
        "derniere_fin": derniere_fin,
        "mois": web.table(lignes),
        "categories": web.table(categories)
    }))
}

// toutes les opérations, pour un tableur (séparées par des points-virgules, comme l'attend un tableur en français)
def champ(s: string) -> string {
    return "\"" + s.replace("\"", "\"\"") + "\""
}

@web.route("/export.csv")
def exporter() -> Response {
    let csv = chr(65279) + "date;type;categorie;libelle;montant\n"      // chr(65279) : Excel y lit les accents
    for o in sorted(operations(), key=lambda o: o.date) {
        let montant = str(o.centimes / 100) + "," + str(o.centimes % 100).zfill(2)
        if o.nature == "depense" {
            montant = "-" + montant
        }
        csv = csv + o.date + ";" + o.nature + ";" + champ(o.categorie) + ";" + champ(o.libelle) + ";" + montant + "\n"
    }
    let r = Response(200, "text/csv; charset=utf-8", csv, "")
    return web.with_header(r, "Content-Disposition", "attachment; filename=\"budget.csv\"")
}

// ./budget lance sur le port 8080, ./budget 8081 sur un autre
def main() -> int {
    let port = 8080
    let args = os.args()
    if len(args) > 0 and que_des_chiffres(args[0]) {
        port = int(args[0])
    }
    web.run(port)
    return 0
}
