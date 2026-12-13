/*
 * V0.66: the module gui (import gui): a window to draw in, in real time, like pygame:
 * shapes, text, images, the keyboard, the mouse (or a finger).
 *
 * Copied into the C of the programs that import gui (tools/embed_file.cmake), after the
 * runtime of strings and lists.  SDL3 is not linked: it is loaded (dlopen) when the first
 * window opens, so a program that imports gui, or nbody, without opening a window needs
 * nothing more.  The part of SDL3 used is declared below (SDL keeps it the same in every
 * 3.x version); tests/gui_abi.c checks it against the headers of SDL.
 *
 * One window at a time.  Each turn of the loop:  while w.running() { draw...  w.present() }
 * running() reads what happened since the last turn, present() shows the frame and waits
 * to keep 60 frames a second.
 *
 * In Termux the window goes to the app Termux:X11: without DISPLAY, the runtime uses :0,
 * starts the X server termux-x11 when it is not running, and brings the app to the front.
 *
 * V0.85: w.pixels(img, x, y, w, h) draws a whole matrix[u32] of colors 0xRRGGBB at once, each cell a
 * sharp square: with SDL3 one texture per grid size, refilled each frame; in the browser one command.
 *
 * For the tests: CLAIR_GUI_FRAMES=n closes the window after n frames, CLAIR_GUI_SHOT=file.png
 * keeps the last frame, CLAIR_GUI_EVENTS="frame:kind:x:y[:more];..." adds mouse and key events
 * (kind: down, up, move, wheel, keydown, keyup), CLAIR_SDL3=none acts as if SDL3 were missing
 * (CLAIR_SDL3=path: the SDL3 to load).
 */

/* ---- the part of SDL3 that is used ---- */

typedef struct { float x, y, w, h; } ClairSdlFRect;
typedef struct { int x, y, w, h; } ClairSdlRect;
typedef struct { float x, y; } ClairSdlFPoint;
typedef struct { float r, g, b, a; } ClairSdlFColor;
typedef struct { ClairSdlFPoint position; ClairSdlFColor color; ClairSdlFPoint tex_coord; } ClairSdlVertex;
typedef struct { uint32_t flags, format; int w, h, pitch; void *pixels; } ClairSdlSurface;   /* the beginning */
typedef union {
    uint32_t type;
    struct { uint32_t type, reserved; uint64_t timestamp; uint32_t window, which, scancode, key; uint16_t mod, raw; bool down, repeat; } key;
    struct { uint32_t type, reserved; uint64_t timestamp; uint32_t window; const char *text; } text;
    struct { uint32_t type, reserved; uint64_t timestamp; uint32_t window, which, state; float x, y, xrel, yrel; } motion;
    struct { uint32_t type, reserved; uint64_t timestamp; uint32_t window, which; uint8_t button; bool down; uint8_t clicks, padding; float x, y; } button;
    struct { uint32_t type, reserved; uint64_t timestamp; uint32_t window, which; float x, y; uint32_t direction; float mouse_x, mouse_y; } wheel;
    struct { uint32_t type, reserved; uint64_t timestamp; uint32_t window; int32_t data1, data2; } window;
    uint8_t padding[128];
} ClairSdlEvent;

enum {
    CLAIR_SDL_INIT_VIDEO = 0x20, CLAIR_SDL_WINDOW_BORDERLESS = 0x10, CLAIR_SDL_WINDOW_RESIZABLE = 0x20,
    CLAIR_SDL_BLENDMODE_BLEND = 1,
    CLAIR_SDL_EVENT_QUIT = 0x100, CLAIR_SDL_EVENT_WINDOW_RESIZED = 0x206, CLAIR_SDL_EVENT_WINDOW_CLOSE_REQUESTED = 0x210,
    CLAIR_SDL_EVENT_KEY_DOWN = 0x300, CLAIR_SDL_EVENT_KEY_UP = 0x301, CLAIR_SDL_EVENT_TEXT_INPUT = 0x303,
    CLAIR_SDL_EVENT_MOUSE_MOTION = 0x400, CLAIR_SDL_EVENT_MOUSE_BUTTON_DOWN = 0x401, CLAIR_SDL_EVENT_MOUSE_BUTTON_UP = 0x402,
    CLAIR_SDL_EVENT_MOUSE_WHEEL = 0x403, CLAIR_SDL_MOUSEWHEEL_FLIPPED = 1, CLAIR_SDL_SCANCODES = 512,
    CLAIR_SDL_PIXELFORMAT_XRGB8888 = 0x16161804, CLAIR_SDL_TEXTUREACCESS_STREAMING = 1, CLAIR_SDL_SCALEMODE_NEAREST = 0   /* V0.85 */
};

static struct {
    void *lib;
    bool (*Init)(uint32_t);
    void (*Quit)(void);
    const char *(*GetError)(void);
    uint32_t (*GetPrimaryDisplay)(void);
    bool (*GetDisplayBounds)(uint32_t, ClairSdlRect *);
    bool (*CreateWindowAndRenderer)(const char *, int, int, uint64_t, void **, void **);
    void (*DestroyRenderer)(void *);
    void (*DestroyWindow)(void *);
    bool (*SetRenderDrawBlendMode)(void *, uint32_t);
    bool (*StartTextInput)(void *);
    bool (*SetRenderDrawColor)(void *, uint8_t, uint8_t, uint8_t, uint8_t);
    bool (*RenderClear)(void *);
    bool (*PollEvent)(ClairSdlEvent *);
    const char *(*GetKeyName)(uint32_t);
    int (*GetScancodeFromName)(const char *);
    uint32_t (*GetKeyFromName)(const char *);
    int (*GetScancodeFromKey)(uint32_t, uint16_t *);
    bool (*GetCurrentRenderOutputSize)(void *, int *, int *);
    bool (*RenderFillRect)(void *, const ClairSdlFRect *);
    bool (*RenderFillRects)(void *, const ClairSdlFRect *, int);
    bool (*RenderRect)(void *, const ClairSdlFRect *);
    bool (*RenderLine)(void *, float, float, float, float);
    bool (*RenderLines)(void *, const ClairSdlFPoint *, int);
    bool (*RenderPoint)(void *, float, float);
    bool (*RenderGeometry)(void *, void *, const ClairSdlVertex *, int, const int *, int);
    ClairSdlSurface *(*LoadSurface)(const char *);            /* SDL 3.4 (PNG and BMP) */
    ClairSdlSurface *(*LoadBMP)(const char *);
    void *(*CreateTextureFromSurface)(void *, ClairSdlSurface *);
    void (*DestroySurface)(ClairSdlSurface *);
    void (*DestroyTexture)(void *);
    bool (*RenderTexture)(void *, void *, const ClairSdlFRect *, const ClairSdlFRect *);
    bool (*RenderTextureRotated)(void *, void *, const ClairSdlFRect *, const ClairSdlFRect *, double, const ClairSdlFPoint *, int);
    bool (*RenderPresent)(void *);
    uint64_t (*GetTicksNS)(void);
    void (*DelayNS)(uint64_t);
    bool (*SetWindowTitle)(void *, const char *);
    bool (*HideWindow)(void *);
    ClairSdlSurface *(*RenderReadPixels)(void *, const ClairSdlRect *);
    bool (*SaveBMP)(ClairSdlSurface *, const char *);
    bool (*SavePNG)(ClairSdlSurface *, const char *);          /* SDL 3.4 */
    bool (*ReadSurfacePixel)(ClairSdlSurface *, int, int, uint8_t *, uint8_t *, uint8_t *, uint8_t *);
    void *(*CreateTexture)(void *, uint32_t, int, int, int);          /* V0.85: w.pixels() */
    bool (*UpdateTexture)(void *, const ClairSdlRect *, const void *, int);
    bool (*SetTextureScaleMode)(void *, int);
} clair_sdl;

static bool clair_web_install(void);              /* V0.82: the window in the browser, below */

/*
 * V0.82: where the window goes.  1: the browser (CLAIR_GUI=navigateur, or Termux without X11: no app
 * to install), 0: SDL3 (CLAIR_GUI=sdl or x11), -1: SDL3 when it is there and can open a window, else
 * the browser.
 */
static int clair_gui_where(void) {
    const char *m = getenv("CLAIR_GUI");
    if (m && m[0]) return strcasecmp(m, "sdl") == 0 || strcasecmp(m, "sdl3") == 0 || strcasecmp(m, "x11") == 0 ? 0 : 1;
    const char *prefix = getenv("PREFIX");
    if (prefix && strstr(prefix, "com.termux") && !getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) return 1;
    return -1;
}

/* loads SDL3 (once); false when it is not there */
static bool clair_sdl_load(void) {
    if (clair_sdl.lib) return true;
    int where = clair_gui_where();
    if (where == 1) return clair_web_install();
    const char *forced = getenv("CLAIR_SDL3");
    if (forced && strcmp(forced, "none") == 0) return where < 0 ? clair_web_install() : false;   /* the tests: as if SDL3 were not there */
    const char *prefix = getenv("PREFIX");
    const char *names[6] = { getenv("CLAIR_SDL3"), NULL, NULL, "libSDL3.so.0", "libSDL3.so", "libSDL3.0.dylib" };
    static char p1[600], p2[600];
    if (prefix) {
        snprintf(p1, sizeof(p1), "%s/lib/libSDL3.so.0", prefix);
        snprintf(p2, sizeof(p2), "%s/lib/libSDL3.so", prefix);
        names[1] = p1;
        names[2] = p2;
    }
    void *lib = NULL;
    for (int i = 0; i < 6 && !lib; i++) if (names[i] && names[i][0]) lib = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
    if (!lib) return where < 0 ? clair_web_install() : false;
#define CLAIR_SDL_SYM(field, name, needed) \
    do { *(void **)&clair_sdl.field = dlsym(lib, name); if (!clair_sdl.field && (needed)) { dlclose(lib); return false; } } while (0)
    CLAIR_SDL_SYM(Init, "SDL_Init", 1);
    CLAIR_SDL_SYM(Quit, "SDL_Quit", 1);
    CLAIR_SDL_SYM(GetError, "SDL_GetError", 1);
    CLAIR_SDL_SYM(GetPrimaryDisplay, "SDL_GetPrimaryDisplay", 1);
    CLAIR_SDL_SYM(GetDisplayBounds, "SDL_GetDisplayBounds", 1);
    CLAIR_SDL_SYM(CreateWindowAndRenderer, "SDL_CreateWindowAndRenderer", 1);
    CLAIR_SDL_SYM(DestroyRenderer, "SDL_DestroyRenderer", 1);
    CLAIR_SDL_SYM(DestroyWindow, "SDL_DestroyWindow", 1);
    CLAIR_SDL_SYM(SetRenderDrawBlendMode, "SDL_SetRenderDrawBlendMode", 1);
    CLAIR_SDL_SYM(StartTextInput, "SDL_StartTextInput", 1);
    CLAIR_SDL_SYM(SetRenderDrawColor, "SDL_SetRenderDrawColor", 1);
    CLAIR_SDL_SYM(RenderClear, "SDL_RenderClear", 1);
    CLAIR_SDL_SYM(PollEvent, "SDL_PollEvent", 1);
    CLAIR_SDL_SYM(GetKeyName, "SDL_GetKeyName", 1);
    CLAIR_SDL_SYM(GetScancodeFromName, "SDL_GetScancodeFromName", 1);
    CLAIR_SDL_SYM(GetKeyFromName, "SDL_GetKeyFromName", 1);
    CLAIR_SDL_SYM(GetScancodeFromKey, "SDL_GetScancodeFromKey", 1);
    CLAIR_SDL_SYM(GetCurrentRenderOutputSize, "SDL_GetCurrentRenderOutputSize", 1);
    CLAIR_SDL_SYM(RenderFillRect, "SDL_RenderFillRect", 1);
    CLAIR_SDL_SYM(RenderFillRects, "SDL_RenderFillRects", 1);
    CLAIR_SDL_SYM(RenderRect, "SDL_RenderRect", 1);
    CLAIR_SDL_SYM(RenderLine, "SDL_RenderLine", 1);
    CLAIR_SDL_SYM(RenderLines, "SDL_RenderLines", 1);
    CLAIR_SDL_SYM(RenderPoint, "SDL_RenderPoint", 1);
    CLAIR_SDL_SYM(RenderGeometry, "SDL_RenderGeometry", 1);
    CLAIR_SDL_SYM(LoadSurface, "SDL_LoadSurface", 0);
    CLAIR_SDL_SYM(LoadBMP, "SDL_LoadBMP", 1);
    CLAIR_SDL_SYM(CreateTextureFromSurface, "SDL_CreateTextureFromSurface", 1);
    CLAIR_SDL_SYM(DestroySurface, "SDL_DestroySurface", 1);
    CLAIR_SDL_SYM(DestroyTexture, "SDL_DestroyTexture", 1);
    CLAIR_SDL_SYM(RenderTexture, "SDL_RenderTexture", 1);
    CLAIR_SDL_SYM(RenderTextureRotated, "SDL_RenderTextureRotated", 1);
    CLAIR_SDL_SYM(RenderPresent, "SDL_RenderPresent", 1);
    CLAIR_SDL_SYM(GetTicksNS, "SDL_GetTicksNS", 1);
    CLAIR_SDL_SYM(DelayNS, "SDL_DelayNS", 1);
    CLAIR_SDL_SYM(SetWindowTitle, "SDL_SetWindowTitle", 1);
    CLAIR_SDL_SYM(HideWindow, "SDL_HideWindow", 1);
    CLAIR_SDL_SYM(RenderReadPixels, "SDL_RenderReadPixels", 1);
    CLAIR_SDL_SYM(SaveBMP, "SDL_SaveBMP", 1);
    CLAIR_SDL_SYM(SavePNG, "SDL_SavePNG", 0);
    CLAIR_SDL_SYM(ReadSurfacePixel, "SDL_ReadSurfacePixel", 1);
    CLAIR_SDL_SYM(CreateTexture, "SDL_CreateTexture", 1);
    CLAIR_SDL_SYM(UpdateTexture, "SDL_UpdateTexture", 1);
    CLAIR_SDL_SYM(SetTextureScaleMode, "SDL_SetTextureScaleMode", 1);
#undef CLAIR_SDL_SYM
    clair_sdl.lib = lib;
    return true;
}

/* ---- the letters: 8 x 8 pixels, U+0020 to U+007E and U+00A0 to U+00FF (accents), public domain
   (Daniel Hepper, font8x8, after the IBM VGA fonts); bit 0 is the pixel on the left ---- */
