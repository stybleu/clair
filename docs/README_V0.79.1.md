# Clair V0.79.1

## Le module pdf : lire un PDF, sans rien installer

```text
import pdf

def main() {
    for p in pdf.pages("releve.pdf") {
        print(p)
    }
}
```

```text
Date     Valeur     Libellé                                       Débit        Crédit
01/12    01/12      VIR SEPA SALAIRE ACME SARL                                1 850,00
03/12    03/12      PRLV SEPA LOYER SCI LES TILLEULS             650,00
05/12    04/12      CB CARREFOUR MARKET 04/12                     87,45
```

Le texte garde ses lignes et ses colonnes, comme `pdftotext -layout` : les colonnes d'un tableau
restent séparées par deux espaces au moins, et un mot loin du précédent garde sa colonne. Un
programme peut donc retrouver dans quelle colonne (Débit, Crédit) est un montant.

| | |
|---|---|
| `pdf.pages(chemin)` | le texte de chaque page, une `list[string]` |
| `pdf.text(chemin)` | tout le texte, page après page |
| `pdf.lines(chemin)` | les lignes de toutes les pages, une `list[string]` |
| `pdf.error()` | pourquoi le dernier appel n'a rien donné (`""` quand tout va bien) |

Un fichier illisible n'arrête pas le programme. `pdf.pages` rend `[]`, `pdf.text` rend `""`, et
`pdf.error()` dit pourquoi :
- `cannot read releve.pdf: No such file or directory` ;
- `releve.pdf is not a PDF` ;
- `this PDF is protected by a password: Clair cannot open it`.

Un PDF scanné ou photographié n'est fait que d'images : ses pages sont là, mais leur texte est vide.

### Ce qu'il sait lire

Le module est écrit en C, dans `src/clair_pdf_rt.c`, et copié dans les programmes qui font
`import pdf`. Il ne dépend ni de poppler ni de zlib.

- **Le fichier.** Il lit les tables de références (`xref`), les flux de références (PDF 1.5),
  les flux d'objets et les fichiers modifiés plusieurs fois (`/Prev`). Quand la table est abîmée
  ou absente, il retrouve les objets en parcourant le fichier.
- **La compression.** Il connaît Flate (avec les prédicteurs PNG et TIFF), LZW, ASCII85,
  ASCIIHex et RunLength. Les images (DCT, JPX, CCITT, JBIG2) sont laissées de côté.
- **Les pages.** Il exécute leurs opérateurs de texte (`Tj`, `TJ`, `'`, `"`, `Td`, `Tm`, `T*`,
  `Tc`, `Tw`, `Tz`, `TL`, `Ts`), l'état graphique (`q`, `Q`, `cm`) et les formulaires (`Do`).
  Il saute les images en ligne. Une page tournée (`/Rotate`) ou dessinée de côté se lit droite.
- **Les polices.** Il passe des codes au texte Unicode :
  - par la table `ToUnicode` (`bfchar`, `bfrange`) ;
  - par les encodages WinAnsi, MacRoman et Standard, avec leurs `Differences` et les noms de
    glyphes (`eacute`, `Euro`, `uni00E9`...) ;
  - pour les polices Type0, en Identity-H ou avec un CMap intégré ;
  - pour les polices Type3.

  Il lit aussi les largeurs (`Widths`, `W`), et celles des polices standard (Helvetica, Times,
  Courier) quand le PDF ne les donne pas. Les ligatures (ﬁ, ﬂ) redeviennent `fi`, `fl`.
- **La mise en page.** Les lettres sont remises en lignes, de haut en bas, puis en mots.
  - Un texte dessiné deux fois (faux gras, ombre) n'est gardé qu'une fois.
  - L'espacement des lettres (`Tc`) n'est pas pris pour des espaces.
  - Le texte écrit de côté dans une marge est mis à la fin de la page.
- **Le chiffrement.** Un PDF protégé sans mot de passe d'ouverture (souvent les relevés de
  banque, protégés seulement contre la copie) est déchiffré. Il sait faire RC4 40 et 128 bits,
  AES-128 et AES-256 (révisions 5 et 6). Pour cela, il contient MD5, RC4, AES, SHA-256 et
  SHA-384/512, écrits pour Clair.

### Comparé à pdftotext

Sur les fichiers de test (reportlab, LibreOffice, Chrome, wkhtmltopdf, pdflatex, matplotlib),
le texte est le même que celui de `pdftotext -layout`, aux marges près. Sur un relevé de 300
pages, Clair met 0,18 s et pdftotext 0,36 s.

## Le budget importe un relevé de compte

