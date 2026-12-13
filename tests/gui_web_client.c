/*
 * V0.82 : le role de la page de Chrome, pour les tests du module gui dans le navigateur (tests/run_tests.sh),
 * sur un telephone ou un ordinateur sans navigateur pilotable. Le programme le lance par CLAIR_GUI_OPEN :
 *     CLAIR_GUI_OPEN='./gui_web_client "$1"'
 * Il demande la page, puis les images du programme une a une, comme la page ; il verifie chaque commande,
 * envoie des evenements (GUI_CLIENT_EVENTS="3:d 40 95 1;4:u 40 95 1;..." : a la requete 3, ...), repond
 * aux lectures de pixels par la couleur 7, 8, 9, et ecrit ce qu'il a vu dans GUI_CLIENT_OUT a la fin.
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int port;
static char base[200];
static FILE *out;

static int connecter(void) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof(a)) != 0) return -1;
    return s;
}

/* une requete ; la reponse (son corps) dans *corps, sa taille ; le code HTTP */
static int requete(int s, const char *methode, const char *chemin, const void *envoi, size_t n, unsigned char **corps, size_t *taille) {
    char tete[600];
    int k = snprintf(tete, sizeof(tete), "%s %s%s HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: %zu\r\n\r\n", methode, base, chemin, n);
    if (write(s, tete, (size_t)k) != k) return -1;
    if (n && write(s, envoi, n) != (ssize_t)n) return -1;
    size_t cap = 65536, len = 0;
    unsigned char *b = malloc(cap);
    size_t fin = 0, attendu = 0;
    int code = -1;
    for (;;) {
        if (len == cap) { cap *= 2; b = realloc(b, cap); }
        ssize_t r = read(s, b + len, cap - len);
        if (r <= 0) { free(b); return -1; }
        len += (size_t)r;
        if (!fin) {
            for (size_t i = 0; i + 3 < len; i++) if (!memcmp(b + i, "\r\n\r\n", 4)) { fin = i + 4; break; }
            if (fin) {
                b[fin - 1] = 0;
                sscanf((char *)b, "HTTP/1.1 %d", &code);
                char *cl = strstr((char *)b, "Content-Length: ");
                attendu = cl ? (size_t)strtoul(cl + 16, NULL, 10) : 0;
            }
        }
        if (fin && len >= fin + attendu) break;
    }
    *corps = malloc(attendu + 1);
    memcpy(*corps, b + fin, attendu);
    (*corps)[attendu] = 0;
    *taille = attendu;
    free(b);
    return code;
}

static uint32_t u32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