static const char clair_gui_font_hex[] =
    "0000000000000000183c3c1818001800363600000000000036367f367f3636000c3e031e301f0c00006333180c6663001c361c6e3b336e000606030000000000"
    "180c0606060c1800060c1818180c060000663cff3c660000000c0c3f0c0c000000000000000c0c060000003f0000000000000000000c0c006030180c06030100"
    "3e63737b6f673e000c0e0c0c0c0c3f001e33301c06333f001e33301c30331e00383c36337f3078003f031f3030331e001c06031f33331e003f3330180c0c0c00"
    "1e33331e33331e001e33333e30180e00000c0c00000c0c00000c0c00000c0c06180c0603060c180000003f00003f0000060c1830180c06001e3330180c000c00"
    "3e637b7b7b031e000c1e33333f3333003f66663e66663f003c66030303663c001f36666666361f007f46161e16467f007f46161e16060f003c66030373667c00"
    "3333333f333333001e0c0c0c0c0c1e007830303033331e006766361e366667000f06060646667f0063777f7f6b63630063676f7b736363001c36636363361c00"
    "3f66663e06060f001e3333333b1e38003f66663e366667001e33070e38331e003f2d0c0c0c0c1e003333333333333f0033333333331e0c006363636b7f776300"
    "6363361c1c3663003333331e0c0c1e007f6331184c667f001e06060606061e0003060c18306040001e18181818181e00081c36630000000000000000000000ff"
    "0c0c18000000000000001e303e336e000706063e66663b0000001e3303331e003830303e33336e0000001e333f031e001c36060f06060f0000006e33333e301f"
    "0706366e666667000c000e0c0c0c1e00300030303033331e070666361e3667000e0c0c0c0c0c1e000000337f7f6b630000001f333333330000001e3333331e00"
    "00003b66663e060f00006e33333e307800003b6e66060f0000003e031e301f00080c3e0c0c2c18000000333333336e0000003333331e0c000000636b7f7f3600"
    "000063361c36630000003333333e301f00003f190c263f00380c0c070c0c38001818180018181800070c0c380c0c07006e3b0000000000000000000000000000"
    "0000000000000000181800181818180018187e03037e18181c36260f06673f000000633e363e630033331e3f0c3f0c0c18181800181818007cc61c36361c331e"
    "33000000000000003c4299858599423c3c36367c0000000000cc663366cc00000000003f3030000000000000000000003c429da59da5423c7e00000000000000"
    "1c36361c0000000018187e1818007e001c30180c3c0000001c3018301c000000180c00000000000000006666663e0603fedbdbded8d8d8000000001818000000"
    "000000000018301e080c081c000000001c36361c00000000003366cc66330000c36333bdecf6f303c363337bcc6633f003c463b4dbace6800c000c0603331e00"
    "07001c36637f630070001c36637f63001c36003e637f63006e3b003e637f6300631c36637f6363000c0c001e333f33007c36337f333373001e3303331e18301e"
    "07003f061e063f0038003f061e063f000c123f061e063f0036003f061e063f0007001e0c0c0c1e0038001e0c0c0c1e000c12001e0c0c1e0033001e0c0c0c1e00"
    "3f666f6f66663f003f0033373f3b33000e00183c663c18007000183c663c18003c66183c663c18006e3b003e63633e00c3183c66663c180000361c081c360000"
    "5c36737b6f361d000e00666666663c007000666666663c003c66006666663c003300333333331e00700066663c1818000f063e66663e060f001e331f331f0303"
    "07001e303e337e0038001e303e337e007ec33c607c66fc006e3b1e303e337e0033001e303e337e000c0c1e303e337e000000fe30fe33fe0000001e03031e301c"
    "07001e333f031e0038001e333f031e007ec33c667e063c0033001e333f031e0007000e0c0c0c1e001c000e0c0c0c1e003e631c1818183c0033000e0c0c0c1e00"
    "1b0e1b303e331e00001f001f333333000007001e33331e000038001e33331e001e33001e33331e006e3b001e33331e000033001e33331e001818007e00181800"
    "00603c767e6e3c060007003333337e000038003333337e001e33003333337e000033003333337e0000380033333e301f0000063e663e060000330033333e301f";

static unsigned char clair_gui_font[192][8];

static void clair_gui_font_read(void) {               /* once: 16 hexadecimal digits per letter */
    static int done = 0;
    if (done) return;
    for (int i = 0; i < 192 * 8; i++) {
        char a = clair_gui_font_hex[2 * i], b = clair_gui_font_hex[2 * i + 1];
        clair_gui_font[i / 8][i % 8] = (unsigned char)(((a <= '9' ? a - '0' : a - 'a' + 10) << 4) | (b <= '9' ? b - '0' : b - 'a' + 10));
    }
    done = 1;
}

/* ---- the window ---- */

#define CLAIR_GUI_EVENTS 256
#define CLAIR_GUI_IMAGES 1024
#define CLAIR_GUI_GRIDS 8                            /* V0.85: textures of w.pixels(), one per grid size */

typedef struct {
    char kind[16];
    char key[32];
    char text[32];
    float x, y;
    int button;
} ClairGuiEvent;

static struct {
    void *window, *renderer;
    int open, quit, inited, closing;
    ClairGuiEvent events[CLAIR_GUI_EVENTS];
    int nevents;
    bool keys_before[CLAIR_SDL_SCANCODES], keys_now[CLAIR_SDL_SCANCODES];
    uint32_t mouse_before, mouse_now;            /* bit b-1: button b held */
    uint32_t mouse_later;                        /* V0.82.1: let go in the frame it was pressed: at the next frame */
    float mx, my, wheel;
    uint64_t frame_ns, last_ns, start_ns, fps_ns;
    double dt, fps;
    int fps_frames;
    long frames, stop_after;                     /* CLAIR_GUI_FRAMES */
    void *images[CLAIR_GUI_IMAGES];
    int image_w[CLAIR_GUI_IMAGES], image_h[CLAIR_GUI_IMAGES];
    int nimages;
    uint8_t cr, cg, cb, ca;                      /* the color of the next drawings */
    uint64_t active_button;                      /* the button held down (its hash), 0: none */
    ClairSdlFRect *rects;                        /* the pixels of a text */
    size_t nrects, caprects;
    void *grids[CLAIR_GUI_GRIDS];                /* V0.85: w.pixels() with SDL3 */
    int grid_w[CLAIR_GUI_GRIDS], grid_h[CLAIR_GUI_GRIDS];
    int ngrids;
} clair_gui;

_Noreturn static void clair_gui_fail(const char *what, const char *detail) {
    fprintf(stderr, "Clair runtime error: %s%s\n", what, detail ? detail : "");
    exit(EXIT_FAILURE);
}

/*
 * ---- V0.82: the window in the browser (Chrome on the phone): no SDL3, no X11 ----
 *
 * The functions of clair_sdl above are replaced by the ones below: the rest of the module (and the
 * window of nbody) is the same.  The program serves a page on 127.0.0.1 (src/clair_gui_page.html) and
 * opens it (termux-open-url in Termux, CLAIR_GUI_OPEN="command" elsewhere: $1 is the address).
 * What is drawn is kept as small commands; present() hands them to the page, which draws them on a
 * canvas and sends back what the finger, the mouse and the keyboard did:
 *
 *     page                                         program
 *     POST frame (events since the last time)  ->  kept until present()
 *                                              <-  the commands of the frame (binary, see below)
 *     GET img/N                                ->  the file of an image
 *     POST pixels (after a READ command)       ->  w.pixel(), w.screenshot()
 *     sendBeacon quit (the page goes away)     ->  quit, if no page comes back within 2 s
 *
 * The commands (little endian): 1 clear, 2 color r g b a, 3 rectangles n (x y w h)*, 4 a frame x y w h,
 * 5 lines n (x y)*, 6 point x y, 7 triangles r g b a n (x y)*3n, 8 image id x y w h angle, 9 title,
 * 10 image id w h (load img/id), 11 size w h fill, 12 the window closed, 13 read x y w h, 14 end of the
 * program, 15 present, 16 another page shows the window, 17 field r g b a nx ny x y w h (nx*ny bytes),
 * 18 pixels nx ny x y w h (nx*ny*4 bytes: red, green, blue, 255).
 */

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>

#define CLAIR_WEB_CONNS 16

typedef struct {
    int fd;
    char *buf;
    size_t len, cap;
    int held;                          /* a POST frame waiting for the next commands */
} ClairWebConn;

typedef struct { unsigned char *data; size_t len; const char *mime; int w, h, alive, sent; } ClairWebImage;

static struct {
    int on, fd, port, connected;
    char token[40], url[160], err[300];
    ClairWebConn c[CLAIR_WEB_CONNS];
    unsigned char *cmd;
    size_t cmd_len, cmd_cap;
    char *ev;                          /* the events received: one per line, read by PollEvent */
    size_t ev_len, ev_cap, ev_pos;
    char page[40];                     /* the page that shows the window */
    int page_new;                      /* it has not received the window yet */
    double vw, vh;                     /* its size (CSS pixels) */
    int w, h, fill, window;
    char title[256];
    uint8_t r, g, b, a;
    ClairWebImage *img;
    int nimg, capimg;
    unsigned char *pixels;
    size_t pixels_len;
    int pixels_ready;
    uint64_t quit_at;                  /* the page went away at this time */
    int quit;
    char text[96];                     /* the text of the last text event */
    pid_t opener;                      /* V0.82.1: the command that opens the page, while it runs */
    uint64_t gen, read_gen;            /* commands added; when the last pixel was read */
    int read_x, read_y;
    unsigned char read_px[4];
} clair_web;

static uint64_t clair_web_ticks(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

static void clair_web_grow(unsigned char **p, size_t *cap, size_t need) {
    if (need <= *cap) return;
    size_t c = *cap ? *cap : 4096;
    while (c < need) c *= 2;
    unsigned char *q = realloc(*p, c);
    if (!q) clair_gui_fail("out of memory", NULL);
    *p = q;
    *cap = c;
}

static void clair_web_put(const void *data, size_t n) {
    clair_web.gen++;
    clair_web_grow(&clair_web.cmd, &clair_web.cmd_cap, clair_web.cmd_len + n);
    memcpy(clair_web.cmd + clair_web.cmd_len, data, n);
    clair_web.cmd_len += n;
}

static void clair_web_u8(unsigned v) { unsigned char b = (unsigned char)v; clair_web_put(&b, 1); }
static void clair_web_u32(uint32_t v) {
    unsigned char b[4] = { (unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16), (unsigned char)(v >> 24) };
    clair_web_put(b, 4);
}
static void clair_web_f32(float v) { uint32_t u; memcpy(&u, &v, 4); clair_web_u32(u); }

/* ---- the server ---- */

static void clair_web_close_conn(ClairWebConn *c) {
    if (c->fd >= 0) close(c->fd);
    c->fd = -1;
    c->len = 0;
    c->held = 0;
}

/* writes all of it (the socket does not block: waits when it is full) */
static int clair_web_send(ClairWebConn *c, const void *data, size_t n) {
    const char *p = data;
    while (n > 0 && c->fd >= 0) {
        ssize_t k = send(c->fd, p, n, MSG_NOSIGNAL);
        if (k > 0) { p += k; n -= (size_t)k; continue; }
        if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            struct pollfd w = { c->fd, POLLOUT, 0 };
            if (poll(&w, 1, 5000) <= 0) { clair_web_close_conn(c); return 0; }
            continue;
        }
        clair_web_close_conn(c);
        return 0;
    }
    return c->fd >= 0;
}

static void clair_web_reply(ClairWebConn *c, int status, const char *type, const void *body, size_t n) {
    char head[400];
    const char *word = status == 200 ? "OK" : status == 204 ? "No Content" : "Not Found";
    int k = snprintf(head, sizeof(head), "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Cache-Control: no-store\r\nConnection: keep-alive\r\n\r\n", status, word, type, n);
    if (clair_web_send(c, head, (size_t)k) && n) clair_web_send(c, body, n);
}

/* the events of the page: "d x y button", "u ...", "m x y", "w dy", "k code", "K code", "t text", "r w h", "q" */
static void clair_web_add_events(const char *body, size_t n) {
    if (!n) return;
    clair_web_grow((unsigned char **)&clair_web.ev, &clair_web.ev_cap, clair_web.ev_len + n + 2);
    memcpy(clair_web.ev + clair_web.ev_len, body, n);
    clair_web.ev_len += n;
    clair_web.ev[clair_web.ev_len++] = '\n';
    clair_web.ev[clair_web.ev_len] = '\0';
}

/* the page (src/clair_gui_page.html, written before this runtime by the compiler) */
static void clair_web_page_page(ClairWebConn *c) {
    clair_web_reply(c, 200, "text/html; charset=utf-8", clair_web_page, strlen(clair_web_page));
}

/* one request (with its body): what it asks */
static void clair_web_request(ClairWebConn *c, const char *method, const char *path, char *body, size_t n) {
    size_t t = strlen(clair_web.token);
    if (path[0] != '/' || strncmp(path + 1, clair_web.token, t) != 0 || path[1 + t] != '/') {
        clair_web_reply(c, 404, "text/plain", "", 0);
        return;
    }
    const char *what = path + 2 + t;
    if (strcmp(method, "GET") == 0 && (what[0] == '\0' || what[0] == '?')) {
        clair_web_page_page(c);
    } else if (strcmp(method, "GET") == 0 && strncmp(what, "img/", 4) == 0) {
        int id = atoi(what + 4);
        if (id >= 1 && id <= clair_web.nimg && clair_web.img[id - 1].alive)
            clair_web_reply(c, 200, clair_web.img[id - 1].mime, clair_web.img[id - 1].data, clair_web.img[id - 1].len);
        else clair_web_reply(c, 404, "text/plain", "", 0);
    } else if (strcmp(method, "POST") == 0 && strcmp(what, "frame") == 0) {
        if (n >= 2 && body[0] == 'h' && body[1] == ' ') {          /* a page arrives: h id width height */
            char id[40] = "";
            double vw = 0, vh = 0;
            sscanf(body + 2, "%39s %lf %lf", id, &vw, &vh);
            for (int i = 0; i < CLAIR_WEB_CONNS; i++) {               /* the other page stops */
                ClairWebConn *o = &clair_web.c[i];
                if (o != c && o->fd >= 0 && o->held) {
                    unsigned char stop = 16;
                    o->held = 0;
                    clair_web_reply(o, 200, "application/octet-stream", &stop, 1);
                }
            }
            snprintf(clair_web.page, sizeof(clair_web.page), "%s", id);
            clair_web.page_new = 1;
            clair_web.quit_at = 0;
            if (vw > 0 && vh > 0) {
                if (clair_web.fill && clair_web.connected && (vw != clair_web.vw || vh != clair_web.vh)) {
                    char r[80];
                    int k = snprintf(r, sizeof(r), "r %.0f %.0f", vw, vh);
                    clair_web_add_events(r, (size_t)k);
                }
                clair_web.vw = vw;
                clair_web.vh = vh;
            }
            clair_web.connected = 1;
            char *nl = memchr(body, '\n', n);
            if (nl) clair_web_add_events(nl + 1, n - (size_t)(nl + 1 - body));
        } else {
            clair_web_add_events(body, n);
        }
        c->held = 1;
    } else if (strcmp(method, "POST") == 0 && strcmp(what, "pixels") == 0) {
        free(clair_web.pixels);
        clair_web.pixels = malloc(n ? n : 1);
        if (clair_web.pixels) memcpy(clair_web.pixels, body, n);
        clair_web.pixels_len = clair_web.pixels ? n : 0;
        clair_web.pixels_ready = 1;
        clair_web_reply(c, 204, "text/plain", "", 0);
    } else if (strcmp(method, "POST") == 0 && strcmp(what, "quit") == 0) {
        if (n > 0 && strncmp(body, clair_web.page, n) == 0 && strlen(clair_web.page) == n) clair_web.quit_at = clair_web_ticks();
        clair_web_reply(c, 204, "text/plain", "", 0);
    } else {
        clair_web_reply(c, 404, "text/plain", "", 0);
    }
}

