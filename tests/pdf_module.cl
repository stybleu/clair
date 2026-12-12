// V0.79.1 : le module pdf. Les fichiers de tests/pdf/ sont faits par tests/pdf/fabriquer.py.
import pdf

def montre(chemin: string) {
    let pages = pdf.pages(chemin)
    print("=== " + chemin + " : " + str(len(pages)) + " page(s)" + pdf.error())
    for i, p in enumerate(pages) {
        print("--- page " + str(i + 1))
        print(p)
    }
}

def main() {
    for f in ["releve", "releve_solde", "releve_signe", "chrome", "filtres", "tourne"] {
        montre("tests/pdf/" + f + ".pdf")
    }
    // les mêmes pages, chiffrées, rangées autrement, ou avec une table abîmée : le même texte
    let reference = pdf.text("tests/pdf/releve.pdf")
    for f in ["rc4_40", "rc4_128", "aes128", "aes256", "objstm_aes256", "xref_casse"] {
        print((f + " : " + str(pdf.text("tests/pdf/" + f + ".pdf") == reference) + " " + pdf.error()).strip())
    }
    // pdf.lines : les lignes de toutes les pages
    let n = 0
    for l in pdf.lines("tests/pdf/releve.pdf") {
        if "CB " in l {
            n += 1
        }
    }
    print("lignes CB : " + str(n))
    // ce qui ne se lit pas : [] et une raison
    for f in ["mot_de_passe.pdf", "pas_un_pdf.pdf", "nexiste_pas.pdf"] {
        print(str(len(pdf.pages("tests/pdf/" + f))) + " " + pdf.error())
    }
    print("[" + pdf.text("tests/pdf/nexiste_pas.pdf") + "]")
    montre("tests/pdf/releve.pdf")          // l'erreur d'avant est oubliée
}
