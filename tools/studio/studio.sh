# Clair Studio : un IDE pour Clair dans le navigateur du telephone (V0.58, V0.62.1).
#   sh ~/clair/tools/studio/studio.sh [dossier] [port]
# Le dossier des programmes est ~/clair_projets si on n'en donne pas. Ctrl+C arrete le serveur.
# V0.62.1 : se suffit a lui-meme. Sur un appareil ou Clair n'a jamais ete compile (ou apres une mise
# a jour de ses sources), il compile d'abord Clair, en installant clang, cmake et make s'il le faut.
ICI="$(cd "$(dirname "$0")" && pwd)"
RACINE="$(cd "$ICI/../.." && pwd)"
CLAIR="$RACINE/build/clair"
DOSSIER="${1:-}"
if [ -n "$DOSSIER" ]; then
    mkdir -p "$DOSSIER" && DOSSIER="$(cd "$DOSSIER" && pwd)" || exit 1
fi

# V0.82.3 : l'appli Clair Studio lance le Studio elle-meme en demandant a Termux (RUN_COMMAND) ; Termux
# ne l'accepte que si ~/.termux/termux.properties contient allow-external-apps = true. On l'y met une fois.
if [ -n "${TERMUX_VERSION:-}" ] || [ -d /data/data/com.termux/files/home ]; then
    PROPRIETES="$HOME/.termux/termux.properties"
    if ! grep -qs '^[[:space:]]*allow-external-apps[[:space:]]*=[[:space:]]*true' "$PROPRIETES"; then
        mkdir -p "$HOME/.termux"
        [ -f "$PROPRIETES" ] && sed -i '/^[[:space:]#]*allow-external-apps/d' "$PROPRIETES"
        echo "allow-external-apps = true" >> "$PROPRIETES"
        command -v termux-reload-settings > /dev/null 2>&1 && termux-reload-settings > /dev/null 2>&1
    fi
    # Le Termux du Play Store ne recoit aucune commande d'une autre appli : le raccourci « Clair Studio » de
    # Termux (ecran d'accueil : Widgets, Termux) lance ce script, qui ouvre ensuite l'appli.
    RACCOURCI="$HOME/.shortcuts/Clair Studio"
    TEXTE="#!${PREFIX:-/data/data/com.termux/files/usr}/bin/sh
# Clair Studio : lance le Studio, qui ouvre l'appli (cree par studio.sh)
exec sh \"$ICI/studio.sh\""
    if [ "$(cat "$RACCOURCI" 2> /dev/null)" != "$TEXTE" ]; then
        mkdir -p "$HOME/.shortcuts/icons" && chmod 700 "$HOME/.shortcuts" &&
            printf '%s\n' "$TEXTE" > "$RACCOURCI" && chmod 700 "$RACCOURCI" &&
            cp -f "$ICI/raccourci.png" "$HOME/.shortcuts/icons/Clair Studio.png" 2> /dev/null
    fi
fi

# Clair lui-meme : absent, ou plus ancien qu'un de ses fichiers sources
a_jour() {
    [ -x "$CLAIR" ] || return 1
    command -v find > /dev/null 2>&1 || return 0
    [ -z "$(find "$RACINE/src" "$RACINE/tools/embed_file.cmake" "$RACINE/CMakeLists.txt" -newer "$CLAIR" 2> /dev/null | head -n 1)" ]
}
if ! a_jour; then
    MANQUE=""
    for outil in clang cmake make; do
        command -v "$outil" > /dev/null 2>&1 || MANQUE="$MANQUE $outil"
    done
    if [ -n "$MANQUE" ]; then
        if ! command -v pkg > /dev/null 2>&1; then
            echo "Clair Studio : il manque$MANQUE pour compiler Clair."
            exit 1
        fi
        echo "Clair Studio : installation de$MANQUE (une seule fois)..."
        yes 2> /dev/null | pkg install -y clang cmake make libgmp > "$HOME/clair_install.log" 2>&1 || {
            echo "Clair Studio : l'installation a echoue :"
            tail -n 4 "$HOME/clair_install.log"
            exit 1
        }
    fi
    if [ -x "$CLAIR" ]; then
        echo "Clair Studio : Clair a change, compilation..."
    else
        echo "Clair Studio : premiere compilation de Clair (quelques minutes)..."
    fi
    { cmake -S "$RACINE" -B "$RACINE/build" && cmake --build "$RACINE/build" -j2; } < /dev/null > "$HOME/clair_build.log" 2>&1 || {
        echo "Clair Studio : la compilation de Clair a echoue :"
        grep -m 4 -i error "$HOME/clair_build.log"
        exit 1
    }
fi

# le Studio : la premiere fois, puis quand studio.cl ou Clair change
cd "$ICI" || exit 1
if [ ! -x "$RACINE/build/studio" ] || [ studio.cl -nt "$RACINE/build/studio" ] || [ "$CLAIR" -nt "$RACINE/build/studio" ]; then
    echo "Clair Studio : compilation du Studio..."
    "$CLAIR" studio.cl -o "$RACINE/build/studio" || exit 1
fi
# V0.71.6 : l'appli Clair Studio (Android), sans les menus du navigateur. Dans Termux, elle est construite
# (les outils s'installent la premiere fois) et proposee a l'installation quand le telephone n'a pas la
# version de ces sources. CLAIR_STUDIO_APP=0 : le navigateur, comme avant. Lance par l'appli elle-meme
# (CLAIR_STUDIO_OUVRIR=0), le Studio ne verifie rien.
# Android : ouvrir l'application sans dependre
# de la detection de version par le systeme.
if [ "${CLAIR_STUDIO_OUVRIR:-1}" = 1 ] &&
   [ "${CLAIR_STUDIO_APP:-1}" = 1 ] &&
   command -v am >/dev/null 2>&1; then
    export CLAIR_STUDIO_APPLI=1
fi

exec "$RACINE/build/studio" "$DOSSIER" "${2:-8090}"