/* the requests that are there in full */
static void clair_web_read_requests(ClairWebConn *c) {
    for (;;) {
        if (c->fd < 0 || c->held) return;                /* a held request is answered first */
        char *end = NULL;
        for (size_t i = 0; i + 3 < c->len; i++) {
            if (c->buf[i] == '\r' && c->buf[i + 1] == '\n' && c->buf[i + 2] == '\r' && c->buf[i + 3] == '\n') { end = c->buf + i; break; }
        }
        if (!end) return;
        size_t head = (size_t)(end - c->buf) + 4, body = 0;
        char method[8] = "", path[300] = "";
        sscanf(c->buf, "%7s %299s", method, path);
        for (char *p = c->buf; p < end; p++) {
            if ((p == c->buf || p[-1] == '\n') && strncasecmp(p, "content-length:", 15) == 0) body = (size_t)strtoul(p + 15, NULL, 10);
        }
        if (body > 256u * 1024 * 1024) { clair_web_close_conn(c); return; }
        if (c->len < head + body) return;
        char *b = malloc(body + 1);
        if (!b) clair_gui_fail("out of memory", NULL);
        memcpy(b, c->buf + head, body);
        b[body] = '\0';
        memmove(c->buf, c->buf + head + body, c->len - head - body);
        c->len -= head + body;
        clair_web_request(c, method, path, b, body);
        free(b);
    }
}

/* waits at most ms for what comes (connections, requests), and answers it */
static void clair_web_poll(int ms) {
    struct pollfd p[CLAIR_WEB_CONNS + 1];
    int who[CLAIR_WEB_CONNS + 1], n = 0;
    p[n].fd = clair_web.fd; p[n].events = POLLIN; p[n].revents = 0; who[n++] = -1;
    for (int i = 0; i < CLAIR_WEB_CONNS; i++) {
        if (clair_web.c[i].fd < 0) continue;
        p[n].fd = clair_web.c[i].fd; p[n].events = POLLIN; p[n].revents = 0; who[n++] = i;
    }
    if (poll(p, (nfds_t)n, ms) <= 0) return;
    for (int k = 0; k < n; k++) {
        if (!p[k].revents) continue;
        if (who[k] < 0) {
            int s = accept(clair_web.fd, NULL, NULL);
            if (s < 0) continue;
            fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
            int slot = -1;
            for (int i = 0; i < CLAIR_WEB_CONNS && slot < 0; i++) if (clair_web.c[i].fd < 0) slot = i;
            if (slot < 0) { close(s); continue; }
            clair_web.c[slot].fd = s;
            clair_web.c[slot].len = 0;
            clair_web.c[slot].held = 0;
            continue;
        }
        ClairWebConn *c = &clair_web.c[who[k]];
        for (;;) {
            if (c->cap - c->len < 65536) {
                size_t cap = c->cap ? c->cap * 2 : 131072;
                char *q = realloc(c->buf, cap);
                if (!q) clair_gui_fail("out of memory", NULL);
                c->buf = q;
                c->cap = cap;
            }
            ssize_t r = recv(c->fd, c->buf + c->len, c->cap - c->len, 0);
            if (r > 0) { c->len += (size_t)r; continue; }
            if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) clair_web_close_conn(c);
            break;
        }
        clair_web_read_requests(c);
    }
}

static ClairWebConn *clair_web_held(void) {
    for (int i = 0; i < CLAIR_WEB_CONNS; i++) if (clair_web.c[i].fd >= 0 && clair_web.c[i].held) return &clair_web.c[i];
    return NULL;
}

/* the page went away 2 s ago and no other came: the window is closed */
static int clair_web_gone(void) {
    if (clair_web.quit_at && clair_web_ticks() - clair_web.quit_at > 2000000000ull) {
        clair_web.quit_at = 0;
        clair_web.quit = 1;
        return 1;
    }
    return clair_web.quit;
}

/* what a new page needs first: the window, its title, the color, the images */
static void clair_web_preamble(unsigned char **out, size_t *len, size_t *cap) {
    size_t keep = clair_web.cmd_len;
    unsigned char *saved = clair_web.cmd;
    size_t saved_cap = clair_web.cmd_cap;
    clair_web.cmd = NULL;
    clair_web.cmd_len = clair_web.cmd_cap = 0;
    if (clair_web.window) {
        clair_web_u8(11); clair_web_u32((uint32_t)clair_web.w); clair_web_u32((uint32_t)clair_web.h); clair_web_u8((unsigned)clair_web.fill);
        size_t n = strlen(clair_web.title);
        clair_web_u8(9); clair_web_u32((uint32_t)n); clair_web_put(clair_web.title, n);
    }
    clair_web_u8(2); clair_web_u8(clair_web.r); clair_web_u8(clair_web.g); clair_web_u8(clair_web.b); clair_web_u8(clair_web.a);
    for (int i = 0; i < clair_web.nimg; i++) {
        if (!clair_web.img[i].alive) continue;
        clair_web_u8(10); clair_web_u32((uint32_t)(i + 1)); clair_web_u32((uint32_t)clair_web.img[i].w); clair_web_u32((uint32_t)clair_web.img[i].h);
    }
    *out = clair_web.cmd;
    *len = clair_web.cmd_len;
    *cap = clair_web.cmd_cap;
    clair_web.cmd = saved;
    clair_web.cmd_len = keep;
    clair_web.cmd_cap = saved_cap;
}

/*
 * hands the commands to the page, ending with last (15 present, 13 read, 12 closed, 14 end); waits
 * for its request (at most wait_ms, -1: as long as needed).  0 when no page took them.
 */
static int clair_web_flush(unsigned last, int wait_ms) {
    clair_web_u8(last);
    uint64_t start = clair_web_ticks();
    int told = 0;
    for (;;) {
        ClairWebConn *c = clair_web_held();
        if (c) {
            unsigned char *pre = NULL;
            size_t pre_len = 0, pre_cap = 0;
            if (clair_web.page_new) clair_web_preamble(&pre, &pre_len, &pre_cap);
            clair_web.page_new = 0;
            c->held = 0;
            if (pre_len) {
                clair_web_grow(&pre, &pre_cap, pre_len + clair_web.cmd_len);
                memcpy(pre + pre_len, clair_web.cmd, clair_web.cmd_len);
                clair_web_reply(c, 200, "application/octet-stream", pre, pre_len + clair_web.cmd_len);
            } else {
                clair_web_reply(c, 200, "application/octet-stream", clair_web.cmd, clair_web.cmd_len);
            }
            free(pre);
            clair_web.cmd_len = 0;
            clair_web_read_requests(c);          /* what came behind it */
            return 1;
        }
        if (clair_web_gone()) { clair_web.cmd_len = 0; return 0; }
        uint64_t spent = (clair_web_ticks() - start) / 1000000ull;
        if (wait_ms >= 0 && spent >= (uint64_t)wait_ms) { clair_web.cmd_len--; return 0; }
        if (clair_web.opener > 0) {                      /* V0.82.1: the command that opens the page is done */
            int st = 0;
            if (waitpid(clair_web.opener, &st, WNOHANG) == clair_web.opener) {
                clair_web.opener = 0;
                if (!clair_web.connected && (!WIFEXITED(st) || WEXITSTATUS(st) != 0))
                    fprintf(stderr, "gui: the browser could not be opened (code %d)\n", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
            }
        }
        if (!told && !clair_web.connected && spent > 8000) {
            fprintf(stderr, "gui: no page yet: open %s in Chrome\n"
                            "     (in Termux: long press, More, Select URL)\n", clair_web.url);
            told = 1;
        }
        if (getenv("CLAIR_GUI_FRAMES") && spent > 60000) clair_gui_fail("gui: no browser came in 60 s (CLAIR_GUI_FRAMES)", NULL);
        clair_web_poll(wait_ms < 0 ? 200 : (int)(wait_ms - spent < 200 ? wait_ms - spent : 200));
    }
}

/* ---- the functions of SDL3, for the browser ---- */

/*
 * V0.82.2: a program started in Termux, while Clair Studio runs, shows its window in the Studio: it reads
 * the key and the port of the Studio ($HOME/clair/tools/studio/data/jeton and port, or CLAIR_STUDIO_DONNEES)
 * and sends the address of its page (POST /api/fenetre?t=key).  studio_url gets the address of the Studio.
 * 1 when the Studio took it.
 */
static int clair_web_read_small(const char *dir, const char *name, char *out, size_t n) {
    char path[700];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t k = fread(out, 1, n - 1, f);
    fclose(f);
    out[k] = '\0';
    while (k > 0 && (out[k - 1] == '\n' || out[k - 1] == '\r' || out[k - 1] == ' ')) out[--k] = '\0';
    return k > 0;
}

static int clair_web_to_studio(char *studio_url, size_t n) {
    char dir[600], key[80], port_text[16];
    const char *d = getenv("CLAIR_STUDIO_DONNEES"), *home = getenv("HOME");
    if (d && d[0]) snprintf(dir, sizeof(dir), "%s", d);
    else if (home) snprintf(dir, sizeof(dir), "%s/clair/tools/studio/data", home);
    else return 0;
    if (!clair_web_read_small(dir, "jeton", key, sizeof(key))) return 0;
    for (const char *p = key; *p; p++) if (!isalnum((unsigned char)*p)) return 0;
    int port = clair_web_read_small(dir, "port", port_text, sizeof(port_text)) ? atoi(port_text) : 8090;
    if (port <= 0 || port > 65535) return 0;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return 0;
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons((uint16_t)port);
    struct timeval tv = { 1, 0 };
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    char req[900], rep[64] = "";
    /* Host with its port: the server of the Studio (module web) refuses any other */
    int k = snprintf(req, sizeof(req), "POST /api/fenetre?t=%s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nContent-Length: %zu\r\n"
                     "Connection: close\r\n\r\n%s", key, port, strlen(clair_web.url), clair_web.url);
    int ok = connect(s, (struct sockaddr *)&a, sizeof(a)) == 0 && send(s, req, (size_t)k, MSG_NOSIGNAL) == k &&
             recv(s, rep, sizeof(rep) - 1, 0) > 12 && strncmp(rep + 9, "200", 3) == 0;
    close(s);
    if (ok) snprintf(studio_url, n, "http://127.0.0.1:%d/?t=%s", port, key);
    return ok;
}

static bool clair_web_Init(uint32_t flags) {
    (void)flags;
    if (clair_web.fd > 0) return true;
    signal(SIGPIPE, SIG_IGN);
    for (int i = 0; i < CLAIR_WEB_CONNS; i++) clair_web.c[i].fd = -1;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) { snprintf(clair_web.err, sizeof(clair_web.err), "socket: %s", strerror(errno)); return false; }
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const char *port = getenv("CLAIR_GUI_PORT");
    a.sin_port = htons((uint16_t)(port ? atoi(port) : 0));
    socklen_t al = sizeof(a);
    if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(s, 16) != 0 || getsockname(s, (struct sockaddr *)&a, &al) != 0) {
        snprintf(clair_web.err, sizeof(clair_web.err), "the port %s: %s", port ? port : "0", strerror(errno));
        close(s);
        return false;
    }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
    clair_web.fd = s;
    clair_web.port = ntohs(a.sin_port);
    unsigned char rnd[12];
    int u = open("/dev/urandom", O_RDONLY);
    if (u < 0 || read(u, rnd, sizeof(rnd)) != (ssize_t)sizeof(rnd)) {
        uint64_t t = clair_web_ticks() ^ ((uint64_t)getpid() << 32);
        for (size_t i = 0; i < sizeof(rnd); i++) { t = t * 6364136223846793005ull + 1442695040888963407ull; rnd[i] = (unsigned char)(t >> 56); }
    }
    if (u >= 0) close(u);
    for (size_t i = 0; i < sizeof(rnd); i++) snprintf(clair_web.token + 2 * i, 3, "%02x", rnd[i]);
    snprintf(clair_web.url, sizeof(clair_web.url), "http://127.0.0.1:%d/%s/", clair_web.port, clair_web.token);
    clair_web.r = clair_web.g = clair_web.b = 0;
    clair_web.a = 255;
    /*
     * V0.82.1: where the page opens.
     *  - in Clair Studio (CLAIR_GUI_STUDIO=1): a line ESC[clair:gui address] that the Studio replaces by the
     *    window, over the editor (in Chrome as in the app): nothing to open;
     *  - CLAIR_GUI_OPEN="command \"$1\"" ($1: the address; empty: nothing);
     *  - in Termux: the app Clair Studio (its activity Fenetre, full screen), else Chrome (termux-open-url),
     *    as studio.sh opens the Studio: sh found in the PATH, after a second;
     *  - a desktop: xdg-open.
     */
    const char *how = getenv("CLAIR_GUI_OPEN"), *studio = getenv("CLAIR_GUI_STUDIO");
    char cmd[900] = "", studio_url[200] = "";
    int in_studio = 0;
    const char *prefix = getenv("PREFIX");
    char tou[600] = "";
    if (prefix) snprintf(tou, sizeof(tou), "%s/bin/am", prefix);
    if (how) snprintf(cmd, sizeof(cmd), "%s", how);
    else if (studio && strcmp(studio, "1") == 0) {
        printf("\x1b[clair:gui %s]\n", clair_web.url);
        fflush(stdout);
    } else if (clair_web_to_studio(studio_url, sizeof(studio_url))) {
        /* V0.82.2: Clair Studio shows the window; it comes to the front (the app, else its page in Chrome) */
        in_studio = 1;
        if (tou[0] && access(tou, X_OK) == 0)
            snprintf(cmd, sizeof(cmd), "r=\"$(am start -n clair.studio/.Studio 2>&1)\" || r=Error; "
                     "case \"$r\" in *rror*|*xception*|*enial*) termux-open-url \"%s\";; esac", studio_url);
    } else if (tou[0] && access(tou, X_OK) == 0) {
        snprintf(cmd, sizeof(cmd), "sleep 1; r=\"$(am start -n clair.studio/.Fenetre -a android.intent.action.VIEW -d \"$1\" 2>&1)\" || r=Error; "
                 "case \"$r\" in *rror*|*xception*|*enial*) termux-open-url \"$1\";; esac");
    } else if ((getenv("DISPLAY") || getenv("WAYLAND_DISPLAY")) && access("/usr/bin/xdg-open", X_OK) == 0) {
        snprintf(cmd, sizeof(cmd), "xdg-open \"$1\"");
    }
    if (in_studio) fprintf(stderr, "gui: the window is in Clair Studio (%s)\n", clair_web.url);
    else if (!studio || strcmp(studio, "1") != 0 || how) fprintf(stderr, "gui: the window is in the browser: %s\n", clair_web.url);
    if (cmd[0]) {
        fflush(stdout);
        fflush(stderr);
        pid_t child = fork();
        if (child == 0) {
            int null = open("/dev/null", O_RDWR);
            if (null >= 0) { dup2(null, 0); dup2(null, 1); if (null > 2) close(null); }
            close(clair_web.fd);
            execlp("sh", "sh", "-c", cmd, "sh", clair_web.url, (char *)NULL);
            execl("/system/bin/sh", "sh", "-c", cmd, "sh", clair_web.url, (char *)NULL);
            _exit(127);
        }
        clair_web.opener = child > 0 ? child : 0;
    }
    /* the page comes: its size is the size of the screen */
    clair_web_flush(15, -1);
    return clair_web.connected;
}

static void clair_web_Quit(void) {
    if (clair_web.fd <= 0) return;
    clair_web.cmd_len = 0;
    clair_web_flush(14, 1500);
    for (int i = 0; i < CLAIR_WEB_CONNS; i++) if (clair_web.c[i].fd >= 0) clair_web_close_conn(&clair_web.c[i]);
    close(clair_web.fd);
    clair_web.fd = 0;
    for (int i = 0; i < clair_web.nimg; i++) free(clair_web.img[i].data);
    free(clair_web.img);
    clair_web.img = NULL;
    clair_web.nimg = clair_web.capimg = 0;
}

