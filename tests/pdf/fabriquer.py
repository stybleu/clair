# V0.79.1 : fabrique les PDF de tests/pdf/ (il faut Python, reportlab et qpdf ; pas besoin pour lancer les tests).
#   cd tests/pdf && python3 fabriquer.py
# chrome.pdf vient de Chrome (une page HTML imprimée en PDF) : polices Type0 Identity-H, ToUnicode, ligatures.
import base64, subprocess, zlib
from reportlab.lib.pagesizes import A4
from reportlab.pdfgen import canvas
W, H = A4

def releve():
    c = canvas.Canvas("releve.pdf", pagesize=A4, invariant=1)
    c.setFont("Helvetica-Bold", 14); c.drawString(50, H - 60, "BANQUE EXEMPLE - Relevé de compte")
    c.setFont("Helvetica", 10)
    c.drawString(50, H - 80, "Compte courant n° 00012345678 - M. JEAN DUPONT")
    c.drawString(50, H - 95, "Période du 01/12/2026 au 31/12/2026")
    y = H - 130
    c.setFont("Helvetica-Bold", 10)
    c.drawString(50, y, "Date"); c.drawString(100, y, "Valeur"); c.drawString(160, y, "Libellé")
    c.drawRightString(440, y, "Débit"); c.drawRightString(520, y, "Crédit")
    c.setFont("Helvetica", 10)
    ops = [("01/12", "01/12", "SOLDE PRECEDENT AU 30/11/2026", "", "1 234,56"),
           ("01/12", "01/12", "VIR SEPA SALAIRE ACME SARL", "", "1 850,00"),
           ("03/12", "03/12", "PRLV SEPA LOYER SCI LES TILLEULS", "650,00", ""),
           ("05/12", "04/12", "CB CARREFOUR MARKET 04/12", "87,45", ""),
           ("06/12", "05/12", "CB TOTALENERGIES STATION", "42,50", ""),
           ("08/12", "08/12", "PRLV SEPA EDF CLIENTS PARTICULIERS", "78,30", ""),
           ("10/12", "10/12", "PRLV FREE MOBILE", "15,99", ""),
           ("12/12", "12/12", "VIR CAF ALLOCATIONS", "", "120,00"),
           ("15/12", "14/12", "CB PHARMACIE DU CENTRE", "12,80", ""),
           ("20/12", "19/12", "RETRAIT DAB 19/12 VILLENEUVE", "40,00", ""),
           ("23/12", "22/12", "CB LECLERC 22/12 VILLENEUVE", "1 102,37", "")]
    y -= 18
    for d, v, l, deb, cre in ops:
        c.drawString(50, y, d); c.drawString(100, y, v); c.drawString(160, y, l)
        if deb: c.drawRightString(440, y, deb)
        if cre: c.drawRightString(520, y, cre)
        y -= 15
    c.setFont("Helvetica-Bold", 10)
    c.drawString(160, y - 5, "TOTAL DES OPERATIONS"); c.drawRightString(440, y - 5, "2 029,41"); c.drawRightString(520, y - 5, "1 970,00")
    c.drawString(160, y - 20, "NOUVEAU SOLDE AU 31/12/2026"); c.drawRightString(520, y - 20, "1 175,15")
    c.saveState(); c.translate(30, 200); c.rotate(90); c.setFont("Helvetica", 6)
    c.drawString(0, 0, "Document a conserver - Banque Exemple SA"); c.restoreState()
    c.showPage()
    c.setFont("Helvetica", 10); c.drawString(50, H - 60, "Page 2 : informations - Œuvre, été, à côté, ½ €")
    c.save()

def releve_solde():                                  # une colonne Solde, des dates 28.12.26, deux années
    c = canvas.Canvas("releve_solde.pdf", pagesize=A4, invariant=1)
    rows = [("28.12.26", "VIREMENT RECU EMPLOYEUR", "", "2 300,00", "3 120,45"), ("29.12.26", "PRELEVEMENT MAAF ASSURANCES", "45,90", "", "3 074,55"),
            ("30.12.26", "CARTE 29/12 LIDL VILLENEUVE", "63,12", "", "3 011,43"), ("02.01.27", "PRLV LOYER JANVIER", "690,00", "", "2 321,43"),
            ("03.01.27", "CARTE 02/01 NETFLIX.COM", "13,49", "", "2 307,94")]
    for page in range(2):
        c.setFont("Helvetica", 10); y = H - 80
        c.drawString(40, y, "Date"); c.drawString(110, y, "Nature de l'opération"); c.drawRightString(390, y, "Débit")
        c.drawRightString(470, y, "Crédit"); c.drawRightString(560, y, "Solde")
        y -= 18
        for d, l, deb, cre, so in rows[page * 3:page * 3 + 3]:
            c.drawString(40, y, d); c.drawString(110, y, l)
            if deb: c.drawRightString(390, y, deb)
            if cre: c.drawRightString(470, y, cre)
            c.drawRightString(560, y, so); y -= 15
        c.drawString(40, 60, "Relevé du 28.12.2026 au 03.01.2027 - page %d" % (page + 1))
        c.showPage()
    c.save()