int main(int argc, char **argv) {
    if (argc < 2 || sscanf(argv[1], "http://127.0.0.1:%d", &port) != 1) return 2;
    const char *p = strchr(argv[1] + 7, '/');
    snprintf(base, sizeof(base), "%s", p ? p : "/");
    out = fopen(getenv("GUI_CLIENT_OUT") ? getenv("GUI_CLIENT_OUT") : "/dev/null", "w");
    int s = connecter();
    unsigned char *corps;
    size_t n;
    if (s < 0 || requete(s, "GET", "", NULL, 0, &corps, &n) != 200 || !strstr((char *)corps, "<canvas")) { fprintf(out, "pas de page\n"); return 1; }
    free(corps);
    long images = 0, rectangles = 0, triangles = 0, champs = 0, lectures = 0, chargees = 0, grilles = 0;
    char grille[80] = "";                              /* V0.85 : la premiere image de w.pixels() */
    char titre[200] = "";
    const char *evs = getenv("GUI_CLIENT_EVENTS");
    for (long tour = 0;; tour++) {
        char envoi[2000] = "";
        size_t e = 0;
        if (tour == 0) e = (size_t)snprintf(envoi, sizeof(envoi), "h client 412 860\n");
        for (const char *q = evs; q && *q;) {                 /* les evenements de ce tour */
            size_t l = strcspn(q, ";");
            long t = atol(q);
            const char *deux = memchr(q, ':', l);
            if (t == tour && deux && e + l < sizeof(envoi) - 2) {
                memcpy(envoi + e, deux + 1, l - (size_t)(deux + 1 - q));
                e += l - (size_t)(deux + 1 - q);
                envoi[e++] = '\n';
            }
            q += l + (q[l] == ';');
        }
        if (requete(s, "POST", "frame", envoi, e, &corps, &n) != 200) { fprintf(out, "plus de reponse au tour %ld\n", tour); return 1; }
        size_t i = 0;
        int suite = 0;
        while (i < n && !suite) {
            unsigned op = corps[i++];
            switch (op) {
                case 1: break;
                case 2: i += 4; break;
                case 3: rectangles += u32(corps + i); i += 4 + 16 * (size_t)u32(corps + i); break;
                case 4: i += 16; break;
                case 5: i += 4 + 8 * (size_t)u32(corps + i); break;
                case 6: i += 8; break;
                case 7: triangles += u32(corps + i + 4); i += 8 + 24 * (size_t)u32(corps + i + 4); break;
                case 8: i += 24; break;
                case 9: { uint32_t k = u32(corps + i); snprintf(titre, sizeof(titre), "%.*s", (int)k, corps + i + 4); i += 4 + k; break; }
                case 10: {                                     /* une image : la page la charge */
                    char chemin[40];
                    snprintf(chemin, sizeof(chemin), "img/%u", u32(corps + i));
                    unsigned char *img;
                    size_t m;
                    int t = connecter();
                    int code = t >= 0 ? requete(t, "GET", chemin, NULL, 0, &img, &m) : -2;
                    if (code == 200 && m > 8) { chargees++; free(img); } else fprintf(out, "image %s : %d\n", chemin, code);
                    if (t >= 0) close(t);
                    i += 12;
                    break;
                }
                case 11: fprintf(out, "fenetre %u x %u%s\n", u32(corps + i), u32(corps + i + 4), corps[i + 8] ? " (toute la page)" : ""); i += 9; break;
                case 12: fprintf(out, "fenetre fermee\n"); break;
                case 13: {                                     /* une lecture de pixels : 7, 8, 9 partout */
                    size_t m = (size_t)u32(corps + i + 8) * u32(corps + i + 12) * 4;
                    unsigned char *px = malloc(m), *rep;
                    size_t rn;
                    for (size_t k = 0; k < m; k += 4) { px[k] = 7; px[k + 1] = 8; px[k + 2] = 9; px[k + 3] = 255; }
                    if (requete(s, "POST", "pixels", px, m, &rep, &rn) != 204) { fprintf(out, "pixels refuses\n"); return 1; }
                    free(rep);
                    free(px);
                    lectures++;
                    suite = 1;
                    break;
                }
                case 14:
                    fprintf(out, "titre %s\nimages %ld, rectangles > 0 : %d, triangles > 0 : %d, champs %ld, lectures %ld, images chargees %ld\n",
                            titre, images, rectangles > 0, triangles > 0, champs, lectures, chargees);
                    if (grilles) fprintf(out, "grilles de pixels %ld, la premiere : %s\n", grilles, grille);
                    fprintf(out, "fin du programme\n");
                    fclose(out);
                    return 0;
                case 15: images++; suite = 1; break;
                case 16: fprintf(out, "une autre page\n"); return 1;
                case 17: champs++; i += 4 + 8 + 16 + (size_t)u32(corps + i + 4) * u32(corps + i + 8); break;
                case 18: {                                     /* V0.85 : w.pixels() : nx ny x y w h, puis les couleurs */
                    uint32_t nx = u32(corps + i), ny = u32(corps + i + 4);
                    const unsigned char *c = corps + i + 24;
                    if (!grilles && i + 24 + 4 * (size_t)nx * ny <= n)
                        snprintf(grille, sizeof(grille), "%u x %u, %u,%u,%u,%u puis %u,%u,%u", nx, ny, c[0], c[1], c[2], c[3],
                                 c[4 * ((size_t)nx * ny - 1)], c[4 * ((size_t)nx * ny - 1) + 1], c[4 * ((size_t)nx * ny - 1) + 2]);
                    grilles++;
                    i += 24 + 4 * (size_t)nx * ny;
                    break;
                }
                default: fprintf(out, "commande inconnue %u\n", op); return 1;
            }
        }
        if (i > n) { fprintf(out, "commande coupee\n"); return 1; }
        free(corps);
    }
}