static const char *clair_web_GetError(void) { return clair_web.err; }
static uint32_t clair_web_GetPrimaryDisplay(void) { return 1; }

static bool clair_web_GetDisplayBounds(uint32_t id, ClairSdlRect *r) {
    (void)id;
    r->x = r->y = 0;
    r->w = clair_web.vw > 0 ? (int)clair_web.vw : 800;
    r->h = clair_web.vh > 0 ? (int)clair_web.vh : 600;
    return true;
}

static void clair_web_size_command(void) {
    clair_web_u8(11); clair_web_u32((uint32_t)clair_web.w); clair_web_u32((uint32_t)clair_web.h); clair_web_u8((unsigned)clair_web.fill);
}

static bool clair_web_SetWindowTitle(void *w, const char *t) {
    (void)w;
    snprintf(clair_web.title, sizeof(clair_web.title), "%s", t ? t : "");
    size_t n = strlen(clair_web.title);
    clair_web_u8(9); clair_web_u32((uint32_t)n); clair_web_put(clair_web.title, n);
    return true;
}

static bool clair_web_CreateWindowAndRenderer(const char *title, int w, int h, uint64_t flags, void **win, void **ren) {
    clair_web.w = w;
    clair_web.h = h;
    clair_web.fill = (flags & CLAIR_SDL_WINDOW_BORDERLESS) != 0;
    clair_web.window = 1;
    clair_web.quit = 0;
    clair_web_size_command();
    clair_web_SetWindowTitle(NULL, title);
    *win = *ren = &clair_web;
    return true;
}

static void clair_web_DestroyRenderer(void *r) { (void)r; }
static void clair_web_DestroyWindow(void *w) {
    (void)w;
    if (clair_web.window) { clair_web.window = 0; clair_web_u8(12); }
}
static bool clair_web_HideWindow(void *w) {
    (void)w;
    if (!clair_web.window) return true;
    clair_web.window = 0;
    clair_web_u8(12);
    clair_web_flush(15, 0);                       /* the page says so now, when it is waiting */
    return true;
}
static bool clair_web_SetRenderDrawBlendMode(void *r, uint32_t m) { (void)r; (void)m; return true; }
static bool clair_web_StartTextInput(void *w) { (void)w; return true; }

static bool clair_web_SetRenderDrawColor(void *ren, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    (void)ren;
    if (r == clair_web.r && g == clair_web.g && b == clair_web.b && a == clair_web.a) return true;
    clair_web.r = r; clair_web.g = g; clair_web.b = b; clair_web.a = a;
    clair_web_u8(2); clair_web_u8(r); clair_web_u8(g); clair_web_u8(b); clair_web_u8(a);
    return true;
}

static bool clair_web_RenderClear(void *r) {
    (void)r;
    clair_web_u8(1);
    return true;
}

/* the keys: the code of the browser (KeyboardEvent.code), the scancode and the name of SDL */
static const struct { const char *code, *name; int scancode; } clair_web_keys[] = {
    { "Enter", "Return", 40 }, { "Escape", "Escape", 41 }, { "Backspace", "Backspace", 42 }, { "Tab", "Tab", 43 },
    { "Space", "Space", 44 }, { "Minus", "-", 45 }, { "Equal", "=", 46 }, { "BracketLeft", "[", 47 },
    { "BracketRight", "]", 48 }, { "Backslash", "\\", 49 }, { "Semicolon", ";", 51 }, { "Quote", "'", 52 },
    { "Backquote", "`", 53 }, { "Comma", ",", 54 }, { "Period", ".", 55 }, { "Slash", "/", 56 },
    { "CapsLock", "CapsLock", 57 }, { "PrintScreen", "PrintScreen", 70 }, { "ScrollLock", "ScrollLock", 71 },
    { "Pause", "Pause", 72 }, { "Insert", "Insert", 73 }, { "Home", "Home", 74 }, { "PageUp", "PageUp", 75 },
    { "Delete", "Delete", 76 }, { "End", "End", 77 }, { "PageDown", "PageDown", 78 }, { "ArrowRight", "Right", 79 },
    { "ArrowLeft", "Left", 80 }, { "ArrowDown", "Down", 81 }, { "ArrowUp", "Up", 82 }, { "NumLock", "Numlock", 83 },
    { "NumpadDivide", "Keypad /", 84 }, { "NumpadMultiply", "Keypad *", 85 }, { "NumpadSubtract", "Keypad -", 86 },
    { "NumpadAdd", "Keypad +", 87 }, { "NumpadEnter", "Keypad Enter", 88 }, { "NumpadDecimal", "Keypad .", 99 },
    { "ControlLeft", "Left Ctrl", 224 }, { "ShiftLeft", "Left Shift", 225 }, { "AltLeft", "Left Alt", 226 },
    { "MetaLeft", "Left GUI", 227 }, { "ControlRight", "Right Ctrl", 228 }, { "ShiftRight", "Right Shift", 229 },
    { "AltRight", "Right Alt", 230 }, { "MetaRight", "Right GUI", 231 }
};

/* KeyA..KeyZ 4..29, Digit1..Digit9 30..38, Digit0 39, F1..F12 58..69, Numpad1..9 89..97, Numpad0 98 */
static int clair_web_scancode_of_code(const char *code) {
    if (strncmp(code, "Key", 3) == 0 && code[3] >= 'A' && code[3] <= 'Z' && !code[4]) return 4 + code[3] - 'A';
    if (strncmp(code, "Digit", 5) == 0 && code[5] >= '0' && code[5] <= '9' && !code[6]) return code[5] == '0' ? 39 : 29 + code[5] - '0';
    if (strncmp(code, "Numpad", 6) == 0 && code[6] >= '0' && code[6] <= '9' && !code[7]) return code[6] == '0' ? 98 : 88 + code[6] - '0';
    if (code[0] == 'F' && code[1] >= '1' && code[1] <= '9') {
        int k = atoi(code + 1);
        if (k >= 1 && k <= 12) return 57 + k;
    }
    for (size_t i = 0; i < sizeof(clair_web_keys) / sizeof(clair_web_keys[0]); i++)
        if (strcmp(code, clair_web_keys[i].code) == 0) return clair_web_keys[i].scancode;
    return 0;
}

static const char *clair_web_GetKeyName(uint32_t key) {
    static char name[16];
    int s = (int)key;
    if (s >= 4 && s <= 29) { name[0] = (char)('A' + s - 4); name[1] = '\0'; return name; }
    if (s >= 30 && s <= 39) { name[0] = s == 39 ? '0' : (char)('1' + s - 30); name[1] = '\0'; return name; }
    if (s >= 58 && s <= 69) { snprintf(name, sizeof(name), "F%d", s - 57); return name; }
    if (s >= 89 && s <= 98) { snprintf(name, sizeof(name), "Keypad %d", s == 98 ? 0 : s - 88); return name; }
    for (size_t i = 0; i < sizeof(clair_web_keys) / sizeof(clair_web_keys[0]); i++)
        if (clair_web_keys[i].scancode == s) return clair_web_keys[i].name;
    return "";
}

static int clair_web_GetScancodeFromName(const char *name) {
    if (!name || !name[0]) return 0;
    for (int s = 4; s < 232; s++) {
        const char *n = clair_web_GetKeyName((uint32_t)s);
        if (n[0] && strcasecmp(n, name) == 0) return s;
    }
    return 0;
}
static uint32_t clair_web_GetKeyFromName(const char *name) { (void)name; return 0; }
static int clair_web_GetScancodeFromKey(uint32_t key, uint16_t *mod) { (void)mod; return (int)key; }

static bool clair_web_GetCurrentRenderOutputSize(void *r, int *w, int *h) {
    (void)r;
    *w = clair_web.w;
    *h = clair_web.h;
    return true;
}

static bool clair_web_RenderFillRects(void *r, const ClairSdlFRect *rects, int n) {
    (void)r;
    if (n <= 0) return true;
    clair_web_u8(3);
    clair_web_u32((uint32_t)n);
    for (int i = 0; i < n; i++) { clair_web_f32(rects[i].x); clair_web_f32(rects[i].y); clair_web_f32(rects[i].w); clair_web_f32(rects[i].h); }
    return true;
}
static bool clair_web_RenderFillRect(void *r, const ClairSdlFRect *rect) {
    if (rect) return clair_web_RenderFillRects(r, rect, 1);
    ClairSdlFRect all = { 0, 0, (float)clair_web.w, (float)clair_web.h };
    return clair_web_RenderFillRects(r, &all, 1);
}
static bool clair_web_RenderRect(void *r, const ClairSdlFRect *rect) {
    (void)r;
    ClairSdlFRect all = { 0, 0, (float)clair_web.w, (float)clair_web.h };
    if (!rect) rect = &all;
    clair_web_u8(4); clair_web_f32(rect->x); clair_web_f32(rect->y); clair_web_f32(rect->w); clair_web_f32(rect->h);
    return true;
}
static bool clair_web_RenderLines(void *r, const ClairSdlFPoint *p, int n) {
    (void)r;
    if (n < 2) return true;
    clair_web_u8(5);
    clair_web_u32((uint32_t)n);
    for (int i = 0; i < n; i++) { clair_web_f32(p[i].x); clair_web_f32(p[i].y); }
    return true;
}
static bool clair_web_RenderLine(void *r, float x1, float y1, float x2, float y2) {
    ClairSdlFPoint p[2] = { { x1, y1 }, { x2, y2 } };
    return clair_web_RenderLines(r, p, 2);
}
static bool clair_web_RenderPoint(void *r, float x, float y) {
    (void)r;
    clair_web_u8(6); clair_web_f32(x); clair_web_f32(y);
    return true;
}

static uint8_t clair_web_byte(float v) { return (uint8_t)(v <= 0 ? 0 : v >= 1 ? 255 : v * 255.0f + 0.5f); }

/* triangles: one command for the ones of the same color side by side */
static bool clair_web_RenderGeometry(void *r, void *tex, const ClairSdlVertex *v, int nv, const int *idx, int ni) {
    (void)r; (void)tex;
    int nt = idx ? ni / 3 : nv / 3;
    int t = 0;
    while (t < nt) {
        int i0 = idx ? idx[3 * t] : 3 * t;
        if (i0 < 0 || i0 >= nv) return false;
        ClairSdlFColor c = v[i0].color;
        int u = t + 1;
        while (u < nt) {
            int j = idx ? idx[3 * u] : 3 * u;
            if (j < 0 || j >= nv || memcmp(&v[j].color, &c, sizeof(c)) != 0) break;
            u++;
        }
        clair_web_u8(7);
        clair_web_u8(clair_web_byte(c.r)); clair_web_u8(clair_web_byte(c.g)); clair_web_u8(clair_web_byte(c.b)); clair_web_u8(clair_web_byte(c.a));
        clair_web_u32((uint32_t)(u - t));
        for (int k = 3 * t; k < 3 * u; k++) {
            int j = idx ? idx[k] : k;
            if (j < 0 || j >= nv) j = 0;
            clair_web_f32(v[j].position.x);
            clair_web_f32(v[j].position.y);
        }
        t = u;
    }
    return true;
}

/* an image file: its kind and its size, read in its first bytes */
static const char *clair_web_image_kind(const unsigned char *d, size_t n, int *w, int *h) {
    #define CLAIR_BE16(p) ((int)(p)[0] << 8 | (int)(p)[1])
    #define CLAIR_LE16(p) ((int)(p)[0] | (int)(p)[1] << 8)
    #define CLAIR_LE32(p) ((int32_t)((uint32_t)(p)[0] | (uint32_t)(p)[1] << 8 | (uint32_t)(p)[2] << 16 | (uint32_t)(p)[3] << 24))
    if (n >= 24 && memcmp(d, "\x89PNG\r\n\x1a\n", 8) == 0) {
        *w = (int)((uint32_t)d[16] << 24 | (uint32_t)d[17] << 16 | (uint32_t)d[18] << 8 | d[19]);
        *h = (int)((uint32_t)d[20] << 24 | (uint32_t)d[21] << 16 | (uint32_t)d[22] << 8 | d[23]);
        return "image/png";
    }
    if (n >= 10 && memcmp(d, "GIF8", 4) == 0) { *w = CLAIR_LE16(d + 6); *h = CLAIR_LE16(d + 8); return "image/gif"; }
    if (n >= 26 && d[0] == 'B' && d[1] == 'M') {
        *w = CLAIR_LE32(d + 18);
        int32_t hh = CLAIR_LE32(d + 22);
        *h = hh < 0 ? -hh : hh;
        return "image/bmp";
    }
    if (n >= 30 && memcmp(d, "RIFF", 4) == 0 && memcmp(d + 8, "WEBP", 4) == 0) {
        if (memcmp(d + 12, "VP8X", 4) == 0) { *w = 1 + (d[24] | d[25] << 8 | d[26] << 16); *h = 1 + (d[27] | d[28] << 8 | d[29] << 16); }
        else if (memcmp(d + 12, "VP8L", 4) == 0) { uint32_t b = (uint32_t)d[21] | (uint32_t)d[22] << 8 | (uint32_t)d[23] << 16 | (uint32_t)d[24] << 24; *w = 1 + (int)(b & 0x3FFF); *h = 1 + (int)((b >> 14) & 0x3FFF); }
        else { *w = CLAIR_LE16(d + 26) & 0x3FFF; *h = CLAIR_LE16(d + 28) & 0x3FFF; }
        return "image/webp";
    }
    if (n >= 4 && d[0] == 0xFF && d[1] == 0xD8) {
        size_t p = 2;
        while (p + 9 < n) {
            if (d[p] != 0xFF) { p++; continue; }
            unsigned m = d[p + 1];
            if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { p += 2; continue; }
            if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) { *h = CLAIR_BE16(d + p + 5); *w = CLAIR_BE16(d + p + 7); return "image/jpeg"; }
            p += 2 + (size_t)CLAIR_BE16(d + p + 2);
        }
    }
    return NULL;
    #undef CLAIR_BE16
    #undef CLAIR_LE16
    #undef CLAIR_LE32
}

/* a "surface" of the browser: an image file (format 1, its bytes) or pixels read back (format 2, RGBA) */
static ClairSdlSurface *clair_web_LoadSurface(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(clair_web.err, sizeof(clair_web.err), "%s", strerror(errno)); return NULL; }
    size_t cap = 65536, n = 0;
    unsigned char *d = malloc(cap);
    while (d) {
        size_t k = fread(d + n, 1, cap - n, f);
        n += k;
        if (n < cap) break;
        unsigned char *q = realloc(d, cap * 2);
        if (!q) { free(d); d = NULL; break; }
        d = q;
        cap *= 2;
    }
    fclose(f);
    int w = 0, h = 0;
    const char *kind = d ? clair_web_image_kind(d, n, &w, &h) : NULL;
    if (!kind || w <= 0 || h <= 0) {
        free(d);
        snprintf(clair_web.err, sizeof(clair_web.err), "not a PNG, JPEG, GIF, BMP or WebP image");
        return NULL;
    }
    ClairSdlSurface *s = calloc(1, sizeof(ClairSdlSurface));
    if (!s) { free(d); return NULL; }
    s->format = 1;
    s->flags = (uint32_t)n;
    s->w = w;
    s->h = h;
    s->pitch = (int)(intptr_t)kind[6];             /* p, g, b, w, j: the kind, for CreateTexture */
    s->pixels = d;
    return s;
}