def releve_signe():                                  # une seule colonne, des montants signés
    c = canvas.Canvas("releve_signe.pdf", pagesize=A4, invariant=1)
    y = H - 80; c.setFont("Helvetica", 10)
    c.drawString(40, y, "Date"); c.drawString(120, y, "Libellé"); c.drawRightString(520, y, "Montant (EUR)"); y -= 18
    for d, l, m in [("01/10/2026", "SALAIRE OCTOBRE", "+1 750,00"), ("02/10/2026", "ACHAT CB AUCHAN", "-56,30"), ("05/10/2026", "PAIEMENT SNCF", "-24,00"),
                    ("07/10/2026", "REMBOURSEMENT CPAM", "+18,40"), ("09/10/2026", "PRLV DGFIP IMPOT", "-120,00")]:
        c.drawString(40, y, d); c.drawString(120, y, l); c.drawRightString(520, y, m); y -= 15
    c.save()

def lzw(data):                                       # LZWDecode, EarlyChange 1
    dic = {bytes([i]): i for i in range(256)}; nxt = 258; width = 9; codes = [(256, 9)]; w = b""
    for ch in data:
        wc = w + bytes([ch])
        if wc in dic:
            w = wc
            continue
        codes.append((dic[w], width)); dic[wc] = nxt; nxt += 1
        if nxt + 1 > (1 << width) and width < 12: width += 1
        if nxt >= 4094:
            codes.append((256, width)); dic = {bytes([i]): i for i in range(256)}; nxt = 258; width = 9
        w = bytes([ch])
    if w: codes.append((dic[w], width))
    codes.append((257, width))
    acc = n = 0; out = bytearray()
    for code, wd in codes:
        acc = (acc << wd) | code; n += wd
        while n >= 8: n -= 8; out.append((acc >> n) & 255)
    if n: out.append((acc << (8 - n)) & 255)
    return bytes(out)