Dans `exemples/budget/`, la carte **Importer un relevé de compte** prend le PDF téléchargé sur le
site de la banque :

1. **Les opérations sont trouvées.** Une opération est une ligne qui commence par une date (`03/12`,
   `03/12/2026`, `28.12.26`) et qui a un montant (`87,45`, `1 102,37`, `-42,50`). La date de
   valeur qui suit est enlevée du libellé. Les lignes `SOLDE`, `TOTAL` et `REPORT` sont laissées
   de côté.
2. **Le sens de chaque opération est trouvé.**
   - Si le tableau a des titres `Débit` et `Crédit` (ou `Sorties`, `Entrées`...), le montant le
     plus proche de l'une de ces colonnes donne le sens. La colonne `Solde` est ignorée.
   - Sinon, c'est le signe du montant.
   - Sinon, ce sont les mots du libellé (`SALAIRE`, `CAF`, `REMBOURSEMENT`...).
3. **L'année est trouvée.** Une date écrite sans année prend celle de la dernière date complète du
   relevé. Un relevé de décembre à janvier place décembre dans l'année d'avant.
4. **Une catégorie est proposée** d'après le libellé : `LOYER` donne Logement, `CARREFOUR` donne
   Courses, `SNCF` donne Transport, `EDF` donne Factures, `RETRAIT DAB` donne Retraits, et ainsi
   de suite.
5. **On vérifie.** L'appli montre la liste, toute cochée. Une opération déjà enregistrée (même
   jour, même sens, même montant) n'est pas cochée. Importer deux fois le même relevé ne compte
   donc rien en double. On peut décocher une ligne et changer une catégorie.
6. **Enregistrer les opérations cochées** les ajoute au budget, et l'appli ouvre le mois qui en a
   le plus.

Le PDF n'est pas gardé. La liste en attente est rangée dans `data/import-…`, effacée à
l'enregistrement, à l'annulation, ou au bout d'un jour.

Les montants du budget s'écrivent maintenant avec des espaces insécables (`1 850,00 €`) : un
montant n'est plus coupé en fin de ligne.

## Ce qui n'est pas encore là

- **Un PDF avec un mot de passe d'ouverture.** Il faut l'ouvrir, puis l'enregistrer sans mot de
  passe (Imprimer, puis Enregistrer en PDF).
- **Les PDF scannés.** Leur texte est une image : il faudrait de la reconnaissance de
  caractères (OCR).
- **Une police sans `ToUnicode` qui ne donne ses lettres que par sa table interne.** C'est rare :
  les logiciels des banques écrivent toujours `ToUnicode`.
- **Le texte vertical des langues d'Asie.**

## Tests

- **`tests/pdf_module.cl`** lit les fichiers de `tests/pdf/`, faits par `tests/pdf/fabriquer.py`
  (reportlab et qpdf) :
  - un relevé en Helvetica avec du texte dans la marge, un relevé avec une colonne Solde, un
    relevé à montants signés ;
  - une page de Chrome (police Type0 Identity-H, ligatures) ;
  - un PDF écrit à la main avec chaque filtre, `TJ`, `'`, `"`, `Tc`, `Tw`, `Tz`, un formulaire, une
    image en ligne et une police Type0 avec `bfrange` ;
  - une page tournée.

  Le relevé chiffré en RC4 40 et 128 bits, en AES-128 et en AES-256, rangé en flux d'objets, ou
  avec une table abîmée, donne le même texte. Un mot de passe, un fichier qui n'est pas un PDF et
  un fichier absent sont refusés, avec leur raison.
- **`tests/run_budget.sh`** envoie les relevés à l'appli comme le ferait le navigateur :
  - les 10 opérations, les totaux du relevé, les catégories, les doublons décochés ;
  - l'enregistrement des cases cochées, avec une catégorie changée ;
  - un second import du même relevé : seule la ligne laissée reste cochée ;
  - Annuler, la colonne Solde, les années à cheval, les montants signés ;
  - un fichier qui n'est pas un PDF, un mot de passe, un envoi vide.

  `tests/web_client.c` sait maintenant envoyer un fichier (`fichier=CHEMIN`).
- **À part :**
  - 4 000 PDF abîmés au hasard (octets changés, coupés, dupliqués, mots du PDF insérés), lus sous
    AddressSanitizer et UBSan : aucune erreur, aucune boucle sans fin ;
  - des PDF de LibreOffice, wkhtmltopdf, pdflatex et matplotlib comparés à `pdftotext -layout` ;
  - l'import dans Chrome à la taille d'un téléphone : choisir le PDF, décocher, changer une
    catégorie, enregistrer, importer de nouveau, annuler, aucune erreur JavaScript.