static void clair_web_DestroySurface(ClairSdlSurface *s) {
    if (!s) return;
    free(s->pixels);
    free(s);
}

static void *clair_web_CreateTextureFromSurface(void *r, ClairSdlSurface *s) {
    (void)r;
    if (!s || s->format != 1) return NULL;
    if (clair_web.nimg == clair_web.capimg) {
        int cap = clair_web.capimg ? clair_web.capimg * 2 : 16;
        ClairWebImage *q = realloc(clair_web.img, (size_t)cap * sizeof(ClairWebImage));
        if (!q) return NULL;
        clair_web.img = q;
        clair_web.capimg = cap;
    }
    ClairWebImage *im = &clair_web.img[clair_web.nimg++];
    im->len = s->flags;
    im->data = malloc(im->len ? im->len : 1);
    if (!im->data) return NULL;
    memcpy(im->data, s->pixels, im->len);
    char k = (char)s->pitch;
    im->mime = k == 'p' ? "image/png" : k == 'g' ? "image/gif" : k == 'b' ? "image/bmp" : k == 'w' ? "image/webp" : "image/jpeg";
    im->w = s->w;
    im->h = s->h;
    im->alive = 1;
    clair_web_u8(10); clair_web_u32((uint32_t)clair_web.nimg); clair_web_u32((uint32_t)im->w); clair_web_u32((uint32_t)im->h);
    return (void *)(intptr_t)clair_web.nimg;
}

/* the file stays until the end: the page may be loading it still */
static void clair_web_DestroyTexture(void *t) {
    int id = (int)(intptr_t)t;
    if (id < 1 || id > clair_web.nimg) return;
    clair_web.img[id - 1].sent = 1;
}

static bool clair_web_RenderTextureRotated(void *r, void *t, const ClairSdlFRect *src, const ClairSdlFRect *dst, double angle,
                                           const ClairSdlFPoint *center, int flip) {
    (void)r; (void)src; (void)center; (void)flip;
    int id = (int)(intptr_t)t;
    if (id < 1 || id > clair_web.nimg) return false;
    float x = 0, y = 0, w = (float)clair_web.img[id - 1].w, h = (float)clair_web.img[id - 1].h;
    if (dst) { x = dst->x; y = dst->y; w = dst->w; h = dst->h; }
    clair_web_u8(8); clair_web_u32((uint32_t)id);
    clair_web_f32(x); clair_web_f32(y); clair_web_f32(w); clair_web_f32(h); clair_web_f32((float)angle);
    return true;
}
static bool clair_web_RenderTexture(void *r, void *t, const ClairSdlFRect *src, const ClairSdlFRect *dst) {
    return clair_web_RenderTextureRotated(r, t, src, dst, 0, NULL, 0);
}

static bool clair_web_RenderPresent(void *r) {
    (void)r;
    clair_web_flush(15, -1);
    return true;
}

static uint64_t clair_web_GetTicksNS(void) { return clair_web_ticks(); }

/* waits, and answers the page meanwhile (its images) */
static void clair_web_DelayNS(uint64_t ns) {
    uint64_t end = clair_web_ticks() + ns;
    for (;;) {
        uint64_t now = clair_web_ticks();
        if (now >= end) return;
        uint64_t ms = (end - now) / 1000000ull;
        if (clair_web.fd > 0) clair_web_poll(ms > 0 ? (int)ms : 0);
        if (ms == 0) {
            struct timespec t = { 0, (long)(end - now) };
            nanosleep(&t, NULL);
            return;
        }
    }
}

/* what is drawn so far (a part of it): the page draws it, then sends its pixels */
static ClairSdlSurface *clair_web_RenderReadPixels(void *r, const ClairSdlRect *rect) {
    (void)r;
    int x = 0, y = 0, w = clair_web.w, h = clair_web.h;
    if (rect) { x = rect->x; y = rect->y; w = rect->w; h = rect->h; }
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > clair_web.w || y + h > clair_web.h) return NULL;
    /* w.pixel() reads the same pixel 4 times (red, green, blue, alpha): once is enough */
    int one = w == 1 && h == 1, again = one && clair_web.read_gen == clair_web.gen && x == clair_web.read_x && y == clair_web.read_y;
    if (again) {
        ClairSdlSurface *s = calloc(1, sizeof(ClairSdlSurface));
        unsigned char *px = malloc(4);
        if (!s || !px) { free(s); free(px); return NULL; }
        memcpy(px, clair_web.read_px, 4);
        s->format = 2; s->w = s->h = 1; s->pitch = 4; s->pixels = px;
        return s;
    }
    clair_web_u8(13); clair_web_u32((uint32_t)x); clair_web_u32((uint32_t)y); clair_web_u32((uint32_t)w); clair_web_u32((uint32_t)h);
    clair_web.pixels_ready = 0;
    if (!clair_web_flush(13, -1)) return NULL;
    while (!clair_web.pixels_ready) {
        if (clair_web_gone()) return NULL;
        clair_web_poll(200);
    }
    if (clair_web.pixels_len < (size_t)w * (size_t)h * 4) return NULL;
    ClairSdlSurface *s = calloc(1, sizeof(ClairSdlSurface));
    if (!s) return NULL;
    s->format = 2;
    s->w = w;
    s->h = h;
    s->pitch = w * 4;
    s->pixels = clair_web.pixels;
    clair_web.pixels = NULL;
    clair_web.pixels_len = 0;
    if (one) {
        memcpy(clair_web.read_px, s->pixels, 4);
        clair_web.read_x = x;
        clair_web.read_y = y;
        clair_web.read_gen = clair_web.gen;
    }
    /* the commands drawn by the page are not sent again: the frame goes on from there */
    return s;
}

static bool clair_web_ReadSurfacePixel(ClairSdlSurface *s, int x, int y, uint8_t *r, uint8_t *g, uint8_t *b, uint8_t *a) {
    if (!s || s->format != 2 || x < 0 || y < 0 || x >= s->w || y >= s->h) return false;
    const unsigned char *p = (const unsigned char *)s->pixels + (size_t)y * (size_t)s->pitch + (size_t)x * 4;
    *r = p[0]; *g = p[1]; *b = p[2]; *a = p[3];
    return true;
}

static bool clair_web_SaveBMP(ClairSdlSurface *s, const char *path) {
    if (!s || s->format != 2) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    uint32_t row = (uint32_t)((s->w * 3 + 3) & ~3), size = 54 + row * (uint32_t)s->h;
    unsigned char hd[54] = { 'B', 'M' };
    #define CLAIR_PUT32(o, v) do { uint32_t q_ = (uint32_t)(v); hd[o] = (unsigned char)q_; hd[o + 1] = (unsigned char)(q_ >> 8); hd[o + 2] = (unsigned char)(q_ >> 16); hd[o + 3] = (unsigned char)(q_ >> 24); } while (0)
    CLAIR_PUT32(2, size); CLAIR_PUT32(10, 54); CLAIR_PUT32(14, 40); CLAIR_PUT32(18, s->w); CLAIR_PUT32(22, s->h);
    hd[26] = 1; hd[28] = 24; CLAIR_PUT32(34, row * (uint32_t)s->h); CLAIR_PUT32(38, 2835); CLAIR_PUT32(42, 2835);
    #undef CLAIR_PUT32
    fwrite(hd, 1, 54, f);
    unsigned char *line = calloc(1, row);
    for (int y = s->h - 1; line && y >= 0; y--) {
        const unsigned char *p = (const unsigned char *)s->pixels + (size_t)y * (size_t)s->pitch;
        for (int x = 0; x < s->w; x++) { line[3 * x] = p[4 * x + 2]; line[3 * x + 1] = p[4 * x + 1]; line[3 * x + 2] = p[4 * x]; }
        fwrite(line, 1, row, f);
    }
    free(line);
    return fclose(f) == 0;
}

static uint32_t clair_web_crc(const unsigned char *p, size_t n, uint32_t c) {
    static uint32_t table[256];
    if (!table[1]) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            table[i] = v;
        }
    }
    c = ~c;
    for (size_t i = 0; i < n; i++) c = table[(c ^ p[i]) & 255] ^ (c >> 8);
    return ~c;
}

static void clair_web_png_chunk(FILE *f, const char *type, const unsigned char *data, size_t n) {
    unsigned char b[4] = { (unsigned char)(n >> 24), (unsigned char)(n >> 16), (unsigned char)(n >> 8), (unsigned char)n };
    fwrite(b, 1, 4, f);
    fwrite(type, 1, 4, f);
    if (n) fwrite(data, 1, n, f);
    uint32_t c = clair_web_crc((const unsigned char *)type, 4, 0);
    c = clair_web_crc(data, n, c);
    unsigned char e[4] = { (unsigned char)(c >> 24), (unsigned char)(c >> 16), (unsigned char)(c >> 8), (unsigned char)c };
    fwrite(e, 1, 4, f);
}

/* a PNG without compression (stored blocks of deflate): what any program reads */
static bool clair_web_SavePNG(ClairSdlSurface *s, const char *path) {
    if (!s || s->format != 2) return false;
    size_t row = (size_t)s->w * 4 + 1, raw_n = row * (size_t)s->h;
    size_t blocks = raw_n / 65535 + 1, z_n = 2 + raw_n + blocks * 5 + 4;
    unsigned char *z = malloc(z_n), *raw = malloc(raw_n ? raw_n : 1);
    FILE *f = z && raw ? fopen(path, "wb") : NULL;
    if (!f) { free(z); free(raw); return false; }
    for (int y = 0; y < s->h; y++) {
        raw[(size_t)y * row] = 0;
        memcpy(raw + (size_t)y * row + 1, (const unsigned char *)s->pixels + (size_t)y * (size_t)s->pitch, (size_t)s->w * 4);
    }
    size_t o = 0;
    z[o++] = 0x78; z[o++] = 0x01;
    uint32_t a = 1, b2 = 0;
    for (size_t i = 0; i < raw_n; i++) { a = (a + raw[i]) % 65521; b2 = (b2 + a) % 65521; }
    size_t p = 0;
    do {
        size_t k = raw_n - p > 65535 ? 65535 : raw_n - p;
        z[o++] = p + k >= raw_n ? 1 : 0;
        z[o++] = (unsigned char)k; z[o++] = (unsigned char)(k >> 8);
        z[o++] = (unsigned char)~k; z[o++] = (unsigned char)(~k >> 8);
        memcpy(z + o, raw + p, k);
        o += k;
        p += k;
    } while (p < raw_n);
    uint32_t ad = b2 << 16 | a;
    z[o++] = (unsigned char)(ad >> 24); z[o++] = (unsigned char)(ad >> 16); z[o++] = (unsigned char)(ad >> 8); z[o++] = (unsigned char)ad;
    unsigned char ihdr[13] = { (unsigned char)(s->w >> 24), (unsigned char)(s->w >> 16), (unsigned char)(s->w >> 8), (unsigned char)s->w,
                               (unsigned char)(s->h >> 24), (unsigned char)(s->h >> 16), (unsigned char)(s->h >> 8), (unsigned char)s->h,
                               8, 6, 0, 0, 0 };
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    clair_web_png_chunk(f, "IHDR", ihdr, 13);
    clair_web_png_chunk(f, "IDAT", z, o);
    clair_web_png_chunk(f, "IEND", NULL, 0);
    free(z);
    free(raw);
    return fclose(f) == 0;
}

/* the events of the page, one at a time */
static int clair_web_decode(char *s) {                 /* %XX of encodeURIComponent, in place */
    char *o = s;
    for (char *p = s; *p; p++) {
        if (p[0] == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
            char hx[3] = { p[1], p[2], '\0' };
            *o++ = (char)strtol(hx, NULL, 16);
            p += 2;
        } else *o++ = *p;
    }
    *o = '\0';
    return (int)(o - s);
}

static bool clair_web_PollEvent(ClairSdlEvent *e) {
    if (clair_web.fd > 0) clair_web_poll(0);
    memset(e, 0, sizeof(*e));
    if (clair_web_gone() && clair_web.window) {
        clair_web.quit = 0;
        clair_web.window = 0;
        e->type = CLAIR_SDL_EVENT_QUIT;
        return true;
    }
    while (clair_web.ev_pos < clair_web.ev_len) {
        char *line = clair_web.ev + clair_web.ev_pos;
        char *nl = memchr(line, '\n', clair_web.ev_len - clair_web.ev_pos);
        size_t n = nl ? (size_t)(nl - line) : clair_web.ev_len - clair_web.ev_pos;
        clair_web.ev_pos += n + 1;
        if (n == 0) continue;
        char item[200];
        if (n >= sizeof(item)) n = sizeof(item) - 1;
        memcpy(item, line, n);
        item[n] = '\0';
        char kind = item[0];
        double x = 0, y = 0;
        int b = 1;
        switch (kind) {
            case 'd': case 'u':
                sscanf(item + 1, "%lf %lf %d", &x, &y, &b);
                e->type = kind == 'd' ? CLAIR_SDL_EVENT_MOUSE_BUTTON_DOWN : CLAIR_SDL_EVENT_MOUSE_BUTTON_UP;
                e->button.button = (uint8_t)b;
                e->button.down = kind == 'd';
                e->button.clicks = 1;
                e->button.x = (float)x;
                e->button.y = (float)y;
                return true;
            case 'm':
                sscanf(item + 1, "%lf %lf", &x, &y);
                e->type = CLAIR_SDL_EVENT_MOUSE_MOTION;
                e->motion.x = (float)x;
                e->motion.y = (float)y;
                return true;
            case 'w':
                sscanf(item + 1, "%lf", &y);
                e->type = CLAIR_SDL_EVENT_MOUSE_WHEEL;
                e->wheel.y = (float)y;
                return true;
            case 'k': case 'K': {
                int s = clair_web_scancode_of_code(item + 2);
                if (s <= 0) continue;
                e->type = kind == 'k' ? CLAIR_SDL_EVENT_KEY_DOWN : CLAIR_SDL_EVENT_KEY_UP;
                e->key.scancode = (uint32_t)s;
                e->key.key = (uint32_t)s;
                e->key.down = kind == 'k';
                return true;
            }
            case 't':
                snprintf(clair_web.text, sizeof(clair_web.text), "%s", item + 2);
                clair_web_decode(clair_web.text);
                e->type = CLAIR_SDL_EVENT_TEXT_INPUT;
                e->text.text = clair_web.text;
                return true;
            case 'r':
                sscanf(item + 1, "%lf %lf", &x, &y);
                clair_web.vw = x;
                clair_web.vh = y;
                if (!clair_web.fill) continue;
                clair_web.w = (int)x;
                clair_web.h = (int)y;
                e->type = CLAIR_SDL_EVENT_WINDOW_RESIZED;
                e->window.data1 = (int32_t)x;
                e->window.data2 = (int32_t)y;
                return true;
            case 'q':
                e->type = CLAIR_SDL_EVENT_WINDOW_CLOSE_REQUESTED;
                return true;
            default:
                continue;
        }
    }
    clair_web.ev_len = clair_web.ev_pos = 0;
    return false;
}