def filtres():                                       # écrit à la main : chaque filtre, TJ ' " Tc Tw Tz, un formulaire, une image en ligne
    objs = []
    def add(o): objs.append(o); return len(objs)
    content1 = (b"BT /F1 12 Tf 50 750 Td (Filtre ASCII85 : bonjour \\351t\\351) Tj ET\n"
                b"BT /F1 12 Tf 50 730 Td [(Ker) -40 (ning) -600 (avec) 200 (TJ)] TJ ET\n"
                b"BT /F1 12 Tf 14 TL 50 700 Td (ligne un) Tj (ligne deux) ' 5 1 (ligne trois) \" T* (ligne quatre) Tj ET\n"
                b"q 1 0 0 1 300 600 cm /Fm1 Do Q\n"
                b"BI /W 2 /H 2 /CS /G /BPC 8 ID \x00\xff EI\x10\x20 EI\n"
                b"BT /F1 12 Tf 50 600 Td 150 Tz (Etire) Tj 100 Tz 3 Tc ( espace) Tj 0 Tc 6 Tw ( mots) Tj ET\n"
                b"BT /F2 12 Tf 50 570 Td <00480069> Tj ET\n")
    form = b"BT /F1 10 Tf 0 0 Td (Dans un formulaire) Tj ET"
    font1 = add(b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding << /Type /Encoding /BaseEncoding /WinAnsiEncoding /Differences [ 128 /Euro ] >> >>")
    tou = (b"/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n1 begincodespacerange <0000> <FFFF> endcodespacerange\n"
           b"1 beginbfrange <0048> <0049> <0048> endbfrange\n1 beginbfchar <0069> <00E9> endbfchar\nendcmap end end")
    toun = add(b"<< /Length %d >>\nstream\n" % len(tou) + tou + b"\nendstream")
    cid = add(b"<< /Type /Font /Subtype /CIDFontType2 /BaseFont /Fake /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> /DW 600 >>")
    font2 = add(b"<< /Type /Font /Subtype /Type0 /BaseFont /Fake /Encoding /Identity-H /DescendantFonts [%d 0 R] /ToUnicode %d 0 R >>" % (cid, toun))
    fdata = base64.a85encode(form, adobe=True)[2:]
    fm = add(b"<< /Type /XObject /Subtype /Form /BBox [0 0 200 50] /Filter /ASCII85Decode /Length %d >>\nstream\n" % len(fdata) + fdata + b"\nendstream")
    c1 = base64.a85encode(zlib.compress(content1), adobe=True)[2:]
    page1c = add(b"<< /Filter [/ASCII85Decode /FlateDecode] /Length %d >>\nstream\n" % len(c1) + c1 + b"\nendstream")
    c2 = lzw(b"BT /F1 11 Tf 50 750 Td (Page LZW : une ligne assez longue pour que le dictionnaire grandisse) Tj ET\n" * 40)
    page2c = add(b"<< /Filter /LZWDecode /Length %d >>\nstream\n" % len(c2) + c2 + b"\nendstream")
    raw = b"BT /F1 11 Tf 50 750 Td (Page hexa et RunLength) Tj ET"
    rl = bytearray(); i = 0
    while i < len(raw): chunk = raw[i:i + 100]; rl.append(len(chunk) - 1); rl += chunk; i += 100
    rl.append(128)
    c3 = bytes(rl).hex().encode() + b">"
    page3c = add(b"<< /Filter [/ASCIIHexDecode /RunLengthDecode] /Length %d >>\nstream\n" % len(c3) + c3 + b"\nendstream")
    res = b"<< /Font << /F1 %d 0 R /F2 %d 0 R >> /XObject << /Fm1 %d 0 R >> >>" % (font1, font2, fm)
    pages_num = len(objs) + 4
    p1 = add(b"<< /Type /Page /Parent %d 0 R /Contents %d 0 R >>" % (pages_num, page1c))
    p2 = add(b"<< /Type /Page /Parent %d 0 R /Contents [%d 0 R] >>" % (pages_num, page2c))
    p3 = add(b"<< /Type /Page /Parent %d 0 R /Contents %d 0 R >>" % (pages_num, page3c))
    pages = add(b"<< /Type /Pages /Kids [%d 0 R %d 0 R %d 0 R] /Count 3 /Resources %s /MediaBox [0 0 612 792] >>" % (p1, p2, p3, res))
    cat = add(b"<< /Type /Catalog /Pages %d 0 R >>" % pages)
    out = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n"); offs = []
    for i, o in enumerate(objs):
        offs.append(len(out)); out += b"%d 0 obj\n" % (i + 1) + o + b"\nendobj\n"
    x = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objs) + 1)
    for o in offs: out += b"%010d 00000 n \n" % o
    out += b"trailer\n<< /Size %d /Root %d 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objs) + 1, cat, x)
    open("filtres.pdf", "wb").write(out)

releve(); releve_solde(); releve_signe(); filtres()
q = lambda *a: subprocess.run(["qpdf", "--static-id", *a], check=True)
q("--allow-weak-crypto", "--encrypt", "", "proprio", "40", "--", "releve.pdf", "rc4_40.pdf")
q("--allow-weak-crypto", "--encrypt", "", "proprio", "128", "--use-aes=n", "--", "releve.pdf", "rc4_128.pdf")
q("--encrypt", "", "proprio", "128", "--use-aes=y", "--", "releve.pdf", "aes128.pdf")
q("--encrypt", "", "proprio", "256", "--", "releve.pdf", "aes256.pdf")
q("--object-streams=generate", "--encrypt", "", "proprio", "256", "--", "releve.pdf", "objstm_aes256.pdf")
q("--encrypt", "secret", "proprio", "256", "--", "releve.pdf", "mot_de_passe.pdf")
q("--rotate=+90:1", "releve.pdf", "tourne.pdf")
d = open("releve.pdf", "rb").read()
open("xref_casse.pdf", "wb").write(d[:d.rfind(b"startxref")] + b"startxref\n999999\n%%EOF\n")
open("pas_un_pdf.pdf", "wb").write(b"<html>pas un PDF</html>\n")