/* V0.82: w.field(): a grid of values (0 to 1: how much of the color), drawn at once */
static void clair_web_field(const double *v, int nx, int ny, float x, float y, float w, float h) {
    clair_web_u8(17);
    clair_web_u8(clair_gui.cr); clair_web_u8(clair_gui.cg); clair_web_u8(clair_gui.cb); clair_web_u8(clair_gui.ca);
    clair_web_u32((uint32_t)nx); clair_web_u32((uint32_t)ny);
    clair_web_f32(x); clair_web_f32(y); clair_web_f32(w); clair_web_f32(h);
    size_t n = (size_t)nx * (size_t)ny;
    clair_web_grow(&clair_web.cmd, &clair_web.cmd_cap, clair_web.cmd_len + n);
    unsigned char *o = clair_web.cmd + clair_web.cmd_len;
    for (size_t i = 0; i < n; i++) {
        double a = v[i];
        o[i] = (unsigned char)(a > 0 ? (a < 1 ? a * 255.0 + 0.5 : 255) : 0);
    }
    clair_web.cmd_len += n;
}

/* V0.85: w.pixels(): a grid of colors 0xRRGGBB, each cell a sharp square */
static void clair_web_pixels(const uint32_t *v, int nx, int ny, float x, float y, float w, float h) {
    clair_web_u8(18);
    clair_web_u32((uint32_t)nx); clair_web_u32((uint32_t)ny);
    clair_web_f32(x); clair_web_f32(y); clair_web_f32(w); clair_web_f32(h);
    size_t n = (size_t)nx * (size_t)ny;
    clair_web_grow(&clair_web.cmd, &clair_web.cmd_cap, clair_web.cmd_len + 4 * n);
    unsigned char *o = clair_web.cmd + clair_web.cmd_len;
    for (size_t i = 0; i < n; i++, o += 4) {
        uint32_t c = v[i];
        o[0] = (unsigned char)(c >> 16);
        o[1] = (unsigned char)(c >> 8);
        o[2] = (unsigned char)c;
        o[3] = 255;
    }
    clair_web.cmd_len += 4 * n;
}

/* the browser takes the place of SDL3 */
static bool clair_web_install(void) {
    memset(&clair_sdl, 0, sizeof(clair_sdl));
    clair_web.on = 1;
    clair_sdl.lib = &clair_web;
#define CLAIR_WEB_FN(field) *(void **)&clair_sdl.field = (void *)clair_web_##field
    CLAIR_WEB_FN(Init); CLAIR_WEB_FN(Quit); CLAIR_WEB_FN(GetError); CLAIR_WEB_FN(GetPrimaryDisplay);
    CLAIR_WEB_FN(GetDisplayBounds); CLAIR_WEB_FN(CreateWindowAndRenderer); CLAIR_WEB_FN(DestroyRenderer);
    CLAIR_WEB_FN(DestroyWindow); CLAIR_WEB_FN(SetRenderDrawBlendMode); CLAIR_WEB_FN(StartTextInput);
    CLAIR_WEB_FN(SetRenderDrawColor); CLAIR_WEB_FN(RenderClear); CLAIR_WEB_FN(PollEvent); CLAIR_WEB_FN(GetKeyName);
    CLAIR_WEB_FN(GetScancodeFromName); CLAIR_WEB_FN(GetKeyFromName); CLAIR_WEB_FN(GetScancodeFromKey);
    CLAIR_WEB_FN(GetCurrentRenderOutputSize); CLAIR_WEB_FN(RenderFillRect); CLAIR_WEB_FN(RenderFillRects);
    CLAIR_WEB_FN(RenderRect); CLAIR_WEB_FN(RenderLine); CLAIR_WEB_FN(RenderLines); CLAIR_WEB_FN(RenderPoint);
    CLAIR_WEB_FN(RenderGeometry); CLAIR_WEB_FN(LoadSurface); CLAIR_WEB_FN(CreateTextureFromSurface);
    CLAIR_WEB_FN(DestroySurface); CLAIR_WEB_FN(DestroyTexture); CLAIR_WEB_FN(RenderTexture);
    CLAIR_WEB_FN(RenderTextureRotated); CLAIR_WEB_FN(RenderPresent); CLAIR_WEB_FN(GetTicksNS); CLAIR_WEB_FN(DelayNS);
    CLAIR_WEB_FN(SetWindowTitle); CLAIR_WEB_FN(HideWindow); CLAIR_WEB_FN(RenderReadPixels); CLAIR_WEB_FN(SaveBMP);
    CLAIR_WEB_FN(SavePNG); CLAIR_WEB_FN(ReadSurfacePixel);
#undef CLAIR_WEB_FN
    *(void **)&clair_sdl.LoadBMP = (void *)clair_web_LoadSurface;
    return true;
}

static void clair_gui_need(void) {
    if (!clair_gui.open) clair_gui_fail("gui: open a window first: let w: Window = gui.open(\"title\", 800, 600)", NULL);
}

static bool clair_gui_available(void) { return clair_sdl_load(); }

/* is an X server listening on this socket? */
static bool clair_gui_x_alive(const char *path) {
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0) return false;
    struct sockaddr_un a;
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof(a.sun_path), "%s", path);
    bool ok = connect(s, (struct sockaddr *)&a, sizeof(a)) == 0;
    close(s);
    return ok;
}

/* In Termux: the window goes to the app Termux:X11 (display :0); starts its X server if needed,
   and brings the app to the front. */
static void clair_gui_termux_x11(void) {
    const char *prefix = getenv("PREFIX");
    if (getenv("DISPLAY") || getenv("WAYLAND_DISPLAY") || getenv("SDL_VIDEO_DRIVER") || !prefix || !strstr(prefix, "com.termux")) return;
    setenv("DISPLAY", ":0", 1);
    char sock[600], server[600];
    snprintf(sock, sizeof(sock), "%s/tmp/.X11-unix/X0", prefix);
    snprintf(server, sizeof(server), "%s/bin/termux-x11", prefix);
    if (!clair_gui_x_alive(sock)) {
        if (access(server, X_OK) != 0) return;      /* SDL says why there is no window */
        pid_t child = fork();                       /* the server outlives the program, in its own session */
        if (child == 0) {
            setsid();
            if (fork() == 0) {
                int null = open("/dev/null", O_RDWR);
                if (null >= 0) { dup2(null, 0); dup2(null, 1); dup2(null, 2); if (null > 2) close(null); }
                execl(server, "termux-x11", ":0", (char *)NULL);
                _exit(127);
            }
            _exit(0);
        }
        if (child < 0) return;
        waitpid(child, NULL, 0);
        for (int i = 0; i < 100 && !clair_gui_x_alive(sock); i++) {
            struct timespec t = { 0, 50000000 };
            nanosleep(&t, NULL);
        }
    }
    FILE *p = popen("am start --user 0 -n com.termux.x11/com.termux.x11.MainActivity 2>&1", "r");
    if (!p) return;
    char out[512];
    size_t n = fread(out, 1, sizeof(out) - 1, p);
    out[n] = '\0';
    pclose(p);
    if (strstr(out, "Error") || strstr(out, "rror:"))
        fprintf(stderr, "gui: the window is shown by the app Termux:X11: install it from\n"
                        "     https://github.com/termux/termux-x11/releases (termux-x11-universal-debug.apk)\n");
}

static void clair_gui_destroy(void) {
    for (int i = 0; i < clair_gui.nimages; i++) if (clair_gui.images[i]) clair_sdl.DestroyTexture(clair_gui.images[i]);
    clair_gui.nimages = 0;
    for (int i = 0; i < clair_gui.ngrids; i++) if (clair_gui.grids[i]) clair_sdl.DestroyTexture(clair_gui.grids[i]);
    clair_gui.ngrids = 0;
    if (clair_gui.renderer) clair_sdl.DestroyRenderer(clair_gui.renderer);
    if (clair_gui.window) clair_sdl.DestroyWindow(clair_gui.window);
    clair_gui.renderer = clair_gui.window = NULL;
    clair_gui.open = clair_gui.closing = 0;
}

static void clair_gui_at_exit(void) {
    clair_gui_destroy();
    free(clair_gui.rects);
    if (clair_gui.inited) clair_sdl.Quit();
}

/* gui.open(title, width, height); 0, 0: the whole screen */
static int64_t clair_gui_open(const char *title, int64_t w, int64_t h) {
    if (clair_gui.closing) clair_gui_destroy();
    if (clair_gui.open) clair_gui_fail("gui: one window at a time (w.close() closes the other one)", NULL);
    if (w < 0 || h < 0 || w > 16384 || h > 16384) clair_gui_fail("gui.open(): the size is 1 to 16384 pixels (0, 0: the whole screen)", NULL);
    if (!clair_sdl_load())
        clair_gui_fail("gui needs SDL3 (libSDL3.so.0 not found).\n"
                       "In Termux: pkg install x11-repo && pkg install sdl3 termux-x11-nightly, and the app Termux:X11;\n"
                       "or the window in the browser: CLAIR_GUI=navigateur", NULL);
    if (!clair_gui.inited) {
        bool ok;
        if (clair_web.on) ok = clair_sdl.Init(CLAIR_SDL_INIT_VIDEO);
        else {
            clair_gui_termux_x11();
            ok = clair_sdl.Init(CLAIR_SDL_INIT_VIDEO);
            if (!ok && clair_gui_where() < 0) {          /* V0.82: SDL3 without a screen: the browser */
                dlclose(clair_sdl.lib);
                clair_web_install();
                ok = clair_sdl.Init(CLAIR_SDL_INIT_VIDEO);
            }
        }
        if (!ok && clair_web.on) {
            fprintf(stderr, "Clair runtime error: gui: cannot show the window in the browser (%s).\n", clair_sdl.GetError());
            exit(EXIT_FAILURE);
        }
        if (!ok) {
            fprintf(stderr, "Clair runtime error: gui: no screen to open a window on (%s).\n"
                            "In Termux: pkg install x11-repo && pkg install termux-x11-nightly, and the app Termux:X11\n"
                            "(https://github.com/termux/termux-x11/releases).\n", clair_sdl.GetError());
            exit(EXIT_FAILURE);
        }
        clair_gui.inited = 1;
        atexit(clair_gui_at_exit);
        const char *n = getenv("CLAIR_GUI_FRAMES");
        clair_gui.stop_after = n ? atol(n) : 0;
    }
    uint64_t flags = CLAIR_SDL_WINDOW_RESIZABLE;
    if (w == 0 || h == 0) {
        ClairSdlRect r = { 0, 0, 0, 0 };
        if (!clair_sdl.GetDisplayBounds(clair_sdl.GetPrimaryDisplay(), &r) || r.w < 1 || r.h < 1) { r.w = 800; r.h = 600; }
        if (w == 0) w = r.w;
        if (h == 0) h = r.h;
        flags |= CLAIR_SDL_WINDOW_BORDERLESS;
    }
    if (!clair_sdl.CreateWindowAndRenderer(title, (int)w, (int)h, flags, &clair_gui.window, &clair_gui.renderer)) {
        fprintf(stderr, "Clair runtime error: gui: cannot open the window (%s).\n", clair_sdl.GetError());
        exit(EXIT_FAILURE);
    }
    clair_sdl.SetRenderDrawBlendMode(clair_gui.renderer, CLAIR_SDL_BLENDMODE_BLEND);
    clair_sdl.StartTextInput(clair_gui.window);
    clair_gui.open = 1;
    clair_gui.quit = 0;
    clair_gui.frames = 0;
    clair_gui.frame_ns = 1000000000ull / 60;
    clair_gui.start_ns = clair_gui.last_ns = clair_gui.fps_ns = clair_sdl.GetTicksNS();
    clair_gui.dt = 1.0 / 60;
    clair_gui.fps = 0;
    clair_gui.fps_frames = 0;
    memset(clair_gui.keys_now, 0, sizeof(clair_gui.keys_now));
    clair_gui.mouse_now = 0;
    clair_gui.cr = clair_gui.cg = clair_gui.cb = clair_gui.ca = 255;
    clair_sdl.SetRenderDrawColor(clair_gui.renderer, 0, 0, 0, 255);
    clair_sdl.RenderClear(clair_gui.renderer);
    return 1;
}

static void clair_gui_lower(char *dst, size_t n, const char *src) {
    size_t i = 0;
    for (; src && src[i] && i + 1 < n; i++) dst[i] = (char)tolower((unsigned char)src[i]);
    dst[i] = '\0';
}

static ClairGuiEvent *clair_gui_add_event(const char *kind) {
    if (clair_gui.nevents >= CLAIR_GUI_EVENTS) return NULL;
    ClairGuiEvent *e = &clair_gui.events[clair_gui.nevents++];
    memset(e, 0, sizeof(*e));
    snprintf(e->kind, sizeof(e->kind), "%s", kind);
    return e;
}

static void clair_gui_mouse_event(bool down, int button, float x, float y) {
    ClairGuiEvent *e = clair_gui_add_event(down ? "mouse_down" : "mouse_up");
    if (e) { e->x = x; e->y = y; e->button = button; }
    clair_gui.mx = x;
    clair_gui.my = y;
    if (button >= 1 && button <= 5) {
        uint32_t m = 1u << (button - 1);
        if (down) clair_gui.mouse_now |= m;
        else if ((clair_gui.mouse_now & m) && !(clair_gui.mouse_before & m)) clair_gui.mouse_later |= m;   /* a quick tap */
        else clair_gui.mouse_now &= ~m;
    }
}

static void clair_gui_key_event(bool down, int scancode, uint32_t key) {
    ClairGuiEvent *e = clair_gui_add_event(down ? "key_down" : "key_up");
    if (e) clair_gui_lower(e->key, sizeof(e->key), clair_sdl.GetKeyName(key));
    if (scancode > 0 && scancode < CLAIR_SDL_SCANCODES) clair_gui.keys_now[scancode] = down;
}

static int clair_gui_scancode(const char *name, bool fail);

/* CLAIR_GUI_EVENTS (the tests): the events of this frame */
static void clair_gui_test_events(long frame) {
    const char *spec = getenv("CLAIR_GUI_EVENTS");
    if (!spec) return;
    char item[160];
    while (*spec) {
        size_t n = strcspn(spec, ";");
        if (n >= sizeof(item)) n = sizeof(item) - 1;
        memcpy(item, spec, n);
        item[n] = '\0';
        spec += n + (spec[n] == ';');
        long f = 0;
        char kind[16] = "", more[40] = "";
        double x = 0, y = 0;
        if (sscanf(item, "%ld:%15[a-z]:%lf:%lf:%39s", &f, kind, &x, &y, more) < 2 || f != frame) continue;
        if (strcmp(kind, "down") == 0 || strcmp(kind, "up") == 0)
            clair_gui_mouse_event(kind[0] == 'd', more[0] ? atoi(more) : 1, (float)x, (float)y);
        else if (strcmp(kind, "move") == 0) {
            ClairGuiEvent *e = clair_gui_add_event("mouse_move");
            if (e) { e->x = (float)x; e->y = (float)y; }
            clair_gui.mx = (float)x;
            clair_gui.my = (float)y;
        } else if (strcmp(kind, "wheel") == 0) {
            ClairGuiEvent *e = clair_gui_add_event("wheel");
            if (e) { e->x = 0; e->y = (float)y; }
            clair_gui.wheel += (float)y;
        } else if (strcmp(kind, "keydown") == 0 || strcmp(kind, "keyup") == 0) {
            int s = clair_gui_scancode(more, false);
            ClairGuiEvent *e = clair_gui_add_event(kind[3] == 'd' ? "key_down" : "key_up");
            if (e) clair_gui_lower(e->key, sizeof(e->key), more);
            if (s > 0) clair_gui.keys_now[s] = kind[3] == 'd';
        }
    }
}

static int64_t clair_gui_screenshot_to(const char *path);

/* w.running(): reads what happened since the last frame; false once the window is closed */
static bool clair_gui_frame(void) {
    if (clair_gui.closing) clair_gui_destroy();
    if (!clair_gui.open) return false;
    clair_gui.nevents = 0;
    clair_gui.wheel = 0;
    memcpy(clair_gui.keys_before, clair_gui.keys_now, sizeof(clair_gui.keys_now));
    clair_gui.mouse_before = clair_gui.mouse_now;
    clair_gui.mouse_now &= ~clair_gui.mouse_later;   /* V0.82.1: a tap pressed and let go in one frame: let go now */
    clair_gui.mouse_later = 0;
    ClairSdlEvent ev;
    while (clair_sdl.PollEvent(&ev)) {
        ClairGuiEvent *e = NULL;
        switch (ev.type) {
            case CLAIR_SDL_EVENT_QUIT:
            case CLAIR_SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                clair_gui.quit = 1;
                clair_gui_add_event("quit");
                break;
            case CLAIR_SDL_EVENT_KEY_DOWN:
            case CLAIR_SDL_EVENT_KEY_UP:
                clair_gui_key_event(ev.type == CLAIR_SDL_EVENT_KEY_DOWN, (int)ev.key.scancode, ev.key.key);
                break;
            case CLAIR_SDL_EVENT_TEXT_INPUT:
                e = clair_gui_add_event("text");
                if (e) snprintf(e->text, sizeof(e->text), "%s", ev.text.text ? ev.text.text : "");
                break;
            case CLAIR_SDL_EVENT_MOUSE_BUTTON_DOWN:
            case CLAIR_SDL_EVENT_MOUSE_BUTTON_UP:
                clair_gui_mouse_event(ev.type == CLAIR_SDL_EVENT_MOUSE_BUTTON_DOWN, ev.button.button, ev.button.x, ev.button.y);
                break;
            case CLAIR_SDL_EVENT_MOUSE_MOTION:
                e = clair_gui_add_event("mouse_move");
                if (e) { e->x = ev.motion.x; e->y = ev.motion.y; }
                clair_gui.mx = ev.motion.x;
                clair_gui.my = ev.motion.y;
                break;
            case CLAIR_SDL_EVENT_MOUSE_WHEEL: {
                float y = ev.wheel.direction == CLAIR_SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y : ev.wheel.y;
                clair_gui.wheel += y;
                e = clair_gui_add_event("wheel");
                if (e) { e->x = ev.wheel.x; e->y = y; }
                break;
            }
            case CLAIR_SDL_EVENT_WINDOW_RESIZED:
                e = clair_gui_add_event("resize");
                if (e) { e->x = (float)ev.window.data1; e->y = (float)ev.window.data2; }
                break;
            default:
                break;
        }
    }
    clair_gui_test_events(clair_gui.frames);
    if (clair_gui.stop_after > 0 && clair_gui.frames >= clair_gui.stop_after) {
        const char *shot = getenv("CLAIR_GUI_SHOT");
        if (shot && shot[0]) clair_gui_screenshot_to(shot);
        clair_gui.quit = 1;
    }
    clair_gui.frames++;
    return !clair_gui.quit;
}

static int64_t clair_gui_event_count(void) { return clair_gui.nevents; }

/* 0 its kind, 1 its key, 2 the text typed */
static const char *clair_gui_event_text(int64_t i, int64_t what) {
    if (i < 0 || i >= clair_gui.nevents) return "";
    const ClairGuiEvent *e = &clair_gui.events[i];
    const char *s = what == 0 ? e->kind : what == 1 ? e->key : e->text;
    char *d = clair_rt_arena_alloc(strlen(s) + 1);
    strcpy(d, s);
    return d;
}

/* 0 x, 1 y, 2 the mouse button */
static double clair_gui_event_num(int64_t i, int64_t what) {
    if (i < 0 || i >= clair_gui.nevents) return 0;
    const ClairGuiEvent *e = &clair_gui.events[i];
    return what == 0 ? e->x : what == 1 ? e->y : e->button;
}

/* "left", "a", "space", "return"... and in French: gauche, droite, haut, bas, espace, entree, echap */
static int clair_gui_scancode(const char *name, bool fail) {
    static const char *const fr[][2] = {
        { "gauche", "Left" }, { "droite", "Right" }, { "haut", "Up" }, { "bas", "Down" }, { "espace", "Space" },
        { "entree", "Return" }, { "entrée", "Return" }, { "enter", "Return" }, { "echap", "Escape" },
        { "échap", "Escape" }, { "esc", "Escape" }, { "maj", "Left Shift" }, { "shift", "Left Shift" },
        { "ctrl", "Left Ctrl" }, { "alt", "Left Alt" }, { "tab", "Tab" }, { "retour", "Backspace" }
    };
    for (size_t i = 0; i < sizeof(fr) / sizeof(fr[0]); i++) if (strcasecmp(name, fr[i][0]) == 0) name = fr[i][1];
    int s = clair_sdl.GetScancodeFromName(name);
    if (s <= 0) {
        uint32_t k = clair_sdl.GetKeyFromName(name);
        if (k != 0) s = clair_sdl.GetScancodeFromKey(k, NULL);
    }
    if ((s <= 0 || s >= CLAIR_SDL_SCANCODES) && fail) clair_gui_fail("gui: unknown key ", name);
    return s > 0 && s < CLAIR_SDL_SCANCODES ? s : 0;
}

/* 0 held, 1 pressed at this frame, 2 released at this frame */
static bool clair_gui_key(const char *name, int64_t what) {
    clair_gui_need();
    int s = clair_gui_scancode(name, true);
    bool now = clair_gui.keys_now[s], before = clair_gui.keys_before[s];
    return what == 0 ? now : what == 1 ? (now && !before) : (!now && before);
}

/* 0 x, 1 y, 2 the wheel at this frame */
static double clair_gui_mouse(int64_t what) {
    clair_gui_need();
    return what == 0 ? clair_gui.mx : what == 1 ? clair_gui.my : clair_gui.wheel;
}

/* button 1 left, 2 middle, 3 right; 0 held, 1 pressed at this frame, 2 released at this frame */
static bool clair_gui_mouse_button(int64_t button, int64_t what) {
    clair_gui_need();
    if (button < 1 || button > 5) return false;
    uint32_t m = 1u << (button - 1);
    bool now = (clair_gui.mouse_now & m) != 0, before = (clair_gui.mouse_before & m) != 0;
    return what == 0 ? now : what == 1 ? (now && !before) : (!now && before);
}

/* 0 the width, 1 the height of the window */
static int64_t clair_gui_size(int64_t what) {
    clair_gui_need();
    int w = 0, h = 0;
    clair_sdl.GetCurrentRenderOutputSize(clair_gui.renderer, &w, &h);
    return what == 0 ? w : h;
}

static uint8_t clair_gui_byte(int64_t v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

static int64_t clair_gui_set_color(int64_t r, int64_t g, int64_t b, int64_t a) {
    clair_gui.cr = clair_gui_byte(r);
    clair_gui.cg = clair_gui_byte(g);
    clair_gui.cb = clair_gui_byte(b);
    clair_gui.ca = clair_gui_byte(a);
    if (clair_gui.renderer) clair_sdl.SetRenderDrawColor(clair_gui.renderer, clair_gui.cr, clair_gui.cg, clair_gui.cb, clair_gui.ca);
    return 0;
}

static int64_t clair_gui_clear(void) {
    clair_gui_need();
    clair_sdl.RenderClear(clair_gui.renderer);
    return 0;
}

static int64_t clair_gui_rect(double x, double y, double w, double h, bool fill) {
    clair_gui_need();
    ClairSdlFRect r = { (float)x, (float)y, (float)w, (float)h };
    if (fill) clair_sdl.RenderFillRect(clair_gui.renderer, &r);
    else clair_sdl.RenderRect(clair_gui.renderer, &r);
    return 0;
}

static int64_t clair_gui_line(double x1, double y1, double x2, double y2) {
    clair_gui_need();
    clair_sdl.RenderLine(clair_gui.renderer, (float)x1, (float)y1, (float)x2, (float)y2);
    return 0;
}

static int64_t clair_gui_point(double x, double y) {
    clair_gui_need();
    clair_sdl.RenderPoint(clair_gui.renderer, (float)x, (float)y);
    return 0;
}

/* filled triangles: n points around (a fan from the first), in the current color */
static void clair_gui_fan(const float *xs, const float *ys, int n) {
    if (n < 3) return;
    ClairSdlVertex *v = malloc((size_t)n * sizeof(ClairSdlVertex));
    int *idx = malloc((size_t)(n - 2) * 3 * sizeof(int));
    if (!v || !idx) { free(v); free(idx); clair_gui_fail("out of memory", NULL); }
    ClairSdlFColor c = { clair_gui.cr / 255.0f, clair_gui.cg / 255.0f, clair_gui.cb / 255.0f, clair_gui.ca / 255.0f };
    for (int i = 0; i < n; i++) {
        v[i].position.x = xs[i];
        v[i].position.y = ys[i];
        v[i].color = c;
        v[i].tex_coord.x = v[i].tex_coord.y = 0;
    }
    for (int i = 0; i < n - 2; i++) { idx[3 * i] = 0; idx[3 * i + 1] = i + 1; idx[3 * i + 2] = i + 2; }
    clair_sdl.RenderGeometry(clair_gui.renderer, NULL, v, n, idx, (n - 2) * 3);
    free(v);
    free(idx);
}

/* a line through n points (closed: back to the first) */
static void clair_gui_path(const float *xs, const float *ys, int n, bool closed) {
    if (n < 2) return;
    ClairSdlFPoint *p = malloc((size_t)(n + 1) * sizeof(ClairSdlFPoint));
    if (!p) clair_gui_fail("out of memory", NULL);
    for (int i = 0; i < n; i++) { p[i].x = xs[i]; p[i].y = ys[i]; }
    if (closed) p[n] = p[0];
    clair_sdl.RenderLines(clair_gui.renderer, p, n + (closed ? 1 : 0));
    free(p);
}

static int64_t clair_gui_circle(double cx, double cy, double r, bool fill) {
    clair_gui_need();
    if (!(r > 0)) return 0;
    int n = r > 2000 ? 720 : (int)(r * 0.75) + 16;
    float *xs = malloc((size_t)n * sizeof(float)), *ys = malloc((size_t)n * sizeof(float));
    if (!xs || !ys) { free(xs); free(ys); clair_gui_fail("out of memory", NULL); }
    for (int i = 0; i < n; i++) {
        double a = 2 * 3.14159265358979323846 * i / n;
        xs[i] = (float)(cx + r * cos(a));
        ys[i] = (float)(cy + r * sin(a));
    }
    if (fill) clair_gui_fan(xs, ys, n);
    else clair_gui_path(xs, ys, n, true);
    free(xs);
    free(ys);
    return 0;
}

/* mode 0: the outline of a polygon, 1: a filled convex polygon, 2: a line through the points */
static int64_t clair_gui_polygon(ClairList xs, ClairList ys, int64_t mode) {
    clair_gui_need();
    if (!xs || !ys || xs->len != ys->len) clair_gui_fail("gui: as many x as y are needed", NULL);
    int n = (int)xs->len;
    if (n < 2) return 0;
    float *fx = malloc((size_t)n * sizeof(float)), *fy = malloc((size_t)n * sizeof(float));
    if (!fx || !fy) { free(fx); free(fy); clair_gui_fail("out of memory", NULL); }
    for (int i = 0; i < n; i++) { fx[i] = (float)((double *)xs->data)[i]; fy[i] = (float)((double *)ys->data)[i]; }
    if (mode == 1) clair_gui_fan(fx, fy, n);
    else clair_gui_path(fx, fy, n, mode == 0);
    free(fx);
    free(fy);
    return 0;
}

/*
 * V0.82: w.field(values, nx, ny, x, y, w, h, c): a grid of nx * ny values, row by row, drawn in the
 * rectangle x, y, w, h; each value (0 to 1) says how much of the color c covers its cell: the
 * pheromones of ants, the heat of a plate.  In the browser: one picture, smoothed; with SDL3: a
 * rectangle for each cell that is not empty.
 */
static int64_t clair_gui_field(ClairList values, int64_t nx, int64_t ny, double x, double y, double w, double h) {
    clair_gui_need();
    if (nx < 1 || ny < 1 || nx > 4096 || ny > 4096) clair_gui_fail("gui: w.field() needs 1 to 4096 cells across and down", NULL);
    if (!values || values->len != (size_t)(nx * ny)) clair_gui_fail("gui: w.field() needs nx * ny values, row after row", NULL);
    const double *v = (const double *)values->data;
    if (clair_web.on) {
        clair_web_field(v, (int)nx, (int)ny, (float)x, (float)y, (float)w, (float)h);
        return 0;
    }
    uint8_t r = clair_gui.cr, g = clair_gui.cg, b = clair_gui.cb, a = clair_gui.ca;
    float cw = (float)(w / (double)nx), ch = (float)(h / (double)ny);
    for (int64_t j = 0; j < ny; j++) {
        for (int64_t i = 0; i < nx; i++) {
            double t = v[j * nx + i];
            if (!(t > 0.002)) continue;
            clair_sdl.SetRenderDrawColor(clair_gui.renderer, r, g, b, (uint8_t)(a * (t < 1 ? t : 1) + 0.5));
            ClairSdlFRect cell = { (float)x + (float)i * cw, (float)y + (float)j * ch, cw, ch };
            clair_sdl.RenderFillRect(clair_gui.renderer, &cell);
        }
    }
    clair_sdl.SetRenderDrawColor(clair_gui.renderer, r, g, b, a);
    return 0;
}

static int64_t clair_gui_triangle(double x1, double y1, double x2, double y2, double x3, double y3) {
    clair_gui_need();
    float xs[3] = { (float)x1, (float)x2, (float)x3 }, ys[3] = { (float)y1, (float)y2, (float)y3 };
    clair_gui_fan(xs, ys, 3);
    return 0;
}

/* the next character of a UTF-8 text, as its glyph (? when there is none) */
static int clair_gui_glyph(const unsigned char **p) {
    const unsigned char *s = *p;
    unsigned c = *s++;
    if (c >= 0xC0) {
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
        c &= (unsigned)(0x3F >> more);
        for (int i = 0; i < more && (*s & 0xC0) == 0x80; i++) c = (c << 6) | (*s++ & 0x3F);
    } else if (c >= 0x80) {
        c = '?';
    }
    *p = s;
    if (c >= 0x20 && c < 0x7F) return (int)c - 0x20;
    if (c >= 0xA0 && c <= 0xFF) return 96 + (int)c - 0xA0;
    if (c == 0x2019) return '\'' - 0x20;
    if (c == 0x0153) return -1;                   /* oe, written as two letters */
    return '?' - 0x20;
}

static void clair_gui_add_rect(float x, float y, float w, float h) {
    if (clair_gui.nrects == clair_gui.caprects) {
        size_t cap = clair_gui.caprects ? clair_gui.caprects * 2 : 1024;
        ClairSdlFRect *r = realloc(clair_gui.rects, cap * sizeof(ClairSdlFRect));
        if (!r) clair_gui_fail("out of memory", NULL);
        clair_gui.rects = r;
        clair_gui.caprects = cap;
    }
    ClairSdlFRect *r = &clair_gui.rects[clair_gui.nrects++];
    r->x = x;
    r->y = y;
    r->w = w;
    r->h = h;
}

static void clair_gui_draw_glyph(int g, float x, float y, float k) {
    for (int row = 0; row < 8; row++) {
        unsigned bits = clair_gui_font[g][row];
        float top = roundf(y + row * k), bottom = roundf(y + (row + 1) * k);     /* whole pixels: no gaps */
        int col = 0;
        while (bits) {                            /* runs of pixels side by side: one rectangle each */
            if (!(bits & 1)) { bits >>= 1; col++; continue; }
            int start = col;
            while (bits & 1) { bits >>= 1; col++; }
            float left = roundf(x + start * k), right = roundf(x + col * k);
            clair_gui_add_rect(left, top, right - left, bottom - top);
        }
    }
}

/* text with the 8 x 8 letters (accents included); size: the height of a letter in pixels */
static int64_t clair_gui_text(const char *s, double x, double y, double size) {
    clair_gui_need();
    float k = (float)(size / 8);
    if (!(k > 0) || !s) return 0;
    clair_gui_font_read();
    clair_gui.nrects = 0;
    float cx = (float)x;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int g = clair_gui_glyph(&p);
        if (g < 0) {
            clair_gui_draw_glyph('o' - 0x20, cx, (float)y, k);
            cx += 8 * k;
            g = 'e' - 0x20;
        }
        clair_gui_draw_glyph(g, cx, (float)y, k);
        cx += 8 * k;
    }
    if (clair_gui.nrects) clair_sdl.RenderFillRects(clair_gui.renderer, clair_gui.rects, (int)clair_gui.nrects);
    return 0;
}

static double clair_gui_text_width(const char *s, double size) {
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)s; p && *p; p++) n += (*p & 0xC0) != 0x80;   /* characters, not bytes */
    for (const char *q = s; q && (q = strstr(q, "\xc5\x93")); q += 2) n++;                            /* oe: two letters */
    return (double)n * size;
}

/* gui.image(path): a PNG or BMP image, kept by the graphics card */
static int64_t clair_gui_image_load(const char *path) {
    clair_gui_need();
    if (clair_gui.nimages >= CLAIR_GUI_IMAGES) clair_gui_fail("gui: more than 1024 images", NULL);
    ClairSdlSurface *s = clair_sdl.LoadSurface ? clair_sdl.LoadSurface(path) : clair_sdl.LoadBMP(path);
    if (!s) {
        char msg[300];
        snprintf(msg, sizeof(msg), "%s (%s)", path, clair_sdl.GetError());
        clair_gui_fail("gui: cannot read the image ", msg);
    }
    void *t = clair_sdl.CreateTextureFromSurface(clair_gui.renderer, s);
    int i = clair_gui.nimages++;
    clair_gui.images[i] = t;
    clair_gui.image_w[i] = s->w;
    clair_gui.image_h[i] = s->h;
    clair_sdl.DestroySurface(s);
    if (!t) clair_gui_fail("gui: cannot keep the image ", path);
    return i + 1;
}

static int64_t clair_gui_image_size(int64_t id, int64_t what) {
    if (id < 1 || id > clair_gui.nimages) return 0;
    return what == 0 ? clair_gui.image_w[id - 1] : clair_gui.image_h[id - 1];
}

/* draws the image at x, y with the size w, h, turned by angle degrees around its center */
static int64_t clair_gui_image_draw(int64_t id, double x, double y, double w, double h, double angle) {
    clair_gui_need();
    if (id < 1 || id > clair_gui.nimages) clair_gui_fail("gui: not an image", NULL);
    ClairSdlFRect d = { (float)x, (float)y, (float)w, (float)h };
    if (angle == 0) clair_sdl.RenderTexture(clair_gui.renderer, clair_gui.images[id - 1], NULL, &d);
    else clair_sdl.RenderTextureRotated(clair_gui.renderer, clair_gui.images[id - 1], NULL, &d, angle, NULL, 0);
    return 0;
}

/*
 * V0.85: w.pixels(img, x, y, w, h): the matrix[u32] img, one color 0xRRGGBB per cell (img[y][x]), drawn at
 * once in the rectangle x, y, w, h, each cell a sharp square: falling sand, a picture computed by the
 * program.  In the browser: one command; with SDL3: one texture for each grid size, kept from one frame
 * to the next and only refilled.
 */
static int64_t clair_gui_pixels(ClairMatrix m, double x, double y, double w, double h) {
    clair_gui_need();
    if (!m || m->rows <= 0 || m->cols <= 0) return 0;
    if (m->rows > 4096 || m->cols > 4096) clair_gui_fail("gui: w.pixels() needs 1 to 4096 rows and columns", NULL);
    int cols = (int)m->cols, rows = (int)m->rows, i = 0;
    if (clair_web.on) {
        clair_web_pixels((const uint32_t *)m->data, cols, rows, (float)x, (float)y, (float)w, (float)h);
        return 0;
    }
    while (i < clair_gui.ngrids && (clair_gui.grid_w[i] != cols || clair_gui.grid_h[i] != rows)) i++;
    if (i == clair_gui.ngrids) {
        if (i == CLAIR_GUI_GRIDS) {                  /* a ninth size: the oldest texture goes */
            clair_sdl.DestroyTexture(clair_gui.grids[0]);
            memmove(clair_gui.grids, clair_gui.grids + 1, (CLAIR_GUI_GRIDS - 1) * sizeof(clair_gui.grids[0]));
            memmove(clair_gui.grid_w, clair_gui.grid_w + 1, (CLAIR_GUI_GRIDS - 1) * sizeof(int));
            memmove(clair_gui.grid_h, clair_gui.grid_h + 1, (CLAIR_GUI_GRIDS - 1) * sizeof(int));
            i = CLAIR_GUI_GRIDS - 1;
        } else clair_gui.ngrids++;
        void *t = clair_sdl.CreateTexture(clair_gui.renderer, CLAIR_SDL_PIXELFORMAT_XRGB8888, CLAIR_SDL_TEXTUREACCESS_STREAMING, cols, rows);
        if (!t) clair_gui_fail("gui: w.pixels(): cannot make the texture: ", clair_sdl.GetError());
        clair_sdl.SetTextureScaleMode(t, CLAIR_SDL_SCALEMODE_NEAREST);
        clair_gui.grids[i] = t;
        clair_gui.grid_w[i] = cols;
        clair_gui.grid_h[i] = rows;
    }
    if (!clair_sdl.UpdateTexture(clair_gui.grids[i], NULL, m->data, cols * 4))
        clair_gui_fail("gui: w.pixels(): cannot fill the texture: ", clair_sdl.GetError());
    ClairSdlFRect d = { (float)x, (float)y, (float)w, (float)h };
    clair_sdl.RenderTexture(clair_gui.renderer, clair_gui.grids[i], NULL, &d);
    return 0;
}

/* w.present(): shows the frame, waits to keep the frame rate */
static int64_t clair_gui_present(void) {
    clair_gui_need();
    clair_sdl.RenderPresent(clair_gui.renderer);
    uint64_t now = clair_sdl.GetTicksNS();
    if (clair_gui.frame_ns && now - clair_gui.last_ns < clair_gui.frame_ns && !clair_gui.stop_after) {
        clair_sdl.DelayNS(clair_gui.frame_ns - (now - clair_gui.last_ns));
        now = clair_sdl.GetTicksNS();
    }
    clair_gui.dt = clair_gui.stop_after ? 1.0 / 60 : (double)(now - clair_gui.last_ns) / 1e9;   /* the tests: always 1/60 s */
    clair_gui.last_ns = now;
    clair_gui.fps_frames++;
    if (now - clair_gui.fps_ns >= 500000000ull) {
        clair_gui.fps = clair_gui.fps_frames * 1e9 / (double)(now - clair_gui.fps_ns);
        clair_gui.fps_frames = 0;
        clair_gui.fps_ns = now;
    }
    return 0;
}

/* frames per second wanted (0: as fast as possible) */
static int64_t clair_gui_set_fps(int64_t n) {
    clair_gui.frame_ns = n > 0 ? 1000000000ull / (uint64_t)n : 0;
    return 0;
}

/* 0 the seconds of the last frame, 1 the seconds since the window opened, 2 the frames per second measured */
static double clair_gui_time(int64_t what) {
    clair_gui_need();
    if (what == 0) return clair_gui.dt;
    if (what == 1) return (double)(clair_sdl.GetTicksNS() - clair_gui.start_ns) / 1e9;
    return clair_gui.fps;
}

static int64_t clair_gui_title(const char *t) {
    clair_gui_need();
    clair_sdl.SetWindowTitle(clair_gui.window, t);
    return 0;
}

/* what is drawn so far, as a PNG (or a BMP when the name ends with .bmp) */
static int64_t clair_gui_screenshot_to(const char *path) {
    ClairSdlSurface *s = clair_sdl.RenderReadPixels(clair_gui.renderer, NULL);
    if (!s) return 0;
    size_t n = strlen(path);
    bool bmp = (n > 4 && strcasecmp(path + n - 4, ".bmp") == 0) || !clair_sdl.SavePNG;
    bool ok = bmp ? clair_sdl.SaveBMP(s, path) : clair_sdl.SavePNG(s, path);
    clair_sdl.DestroySurface(s);
    return ok;
}

static bool clair_gui_screenshot(const char *path) {
    clair_gui_need();
    return clair_gui_screenshot_to(path) != 0;
}

/* the color of a pixel drawn so far: 0 red, 1 green, 2 blue, 3 alpha (-1 outside the window) */
static int64_t clair_gui_pixel(int64_t x, int64_t y, int64_t what) {
    clair_gui_need();
    ClairSdlRect r = { (int)x, (int)y, 1, 1 };
    ClairSdlSurface *s = clair_sdl.RenderReadPixels(clair_gui.renderer, &r);
    if (!s) return -1;
    uint8_t c[4] = { 0, 0, 0, 0 };
    bool ok = clair_sdl.ReadSurfacePixel(s, 0, 0, &c[0], &c[1], &c[2], &c[3]);
    clair_sdl.DestroySurface(s);
    return ok && what >= 0 && what < 4 ? c[what] : -1;
}

/* a button: drawn, and true at the frame where it is clicked (pressed then let go on it) */
static bool clair_gui_button(const char *label, double x, double y, double w, double h) {
    clair_gui_need();
    uint64_t id = 1469598103934665603ULL;                  /* FNV-1a of the label and the place */
    for (const unsigned char *p = (const unsigned char *)label; *p; p++) id = (id ^ *p) * 1099511628211ULL;
    double place[4] = { x, y, w, h };
    const unsigned char *pb = (const unsigned char *)place;
    for (size_t i = 0; i < sizeof(place); i++) id = (id ^ pb[i]) * 1099511628211ULL;
    if (!id) id = 1;
    bool inside = clair_gui.mx >= x && clair_gui.mx < x + w && clair_gui.my >= y && clair_gui.my < y + h;
    bool down = (clair_gui.mouse_now & 1) != 0, was = (clair_gui.mouse_before & 1) != 0;
    bool clicked = false;
    if (inside && down && !was) clair_gui.active_button = id;
    if (!down && was) {
        clicked = inside && clair_gui.active_button == id;
        if (clair_gui.active_button == id) clair_gui.active_button = 0;
    }
    bool held = down && clair_gui.active_button == id;
    uint8_t r = clair_gui.cr, g = clair_gui.cg, b = clair_gui.cb, a = clair_gui.ca;
    int shade = held ? 70 : 52;
    clair_sdl.SetRenderDrawColor(clair_gui.renderer, (uint8_t)shade, (uint8_t)(shade + 6), (uint8_t)(shade + 20), 230);
    ClairSdlFRect box = { (float)x, (float)y, (float)w, (float)h };
    clair_sdl.RenderFillRect(clair_gui.renderer, &box);
    clair_sdl.SetRenderDrawColor(clair_gui.renderer, 120, 130, 155, 255);
    clair_sdl.RenderRect(clair_gui.renderer, &box);
    double size = h * 0.42 < 8 ? 8 : h * 0.42;
    double tw = clair_gui_text_width(label, size);
    if (tw > w - 8) { size = size * (w - 8) / tw; tw = clair_gui_text_width(label, size); }
    clair_sdl.SetRenderDrawColor(clair_gui.renderer, 240, 242, 248, 255);
    clair_gui_text(label, x + (w - tw) / 2, y + (h - size) / 2 + (held ? 1 : 0), size);
    clair_gui_set_color(r, g, b, a);
    return clicked;
}

/* the named colors: English and French; 0 red, 1 green, 2 blue */
static int64_t clair_gui_color_name(const char *name, int64_t what) {
    static const struct { const char *en, *fr; int r, g, b; } colors[] = {
        { "black", "noir", 0, 0, 0 }, { "white", "blanc", 255, 255, 255 }, { "red", "rouge", 230, 41, 55 },
        { "green", "vert", 0, 160, 70 }, { "blue", "bleu", 30, 100, 230 }, { "yellow", "jaune", 253, 220, 40 },
        { "orange", "orange", 255, 150, 0 }, { "purple", "violet", 140, 60, 200 }, { "pink", "rose", 255, 120, 180 },
        { "brown", "marron", 130, 85, 50 }, { "gray", "gris", 128, 128, 128 }, { "grey", "gris", 128, 128, 128 },
        { "cyan", "cyan", 0, 200, 220 }, { "magenta", "magenta", 220, 0, 200 },
        { "dark", "sombre", 16, 18, 24 }, { "light", "clair", 235, 237, 242 }, { "sky", "ciel", 110, 180, 245 }
    };
    for (size_t i = 0; i < sizeof(colors) / sizeof(colors[0]); i++) {
        if (strcasecmp(name, colors[i].en) == 0 || strcasecmp(name, colors[i].fr) == 0)
            return what == 0 ? colors[i].r : what == 1 ? colors[i].g : colors[i].b;
    }
    clair_gui_fail("gui.color(): unknown color (black/noir, white/blanc, red/rouge, green/vert, blue/bleu, "
                   "yellow/jaune, orange, purple/violet, pink/rose, brown/marron, gray/gris, cyan, magenta, "
                   "dark/sombre, light/clair, sky/ciel): ", name);
}

/* "#ffcc00" or "ffcc00": 0 red, 1 green, 2 blue */
static int64_t clair_gui_hex(const char *text, int64_t what) {
    const char *p = text[0] == '#' ? text + 1 : text;
    int v[6];
    if (strlen(p) != 6) clair_gui_fail("gui.hex() needs 6 hexadecimal digits, like \"#ffcc00\": ", text);
    for (int i = 0; i < 6; i++) {
        char c = (char)tolower((unsigned char)p[i]);
        v[i] = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v[i] < 0) clair_gui_fail("gui.hex() needs 6 hexadecimal digits, like \"#ffcc00\": ", text);
    }
    int k = (int)(what < 0 ? 0 : what > 2 ? 2 : what);
    return v[2 * k] * 16 + v[2 * k + 1];
}

/* w.close(): the window goes away; running() gives false, and gui.open can open another one */
static int64_t clair_gui_close(void) {
    if (clair_gui.open && !clair_gui.closing) {
        clair_gui.closing = 1;                     /* what is drawn after close() still has a window */
        clair_sdl.HideWindow(clair_gui.window);
    }
    clair_gui.quit = 1;
    return 0;
}
