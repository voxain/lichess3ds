/*
 * lichess3ds - an unofficial Lichess client for the Nintendo 3DS (homebrew).
 * Uses the Lichess Board API: https://lichess.org/api#tag/Board
 */
#include <3ds.h>
#include <citro2d.h>

#include <dirent.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "chess.h"
#include "engine.h"
#include "json.h"
#include "net.h"
#include "settings.h"
#include "sound.h"
#include "ui.h"

/* Main-thread stack (the .3dsx default is only 32 KB). */
u32 __stacksize__ = 0x40000;

#define TOKEN_DIR  "sdmc:/3ds/lichess3ds"
#define TOKEN_PATH TOKEN_DIR "/token.txt"
#define MAX_PLY    1024
#define MAX_INC    8
#define MAX_GAMES  32
#define MAX_KNOWN  64
#define MAX_SETS   16

/* Stream slots */
enum { TAG_EVENTS = 0, TAG_GAME = 1, TAG_WAIT = 2 };
/* Request tags */
enum {
    REQ_ACCOUNT = 10, REQ_MOVE, REQ_RESIGN, REQ_ABORT, REQ_DRAW, REQ_CHALLENGE, REQ_AI,
    REQ_PLAYING, REQ_ACCEPT, REQ_DECLINE, REQ_CANCEL, REQ_SEEK_CORR, REQ_TAKEBACK, REQ_PZ_LICHESS, REQ_PZ_CHESSCOM, REQ_PZ_SOLVE
};

typedef enum { ST_TOKEN, ST_LOADING, ST_MENU, ST_SETUP, ST_WAITING, ST_MYGAMES, ST_INCOMING, ST_SETTINGS, ST_GAME, ST_PUZZLES } State;
enum { SETUP_SEEK, SETUP_FRIEND, SETUP_AI, SETUP_TRAIN, ACTION_PUZZLE };
enum { WAIT_SEEK, WAIT_CHALLENGE, WAIT_AI, WAIT_ACCEPT, WAIT_SIMPLE };
enum { ROW_USER, ROW_LEVEL, ROW_TC, ROW_COLOR, ROW_RATED, ROW_START, ROW_BACK,
       ROW_T_RATING, ROW_T_EVAL, ROW_T_HINTS, ROW_T_BEST, ROW_T_TAKEBACK, ROW_T_RESUME };
typedef enum { MODAL_NONE, MODAL_LEAVE, MODAL_RESIGN, MODAL_QUIT, MODAL_ACCEPT_IN_GAME } ModalKind;

typedef struct { const char *label; int minutes, inc, days; } TimeCtl;

/* Board API: lobby seeks must be rapid, classical or correspondence. */
static const TimeCtl SEEK_TC[] = {
    {"10+0", 10, 0, 0}, {"10+5", 10, 5, 0}, {"15+10", 15, 10, 0}, {"30+0", 30, 0, 0},
    {"30+20", 30, 20, 0}, {"1 day / move", 0, 0, 1}, {"2 days / move", 0, 0, 2},
    {"3 days / move", 0, 0, 3}, {"5 days / move", 0, 0, 5}, {"7 days / move", 0, 0, 7},
    {"14 days / move", 0, 0, 14},
};
/* Direct challenges and AI games may also be blitz. */
static const TimeCtl CHAL_TC[] = {
    {"3+2", 3, 2, 0}, {"5+0", 5, 0, 0}, {"5+3", 5, 3, 0}, {"10+0", 10, 0, 0}, {"10+5", 10, 5, 0},
    {"15+10", 15, 10, 0}, {"30+0", 30, 0, 0}, {"30+20", 30, 20, 0}, {"1 day / move", 0, 0, 1},
    {"2 days / move", 0, 0, 2}, {"3 days / move", 0, 0, 3}, {"5 days / move", 0, 0, 5},
    {"7 days / move", 0, 0, 7}, {"14 days / move", 0, 0, 14},
};
#define N_SEEK_TC (int)(sizeof SEEK_TC / sizeof SEEK_TC[0])
#define N_CHAL_TC (int)(sizeof CHAL_TC / sizeof CHAL_TC[0])

/* Training (offline vs on-device Stockfish) */
static const TimeCtl TRAIN_TC[] = {
    {"Unlimited", 0, 0, 0}, {"5+0", 5, 0, 0}, {"10+0", 10, 0, 0}, {"10+5", 10, 5, 0}, {"15+10", 15, 10, 0},
    {"30+0", 30, 0, 0}, {"60+0", 60, 0, 0},
};
#define N_TRAIN_TC (int)(sizeof TRAIN_TC / sizeof TRAIN_TC[0])
static const int TRAIN_SKILL[10] = {0, 2, 4, 6, 8, 10, 13, 16, 18, 20};
static const int TRAIN_MS[10] = {80, 120, 180, 250, 350, 450, 600, 800, 1000, 1300};

enum { LOCAL_NONE = 0, LOCAL_TRAIN = 1, LOCAL_PUZZLE = 2 };
enum { JOB_TURN = 1, JOB_AFTER, JOB_MOVE, JOB_REVIEW };
enum { CLS_NONE, CLS_BEST, CLS_EXCELLENT, CLS_GOOD, CLS_INACCURACY, CLS_MISTAKE, CLS_BLUNDER };
static const char *CLS_NAME[] = {"", "Best move", "Excellent", "Good", "Inaccuracy", "Mistake", "Blunder"};
static const char *CLS_MARK[] = {"", "!", "", "", "?!", "?", "??"};
#define EVAL_UNKNOWN (-999999)

/* Lichess puzzle themes (API "angle" keys) */
typedef struct { const char *key, *label; } PzTheme;
static const PzTheme PZ_THEMES[] = {
    {"mix", "Healthy mix"}, {"mateIn1", "Mate in 1"}, {"mateIn2", "Mate in 2"}, {"mateIn3", "Mate in 3"},
    {"fork", "Fork"}, {"pin", "Pin"}, {"skewer", "Skewer"}, {"discoveredAttack", "Discovered attack"},
    {"hangingPiece", "Hanging piece"}, {"sacrifice", "Sacrifice"}, {"deflection", "Deflection"},
    {"attraction", "Attraction"}, {"backRankMate", "Back rank mate"}, {"promotion", "Promotion"},
    {"defensiveMove", "Defensive move"}, {"quietMove", "Quiet move"}, {"opening", "Opening"},
    {"middlegame", "Middlegame"}, {"endgame", "Endgame"}, {"rookEndgame", "Rook endgame"},
    {"pawnEndgame", "Pawn endgame"}, {"short", "Short (2 moves)"}, {"long", "Long (3+ moves)"},
};
#define N_PZ_THEMES (int)(sizeof PZ_THEMES / sizeof PZ_THEMES[0])
static const char *PZ_DIFFS[] = {"easiest", "easier", "normal", "harder", "hardest"};
static const char *PZ_DIFF_LABELS[] = {"Easiest", "Easier", "Normal", "Harder", "Hardest"};
enum { PZS_LICHESS_DAILY, PZS_CHESSCOM_DAILY, PZS_CHESSCOM_RANDOM, PZS_LICHESS_THEME, PZS_OFFLINE };
#define PZ_PACK_PATH "romfs:/puzzles.dat"

#define TRAIN_SAVE "sdmc:/3ds/lichess3ds/training.sav"

static const char *RATED_OPTS[] = {"Casual", "Rated"};
static const char *COLOR_OPTS[] = {"Random", "White", "Black"};
static const char *COLOR_KEYS[] = {"random", "white", "black"};

typedef struct { const char *name; u32 light, dark; } BoardTheme;
static const BoardTheme BOARD_THEMES[] = {
    {"Brown", 0xF0D9B5, 0xB58863}, {"Blue", 0xDEE3E6, 0x8CA2AD}, {"Green", 0xFFFFDD, 0x86A666},
    {"Purple", 0x9F90B0, 0x7D4A8D}, {"Slate", 0xDDE2E8, 0x6F8296}, {"Walnut", 0xE8C99B, 0x9A6B43},
    {"Ice", 0xE8F1F6, 0x9AB8CC},
    /* darker boards */
    {"Midnight", 0x8796AC, 0x3C4A62}, {"Charcoal", 0x9A9A9A, 0x4A4A4A}, {"Dark wood", 0xA88563, 0x5A3E2A},
    {"Forest", 0x7FA06D, 0x3E5F3A}, {"Plum", 0x9D86A6, 0x543F63}, {"Obsidian", 0x6E6E7C, 0x32323C},
};
#define N_THEMES (int)(sizeof BOARD_THEMES / sizeof BOARD_THEMES[0])

typedef struct { const char *set, *author, *license; } SetCredit;
static const SetCredit SET_CREDITS[] = {
    {"cburnett", "Colin M.L. Burnett", "GPLv2+"}, {"merida", "Armando H. Marroquin", "GPLv2+"},
    {"chessnut", "Alexis Luengas", "Apache 2.0"}, {"fantasy", "Maurizio Monge", "MIT"},
    {"celtic", "Maurizio Monge", "MIT"}, {"spatial", "Maurizio Monge", "MIT"},
    {"rhosgfx", "RhosGFX", "CC0"}, {"kiwen-suwi", "neverRare", "CC BY 4.0"},
};

typedef struct {
    char id[16], name[40], tc[32], speed[16], variant[24], your_color[12];
    int rating, rated;
} Incoming;

typedef struct {
    char id[16], opp[48], info[48];
    int my_turn;
} GameEntry;

typedef struct {
    char id[16];
    int gen, loaded;
    int my_color;             /* WHITE, BLACK or -1 when spectating */
    int flipped;
    char wname[56], bname[56];
    Position start, pos;
    char server_moves[MAX_PLY * 6];
    int server_ply;
    char pending[6];
    int pending_base;
    int ply;
    char san[MAX_PLY][12];
    Move hist[MAX_PLY];
    uint8_t hist_cap[MAX_PLY], hist_check[MAX_PLY];
    long wtime, btime;
    u64 stamp;
    char status[20], winner[8], speed[16];
    int rated, corr, over;
    int wdraw, bdraw, wtakeback, btakeback;
    int opp_gone;
    Move legal[MAX_MOVES];
    int nlegal;
    int sel, cursor, cursor_visible;
    int promo_open, promo_choice;
    Move promo_move;
    u64 reconnect_at;

    /* history browsing: -1 = live, otherwise number of plies shown */
    int view_ply, vcached;
    Position vpos;
    int new_while_browsing;

    /* animation / drag / sound bookkeeping */
    int shown_ply, suppress_anim, sounded_ply, start_sounded, lowtime_flags;

    /* local games (training / puzzles) and engine analysis */
    int local;
    long winc, binc;
    char end_reason[32];
    int job_inflight, jobq[6], jobq_n;
    int eval_cp[MAX_PLY + 1];          /* white's view, EVAL_UNKNOWN if not analysed */
    char best[MAX_PLY + 1][6];         /* engine's best move in the position after ply i */
    uint8_t cls[MAX_PLY];              /* classification of move i */
    int fb_ply;                        /* move with fresh coach feedback, -1 none */
    int hint_level, hint_ply, hints_used;
    int reviewing, reviewed, review_counts[2][7];
    float accuracy[2];                 /* per side, after review; <0 unknown */
    int pz_submitted;
    char pz_sol[40][6];
    int pz_n, pz_idx, pz_errors, pz_shown, pz_auto;
    u64 pz_reply_at;
    char pz_title[64], pz_info[96];
    struct { int active, from, to, pc, from2, to2, pc2; u64 t0; int dur; } anim;
    struct { int active, from, moved, was_selected; float x, y, sx, sy; } drag;
} Game;

static struct {
    State state, prev_state;
    ModalKind modal;
    char token[128];
    char my_id[48], my_name[48];
    char toast[200];
    u64 toast_until;
    char error[200];
    int menu_sel;

    int setup_kind, row_sel, last_action;
    int set_sel, set_scroll;

    int wait_kind, wait_gen;
    u64 wait_deadline, wait_started;
    char wait_text[200], chal_id[16];

    int ev_gen;
    u64 ev_connected_at, ev_reconnect_at;
    char known[MAX_KNOWN][16];
    int nknown;

    Incoming inc[MAX_INC];
    int ninc;

    GameEntry games[MAX_GAMES];
    int ngames, games_loading, games_sel, my_turn_count;
    u64 playing_fetched;

    Game game;
    int game_seq;
    int quit;
    int sleep_blocked;
    u64 rep_start, rep_last;
    int setup_scroll;
    int pz_loading, pz_source, pz_sel, pz_noauth_retry, pz_scroll;
    char pz_error[96];
    int offline; /* no Lichess session: only training, offline puzzles and settings */
} A;

/* Saved puzzle so Retry can restart it */
static struct {
    Position start;
    char setup[6];
    char sol[40][6];
    int n;
    char title[64], info[96];
    int source;
    char id[16], angle[24];
} g_pz;

static C2D_SpriteSheet g_pieces;  /* current piece set; NULL -> fallback discs */
static C2D_SpriteSheet g_splash;
static u64 g_splash_until;
static char g_sets[MAX_SETS][24];
static int g_nsets;

/* ======================================================================== */
/* Utilities                                                                 */
/* ======================================================================== */

static u64 now_ms(void) { return osGetTime(); }
static void copy(char *dst, size_t n, const char *src) { snprintf(dst, n, "%s", src ? src : ""); }
static u32 hexc(u32 rgb, u8 a) { return C2D_Color32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, a); }

static void toast(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(A.toast, sizeof A.toast, fmt, ap);
    va_end(ap);
    A.toast_until = now_ms() + 3500;
}

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    size_t i = 0;
    while (s[i] == ' ' || s[i] == '\t') i++;
    if (i) memmove(s, s + i, strlen(s + i) + 1);
}

static int load_token(void)
{
    FILE *f = fopen(TOKEN_PATH, "r");
    if (!f) return 0;
    char buf[128] = "";
    if (!fgets(buf, sizeof buf, f)) buf[0] = 0;
    fclose(f);
    trim(buf);
    copy(A.token, sizeof A.token, buf);
    return A.token[0] != 0;
}

static int save_token(const char *t)
{
    mkdir("sdmc:/3ds", 0777);
    mkdir(TOKEN_DIR, 0777);
    FILE *f = fopen(TOKEN_PATH, "w");
    if (!f) return 0;
    fprintf(f, "%s\n", t);
    fclose(f);
    return 1;
}

static int is_ok(long code) { return code >= 200 && code < 300; }

static void http_error(const Msg *m, char *out, size_t n)
{
    if (m->code < 0) { snprintf(out, n, "Network error: %s", m->data ? m->data : "unknown"); return; }
    JNode *j = json_parse(m->data);
    JNode *e = json_get(j, "error");
    if (e && e->type == J_STR) snprintf(out, n, "%s", e->str);
    else if (e && e->type == J_OBJ && e->child) {
        JNode *c = e->child;
        const char *msg = (c->type == J_ARR && c->child && c->child->type == J_STR) ? c->child->str
                        : (c->type == J_STR ? c->str : "invalid request");
        snprintf(out, n, "%s: %s", c->key ? c->key : "error", msg);
    } else if (m->code == 401) snprintf(out, n, "Token rejected (401). Check its scopes.");
    else if (m->code == 429) snprintf(out, n, "Rate limited by Lichess (429). Wait a minute.");
    else snprintf(out, n, "HTTP error %ld", m->code);
    json_free(j);
}

static int valid_username(const char *s)
{
    size_t n = strlen(s);
    if (n < 2 || n > 30) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

static int valid_id(const char *s)
{
    size_t n = strlen(s);
    if (n < 4 || n > 12) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
    }
    return 1;
}

static int keyboard(const char *hint, const char *initial, char *out, size_t n)
{
    static SwkbdState kb; /* static: keep the applet state off the stack */
    static char buf[128];
    memset(&kb, 0, sizeof kb);
    memset(buf, 0, sizeof buf);
    int maxlen = (int)n - 1;
    if (maxlen > (int)sizeof buf - 1) maxlen = (int)sizeof buf - 1;
    applog("keyboard: open");
    swkbdInit(&kb, SWKBD_TYPE_WESTERN, 2, maxlen);
    swkbdSetHintText(&kb, hint);
    if (initial && initial[0]) swkbdSetInitialText(&kb, initial);
    swkbdSetValidation(&kb, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    SwkbdButton b = swkbdInputText(&kb, buf, sizeof buf);
    applog("keyboard: button %d, %u chars", (int)b, (unsigned)strlen(buf));
    if (b != SWKBD_BUTTON_CONFIRM) return 0;
    trim(buf);
    if (!buf[0]) return 0;
    copy(out, n, buf);
    return 1;
}

static void fmt_clock(long ms, char *out, size_t n)
{
    if (ms < 0) ms = 0;
    long s = ms / 1000;
    if (ms < 10000) snprintf(out, n, "%ld.%ld", s, (ms % 1000) / 100);
    else if (s >= 3600) snprintf(out, n, "%ld:%02ld:%02ld", s / 3600, (s / 60) % 60, s % 60);
    else snprintf(out, n, "%ld:%02ld", s / 60, s % 60);
}

static int count_tokens(const char *s)
{
    int n = 0, in = 0;
    for (; *s; s++) {
        if (*s == ' ') in = 0;
        else if (!in) { in = 1; n++; }
    }
    return n;
}

static int known_game(const char *id)
{
    for (int i = 0; i < A.nknown && i < MAX_KNOWN; i++)
        if (!strcmp(A.known[i], id)) return 1;
    return 0;
}

static void remember_game(const char *id)
{
    if (known_game(id)) return;
    copy(A.known[A.nknown % MAX_KNOWN], 16, id);
    A.nknown++;
}

/* Key that fires on press and then repeats while held. */
static int repeat_key(u32 kd, u32 kh, u32 key)
{
    u64 t = now_ms();
    if (kd & key) { A.rep_start = t; A.rep_last = t; return 1; }
    if ((kh & key) && t - A.rep_start > 350 && t - A.rep_last > 70) { A.rep_last = t; return 1; }
    return 0;
}

/* ======================================================================== */
/* Piece sets                                                                */
/* ======================================================================== */

static void discover_piece_sets(void)
{
    g_nsets = 0;
    DIR *d = opendir("romfs:/gfx");
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && g_nsets < MAX_SETS) {
        size_t n = strlen(e->d_name);
        if (n > 11 && !strncmp(e->d_name, "pieces_", 7) && !strcmp(e->d_name + n - 4, ".t3x")) {
            size_t len = n - 11;
            if (len >= sizeof g_sets[0]) continue;
            memcpy(g_sets[g_nsets], e->d_name + 7, len);
            g_sets[g_nsets][len] = 0;
            g_nsets++;
        }
    }
    closedir(d);
    /* alphabetical, with the Lichess default first */
    for (int i = 0; i < g_nsets; i++)
        for (int j = i + 1; j < g_nsets; j++) {
            int swap = strcmp(g_sets[j], "cburnett") == 0 ||
                       (strcmp(g_sets[i], "cburnett") && strcmp(g_sets[i], g_sets[j]) > 0);
            if (swap) { char t[24]; memcpy(t, g_sets[i], 24); memcpy(g_sets[i], g_sets[j], 24); memcpy(g_sets[j], t, 24); }
        }
}

static void load_piece_set(const char *name)
{
    if (g_pieces) { C2D_SpriteSheetFree(g_pieces); g_pieces = NULL; }
    char path[64];
    snprintf(path, sizeof path, "romfs:/gfx/pieces_%s.t3x", name);
    g_pieces = C2D_SpriteSheetLoad(path);
    if (!g_pieces && strcmp(name, "cburnett")) {
        g_pieces = C2D_SpriteSheetLoad("romfs:/gfx/pieces_cburnett.t3x");
        if (g_pieces) copy(S.piece_set, sizeof S.piece_set, "cburnett");
    }
    applog("piece set %s: %s", name, g_pieces ? "ok" : "missing");
}

static int current_set_index(void)
{
    for (int i = 0; i < g_nsets; i++) if (!strcmp(g_sets[i], S.piece_set)) return i;
    return 0;
}

static const SetCredit *set_credit(const char *set)
{
    for (size_t i = 0; i < sizeof SET_CREDITS / sizeof SET_CREDITS[0]; i++)
        if (!strcmp(SET_CREDITS[i].set, set)) return &SET_CREDITS[i];
    return NULL;
}

static const BoardTheme *theme(void) { return &BOARD_THEMES[S.board_theme % N_THEMES]; }

/* ======================================================================== */
/* Lichess flows                                                             */
/* ======================================================================== */

static void open_mygames(void);

static void go_menu(void)
{
    A.state = ST_MENU;
    if (A.my_id[0] && now_ms() - A.playing_fetched > 30000) {
        A.playing_fetched = now_ms();
        net_request(REQ_PLAYING, 1, "GET", "/api/account/playing?nb=30", NULL); /* gen 1 = badge refresh */
    }
}

static void start_events(void)
{
    A.ev_gen = net_stream_start(TAG_EVENTS, "GET", "/api/stream/event", NULL);
    A.ev_connected_at = now_ms();
    A.ev_reconnect_at = 0;
}

static void start_loading(void)
{
    applog("loading: GET /api/account");
    A.error[0] = 0;
    A.state = ST_LOADING;
    net_set_token(A.token);
    net_request(REQ_ACCOUNT, 0, "GET", "/api/account", NULL);
}

static int menu_needs_lichess(int i);

/* Offline mode: no Lichess session. Training, the offline puzzle pack and settings still work;
 * web puzzles too if there is a connection. */
static void go_offline(const char *why)
{
    applog("offline mode: %s", why ? why : "chosen");
    A.offline = 1;
    A.error[0] = 0;
    A.my_id[0] = A.my_name[0] = 0;
    A.my_turn_count = A.ninc = 0;
    if (menu_needs_lichess(A.menu_sel)) A.menu_sel = 3; /* MI_TRAIN */
    go_menu();
    if (why) toast("%s", why);
}

static void start_waiting(int kind, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(A.wait_text, sizeof A.wait_text, fmt, ap);
    va_end(ap);
    A.wait_kind = kind;
    A.wait_deadline = 0;
    A.wait_started = now_ms();
    A.state = ST_WAITING;
}

static void game_stream_connect(void)
{
    char path[96];
    snprintf(path, sizeof path, "/api/board/game/stream/%s", A.game.id);
    A.game.gen = net_stream_start(TAG_GAME, "GET", path, NULL);
    A.game.reconnect_at = 0;
}

static void enter_game(const char *id)
{
    if (!valid_id(id)) { toast("Bad game id"); return; }
    if (A.state == ST_GAME && !strcmp(A.game.id, id)) return;
    net_stream_stop(TAG_WAIT);
    memset(&A.game, 0, sizeof A.game);
    copy(A.game.id, sizeof A.game.id, id);
    A.game.sel = -1;
    A.game.my_color = -1;
    A.game.view_ply = -1;
    A.game.vcached = -1;
    A.game.cursor = SQ(4, 1);
    pos_startpos(&A.game.start);
    A.game.pos = A.game.start;
    A.game_seq++;
    A.modal = MODAL_NONE;
    remember_game(id);
    game_stream_connect();
    net_warm_up();
    A.state = ST_GAME;
}

static void job_clear(void);

static void save_training(void);

static void leave_game(void)
{
    net_stream_stop(TAG_GAME);
    job_clear();
    if (A.game.local == LOCAL_TRAIN) save_training();
    A.game.local = LOCAL_NONE;
    A.game.id[0] = 0;
    A.modal = MODAL_NONE;
    A.playing_fetched = 0;
    go_menu();
}

static void start_seek(void)
{
    if (S.seek_tc >= N_SEEK_TC) S.seek_tc = 0;
    const TimeCtl *tc = &SEEK_TC[S.seek_tc];
    const char *rated = S.rated ? "true" : "false";
    char body[160];
    A.last_action = SETUP_SEEK;
    settings_save();
    if (tc->days) {
        snprintf(body, sizeof body, "rated=%s&days=%d&variant=standard", rated, tc->days);
        net_request(REQ_SEEK_CORR, 0, "POST", "/api/board/seek", body);
        start_waiting(WAIT_SIMPLE, "Posting correspondence seek (%s)", tc->label);
    } else {
        snprintf(body, sizeof body, "rated=%s&time=%d&increment=%d&variant=standard", rated, tc->minutes, tc->inc);
        A.wait_gen = net_stream_start(TAG_WAIT, "POST", "/api/board/seek", body);
        start_waiting(WAIT_SEEK, "Looking for an opponent\n%s, %s", tc->label, RATED_OPTS[S.rated]);
    }
}

static void start_friend_challenge(void)
{
    if (!valid_username(S.friend_name)) { toast("Enter a valid Lichess username first"); sound_play(SND_ERROR); return; }
    if (!strcasecmp(S.friend_name, A.my_id)) { toast("You can't challenge yourself"); sound_play(SND_ERROR); return; }
    if (S.chal_tc >= N_CHAL_TC) S.chal_tc = 0;
    const TimeCtl *tc = &CHAL_TC[S.chal_tc];
    const char *rated = S.rated ? "true" : "false";
    char body[200], path[96];
    snprintf(path, sizeof path, "/api/challenge/%s", S.friend_name);
    A.chal_id[0] = 0;
    A.last_action = SETUP_FRIEND;
    settings_save();
    if (tc->days) {
        snprintf(body, sizeof body, "rated=%s&days=%d&color=%s&variant=standard", rated, tc->days, COLOR_KEYS[S.color]);
        net_request(REQ_CHALLENGE, 0, "POST", path, body);
        start_waiting(WAIT_SIMPLE, "Sending challenge to %s", S.friend_name);
    } else {
        snprintf(body, sizeof body, "rated=%s&clock.limit=%d&clock.increment=%d&color=%s&variant=standard&keepAliveStream=true",
                 rated, tc->minutes * 60, tc->inc, COLOR_KEYS[S.color]);
        A.wait_gen = net_stream_start(TAG_WAIT, "POST", path, body);
        start_waiting(WAIT_CHALLENGE, "Waiting for %s to accept\n%s, %s", S.friend_name, tc->label, RATED_OPTS[S.rated]);
    }
}

static void start_ai(void)
{
    if (S.chal_tc >= N_CHAL_TC) S.chal_tc = 0;
    const TimeCtl *tc = &CHAL_TC[S.chal_tc];
    char body[200];
    A.last_action = SETUP_AI;
    settings_save();
    if (tc->days)
        snprintf(body, sizeof body, "level=%d&days=%d&color=%s&variant=standard", S.ai_level + 1, tc->days, COLOR_KEYS[S.color]);
    else
        snprintf(body, sizeof body, "level=%d&clock.limit=%d&clock.increment=%d&color=%s&variant=standard",
                 S.ai_level + 1, tc->minutes * 60, tc->inc, COLOR_KEYS[S.color]);
    net_request(REQ_AI, 0, "POST", "/api/challenge/ai", body);
    start_waiting(WAIT_AI, "Starting a game against\nStockfish level %d", S.ai_level + 1);
}

static void start_training(void);
static void start_puzzle_from_saved(void);
static void fetch_puzzle(int source);
static int wifi_up(void);
static int g_net_ok, g_ac_ok;

static void play_again(void)
{
    net_stream_stop(TAG_GAME);
    A.game.id[0] = 0;
    if (A.last_action == SETUP_SEEK) start_seek();
    else if (A.last_action == SETUP_FRIEND) start_friend_challenge();
    else if (A.last_action == SETUP_AI) start_ai();
    else if (A.last_action == SETUP_TRAIN) start_training();
    else if (A.last_action == ACTION_PUZZLE) start_puzzle_from_saved();
    else go_menu();
}

static void cancel_waiting(void)
{
    if (A.wait_kind == WAIT_CHALLENGE && A.chal_id[0]) {
        char path[96];
        snprintf(path, sizeof path, "/api/challenge/%s/cancel", A.chal_id);
        net_request(REQ_CANCEL, 0, "POST", path, NULL);
    }
    net_stream_stop(TAG_WAIT); /* closing a seek stream cancels the seek */
    go_menu();
    toast("Cancelled");
}

static void remove_incoming(const char *id)
{
    for (int i = 0; i < A.ninc; i++) {
        if (!strcmp(A.inc[i].id, id)) {
            memmove(&A.inc[i], &A.inc[i + 1], (size_t)(A.ninc - i - 1) * sizeof A.inc[0]);
            A.ninc--;
            return;
        }
    }
}

static int game_is_live(void)
{
    return A.game.id[0] && A.game.loaded && !A.game.over && A.game.my_color >= 0;
}

static void back_from_incoming(void)
{
    A.state = (A.prev_state == ST_GAME && A.game.id[0]) ? ST_GAME : ST_MENU;
}

static void do_accept_incoming(void)
{
    if (!A.ninc) return;
    Incoming *c = &A.inc[0];
    char path[96];
    snprintf(path, sizeof path, "/api/challenge/%s/accept", c->id);
    net_request(REQ_ACCEPT, 0, "POST", path, NULL);
    copy(A.chal_id, sizeof A.chal_id, c->id);
    if (A.game.id[0]) { net_stream_stop(TAG_GAME); A.game.id[0] = 0; }
    start_waiting(WAIT_ACCEPT, "Accepting challenge from %s", c->name);
    remove_incoming(A.chal_id);
}

static void accept_incoming(void)
{
    if (!A.ninc) return;
    if (game_is_live()) { A.modal = MODAL_ACCEPT_IN_GAME; return; }
    do_accept_incoming();
}

static void decline_incoming(void)
{
    if (!A.ninc) return;
    char path[96];
    snprintf(path, sizeof path, "/api/challenge/%s/decline", A.inc[0].id);
    net_request(REQ_DECLINE, 0, "POST", path, "reason=generic");
    toast("Declined challenge from %s", A.inc[0].name);
    remove_incoming(A.inc[0].id);
    if (!A.ninc && A.state == ST_INCOMING) back_from_incoming();
}

static void open_incoming(void)
{
    if (!A.ninc) { toast("No incoming challenges"); return; }
    if (A.state != ST_INCOMING) A.prev_state = A.state;
    A.state = ST_INCOMING;
}

static void open_mygames(void)
{
    A.state = ST_MYGAMES;
    A.games_loading = 1;
    A.games_sel = 0;
    A.playing_fetched = now_ms();
    net_request(REQ_PLAYING, 0, "GET", "/api/account/playing?nb=30", NULL);
}

/* ======================================================================== */
/* Game state                                                                */
/* ======================================================================== */

static void game_rebuild(void)
{
    Game *g = &A.game;
    int prev_ply = g->ply;
    g->pos = g->start;
    g->ply = 0;
    static char all[sizeof g->server_moves + 8]; /* static: keep it off the main stack */
    snprintf(all, sizeof all, "%s%s%s", g->server_moves, (g->pending[0] && g->server_moves[0]) ? " " : "", g->pending);
    char *save = NULL;
    for (char *tok = strtok_r(all, " ", &save); tok; tok = strtok_r(NULL, " ", &save)) {
        Move m;
        if (g->ply >= MAX_PLY || !parse_uci(&g->pos, tok, &m)) {
            if (g->pending[0] && !strcmp(tok, g->pending)) g->pending[0] = 0;
            break;
        }
        int cap = g->pos.sq[m.to] != 0 || (PTYPE(g->pos.sq[m.from]) == PAWN && m.to == g->pos.ep);
        move_to_san(&g->pos, m, g->san[g->ply]);
        make_move(&g->pos, m);
        g->hist[g->ply] = m;
        g->hist_cap[g->ply] = (uint8_t)cap;
        g->hist_check[g->ply] = (uint8_t)in_check(&g->pos, g->pos.side);
        g->ply++;
    }
    g->nlegal = gen_legal(&g->pos, g->legal);
    g->vcached = -1;
    if (g->view_ply >= g->ply) g->view_ply = -1;
    if (g->view_ply >= 0 && g->ply > prev_ply) g->new_while_browsing = 1;
    if (g->sel >= 0) {
        int pc = g->pos.sq[g->sel];
        if (!pc || (int)PCOLOR(pc) != g->my_color) g->sel = -1;
    }

    /* Sound for a newly played move (not when the game first loads). */
    if (g->loaded && g->ply > g->sounded_ply && g->ply > 0) {
        int i = g->ply - 1;
        sound_play(g->hist_cap[i] ? SND_CAPTURE : SND_MOVE);
        if (g->hist_check[i]) sound_play(SND_CHECK);
    } else if (g->loaded && g->ply < g->sounded_ply) {
        sound_play(SND_CLICK); /* takeback */
    }
    g->sounded_ply = g->ply;
}

static int game_my_turn(void)
{
    Game *g = &A.game;
    return g->loaded && !g->over && g->my_color >= 0 && g->pos.side == g->my_color && !g->pending[0] &&
           !g->pz_reply_at;
}

static int disp_ply(void)
{
    Game *g = &A.game;
    return (g->view_ply < 0 || g->view_ply >= g->ply) ? g->ply : g->view_ply;
}

static const Position *view_pos(void)
{
    Game *g = &A.game;
    int d = disp_ply();
    if (d == g->ply) return &g->pos;
    if (g->vcached != d) {
        g->vpos = g->start;
        for (int i = 0; i < d; i++) make_move(&g->vpos, g->hist[i]);
        g->vcached = d;
    }
    return &g->vpos;
}

static void game_apply_state(const JNode *st)
{
    Game *g = &A.game;
    if (!st) return;
    int was_over = g->over;
    copy(g->server_moves, sizeof g->server_moves, json_str(st, "moves", ""));
    g->server_ply = count_tokens(g->server_moves);
    g->wtime = (long)json_num(st, "wtime", 0);
    g->btime = (long)json_num(st, "btime", 0);
    g->stamp = now_ms();
    copy(g->status, sizeof g->status, json_str(st, "status", "started"));
    copy(g->winner, sizeof g->winner, json_str(st, "winner", ""));
    g->wdraw = json_bool(st, "wdraw", 0);
    g->bdraw = json_bool(st, "bdraw", 0);
    g->wtakeback = json_bool(st, "wtakeback", 0);
    g->btakeback = json_bool(st, "btakeback", 0);
    if (g->pending[0] && g->server_ply > g->pending_base) g->pending[0] = 0;
    g->over = strcmp(g->status, "started") && strcmp(g->status, "created");
    if (g->over) { g->sel = -1; g->promo_open = 0; g->pending[0] = 0; g->opp_gone = 0; g->drag.active = 0; }
    game_rebuild();
    if (g->over && !was_over && g->loaded) {
        sound_play(SND_END);
        if (A.modal == MODAL_RESIGN || A.modal == MODAL_LEAVE) A.modal = MODAL_NONE;
    }
}

static void player_label(const JNode *p, char *out, size_t n)
{
    if (!p) { copy(out, n, "?"); return; }
    if (json_has(p, "aiLevel")) { snprintf(out, n, "Stockfish level %d", (int)json_num(p, "aiLevel", 0)); return; }
    const char *name = json_str(p, "name", json_str(p, "id", "Anonymous"));
    const char *title = json_str(p, "title", NULL);
    int rating = (int)json_num(p, "rating", 0);
    char r[24] = "";
    if (rating) snprintf(r, sizeof r, " (%d%s)", rating, json_bool(p, "provisional", 0) ? "?" : "");
    snprintf(out, n, "%s%s%s%s", title ? title : "", title ? " " : "", name, r);
}

static void handle_game_line(JNode *j)
{
    Game *g = &A.game;
    const char *type = json_str(j, "type", "");
    if (json_has(j, "error")) { toast("Game: %s", json_str(j, "error", "error")); return; }
    if (!strcmp(type, "gameFull")) {
        int first = !g->loaded;
        JNode *w = json_get(j, "white"), *b = json_get(j, "black");
        player_label(w, g->wname, sizeof g->wname);
        player_label(b, g->bname, sizeof g->bname);
        g->my_color = -1;
        if (w && !strcasecmp(json_str(w, "id", ""), A.my_id)) g->my_color = WHITE;
        else if (b && !strcasecmp(json_str(b, "id", ""), A.my_id)) g->my_color = BLACK;
        if (first) g->flipped = (g->my_color == BLACK);
        const char *fen = json_str(j, "initialFen", "startpos");
        if (!strcmp(fen, "startpos") || !pos_from_fen(&g->start, fen)) pos_startpos(&g->start);
        copy(g->speed, sizeof g->speed, json_str(j, "speed", ""));
        g->corr = !strcmp(g->speed, "correspondence") || !strcmp(g->speed, "unlimited");
        g->rated = json_bool(j, "rated", 0);
        const char *vk = json_str(json_get(j, "variant"), "key", "standard");
        if (strcmp(vk, "standard") && strcmp(vk, "fromPosition")) toast("Variant '%s' is not supported", vk);
        game_apply_state(json_get(j, "state"));
        if (first) {
            g->loaded = 1;
            g->shown_ply = g->ply;
            g->sounded_ply = g->ply;
            if (!g->over && g->ply < 2 && !g->start_sounded) { sound_play(SND_START); g->start_sounded = 1; }
            if (g->my_color >= 0) {
                int k = king_square(&g->pos, g->my_color);
                if (k >= 0) g->cursor = k;
            }
        }
    } else if (!strcmp(type, "gameState")) {
        game_apply_state(j);
    } else if (!strcmp(type, "chatLine")) {
        if (!strcmp(json_str(j, "room", "player"), "player"))
            toast("%s: %s", json_str(j, "username", "?"), json_str(j, "text", ""));
    } else if (!strcmp(type, "opponentGone")) {
        g->opp_gone = json_bool(j, "gone", 0);
    }
}

static void train_user_move(Move m, int dragged);
static void puzzle_try(Move m, int dragged);

static void send_move(Move m, int dragged)
{
    Game *g = &A.game;
    if (g->local == LOCAL_TRAIN) { train_user_move(m, dragged); return; }
    if (g->local == LOCAL_PUZZLE) { puzzle_try(m, dragged); return; }
    char uci[6], path[96];
    move_to_uci(m, uci);
    copy(g->pending, sizeof g->pending, uci);
    g->pending_base = g->server_ply;
    g->sel = -1;
    g->suppress_anim = dragged; /* a dragged piece is already where it belongs */
    game_rebuild();
    snprintf(path, sizeof path, "/api/board/game/%s/move/%s", g->id, uci);
    net_request(REQ_MOVE, A.game_seq, "POST", path, NULL);
}

static void game_action(int tag, const char *what)
{
    char path[96];
    snprintf(path, sizeof path, "/api/board/game/%s/%s", A.game.id, what);
    net_request(tag, A.game_seq, "POST", path, NULL);
}

static void view_step(int delta)
{
    Game *g = &A.game;
    if (!g->loaded) return;
    int d = disp_ply() + delta;
    if (d < 0) d = 0;
    if (d > g->ply) d = g->ply;
    if (d == disp_ply()) return;
    g->view_ply = (d == g->ply) ? -1 : d;
    if (g->view_ply < 0) g->new_while_browsing = 0;
    g->sel = -1;
    g->drag.active = 0;
    if (delta > 0 && d > 0) sound_play(g->hist_cap[d - 1] ? SND_CAPTURE : SND_MOVE);
    else sound_play(SND_CLICK);
}

static void view_live(void)
{
    Game *g = &A.game;
    if (g->view_ply < 0) return;
    g->view_ply = -1;
    g->new_while_browsing = 0;
    g->suppress_anim = 1;
    sound_play(SND_CLICK);
}

/* ======================================================================== */
/* Local games: training vs on-device Stockfish, puzzles, engine review       */
/* ======================================================================== */

static int side_at(int ply) { return (A.game.start.side + ply) & 1; }

static void pos_at(int ply, Position *out)
{
    Game *g = &A.game;
    *out = g->start;
    for (int i = 0; i < ply && i < g->ply; i++) make_move(out, g->hist[i]);
}

static float win_pct(int white_cp)
{
    if (white_cp > 2500) white_cp = 2500;   /* also squashes mate scores */
    if (white_cp < -2500) white_cp = -2500;
    return 50.0f + 50.0f * (2.0f / (1.0f + expf(-0.00368208f * white_cp)) - 1.0f);
}

static void eval_text(int white_cp, char *out, size_t n)
{
    if (white_cp == EVAL_UNKNOWN) { copy(out, n, "..."); return; }
    if (white_cp >= 9000) snprintf(out, n, "#%d", (10000 - white_cp + 9) / 10);
    else if (white_cp <= -9000) snprintf(out, n, "#-%d", (10000 + white_cp + 9) / 10);
    else snprintf(out, n, "%+.1f", white_cp / 100.0f);
}

/* Latest known evaluation at or before ply d. */
static int eval_at(int d)
{
    Game *g = &A.game;
    for (int i = d; i >= 0; i--) if (g->eval_cp[i] != EVAL_UNKNOWN) return g->eval_cp[i];
    return EVAL_UNKNOWN;
}

static void analysis_reset(void)
{
    Game *g = &A.game;
    for (int i = 0; i <= MAX_PLY; i++) { g->eval_cp[i] = EVAL_UNKNOWN; g->best[i][0] = 0; }
    memset(g->cls, 0, sizeof g->cls);
    memset(g->review_counts, 0, sizeof g->review_counts);
    g->fb_ply = -1;
    g->reviewing = g->reviewed = 0;
}

static void job_push(int kind, int ply)
{
    Game *g = &A.game;
    if (g->jobq_n < (int)(sizeof g->jobq / sizeof g->jobq[0])) g->jobq[g->jobq_n++] = (kind << 16) | ply;
}

static void job_clear(void)
{
    Game *g = &A.game;
    g->jobq_n = 0;
    if (g->job_inflight) { engine_cancel(); g->job_inflight = 0; }
}

static void job_dispatch(void)
{
    Game *g = &A.game;
    while (!g->job_inflight && g->jobq_n && engine_ready()) {
        int tag = g->jobq[0];
        memmove(g->jobq, g->jobq + 1, (size_t)(--g->jobq_n) * sizeof g->jobq[0]);
        int kind = tag >> 16, ply = tag & 0xFFFF;
        if (ply > g->ply) continue;
        if (kind == JOB_MOVE && (ply != g->ply || g->over)) continue;
        Position q;
        pos_at(ply, &q);
        char fen[100];
        pos_to_fen(&q, fen, sizeof fen);
        int ms = 1500, skill = 20;
        if (kind == JOB_AFTER) ms = 500;
        else if (kind == JOB_REVIEW) ms = 350;
        else if (kind == JOB_MOVE) { ms = TRAIN_MS[S.train_level]; skill = TRAIN_SKILL[S.train_level]; }
        engine_go(fen, ms, skill, tag | ((A.game_seq & 0x7F) << 24));
        g->job_inflight = 1;
    }
}

/* Rates move i from the evaluations before and after it. */
static void classify(int i, int feedback)
{
    Game *g = &A.game;
    if (i < 0 || i >= g->ply) return;
    int a = g->eval_cp[i], b = g->eval_cp[i + 1];
    if (a == EVAL_UNKNOWN || b == EVAL_UNKNOWN) return;
    int mover = side_at(i);
    float loss = mover == WHITE ? win_pct(a) - win_pct(b) : win_pct(b) - win_pct(a);
    char u[6];
    move_to_uci(g->hist[i], u);
    int c;
    if (g->best[i][0] && !strcmp(u, g->best[i])) c = CLS_BEST;
    else if (loss < 2) c = CLS_EXCELLENT;
    else if (loss < 5) c = CLS_GOOD;
    else if (loss < 10) c = CLS_INACCURACY;
    else if (loss < 15) c = CLS_MISTAKE;
    else c = CLS_BLUNDER;
    g->cls[i] = (uint8_t)c;
    if (feedback && g->local == LOCAL_TRAIN && S.train_rating && mover == g->my_color) {
        g->fb_ply = i;
        if (c >= CLS_MISTAKE) sound_play(SND_ERROR);
    }
}

static void local_check_end(void)
{
    Game *g = &A.game;
    const char *st = NULL, *why = "";
    if (!g->nlegal) {
        if (in_check(&g->pos, g->pos.side)) { st = "mate"; copy(g->winner, sizeof g->winner, g->pos.side == WHITE ? "black" : "white"); }
        else { st = "stalemate"; why = "Stalemate"; }
    } else if (is_insufficient_material(&g->pos)) { st = "draw"; why = "Insufficient material"; }
    else if (g->pos.halfmove >= 100) { st = "draw"; why = "50-move rule"; }
    else {
        /* threefold repetition */
        Position q = g->start;
        int reps = 0;
        for (int i = 0; i <= g->ply; i++) {
            if (i) make_move(&q, g->hist[i - 1]);
            if (q.side == g->pos.side && q.castle == g->pos.castle && q.ep == g->pos.ep && !memcmp(q.sq, g->pos.sq, 64)) reps++;
        }
        if (reps >= 3) { st = "draw"; why = "Threefold repetition"; }
    }
    if (!st) return;
    copy(g->status, sizeof g->status, st);
    copy(g->end_reason, sizeof g->end_reason, why);
    g->over = 1;
    g->sel = -1;
    job_clear();
    sound_play(SND_END);
}

/* Applies a move in a local game (clock, move list, end detection). */
static void local_play(Move m, int dragged)
{
    Game *g = &A.game;
    char uci[6];
    move_to_uci(m, uci);
    if (!g->corr) {
        if (g->ply >= 2) {
            long el = (long)(now_ms() - g->stamp);
            if (g->pos.side == WHITE) g->wtime = g->wtime - el + g->winc;
            else g->btime = g->btime - el + g->binc;
        }
        g->stamp = now_ms();
    }
    size_t len = strlen(g->server_moves);
    if (len + 7 < sizeof g->server_moves) {
        snprintf(g->server_moves + len, sizeof g->server_moves - len, "%s%s", len ? " " : "", uci);
        g->server_ply++;
    }
    g->suppress_anim = dragged;
    g->sel = -1;
    g->hint_level = 0;
    game_rebuild();
    if (g->local == LOCAL_TRAIN) { local_check_end(); save_training(); }
}

/* Unfinished training games are kept on the SD card so they can be resumed. */
static void save_training(void)
{
    Game *g = &A.game;
    if (g->local != LOCAL_TRAIN) return;
    if (g->over || !g->ply) { remove(TRAIN_SAVE); return; }
    mkdir("sdmc:/3ds", 0777);
    mkdir(TOKEN_DIR, 0777);
    FILE *f = fopen(TRAIN_SAVE, "w");
    if (!f) return;
    long wt = g->wtime, bt = g->btime;
    if (!g->corr && g->ply >= 2) {           /* charge the side to move for time already used */
        long el = (long)(now_ms() - g->stamp);
        if (g->pos.side == WHITE) wt -= el; else bt -= el;
    }
    fprintf(f, "v1\ncolor=%d\nlevel=%d\ntc=%d\nwtime=%ld\nbtime=%ld\nmoves=%s\n", g->my_color, S.train_level, S.train_tc,
            wt < 0 ? 0 : wt, bt < 0 ? 0 : bt, g->server_moves);
    fclose(f);
}

static struct { int ok, color, level, tc, ply; long wtime, btime; char moves[MAX_PLY * 6]; } g_tsave;

static int load_training_save(void)
{
    memset(&g_tsave, 0, sizeof g_tsave);
    FILE *f = fopen(TRAIN_SAVE, "r");
    if (!f) return 0;
    static char line[MAX_PLY * 6 + 16];
    int version = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, "v1")) version = 1;
        else if (!strncmp(line, "color=", 6)) g_tsave.color = atoi(line + 6);
        else if (!strncmp(line, "level=", 6)) g_tsave.level = atoi(line + 6);
        else if (!strncmp(line, "tc=", 3)) g_tsave.tc = atoi(line + 3);
        else if (!strncmp(line, "wtime=", 6)) g_tsave.wtime = atol(line + 6);
        else if (!strncmp(line, "btime=", 6)) g_tsave.btime = atol(line + 6);
        else if (!strncmp(line, "moves=", 6)) copy(g_tsave.moves, sizeof g_tsave.moves, line + 6);
    }
    fclose(f);
    g_tsave.ply = count_tokens(g_tsave.moves);
    g_tsave.ok = version == 1 && g_tsave.ply > 0 && g_tsave.level >= 0 && g_tsave.level < 10 &&
                 g_tsave.tc >= 0 && g_tsave.tc < N_TRAIN_TC && (g_tsave.color == WHITE || g_tsave.color == BLACK);
    return g_tsave.ok;
}

static int coach_wants_analysis(void)
{
    return S.train_evalbar || S.train_hints || S.train_rating || S.train_bestmove;
}

static void train_turn_start(void)
{
    if (coach_wants_analysis()) job_push(JOB_TURN, A.game.ply);
}

static void train_user_move(Move m, int dragged)
{
    Game *g = &A.game;
    local_play(m, dragged);
    if (g->over) return;
    if (g->job_inflight) engine_stop(); /* finish the background analysis now; it rates this move */
    if (S.train_rating || S.train_evalbar || S.train_bestmove) job_push(JOB_AFTER, g->ply);
    job_push(JOB_MOVE, g->ply);
    job_dispatch();
}

static int g_resuming;

static void start_training(void)
{
    Game *g = &A.game;
    int resume = g_resuming && g_tsave.ok;
    g_resuming = 0;
    if (resume) { S.train_level = g_tsave.level; S.train_tc = g_tsave.tc; }
    net_stream_stop(TAG_GAME);
    engine_start();
    engine_cancel();
    engine_new_game();
    memset(g, 0, sizeof *g);
    analysis_reset();
    g->local = LOCAL_TRAIN;
    copy(g->id, sizeof g->id, "training");
    g->sel = -1;
    g->view_ply = -1;
    g->vcached = -1;
    g->my_color = resume ? g_tsave.color : S.train_color == 1 ? WHITE : S.train_color == 2 ? BLACK : (int)(osGetTime() & 1);
    g->flipped = g->my_color == BLACK;
    char me[56], bot[56];
    copy(me, sizeof me, A.my_name[0] ? A.my_name : "You");
    snprintf(bot, sizeof bot, "Stockfish level %d", S.train_level + 1);
    copy(g->wname, sizeof g->wname, g->my_color == WHITE ? me : bot);
    copy(g->bname, sizeof g->bname, g->my_color == WHITE ? bot : me);
    if (S.train_tc >= N_TRAIN_TC) S.train_tc = 0;
    const TimeCtl *tc = &TRAIN_TC[S.train_tc];
    g->corr = tc->minutes == 0;
    g->wtime = g->btime = tc->minutes * 60000L;
    g->winc = g->binc = tc->inc * 1000L;
    copy(g->speed, sizeof g->speed, g->corr ? "untimed" : tc->label);
    pos_startpos(&g->start);
    g->pos = g->start;
    copy(g->status, sizeof g->status, "started");
    g->cursor = SQ(4, 1);
    if (resume) {
        copy(g->server_moves, sizeof g->server_moves, g_tsave.moves);
        g->server_ply = g_tsave.ply;
        if (!g->corr) { g->wtime = g_tsave.wtime; g->btime = g_tsave.btime; }
    }
    game_rebuild();
    g->shown_ply = g->sounded_ply = g->ply;
    g->loaded = 1;
    g->stamp = now_ms();
    A.game_seq++;
    A.last_action = SETUP_TRAIN;
    if (resume) toast("Resumed your saved game");
    A.modal = MODAL_NONE;
    A.state = ST_GAME;
    settings_save();
    sound_play(SND_START);
    if (g->my_color == g->pos.side) train_turn_start();
    else job_push(JOB_MOVE, g->ply);
    job_dispatch();
}

static void resume_training(void)
{
    if (!load_training_save()) { toast("The saved game couldn't be read"); return; }
    g_resuming = 1;
    start_training();
}

static void train_takeback(void)
{
    Game *g = &A.game;
    if (!S.train_takebacks || !g->ply) return;
    job_clear();
    int n = g->ply - 1;
    while (n > 0 && side_at(n) != g->my_color) n--;
    char moves[sizeof g->server_moves] = "";
    size_t len = 0;
    for (int i = 0; i < n; i++) {
        char u[6];
        move_to_uci(g->hist[i], u);
        len += snprintf(moves + len, sizeof moves - len, "%s%s", i ? " " : "", u);
    }
    copy(g->server_moves, sizeof g->server_moves, moves);
    g->server_ply = n;
    for (int i = n; i < MAX_PLY; i++) g->cls[i] = 0;
    for (int i = n + 1; i <= MAX_PLY; i++) { g->eval_cp[i] = EVAL_UNKNOWN; g->best[i][0] = 0; }
    g->fb_ply = -1;
    g->hint_level = 0;
    g->over = 0;
    g->winner[0] = g->end_reason[0] = 0;
    copy(g->status, sizeof g->status, "started");
    g->view_ply = -1;
    g->reviewed = g->reviewing = 0;
    game_rebuild();
    g->stamp = now_ms();
    save_training();
    if (side_at(g->ply) == g->my_color) train_turn_start();
    else job_push(JOB_MOVE, g->ply);
    job_dispatch();
}

/* Game accuracy per side, modelled on Lichess: each move scores
 * 103.1668 * exp(-0.04354 * win%% lost) - 3.1669, and the game score averages a
 * volatility-weighted mean with a harmonic mean of the move scores. */
static void compute_accuracy(void)
{
    Game *g = &A.game;
    g->accuracy[0] = g->accuracy[1] = -1;
    if (g->ply < 2) return;
    static float wp[MAX_PLY + 1];
    for (int i = 0; i <= g->ply; i++) {
        int e = g->eval_cp[i];
        if (e == EVAL_UNKNOWN) return;
        wp[i] = win_pct(e);
    }
    int win = g->ply / 10;
    if (win < 2) win = 2;
    if (win > 8) win = 8;
    for (int side = 0; side < 2; side++) {
        double wsum = 0, wacc = 0, inv = 0;
        int n = 0;
        for (int i = 0; i < g->ply; i++) {
            if (side_at(i) != side) continue;
            float before = side == WHITE ? wp[i] : 100 - wp[i];
            float after = side == WHITE ? wp[i + 1] : 100 - wp[i + 1];
            float loss = before - after;
            if (loss < 0) loss = 0;
            double acc = 103.1668 * exp(-0.04354 * loss) - 3.1669 + 1; /* +1 uncertainty bonus, as Lichess */
            if (acc > 100) acc = 100;
            if (acc < 0) acc = 0;
            /* volatility: standard deviation of win% in a window around this move */
            int a = i - win / 2 < 0 ? 0 : i - win / 2, b = a + win > g->ply ? g->ply : a + win;
            double m = 0;
            for (int k = a; k <= b; k++) m += wp[k];
            m /= (b - a + 1);
            double var = 0;
            for (int k = a; k <= b; k++) var += (wp[k] - m) * (wp[k] - m);
            double w = sqrt(var / (b - a + 1));
            if (w < 0.5) w = 0.5;
            if (w > 12) w = 12;
            wsum += w;
            wacc += w * acc;
            inv += 1.0 / (acc > 0.5 ? acc : 0.5);
            n++;
        }
        if (n) g->accuracy[side] = (float)((wacc / wsum + n / inv) / 2);
    }
}

static void review_next(int after)
{
    Game *g = &A.game;
    for (int p = after; p <= g->ply; p++)
        if (g->eval_cp[p] == EVAL_UNKNOWN || !g->best[p][0]) { job_push(JOB_REVIEW, p); return; }
    /* done */
    g->reviewing = 0;
    g->reviewed = 1;
    memset(g->review_counts, 0, sizeof g->review_counts);
    for (int i = 0; i < g->ply; i++) {
        classify(i, 0);
        g->review_counts[side_at(i)][g->cls[i]]++;
    }
    compute_accuracy();
    toast("Review ready: step through the moves with " G_L " " G_R);
    sound_play(SND_NOTIFY);
}

static void start_review(void)
{
    Game *g = &A.game;
    if (g->reviewing || g->reviewed || !g->ply) return;
    engine_start();
    job_clear();
    g->reviewing = 1;
    review_next(0);
    job_dispatch();
}

/* Records a Lichess puzzle result on the account (optional; needs puzzle:write). */
static void puzzle_submit(int win)
{
    Game *g = &A.game;
    if (A.offline || !S.pz_rated || g->pz_submitted || (g_pz.source != PZS_LICHESS_DAILY && g_pz.source != PZS_LICHESS_THEME) || !g_pz.id[0])
        return;
    g->pz_submitted = 1;
    char path[96], body[128];
    snprintf(path, sizeof path, "/api/puzzle/batch/%s", g_pz.angle[0] ? g_pz.angle : "mix");
    snprintf(body, sizeof body, "{\"solutions\":[{\"id\":\"%s\",\"win\":%s,\"rated\":true}]}", g_pz.id, win ? "true" : "false");
    net_request(REQ_PZ_SOLVE, 0, "POST", path, body);
}

static void puzzle_solved(void)
{
    Game *g = &A.game;
    g->over = 1;
    g->pz_reply_at = 0;
    g->pz_auto = 0;
    copy(g->status, sizeof g->status, "solved");
    sound_play(SND_END);
    if (!g->pz_shown) toast(g->pz_errors ? "Solved!" : "Solved on the first try!");
    puzzle_submit(!g->pz_errors && !g->pz_shown && !g->hints_used);
}

static void puzzle_try(Move m, int dragged)
{
    Game *g = &A.game;
    if (g->pz_idx >= g->pz_n) return;
    char u[6];
    move_to_uci(m, u);
    int correct = !strcmp(u, g->pz_sol[g->pz_idx]);
    if (!correct) { /* any mating move counts, as on lichess */
        Position q = g->pos;
        make_move(&q, m);
        Move tmp[MAX_MOVES];
        correct = in_check(&q, q.side) && gen_legal(&q, tmp) == 0;
    }
    if (!correct) {
        g->pz_errors++;
        g->sel = -1;
        sound_play(SND_ERROR);
        toast("Not the move. Try again!");
        return;
    }
    local_play(m, dragged);
    g->pz_idx++;
    if (g->pz_idx >= g->pz_n || !g->nlegal) { puzzle_solved(); return; }
    g->pz_reply_at = now_ms() + 450;
}

static void puzzle_tick(void)
{
    Game *g = &A.game;
    if (g->local != LOCAL_PUZZLE || g->over || !g->pz_reply_at || now_ms() < g->pz_reply_at) return;
    g->pz_reply_at = 0;
    Move m;
    if (g->pz_idx < g->pz_n && parse_uci(&g->pos, g->pz_sol[g->pz_idx], &m)) {
        local_play(m, 0);
        g->pz_idx++;
    }
    if (g->pz_idx >= g->pz_n) { puzzle_solved(); return; }
    if (g->pz_auto) g->pz_reply_at = now_ms() + 700; /* keep playing the solution */
}

static void start_puzzle_from_saved(void)
{
    Game *g = &A.game;
    net_stream_stop(TAG_GAME);
    job_clear();
    memset(g, 0, sizeof *g);
    analysis_reset();
    g->local = LOCAL_PUZZLE;
    copy(g->id, sizeof g->id, "puzzle");
    g->sel = -1;
    g->view_ply = -1;
    g->vcached = -1;
    g->corr = 1;
    g->start = g_pz.start;
    copy(g->server_moves, sizeof g->server_moves, g_pz.setup);
    g->server_ply = g_pz.setup[0] ? 1 : 0;
    copy(g->status, sizeof g->status, "started");
    game_rebuild();
    g->my_color = g->pos.side;
    g->flipped = g->my_color == BLACK;
    copy(g->wname, sizeof g->wname, g->my_color == WHITE ? "You" : "Opponent");
    copy(g->bname, sizeof g->bname, g->my_color == WHITE ? "Opponent" : "You");
    memcpy(g->pz_sol, g_pz.sol, sizeof g->pz_sol);
    g->pz_n = g_pz.n;
    copy(g->pz_title, sizeof g->pz_title, g_pz.title);
    copy(g->pz_info, sizeof g->pz_info, g_pz.info);
    copy(g->speed, sizeof g->speed, "puzzle");
    g->loaded = 1;
    g->shown_ply = 0;      /* animate the opponent's last move */
    g->sounded_ply = g->ply;
    A.game_seq++;
    A.last_action = ACTION_PUZZLE;
    A.modal = MODAL_NONE;
    A.state = ST_GAME;
}

static void puzzle_hint(void)
{
    Game *g = &A.game;
    if (g->over || g->pos.side != g->my_color || g->pz_idx >= g->pz_n) return;
    if (g->hint_level < 2) g->hint_level++;
    g->hint_ply = g->ply;
    g->hints_used++;
    sound_play(SND_CLICK);
}

static void puzzle_show_solution(void)
{
    Game *g = &A.game;
    if (g->over) return;
    g->pz_shown = 1;
    g->pz_auto = 1;
    puzzle_submit(0);
    g->pz_reply_at = now_ms() + 200;
    g->hint_level = 0;
}

/* Engine results for training, review and hints. */
static void engine_tick(void)
{
    Game *g = &A.game;
    EngineResult r;
    if (engine_poll(&r)) {
        int seq = (r.tag >> 24) & 0x7F, kind = (r.tag >> 16) & 0xFF, ply = r.tag & 0xFFFF;
        if (seq == (A.game_seq & 0x7F) && g->id[0]) {
            g->job_inflight = 0;
            if (ply <= g->ply) {
                Position q;
                pos_at(ply, &q);
                int cp;
                if (r.ok) cp = r.mate ? (r.mate > 0 ? 10000 - 10 * r.mate : -10000 - 10 * r.mate) : (r.cp > 8000 ? 8000 : r.cp < -8000 ? -8000 : r.cp);
                else cp = in_check(&q, q.side) ? -10000 : 0; /* mated or stalemate */
                int white_cp = q.side == WHITE ? cp : -cp;
                if (kind == JOB_MOVE) {
                    Move m;
                    if (ply == g->ply && !g->over && g->pos.side != g->my_color && r.ok && parse_uci(&g->pos, r.best, &m)) {
                        local_play(m, 0);
                        if (!g->over) train_turn_start();
                    }
                } else {
                    g->eval_cp[ply] = white_cp;
                    if (r.ok) copy(g->best[ply], sizeof g->best[ply], r.best);
                    if (kind == JOB_AFTER && ply > 0) classify(ply - 1, 1);
                    if (kind == JOB_TURN && ply > 0 && g->cls[ply - 1] == CLS_NONE) classify(ply - 1, 0);
                    if (kind == JOB_REVIEW && g->reviewing) review_next(ply + 1);
                }
            }
        }
    }
    job_dispatch();
}

/* ======================================================================== */
/* Network message handling                                                  */
/* ======================================================================== */

static void handle_event_line(JNode *j)
{
    const char *type = json_str(j, "type", "");
    if (!strcmp(type, "gameStart")) {
        JNode *g = json_get(j, "game");
        const char *id = json_str(g, "gameId", json_str(g, "id", ""));
        if (!id[0]) return;
        JNode *compat = json_get(g, "compat");
        int board_ok = compat ? json_bool(compat, "board", 1) : 1;
        const char *oname = json_str(json_get(g, "opponent"), "username", "opponent");
        int is_new = !known_game(id);
        remember_game(id);

        if (A.state == ST_WAITING) {
            int ours = 0;
            if (A.wait_kind == WAIT_SEEK) ours = is_new;
            else if (A.wait_kind == WAIT_CHALLENGE || A.wait_kind == WAIT_ACCEPT) ours = !strcmp(id, A.chal_id);
            if (ours) {
                if (!board_ok) { toast("Lichess won't allow this game via the Board API (too fast)"); go_menu(); }
                else enter_game(id);
                return;
            }
        }
        if (is_new && now_ms() - A.ev_connected_at > 4000 && !(A.state == ST_GAME && !strcmp(A.game.id, id))) {
            toast("New game vs %s - see My games", oname);
            sound_play(SND_NOTIFY);
            A.playing_fetched = 0;
        }
    } else if (!strcmp(type, "gameFinish")) {
        A.playing_fetched = 0;
    } else if (!strcmp(type, "challenge")) {
        JNode *c = json_get(j, "challenge");
        const char *id = json_str(c, "id", "");
        JNode *from = json_get(c, "challenger"), *dest = json_get(c, "destUser");
        if (!id[0] || !strcasecmp(json_str(from, "id", ""), A.my_id)) return; /* our own challenge */
        if (dest && strcasecmp(json_str(dest, "id", ""), A.my_id)) return;
        for (int i = 0; i < A.ninc; i++) if (!strcmp(A.inc[i].id, id)) return;
        if (A.ninc >= MAX_INC) return;
        Incoming *in = &A.inc[A.ninc++];
        memset(in, 0, sizeof *in);
        copy(in->id, sizeof in->id, id);
        copy(in->name, sizeof in->name, json_str(from, "name", json_str(from, "id", "?")));
        in->rating = (int)json_num(from, "rating", 0);
        in->rated = json_bool(c, "rated", 0);
        copy(in->speed, sizeof in->speed, json_str(c, "speed", ""));
        copy(in->variant, sizeof in->variant, json_str(json_get(c, "variant"), "key", "standard"));
        JNode *tc = json_get(c, "timeControl");
        const char *tct = json_str(tc, "type", "");
        if (!strcmp(tct, "clock")) copy(in->tc, sizeof in->tc, json_str(tc, "show", "clock"));
        else if (!strcmp(tct, "correspondence")) snprintf(in->tc, sizeof in->tc, "%d days / move", (int)json_num(tc, "daysPerTurn", 0));
        else copy(in->tc, sizeof in->tc, "Unlimited");
        const char *col = json_str(c, "color", "random");
        copy(in->your_color, sizeof in->your_color, !strcmp(col, "white") ? "Black" : !strcmp(col, "black") ? "White" : "Random");
        toast("Challenge from %s! Press " G_X, in->name);
        sound_play(SND_NOTIFY);
    } else if (!strcmp(type, "challengeCanceled") || !strcmp(type, "challengeDeclined")) {
        JNode *c = json_get(j, "challenge");
        const char *id = json_str(c, "id", "");
        remove_incoming(id);
        if (A.state == ST_INCOMING && !A.ninc) back_from_incoming();
        if (A.state == ST_WAITING && A.wait_kind == WAIT_CHALLENGE && !strcmp(id, A.chal_id)) {
            net_stream_stop(TAG_WAIT);
            go_menu();
            if (!strcmp(type, "challengeDeclined"))
                toast("Challenge declined: %s", json_str(c, "declineReason", "no reason given"));
            else toast("Challenge cancelled");
        }
    }
}

static void handle_wait_line(JNode *j)
{
    if (A.state != ST_WAITING) return;
    if (json_has(j, "error")) {
        JNode *e = json_get(j, "error");
        toast("%s", e->type == J_STR ? e->str : "Request rejected");
        sound_play(SND_ERROR);
        net_stream_stop(TAG_WAIT);
        go_menu();
        return;
    }
    if (A.wait_kind == WAIT_CHALLENGE) {
        JNode *c = json_get(j, "challenge");
        if (!c) c = j;
        const char *id = json_str(c, "id", "");
        if (id[0] && valid_id(id)) copy(A.chal_id, sizeof A.chal_id, id);
        const char *done = json_str(j, "done", NULL);
        if (done) {
            if (!strcmp(done, "accepted") && A.chal_id[0]) enter_game(A.chal_id);
            else { net_stream_stop(TAG_WAIT); go_menu(); toast("Challenge %s", done); }
        }
    }
}

static void handle_wait_end(const Msg *m)
{
    if (A.state != ST_WAITING || (A.wait_kind != WAIT_SEEK && A.wait_kind != WAIT_CHALLENGE)) return;
    if (is_ok(m->code)) {
        A.wait_deadline = now_ms() + 15000; /* gameStart should arrive on the event stream */
    } else {
        char err[160];
        http_error(m, err, sizeof err);
        go_menu();
        toast("%s", err);
        sound_play(SND_ERROR);
    }
}

/* ---------- puzzles: parsing ---------- */

static struct { char tok[600][10]; int n; } g_toks;

static int collect_tok(const char *san, void *ud)
{
    (void)ud;
    if (g_toks.n >= 600) return 0;
    copy(g_toks.tok[g_toks.n++], sizeof g_toks.tok[0], san);
    return 1;
}

static int load_lichess_puzzle(const char *body, char *err, size_t en)
{
    JNode *j = json_parse(body);
    JNode *game = json_get(j, "game"), *pz = json_get(j, "puzzle");
    JNode *sol = json_get(pz, "solution");
    if (!game || !pz || !sol || sol->type != J_ARR || !sol->child) { copy(err, en, "Unexpected puzzle data"); json_free(j); return 0; }
    g_toks.n = 0;
    pgn_tokens(json_str(game, "pgn", ""), collect_tok, NULL);
    int iply = (int)json_num(pz, "initialPly", -1);
    Position p, prev;
    Move last = {0, 0, 0};
    int applied = 0;
    for (int attempt = 0; attempt < 2; attempt++) {
        int limit = attempt == 0 ? g_toks.n : iply + 1;
        pos_startpos(&p);
        prev = p;
        applied = 0;
        for (int i = 0; i < limit && i < g_toks.n; i++) {
            Move m;
            if (!parse_san(&p, g_toks.tok[i], &m)) break;
            prev = p;
            make_move(&p, m);
            last = m;
            applied++;
        }
        Move t;
        if (sol->child->type == J_STR && parse_uci(&p, sol->child->str, &t)) break;
        if (attempt == 1 || iply < 0) { copy(err, en, "Couldn't set up the puzzle position"); json_free(j); return 0; }
    }
    memset(&g_pz, 0, sizeof g_pz);
    if (applied) { g_pz.start = prev; move_to_uci(last, g_pz.setup); }
    else g_pz.start = p;
    for (JNode *e = sol->child; e && g_pz.n < 40; e = e->next)
        if (e->type == J_STR) copy(g_pz.sol[g_pz.n++], sizeof g_pz.sol[0], e->str);
    copy(g_pz.title, sizeof g_pz.title, "Lichess daily puzzle");
    copy(g_pz.id, sizeof g_pz.id, json_str(pz, "id", ""));
    char themes[64] = "";
    JNode *th = json_get(pz, "themes");
    int k = 0;
    for (JNode *e = th ? th->child : NULL; e && k < 2; e = e->next) {
        if (e->type != J_STR || !strcmp(e->str, "short") || !strcmp(e->str, "long") || !strcmp(e->str, "oneMove")) continue;
        size_t L = strlen(themes);
        snprintf(themes + L, sizeof themes - L, "%s%s", k ? ", " : "", e->str);
        k++;
    }
    snprintf(g_pz.info, sizeof g_pz.info, "Rating %d%s%s", (int)json_num(pz, "rating", 0), themes[0] ? " | " : "", themes);
    g_pz.source = 0;
    json_free(j);
    return 1;
}

static int load_chesscom_puzzle(const char *body, int random, char *err, size_t en)
{
    JNode *j = json_parse(body);
    const char *fen = json_str(j, "fen", NULL), *pgn = json_str(j, "pgn", NULL);
    if (!fen || !pgn) { copy(err, en, "Unexpected puzzle data"); json_free(j); return 0; }
    memset(&g_pz, 0, sizeof g_pz);
    if (!pos_from_fen(&g_pz.start, fen)) { copy(err, en, "Bad puzzle position"); json_free(j); return 0; }
    g_toks.n = 0;
    pgn_tokens(pgn, collect_tok, NULL);
    Position p = g_pz.start;
    for (int i = 0; i < g_toks.n && g_pz.n < 40; i++) {
        Move m;
        if (!parse_san(&p, g_toks.tok[i], &m)) break;
        move_to_uci(m, g_pz.sol[g_pz.n++]);
        make_move(&p, m);
    }
    if (!g_pz.n) { copy(err, en, "Couldn't read the puzzle solution"); json_free(j); return 0; }
    copy(g_pz.title, sizeof g_pz.title, json_str(j, "title", "Chess.com puzzle"));
    copy(g_pz.info, sizeof g_pz.info, random ? "Chess.com random daily puzzle" : "Chess.com daily puzzle");
    g_pz.source = random ? 2 : 1;
    json_free(j);
    return 1;
}

/* ---- Offline puzzle pack (romfs:/puzzles.dat, built from the CC0 Lichess puzzle database) ---- */
/* One puzzle per line: "id|rating|themebits(hex)|fen|moves" (see tools/make_puzzle_pack.py). */
static char *g_pack;
static u32 *g_pack_off;
static int g_pack_n, g_pack_tried;
static int g_pack_recent[48], g_pack_rpos;
static u32 g_rng;

static u32 rng_next(void)
{
    if (!g_rng) g_rng = (u32)osGetTime() | 1;
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5;
    return g_rng;
}

static int pack_load(void)
{
    if (g_pack || g_pack_tried) return g_pack_n > 0;
    g_pack_tried = 1;
    FILE *f = fopen(PZ_PACK_PATH, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0 || !(g_pack = malloc(len + 1))) { fclose(f); return 0; }
    len = (long)fread(g_pack, 1, len, f);
    fclose(f);
    g_pack[len] = 0;
    int lines = 0;
    for (long i = 0; i < len; i++) if (g_pack[i] == '\n') lines++;
    g_pack_off = malloc(sizeof(u32) * (lines + 1));
    if (!g_pack_off) { free(g_pack); g_pack = NULL; return 0; }
    char *p = g_pack;
    while (*p) {
        char *e = strchr(p, '\n');
        if (e) *e = 0;
        if (*p) g_pack_off[g_pack_n++] = (u32)(p - g_pack);
        if (!e) break;
        p = e + 1;
    }
    for (int i = 0; i < 48; i++) g_pack_recent[i] = -1;
    applog("puzzle pack: %d puzzles", g_pack_n);
    return g_pack_n > 0;
}

static int pack_rating(int i, u32 *bits)
{
    const char *p = strchr(g_pack + g_pack_off[i], '|');
    if (!p) return 0;
    int r = atoi(p + 1);
    p = strchr(p + 1, '|');
    if (bits) *bits = p ? (u32)strtoul(p + 1, NULL, 16) : 0;
    return r;
}

static int pack_recent(int i)
{
    for (int k = 0; k < 48; k++) if (g_pack_recent[k] == i) return 1;
    return 0;
}

/* Pick a puzzle for the current theme and difficulty: a fixed target rating per difficulty
 * (900..2100), widening the window until something unseen turns up. */
static int pack_pick(void)
{
    int theme = S.pz_theme % N_PZ_THEMES, target = 900 + 300 * (S.pz_diff % 5);
    static const int WIN[] = {150, 300, 600, 5000};
    for (int w = 0; w < 4; w++) {
        for (int allow_recent = 0; allow_recent < 2; allow_recent++) {
            int count = 0;
            for (int pass = 0; pass < 2; pass++) {
                int want = pass ? (int)(rng_next() % (u32)count) : 0, k = 0;
                for (int i = 0; i < g_pack_n; i++) {
                    u32 bits;
                    int r = pack_rating(i, &bits);
                    if (theme && !(bits >> theme & 1)) continue;
                    if (r < target - WIN[w] || r > target + WIN[w]) continue;
                    if (!allow_recent && pack_recent(i)) continue;
                    if (!pass) count++;
                    else if (k++ == want) return i;
                }
                if (!count) break;
            }
        }
    }
    return -1;
}

static int load_pack_puzzle(char *err, size_t en)
{
    if (!pack_load()) { copy(err, en, "The offline puzzle pack is missing from this build"); return 0; }
    int i = pack_pick();
    if (i < 0) { copy(err, en, "No offline puzzles for this theme"); return 0; }
    char line[256];
    copy(line, sizeof line, g_pack + g_pack_off[i]);
    char *f[5];
    int nf = 0;
    for (char *p = line; nf < 5;) {
        f[nf++] = p;
        char *e = strchr(p, '|');
        if (!e) break;
        *e = 0;
        p = e + 1;
    }
    if (nf < 5) { copy(err, en, "Damaged puzzle in the offline pack"); return 0; }
    memset(&g_pz, 0, sizeof g_pz);
    if (!pos_from_fen(&g_pz.start, f[3])) { copy(err, en, "Bad puzzle position"); return 0; }
    Position p = g_pz.start;
    int first = 1;
    for (char *t = strtok(f[4], " "); t; t = strtok(NULL, " ")) {
        Move m;
        if (!parse_uci(&p, t, &m)) break;
        make_move(&p, m);
        if (first) { move_to_uci(m, g_pz.setup); first = 0; }
        else if (g_pz.n < 40) move_to_uci(m, g_pz.sol[g_pz.n++]);
    }
    if (!g_pz.n) { copy(err, en, "Couldn't read the puzzle solution"); return 0; }
    g_pack_recent[g_pack_rpos++ % 48] = i;
    u32 bits = (u32)strtoul(f[2], NULL, 16);
    char themes[64] = "";
    for (int k = 1, shown = 0; k < N_PZ_THEMES && shown < 2; k++) {
        if (!(bits >> k & 1) || !strcmp(PZ_THEMES[k].key, "short") || !strcmp(PZ_THEMES[k].key, "long")) continue;
        size_t L = strlen(themes);
        snprintf(themes + L, sizeof themes - L, "%s%s", shown++ ? ", " : "", PZ_THEMES[k].label);
    }
    snprintf(g_pz.title, sizeof g_pz.title, "Offline: %s", PZ_THEMES[S.pz_theme % N_PZ_THEMES].label);
    snprintf(g_pz.info, sizeof g_pz.info, "Rating %d%s%s", atoi(f[1]), themes[0] ? " | " : "", themes);
    copy(g_pz.id, sizeof g_pz.id, f[0]);
    g_pz.source = PZS_OFFLINE;
    return 1;
}

static void fetch_puzzle(int source)
{
    if (source == PZS_OFFLINE) {
        A.pz_loading = 0;
        A.pz_source = source;
        A.pz_error[0] = 0;
        if (load_pack_puzzle(A.pz_error, sizeof A.pz_error)) start_puzzle_from_saved();
        else { sound_play(SND_ERROR); if (A.state == ST_GAME) toast("%s", A.pz_error); }
        return;
    }
    A.pz_loading = 1;
    A.pz_source = source;
    A.pz_error[0] = 0;
    if (source == PZS_LICHESS_THEME) {
        if (S.pz_theme >= N_PZ_THEMES) S.pz_theme = 0;
        char path[128];
        /* With "rated puzzles" on, ask as the user (puzzles they haven't seen, matched to their
         * puzzle rating); otherwise anonymously, so a token without puzzle scopes still works. */
        snprintf(path, sizeof path, "%s/api/puzzle/next?angle=%s&difficulty=%s", S.pz_rated && !A.pz_noauth_retry ? "" : "!",
                 PZ_THEMES[S.pz_theme].key, PZ_DIFFS[S.pz_diff % 5]);
        net_request(REQ_PZ_LICHESS, PZS_LICHESS_THEME, "GET", path, NULL);
    } else if (source == 0) net_request(REQ_PZ_LICHESS, 0, "GET", "/api/puzzle/daily", NULL);
    else net_request(REQ_PZ_CHESSCOM, source, "GET", source == 2 ? "https://api.chess.com/pub/puzzle/random" : "https://api.chess.com/pub/puzzle", NULL);
}

static void handle_http(const Msg *m)
{
    char err[160];
    int ok = is_ok(m->code);
    if (!ok) http_error(m, err, sizeof err);

    switch (m->tag) {
    case REQ_ACCOUNT: {
        if (A.state != ST_LOADING) break;
        if (!ok) {
            if (m->code == 401) { A.state = ST_TOKEN; copy(A.error, sizeof A.error, "Lichess rejected this token."); }
            else copy(A.error, sizeof A.error, err);
            break;
        }
        JNode *j = json_parse(m->data);
        copy(A.my_id, sizeof A.my_id, json_str(j, "id", ""));
        copy(A.my_name, sizeof A.my_name, json_str(j, "username", A.my_id));
        json_free(j);
        if (!A.my_id[0]) { copy(A.error, sizeof A.error, "Unexpected response from /api/account"); break; }
        A.offline = 0;
        start_events();
        A.playing_fetched = 0;
        go_menu();
        break;
    }
    case REQ_MOVE:
        if (m->gen != A.game_seq) break;
        if (!ok) {
            toast("Move rejected: %s", err);
            sound_play(SND_ERROR);
            A.game.pending[0] = 0;
            game_rebuild();
        }
        break;
    case REQ_RESIGN: case REQ_ABORT: case REQ_DRAW: case REQ_TAKEBACK:
        if (m->gen == A.game_seq && !ok) toast("%s", err);
        break;
    case REQ_AI:
        if (A.state != ST_WAITING || A.wait_kind != WAIT_AI) break;
        if (ok) {
            JNode *j = json_parse(m->data);
            char id[16];
            copy(id, sizeof id, json_str(j, "id", ""));
            json_free(j);
            if (valid_id(id)) enter_game(id);
            else { go_menu(); toast("Unexpected response from Lichess"); }
        } else { go_menu(); toast("%s", err); sound_play(SND_ERROR); }
        break;
    case REQ_CHALLENGE:
        if (A.state != ST_WAITING) break;
        go_menu();
        if (ok) toast("Challenge sent to %s. It stays open until they answer.", S.friend_name);
        else { toast("%s", err); sound_play(SND_ERROR); }
        break;
    case REQ_SEEK_CORR:
        if (A.state != ST_WAITING) break;
        go_menu();
        if (ok) toast("Seek posted. The game will appear in My games.");
        else { toast("%s", err); sound_play(SND_ERROR); }
        break;
    case REQ_ACCEPT:
        if (A.state != ST_WAITING || A.wait_kind != WAIT_ACCEPT) break;
        if (ok) enter_game(A.chal_id);
        else { go_menu(); toast("%s", err); }
        break;
    case REQ_PZ_LICHESS: case REQ_PZ_CHESSCOM: {
        if (!A.pz_loading) break;
        A.pz_loading = 0;
        if (!ok && m->tag == REQ_PZ_LICHESS && m->gen == PZS_LICHESS_THEME && (m->code == 401 || m->code == 403) && !A.pz_noauth_retry) {
            A.pz_noauth_retry = 1;  /* token lacks puzzle:read: fall back to anonymous puzzles */
            toast("Your token can't read puzzles; using unrated puzzles");
            fetch_puzzle(PZS_LICHESS_THEME);
            break;
        }
        if (!ok && m->code < 0 && m->tag == REQ_PZ_LICHESS && m->gen == PZS_LICHESS_THEME) {
            toast("No connection: playing the offline puzzle pack");
            fetch_puzzle(PZS_OFFLINE);
            break;
        }
        if (!ok) { copy(A.pz_error, sizeof A.pz_error, err); sound_play(SND_ERROR); if (A.state == ST_GAME) toast("%s", err); break; }
        int good = m->tag == REQ_PZ_LICHESS ? load_lichess_puzzle(m->data, A.pz_error, sizeof A.pz_error)
                                            : load_chesscom_puzzle(m->data, m->gen == 2, A.pz_error, sizeof A.pz_error);
        if (good && m->tag == REQ_PZ_LICHESS && m->gen == PZS_LICHESS_THEME) {
            g_pz.source = PZS_LICHESS_THEME;
            copy(g_pz.angle, sizeof g_pz.angle, PZ_THEMES[S.pz_theme].key);
            snprintf(g_pz.title, sizeof g_pz.title, "Lichess: %s", PZ_THEMES[S.pz_theme].label);
        } else if (good && m->tag == REQ_PZ_LICHESS) {
            copy(g_pz.angle, sizeof g_pz.angle, "mix");
        }
        if (good) start_puzzle_from_saved();
        else { sound_play(SND_ERROR); if (A.state == ST_GAME) toast("%s", A.pz_error); }
        break;
    }
    case REQ_PZ_SOLVE: {
        if (!ok) {
            if (m->code == 401 || m->code == 403) toast("Add the puzzle:write scope to your token to record puzzles");
            else toast("Puzzle result not recorded: %s", err);
            break;
        }
        JNode *j = json_parse(m->data);
        JNode *rounds = json_get(j, "rounds");
        JNode *r0 = rounds && rounds->child ? rounds->child : NULL;
        int diff = (int)json_num(r0, "ratingDiff", 0);
        JNode *gl = json_get(j, "glicko");
        int rating = (int)json_num(gl, "rating", 0);
        if (rating) toast("Puzzle rating %d (%+d)", rating, diff);
        else toast("Puzzle result recorded on Lichess");
        json_free(j);
        break;
    }
    case REQ_DECLINE: case REQ_CANCEL:
        if (!ok && m->code != 404) toast("%s", err);
        break;
    case REQ_PLAYING: {
        int badge_only = (m->gen == 1);
        if (!badge_only && A.state != ST_MYGAMES) break;
        if (!ok) { A.games_loading = 0; if (!badge_only) toast("%s", err); break; }
        JNode *j = json_parse(m->data);
        JNode *arr = json_get(j, "nowPlaying");
        int count = 0, turn = 0;
        for (JNode *e = arr ? arr->child : NULL; e && count < MAX_GAMES; e = e->next) {
            const char *id = json_str(e, "gameId", "");
            if (!valid_id(id)) continue;
            int mine = json_bool(e, "isMyTurn", 0);
            turn += mine;
            remember_game(id);
            if (!badge_only) {
                GameEntry *ge = &A.games[count];
                copy(ge->id, sizeof ge->id, id);
                JNode *opp = json_get(e, "opponent");
                int r = (int)json_num(opp, "rating", 0);
                if (r) snprintf(ge->opp, sizeof ge->opp, "%s (%d)", json_str(opp, "username", "?"), r);
                else copy(ge->opp, sizeof ge->opp, json_str(opp, "username", "?"));
                ge->my_turn = mine;
                snprintf(ge->info, sizeof ge->info, "%s, %s, you play %s", json_str(e, "speed", ""),
                         json_bool(e, "rated", 0) ? "rated" : "casual", json_str(e, "color", ""));
            }
            count++;
        }
        json_free(j);
        A.my_turn_count = turn;
        if (!badge_only) { A.ngames = count; A.games_loading = 0; if (A.games_sel >= count) A.games_sel = 0; }
        break;
    }
    }
}

static void process_net(void)
{
    Msg *m;
    int budget = 64;
    while (budget-- > 0 && (m = net_poll())) {
        if (m->kind == MSG_HTTP) {
            handle_http(m);
        } else if (m->tag == TAG_EVENTS && m->gen == A.ev_gen) {
            if (m->kind == MSG_LINE) {
                JNode *j = json_parse(m->data);
                if (j) handle_event_line(j);
                json_free(j);
            } else {
                A.ev_reconnect_at = now_ms() + (m->code == 429 ? 60000 : 5000);
            }
        } else if (m->tag == TAG_GAME && m->gen == A.game.gen && A.game.id[0]) {
            if (m->kind == MSG_LINE) {
                JNode *j = json_parse(m->data);
                if (j) handle_game_line(j);
                json_free(j);
            } else if (!A.game.over) {
                if (m->code == 400 || m->code == 404) toast("Can't open this game with the Board API");
                else A.game.reconnect_at = now_ms() + (m->code == 429 ? 60000 : 2000);
            }
        } else if (m->tag == TAG_WAIT && m->gen == A.wait_gen) {
            if (m->kind == MSG_LINE) {
                JNode *j = json_parse(m->data);
                if (j) handle_wait_line(j);
                json_free(j);
            } else {
                handle_wait_end(m);
            }
        }
        msg_free(m);
    }

    u64 t = now_ms();
    if (A.ev_reconnect_at && t >= A.ev_reconnect_at && A.my_id[0]) start_events();
    if (A.game.id[0] && A.game.reconnect_at && t >= A.game.reconnect_at && !A.game.over) game_stream_connect();
    if (A.state == ST_WAITING && A.wait_deadline && t >= A.wait_deadline) {
        go_menu();
        toast(A.wait_kind == WAIT_SEEK ? "Seek ended without a game" : "Challenge ended");
    }
}

/* ======================================================================== */
/* Shared drawing                                                            */
/* ======================================================================== */

static void draw_toast(float y)
{
    u64 t = now_ms();
    if (!A.toast[0] || t > A.toast_until) return;
    float age = (float)(t - (A.toast_until - 3500)), left = (float)(A.toast_until - t);
    float a = 1;
    if (age < 140) a = age / 140;
    if (left < 300) a = left / 300;
    y += (1 - a) * 8; /* slides up as it appears */
    float w = ui_text_width(0.45f, A.toast) + 24;
    if (w > 390) w = 390;
    ui_rrect(200 - w / 2, y, w, 24, 12, RGBA(0x42, 0x3E, 0x39, (u8)(245 * a)));
    ui_text_fit(200, y + 12, 0.45f, RGBA(0xEE, 0xEC, 0xE8, (u8)(255 * a)), AL_CENTER | AL_VCENTER, w - 16, A.toast);
}

/* ---------- small animation helpers ---------- */

static float g_hl_y = -1;              /* animated list highlight */
static u64 g_trans_t;                  /* last screen change */
static float g_ripple_x, g_ripple_y;
static u64 g_ripple_t;

static float tween(float cur, float target)
{
    if (cur < -0.5f) return target;
    float d = target - cur;
    if (d > -0.5f && d < 0.5f) return target;
    return cur + d * 0.35f;
}

static float pulse(float speed) { return 0.5f + 0.5f * sinf(now_ms() * speed); }

static void draw_ripple(void)
{
    u64 t = now_ms() - g_ripple_t;
    if (!g_ripple_t || t > 260) return;
    float p = t / 260.0f;
    C2D_DrawCircleSolid(g_ripple_x, g_ripple_y, 0.5f, 6 + 20 * p, RGBA(0xFF, 0xFF, 0xFF, (u8)(70 * (1 - p))));
}

static void draw_piece(float cx, float cy, int pc, float scale)
{
    if (g_pieces) {
        C2D_Image img = C2D_SpriteSheetGetImage(g_pieces, PCOLOR(pc) * 6 + PTYPE(pc) - 1);
        float half = 15.0f * scale;
        C2D_DrawImageAt(img, cx - half, cy - half, 0.5f, NULL, scale, scale);
        return;
    }
    static const char *letters[] = {"", "", "N", "B", "R", "Q", "K"};
    int white = PCOLOR(pc) == WHITE;
    u32 fill = white ? RGBA(0xFA, 0xFA, 0xFA, 0xFF) : RGBA(0x24, 0x24, 0x24, 0xFF);
    u32 edge = white ? RGBA(0x30, 0x30, 0x30, 0xFF) : RGBA(0xDD, 0xDD, 0xDD, 0xFF);
    float r = (PTYPE(pc) == PAWN ? 8.0f : 13.0f) * scale;
    C2D_DrawCircleSolid(cx, cy, 0.5f, r, edge);
    C2D_DrawCircleSolid(cx, cy, 0.5f, r - 1.5f * scale, fill);
    if (PTYPE(pc) != PAWN) ui_text(cx, cy + 1, 0.55f * scale, edge, AL_CENTER | AL_VCENTER, letters[PTYPE(pc)]);
}

static void sq_xy(int sq, int flipped, float x0, float y0, float s, float *x, float *y)
{
    int f = FILE_OF(sq), r = RANK_OF(sq);
    *x = x0 + (flipped ? 7 - f : f) * s;
    *y = y0 + (flipped ? r : 7 - r) * s;
}

static void draw_board_squares(float x0, float y0, float s, int flipped, int coords)
{
    const BoardTheme *t = theme();
    u32 light = hexc(t->light, 0xFF), dark = hexc(t->dark, 0xFF);
    for (int sq = 0; sq < 64; sq++) {
        float x, y;
        sq_xy(sq, flipped, x0, y0, s, &x, &y);
        ui_rect(x, y, s, s, ((FILE_OF(sq) + RANK_OF(sq)) & 1) ? light : dark);
    }
    if (!coords) return;
    float ts = 0.36f * s / 30, th = 12.0f * s / 30;
    for (int i = 0; i < 8; i++) {
        /* labels take the colour of the opposite square, like on lichess */
        int bf = flipped ? 7 - i : i, br = flipped ? 7 : 0;      /* bottom row, screen column i */
        int lf = flipped ? 7 : 0, lr = flipped ? i : 7 - i;      /* left column, screen row i */
        char fl[2] = {(char)('a' + bf), 0};
        char rk[2] = {(char)('1' + lr), 0};
        u32 cf = ((bf + br) & 1) ? dark : light, cr = ((lf + lr) & 1) ? dark : light;
        float fx = x0 + i * s + s - 2, fy = y0 + 8 * s - th;
        ui_text(fx, fy, ts, cf, AL_RIGHT, fl);
        ui_text(fx + 0.5f, fy, ts, cf, AL_RIGHT, fl);            /* faux bold for legibility */
        ui_text(x0 + 2, y0 + i * s + 1, ts, cr, 0, rk);
        ui_text(x0 + 2.5f, y0 + i * s + 1, ts, cr, 0, rk);
    }
}

static void draw_position(const Position *p, float x0, float y0, float s, int flipped, int skip1, int skip2, int skip3)
{
    for (int sq = 0; sq < 64; sq++) {
        if (!p->sq[sq] || sq == skip1 || sq == skip2 || sq == skip3) continue;
        float x, y;
        sq_xy(sq, flipped, x0, y0, s, &x, &y);
        draw_piece(x + s / 2, y + s / 2, p->sq[sq], s / 30.0f);
    }
}

/* ======================================================================== */
/* Modal dialogs                                                             */
/* ======================================================================== */

static void modal_text(const char **title, const char **body, const char **confirm)
{
    switch (A.modal) {
    case MODAL_LEAVE:
        if (A.game.local == LOCAL_TRAIN) {
            *title = "Leave this training game?";
            *body = "Training games aren't saved.";
            *confirm = "Leave " G_X;
            break;
        }
        *title = "Leave this game?";
        *body = "The game keeps running on Lichess and\nyour clock keeps ticking. You can come\nback any time from My games.";
        *confirm = "Leave " G_X;
        break;
    case MODAL_RESIGN:
        if (A.game.local == LOCAL_TRAIN) { *title = "Resign this game?"; *body = "Stockfish wins this one."; *confirm = "Resign " G_X; break; }
        *title = A.game.ply < 2 ? "Abort this game?" : "Resign this game?";
        *body = A.game.ply < 2 ? "Nobody wins or loses rating." : "Your opponent wins the game.";
        *confirm = A.game.ply < 2 ? "Abort " G_X : "Resign " G_X;
        break;
    case MODAL_QUIT:
        *title = "Quit Lichess 3DS?";
        *body = game_is_live() ? "Your game keeps running on Lichess\nand your clock keeps ticking." : "See you next time!";
        *confirm = "Quit " G_X;
        break;
    case MODAL_ACCEPT_IN_GAME:
        *title = "Accept and leave your game?";
        *body = "You're still playing. Your current game\nkeeps running on Lichess while you\nplay the new one.";
        *confirm = "Accept " G_X;
        break;
    default:
        *title = *body = *confirm = "";
    }
}

static void draw_modal_bottom(void)
{
    const char *title, *body, *confirm;
    modal_text(&title, &body, &confirm);
    ui_rect(0, 0, 320, 240, C_SHADE);
    ui_card(16, 34, 288, 172, C_SURFACE2);
    ui_text(160, 58, 0.6f, C_TEXT, AL_CENTER | AL_VCENTER, title);
    ui_text(160, 100, 0.45f, C_DIM, AL_CENTER | AL_VCENTER, body);
    ui_button(28, 148, 128, 44, "Cancel " G_B, BTN_NORMAL, 0);
    ui_button(166, 148, 128, 44, confirm, A.modal == MODAL_ACCEPT_IN_GAME ? BTN_PRIMARY : BTN_DANGER, 0);
}

static void modal_confirm(void)
{
    ModalKind k = A.modal;
    A.modal = MODAL_NONE;
    switch (k) {
    case MODAL_LEAVE: leave_game(); break;
    case MODAL_RESIGN:
        if (A.game.local == LOCAL_TRAIN) {
            Game *g = &A.game;
            g->over = 1;
            copy(g->status, sizeof g->status, "resign");
            copy(g->winner, sizeof g->winner, g->my_color == WHITE ? "black" : "white");
            job_clear();
            save_training();
            sound_play(SND_END);
        } else game_action(A.game.ply < 2 ? REQ_ABORT : REQ_RESIGN, A.game.ply < 2 ? "abort" : "resign");
        break;
    case MODAL_QUIT: A.quit = 1; break;
    case MODAL_ACCEPT_IN_GAME: do_accept_incoming(); break;
    default: break;
    }
}

static void input_modal(u32 kd, const touchPosition *tp)
{
    int touch = kd & KEY_TOUCH;
    if ((kd & KEY_B) || (touch && ui_hit(tp, 28, 148, 128, 44))) { A.modal = MODAL_NONE; sound_play(SND_CLICK); }
    else if ((kd & KEY_X) || (touch && ui_hit(tp, 166, 148, 128, 44))) modal_confirm();
}

/* ======================================================================== */
/* Screens: splash / token / loading                                         */
/* ======================================================================== */

static void draw_splash_image(void)
{
    if (g_splash) C2D_DrawImageAt(C2D_SpriteSheetGetImage(g_splash, 0), 0, 0, 0.5f, NULL, 1.0f, 1.0f);
}

static void top_splash(const char *status)
{
    draw_splash_image();
    ui_text(388, 176, 0.9f, C_TEXT, AL_RIGHT, "Lichess 3DS");
    ui_text(388, 210, 0.45f, C_DIM, AL_RIGHT, status);
}

static void bottom_pattern(void)
{
    for (int r = 0; r < 8; r++)
        for (int f = 0; f < 11; f++)
            ui_rect(f * 30 - 5, r * 30, 30, 30, ((r + f) & 1) ? RGBA(0x24, 0x22, 0x1F, 0xFF) : RGBA(0x1C, 0x1A, 0x18, 0xFF));
}

static void top_token(void)
{
    ui_header("Welcome", NULL);
    ui_card(12, 38, 376, 172, C_SURFACE);
    ui_text(26, 50, 0.55f, C_TEXT, 0, "Connect your Lichess account");
    ui_text(26, 76, 0.45f, C_DIM, 0,
            "1. On a computer, open lichess.org/account/oauth/token\n"
            "2. Create a token with these scopes:\n"
            "     board:play   challenge:read   challenge:write\n"
            "     (optional, for rated puzzles: puzzle:read puzzle:write)\n"
            "3. Save it as SD:/3ds/lichess3ds/token.txt,\n"
            "    or tap Type token and enter it here.");
    if (A.error[0]) ui_text_fit(26, 186, 0.45f, C_RED, 0, 350, A.error);
    ui_hintbar(G_A " Type token    " G_Y " Reload file    " G_B " Offline    START Quit");
}

static void bottom_token(void)
{
    bottom_pattern();
    ui_button(24, 30, 272, 54, "Type token", BTN_PRIMARY, 0);
    ui_button(24, 96, 272, 46, "Reload token.txt", BTN_NORMAL, 0);
    ui_button(24, 154, 272, 46, A.my_id[0] ? "Back" : "Play offline", BTN_GHOST, 0);
}

static void input_token(u32 kd, const touchPosition *tp)
{
    int touch = kd & KEY_TOUCH;
    if ((touch && ui_hit(tp, 24, 30, 272, 54)) || (kd & KEY_A)) {
        char t[128];
        if (keyboard("Lichess API token (lip_...)", NULL, t, sizeof t)) {
            copy(A.token, sizeof A.token, t);
            if (!save_token(t)) toast("Couldn't save token to SD card");
            start_loading();
        }
    } else if ((touch && ui_hit(tp, 24, 96, 272, 46)) || (kd & KEY_Y)) {
        if (load_token()) start_loading();
        else copy(A.error, sizeof A.error, "No token found at SD:/3ds/lichess3ds/token.txt");
    } else if ((touch && ui_hit(tp, 24, 154, 272, 46)) || (kd & KEY_B)) {
        A.error[0] = 0;
        if (A.my_id[0]) go_menu(); /* came here from Settings while signed in */
        else go_offline(NULL);
    } else if (kd & KEY_START) {
        A.quit = 1;
    }
}

static void top_loading(void)
{
    if (!A.error[0]) {
        char st[64];
        int dots = (int)(now_ms() / 400) % 4;
        snprintf(st, sizeof st, "Connecting to lichess.org%.*s", dots, "...");
        if (g_splash) { top_splash(st); return; }
        ui_header("Lichess 3DS", NULL);
        ui_text(200, 120, 0.6f, C_TEXT, AL_CENTER | AL_VCENTER, st);
        return;
    }
    ui_header("Lichess 3DS", NULL);
    ui_card(20, 60, 360, 120, C_SURFACE);
    ui_text(200, 84, 0.6f, C_RED, AL_CENTER | AL_VCENTER, "Couldn't connect");
    ui_text_fit(200, 118, 0.45f, C_TEXT, AL_CENTER | AL_VCENTER, 340, A.error);
    ui_text(200, 152, 0.45f, C_DIM, AL_CENTER | AL_VCENTER, "Check your Wi-Fi connection, then retry.");
    ui_hintbar(G_A " Retry    " G_B " Play offline    START Quit");
}

static void bottom_loading(void)
{
    bottom_pattern();
    if (!A.error[0]) { ui_button(24, 170, 272, 46, "Play offline", BTN_GHOST, 0); return; }
    ui_button(24, 30, 272, 54, "Retry", BTN_PRIMARY, 0);
    ui_button(24, 96, 272, 46, "Play offline", BTN_NORMAL, 0);
    ui_button(24, 154, 272, 46, "Change token", BTN_GHOST, 0);
}

static void input_loading(u32 kd, const touchPosition *tp)
{
    int touch = kd & KEY_TOUCH;
    if (!A.error[0]) {
        /* A late account reply is ignored once we've left ST_LOADING. */
        if ((kd & KEY_B) || (touch && ui_hit(tp, 24, 170, 272, 46))) go_offline(NULL);
        return;
    }
    if ((kd & KEY_A) || (touch && ui_hit(tp, 24, 30, 272, 54))) start_loading();
    else if ((kd & KEY_B) || (touch && ui_hit(tp, 24, 96, 272, 46))) go_offline(NULL);
    else if (touch && ui_hit(tp, 24, 154, 272, 46)) { A.error[0] = 0; A.state = ST_TOKEN; }
    else if (kd & KEY_START) A.quit = 1;
}

/* ======================================================================== */
/* Screens: main menu                                                        */
/* ======================================================================== */

enum { MI_SEEK, MI_FRIEND, MI_AI, MI_TRAIN, MI_PUZZLES, MI_GAMES, MI_INCOMING, MI_SETTINGS, MI_EXIT, MI_COUNT };
#define ROW_H 33

static const char *MENU_LABELS[] = {"Play online", "Challenge a friend", "Play Stockfish", "Training", "Puzzles",
                                    "My games", "Incoming challenges", "Settings", "Quit"};
static const char *MENU_TILES[] = {"Online", "Friend", "Lichess AI", "Training", "Puzzles", "My games",
                                   "Challenges", "Settings", "Quit"};
static const char *MENU_HELP[] = {
    "Find an opponent in the Lichess lobby.\nRapid, classical and correspondence\n(Lichess limits apps like this to those speeds).",
    "Send a challenge to a Lichess user.\nBlitz is allowed for direct challenges.",
    "Play the Lichess Stockfish AI online,\nfrom gentle level 1 to full-strength level 8.",
    "Offline practice against Stockfish running on\nyour 3DS, with move ratings, eval bar, hints\nand takebacks. Every coach feature is optional.",
    "Lichess puzzles by theme, an offline puzzle\npack, and the Lichess and Chess.com\ndaily puzzles.",
    "Resume your ongoing games,\nincluding correspondence games.",
    "Accept or decline challenges sent to you.",
    "Piece sets, board colours, sounds,\nanimations and your account.",
    "Return to the Home Menu.",
};
static const int MENU_ICONS[] = {ICON_PLAY, ICON_FRIENDS, ICON_CPU, ICON_TARGET, ICON_PUZZLE, ICON_LIST, ICON_MAIL,
                                 ICON_GEAR, ICON_POWER};

static int menu_needs_lichess(int i)
{
    return i == MI_SEEK || i == MI_FRIEND || i == MI_AI || i == MI_GAMES || i == MI_INCOMING;
}

#define TILE_W 100
#define TILE_H 74
#define TILE_X(i) (6 + ((i) % 3) * 104)
#define TILE_Y(i) (4 + ((i) / 3) * 78)

static float g_tile_x = -1, g_tile_y = -1;

static void top_menu(void)
{
    ui_header("Lichess 3DS", A.offline ? "Offline" : A.my_name);
    ui_card(12, 38, 376, 66, C_SURFACE);
    if (A.offline) {
        ui_text(26, 48, 0.62f, C_TEXT, 0, "Offline mode");
        if (menu_needs_lichess(A.menu_sel))
            ui_text(26, 76, 0.45f, C_AMBER, 0, A.token[0] ? "Needs Lichess. Press " G_A " to connect." : "Needs Lichess. Press " G_A " to sign in.");
        else
            ui_text(26, 76, 0.45f, C_DIM, 0, "Training, offline puzzles and settings work here.");
    } else {
        ui_textf(26, 48, 0.62f, C_TEXT, 0, "Hi, %s", A.my_name[0] ? A.my_name : "player");
        if (A.my_turn_count)
            ui_textf(26, 76, 0.45f, C_ACCENT2, 0, "%d game%s waiting for your move", A.my_turn_count, A.my_turn_count > 1 ? "s are" : " is");
        else
            ui_text(26, 76, 0.45f, C_DIM, 0, "Ready for a game?");
        if (A.ninc) ui_chip(300, 78, "Challenge!", C_BLUE, C_TEXT);
    }

    ui_card(12, 112, 376, 100, C_SURFACE);
    ui_icon(MENU_ICONS[A.menu_sel], 36, 136, 20, C_ACCENT2, C_SURFACE);
    ui_text(56, 126, 0.55f, C_TEXT, 0, MENU_LABELS[A.menu_sel]);
    ui_text(26, 152, 0.45f, C_DIM, 0, MENU_HELP[A.menu_sel]);
    ui_hintbar(A.offline ? G_DPAD " Select    " G_A " Open    START Quit"
                         : G_DPAD " Select    " G_A " Open    " G_X " Challenges    START Quit");
}

static void bottom_menu(void)
{
    g_tile_x = g_tile_x < 0 ? TILE_X(A.menu_sel) : tween(g_tile_x, TILE_X(A.menu_sel));
    g_tile_y = g_tile_y < 0 ? TILE_Y(A.menu_sel) : tween(g_tile_y, TILE_Y(A.menu_sel));
    for (int i = 0; i < MI_COUNT; i++) ui_rrect(TILE_X(i), TILE_Y(i), TILE_W, TILE_H, 9, C_SURFACE);
    ui_ring(g_tile_x - 1, g_tile_y - 1, TILE_W + 2, TILE_H + 2, 10, 2, C_ACCENT, C_SURFACE3);
    for (int i = 0; i < MI_COUNT; i++) {
        float x = TILE_X(i), y = TILE_Y(i);
        int sel = i == A.menu_sel;
        int under = sel && g_tile_x > x - 6 && g_tile_x < x + 6 && g_tile_y > y - 6 && g_tile_y < y + 6;
        u32 bg = under ? C_SURFACE3 : C_SURFACE;
        float bob = sel ? 1.5f * pulse(0.006f) : 0;
        int locked = A.offline && menu_needs_lichess(i);
        u32 ic = locked ? C_FAINT : sel ? C_ACCENT2 : (i == MI_EXIT ? C_FAINT : C_DIM);
        ui_icon(MENU_ICONS[i], x + TILE_W / 2, y + 28 - bob, 26, ic, bg);
        ui_text(x + TILE_W / 2, y + 58, 0.46f, locked || i == MI_EXIT ? C_DIM : C_TEXT, AL_CENTER | AL_VCENTER, MENU_TILES[i]);
        if (locked) {
            /* small "offline" dot in the corner */
            C2D_DrawCircleSolid(x + TILE_W - 12, y + 12, 0.5f, 4, C_FAINT);
        }
        char badge[8] = "";
        u32 bc = C_ACCENT;
        if (i == MI_GAMES && A.my_turn_count) snprintf(badge, sizeof badge, "%d", A.my_turn_count);
        if (i == MI_INCOMING && A.ninc) { snprintf(badge, sizeof badge, "%d", A.ninc); bc = C_BLUE; }
        if (badge[0]) {
            float r = 9 + (i == MI_INCOMING ? 1.5f * pulse(0.008f) : 0);
            C2D_DrawCircleSolid(x + TILE_W - 14, y + 14, 0.5f, r, bc);
            ui_text(x + TILE_W - 14, y + 14, 0.42f, C_TEXT, AL_CENTER | AL_VCENTER, badge);
        }
    }
}

static void open_setup(int kind)
{
    A.setup_kind = kind;
    A.row_sel = 0;
    A.setup_scroll = 0;
    A.state = ST_SETUP;
}

static void menu_activate(int i)
{
    sound_play(SND_CLICK);
    if (A.offline && menu_needs_lichess(i)) {
        if (!A.token[0]) { A.error[0] = 0; A.state = ST_TOKEN; }
        else if (!wifi_up()) { toast("No internet connection"); sound_play(SND_ERROR); }
        else start_loading();
        return;
    }
    switch (i) {
    case MI_SEEK: open_setup(SETUP_SEEK); break;
    case MI_FRIEND: open_setup(SETUP_FRIEND); break;
    case MI_AI: open_setup(SETUP_AI); break;
    case MI_TRAIN: engine_start(); load_training_save(); open_setup(SETUP_TRAIN); break;
    case MI_PUZZLES: A.pz_error[0] = 0; A.pz_loading = 0; A.menu_sel = MI_PUZZLES; A.state = ST_PUZZLES; break;
    case MI_GAMES: open_mygames(); break;
    case MI_INCOMING: open_incoming(); break;
    case MI_SETTINGS: A.set_sel = 0; A.set_scroll = 0; A.state = ST_SETTINGS; break;
    case MI_EXIT: A.modal = MODAL_QUIT; break;
    }
}

static void input_menu(u32 kd, u32 kh, const touchPosition *tp)
{
    int sel = A.menu_sel;
    if (repeat_key(kd, kh, KEY_RIGHT)) sel = (sel + 1) % MI_COUNT;
    if (repeat_key(kd, kh, KEY_LEFT)) sel = (sel + MI_COUNT - 1) % MI_COUNT;
    if (repeat_key(kd, kh, KEY_DOWN)) sel = (sel + 3) % MI_COUNT;
    if (repeat_key(kd, kh, KEY_UP)) sel = (sel + MI_COUNT - 3) % MI_COUNT;
    if (sel != A.menu_sel) { A.menu_sel = sel; sound_play(SND_CLICK); }
    if (kd & KEY_A) menu_activate(A.menu_sel);
    if ((kd & KEY_X) && !A.offline) open_incoming();
    if (kd & KEY_START) A.modal = MODAL_QUIT;
    if (kd & KEY_TOUCH)
        for (int i = 0; i < MI_COUNT; i++)
            if (ui_hit(tp, TILE_X(i), TILE_Y(i), TILE_W, TILE_H)) { A.menu_sel = i; menu_activate(i); break; }
}

/* ======================================================================== */
/* Generic option rows (setup + settings)                                    */
/* ======================================================================== */

/* kind: 0 choice, 1 action, 2 text, 3 primary button */
static void draw_row_bg(float y, int kind)
{
    if (kind != 3) ui_rrect(8, y, 304, ROW_H - 4, 7, C_SURFACE);
}

static void draw_row_highlight(int sel_index, int sel_kind)
{
    float target = 4 + sel_index * ROW_H;
    g_hl_y = tween(g_hl_y, target);
    if (sel_kind == 3) return; /* primary buttons show their own focus ring */
    ui_ring(8, g_hl_y, 304, ROW_H - 4, 7, 2, C_ACCENT, C_SURFACE3);
}

static void draw_row(float y, const char *label, const char *value, int selected, int kind)
{
    float h = ROW_H - 4;
    if (kind == 3) { ui_button(8, y, 306, h + 2, label, BTN_PRIMARY, selected); return; }
    ui_text(20, y + h / 2, 0.48f, kind == 1 || selected ? C_TEXT : C_DIM, AL_VCENTER, label);
    if (kind == 0 && value) {
        ui_text(162, y + h / 2, 0.5f, selected ? C_DIM : C_FAINT, AL_CENTER | AL_VCENTER, "<");
        ui_text_fit(232, y + h / 2, 0.5f, C_TEXT, AL_CENTER | AL_VCENTER, 120, value);
        ui_text(300, y + h / 2, 0.5f, selected ? C_DIM : C_FAINT, AL_CENTER | AL_VCENTER, ">");
    } else if (value) {
        ui_text_fit(300, y + h / 2, 0.48f, C_TEXT, AL_RIGHT | AL_VCENTER, 150, value);
    }
}

/* ======================================================================== */
/* Screens: game setup                                                       */
/* ======================================================================== */

static void draw_spinner(float cx, float cy, float r);
static void resume_training(void);
static int load_training_save(void);

#define SETUP_VISIBLE 7

static int setup_rows(int *rows)
{
    int n = 0;
    if (A.setup_kind == SETUP_TRAIN) {
        if (g_tsave.ok) rows[n++] = ROW_T_RESUME;
        rows[n++] = ROW_LEVEL; rows[n++] = ROW_COLOR; rows[n++] = ROW_TC;
        rows[n++] = ROW_T_RATING; rows[n++] = ROW_T_EVAL; rows[n++] = ROW_T_HINTS; rows[n++] = ROW_T_BEST;
        rows[n++] = ROW_T_TAKEBACK; rows[n++] = ROW_START; rows[n++] = ROW_BACK;
        return n;
    }
    if (A.setup_kind == SETUP_FRIEND) rows[n++] = ROW_USER;
    if (A.setup_kind == SETUP_AI) rows[n++] = ROW_LEVEL;
    rows[n++] = ROW_TC;
    if (A.setup_kind != SETUP_SEEK) rows[n++] = ROW_COLOR;
    if (A.setup_kind != SETUP_AI) rows[n++] = ROW_RATED;
    rows[n++] = ROW_START;
    rows[n++] = ROW_BACK;
    return n;
}

static const TimeCtl *setup_tc(int *n, int **sel)
{
    if (A.setup_kind == SETUP_SEEK) { *n = N_SEEK_TC; *sel = &S.seek_tc; return SEEK_TC; }
    if (A.setup_kind == SETUP_TRAIN) { *n = N_TRAIN_TC; *sel = &S.train_tc; return TRAIN_TC; }
    *n = N_CHAL_TC; *sel = &S.chal_tc;
    return CHAL_TC;
}

static void row_change(int row, int d)
{
    int ntc, *tsel;
    setup_tc(&ntc, &tsel);
    int train = A.setup_kind == SETUP_TRAIN;
    switch (row) {
    case ROW_LEVEL:
        if (train) S.train_level = (S.train_level + d + 10) % 10;
        else S.ai_level = (S.ai_level + d + 8) % 8;
        break;
    case ROW_TC: *tsel = (*tsel + d + ntc) % ntc; break;
    case ROW_COLOR:
        if (train) S.train_color = (S.train_color + d + 3) % 3;
        else S.color = (S.color + d + 3) % 3;
        break;
    case ROW_RATED: S.rated ^= 1; break;
    case ROW_T_RATING: S.train_rating ^= 1; break;
    case ROW_T_EVAL: S.train_evalbar ^= 1; break;
    case ROW_T_HINTS: S.train_hints ^= 1; break;
    case ROW_T_BEST: S.train_bestmove ^= 1; break;
    case ROW_T_TAKEBACK: S.train_takebacks ^= 1; break;
    default: return;
    }
    sound_play(SND_CLICK);
}

static void row_activate(int row)
{
    switch (row) {
    case ROW_USER: keyboard("Lichess username", S.friend_name, S.friend_name, sizeof S.friend_name); break;
    case ROW_START:
        sound_play(SND_CLICK);
        if (A.setup_kind == SETUP_SEEK) start_seek();
        else if (A.setup_kind == SETUP_FRIEND) start_friend_challenge();
        else if (A.setup_kind == SETUP_TRAIN) start_training();
        else start_ai();
        break;
    case ROW_BACK: settings_save(); go_menu(); break;
    case ROW_T_RESUME: sound_play(SND_CLICK); resume_training(); break;
    default: row_change(row, 1); break;
    }
}

static const char *onoff(int v) { return v ? "On" : "Off"; }

static void top_setup(void)
{
    static const char *titles[] = {"Play online", "Challenge a friend", "Play Stockfish", "Training"};
    ui_header(titles[A.setup_kind], A.my_name);
    int ntc, *tsel;
    const TimeCtl *tcs = setup_tc(&ntc, &tsel);
    if (*tsel >= ntc) *tsel = 0;
    const TimeCtl *tc = &tcs[*tsel];
    ui_card(12, 38, 376, 172, C_SURFACE);
    if (A.setup_kind == SETUP_TRAIN) {
        int rows[12];
        setup_rows(rows);
        int r = rows[A.row_sel];
        static const char *HELP[] = {
            [ROW_LEVEL] = "Engine strength. Level 1 makes beginner mistakes,\nlevel 10 is Stockfish at full strength on the 3DS.",
            [ROW_COLOR] = "Which side you play.",
            [ROW_TC] = "Unlimited: no clock at all. Timed games use a\nlocal clock with increment.",
            [ROW_T_RATING] = "Rates each of your moves right after you play it:\nbest, excellent, good, inaccuracy, mistake, blunder.",
            [ROW_T_EVAL] = "Shows who's better as a bar next to the moves.",
            [ROW_T_HINTS] = "Adds a hint button: first the piece to move,\nthen the full move.",
            [ROW_T_BEST] = "After an inaccuracy or worse, shows the move\nStockfish would have played.",
            [ROW_T_TAKEBACK] = "Lets you take back moves at any time.",
            [ROW_START] = "Everything runs on your 3DS: no Lichess game\nis played and nothing is sent anywhere.",
            [ROW_BACK] = "Return to the menu (your choices are saved).",
            [ROW_T_RESUME] = "Pick up your unfinished training game where\nyou left it. Starting a new game replaces it.",
        };
        ui_icon(ICON_TARGET, 36, 62, 22, C_ACCENT2, C_SURFACE);
        ui_textf(58, 50, 0.62f, C_TEXT, 0, "Level %d  |  %s", S.train_level + 1, tc->label);
        ui_text(26, 88, 0.45f, C_DIM, 0, r < (int)(sizeof HELP / sizeof HELP[0]) && HELP[r] ? HELP[r] : "");
        if (!engine_ready()) { draw_spinner(36, 186, 7); ui_text(52, 186, 0.42f, C_DIM, AL_VCENTER, "Engine starting..."); }
        else ui_text(26, 180, 0.42f, C_FAINT, 0, "Stockfish 11 on your 3DS");
        ui_hintbar(G_DPAD " Change    " G_A " Select    " G_B " Back");
        return;
    }
    if (tc->days) {
        ui_textf(26, 52, 0.9f, C_TEXT, 0, "%d day%s", tc->days, tc->days > 1 ? "s" : "");
        ui_text(26, 90, 0.45f, C_DIM, 0, "Correspondence: per move, no clock pressure.");
    } else {
        ui_text(26, 50, 0.95f, C_TEXT, 0, tc->label);
        ui_textf(26, 90, 0.45f, C_DIM, 0, "%d minute%s + %d second%s per move", tc->minutes, tc->minutes > 1 ? "s" : "",
                 tc->inc, tc->inc == 1 ? "" : "s");
    }
    const char *note = A.setup_kind == SETUP_SEEK
        ? "Lichess only lets apps like this one seek rapid,\nclassical and correspondence games."
        : A.setup_kind == SETUP_FRIEND ? "Real-time challenges stay open while you wait.\nCorrespondence challenges stay open until answered."
        : "Level 1 is gentle, level 8 is full-strength Stockfish.";
    ui_text(26, 124, 0.45f, C_DIM, 0, note);
    if (A.setup_kind == SETUP_AI) ui_chip(26, 176, "vs Stockfish", C_SURFACE3, C_TEXT);
    else ui_chip(26, 176, RATED_OPTS[S.rated], S.rated ? C_ACCENT : C_SURFACE3, C_TEXT);
    ui_hintbar(G_DPAD " Change    " G_A " Select    " G_B " Back");
}

static void bottom_setup(void)
{
    int rows[12], n = setup_rows(rows);
    int ntc, *tsel;
    const TimeCtl *tcs = setup_tc(&ntc, &tsel);
    int train = A.setup_kind == SETUP_TRAIN;
    if (A.row_sel >= n) A.row_sel = 0;
    if (A.row_sel < A.setup_scroll) A.setup_scroll = A.row_sel;
    if (A.row_sel >= A.setup_scroll + SETUP_VISIBLE) A.setup_scroll = A.row_sel - SETUP_VISIBLE + 1;
    if (n <= SETUP_VISIBLE) A.setup_scroll = 0;
    char value[48];
    int vis = n < SETUP_VISIBLE ? n : SETUP_VISIBLE;
    for (int i = 0; i < vis; i++) draw_row_bg(4 + i * ROW_H, rows[A.setup_scroll + i] == ROW_START ? 3 : 0);
    draw_row_highlight(A.row_sel - A.setup_scroll, rows[A.row_sel] == ROW_START ? 3 : 0);
    for (int i = 0; i < vis; i++) {
        int idx = A.setup_scroll + i;
        float y = 4 + i * ROW_H;
        int sel = (idx == A.row_sel);
        switch (rows[idx]) {
        case ROW_USER: draw_row(y, "Opponent", S.friend_name[0] ? S.friend_name : "Tap to enter", sel, 2); break;
        case ROW_LEVEL:
            snprintf(value, sizeof value, "Level %d", (train ? S.train_level : S.ai_level) + 1);
            draw_row(y, "Strength", value, sel, 0);
            break;
        case ROW_TC: draw_row(y, "Time", tcs[*tsel].label, sel, 0); break;
        case ROW_COLOR: draw_row(y, "Your color", COLOR_OPTS[train ? S.train_color : S.color], sel, 0); break;
        case ROW_RATED: draw_row(y, "Mode", RATED_OPTS[S.rated], sel, 0); break;
        case ROW_T_RATING: draw_row(y, "Move ratings", onoff(S.train_rating), sel, 0); break;
        case ROW_T_EVAL: draw_row(y, "Eval bar", onoff(S.train_evalbar), sel, 0); break;
        case ROW_T_HINTS: draw_row(y, "Hints", onoff(S.train_hints), sel, 0); break;
        case ROW_T_BEST: draw_row(y, "Show best move", onoff(S.train_bestmove), sel, 0); break;
        case ROW_T_TAKEBACK: draw_row(y, "Takebacks", onoff(S.train_takebacks), sel, 0); break;
        case ROW_START:
            draw_row(y, A.setup_kind == SETUP_FRIEND ? "Send challenge" : A.setup_kind == SETUP_SEEK ? "Start seeking" : "Start game",
                     NULL, sel, 3);
            break;
        case ROW_T_RESUME:
            snprintf(value, sizeof value, "move %d, level %d", (g_tsave.ply + 1) / 2, g_tsave.level + 1);
            draw_row(y, "Continue saved game", value, sel, 1);
            break;
        case ROW_BACK: draw_row(y, "Back", NULL, sel, 1); break;
        }
    }
    if (n > SETUP_VISIBLE) {
        float track = SETUP_VISIBLE * ROW_H - 8, thumb = track * SETUP_VISIBLE / n;
        ui_rrect(314, 6, 3, track, 1, C_SURFACE);
        ui_rrect(314, 6 + (track - thumb) * A.setup_scroll / (n - SETUP_VISIBLE), 3, thumb, 1, C_FAINT);
    }
}

static void input_setup(u32 kd, u32 kh, const touchPosition *tp)
{
    int rows[12], n = setup_rows(rows);
    if (repeat_key(kd, kh, KEY_DOWN)) A.row_sel = (A.row_sel + 1) % n;
    if (repeat_key(kd, kh, KEY_UP)) A.row_sel = (A.row_sel + n - 1) % n;
    if (repeat_key(kd, kh, KEY_LEFT)) row_change(rows[A.row_sel], -1);
    if (repeat_key(kd, kh, KEY_RIGHT)) row_change(rows[A.row_sel], 1);
    if (kd & KEY_A) { row_activate(rows[A.row_sel]); return; }
    if (kd & KEY_B) { settings_save(); go_menu(); return; }
    if (kd & KEY_TOUCH) {
        int i = (tp->py - 4) / ROW_H;
        int vis = n < SETUP_VISIBLE ? n : SETUP_VISIBLE;
        if (i < 0 || i >= vis || tp->px < 8 || tp->px >= 312) return;
        A.row_sel = A.setup_scroll + i;
        int r = rows[A.row_sel];
        if (r == ROW_START || r == ROW_BACK || r == ROW_USER || r == ROW_T_RESUME) row_activate(r);
        else if (tp->px >= 140 && tp->px < 230) row_change(r, -1);
        else if (tp->px >= 230) row_change(r, 1);
    }
}

/* ======================================================================== */
/* Screens: puzzles                                                          */
/* ======================================================================== */

enum { PR_THEME, PR_DIFF, PR_PLAY, PR_OFFLINE, PR_LDAILY, PR_CDAILY, PR_CRANDOM, PR_BACK, PR_COUNT };
#define PZ_VISIBLE 7

static int wifi_up(void)
{
    u32 st = 0;
    if (!g_net_ok) return 0;
    if (!g_ac_ok || ACU_GetWifiStatus(&st) != 0) return 1; /* unknown: let the request decide */
    return st != 0;
}

static void top_puzzles(void)
{
    ui_header("Puzzles", A.offline ? "Offline" : A.my_name);
    ui_card(12, 38, 376, 172, C_SURFACE);
    ui_icon(ICON_PUZZLE, 36, 62, 22, C_ACCENT2, C_SURFACE);
    static const char *TITLE[PR_COUNT] = {"Puzzles by theme", "Puzzles by theme", "Lichess puzzles", "Offline puzzles",
                                          "Lichess daily puzzle", "Chess.com daily puzzle", "Random Chess.com puzzle", "Back"};
    static const char *HELP[PR_COUNT] = {
        "Pick a theme with " G_DPAD ". It applies to online\nLichess puzzles and the offline pack.",
        "Online, difficulty is relative to your Lichess\npuzzle rating (1500 if puzzles aren't rated).\nOffline it runs from about 900 to 2100.",
        "",
        "Thousands of puzzles from the Lichess database,\nbuilt into the app. No internet needed;\nresults stay on your 3DS.",
        "Today's Lichess puzzle, the same for everyone.", "Today's Chess.com puzzle.",
        "A random puzzle from the Chess.com daily archive.", "Return to the menu.",
    };
    ui_text(58, 52, 0.58f, C_TEXT, 0, TITLE[A.pz_sel]);
    if (A.pz_sel == PR_PLAY)
        ui_text(26, 84, 0.45f, C_DIM, 0, S.pz_rated && !A.offline ? "Rated: results count toward your Lichess puzzle\nrating (Settings > Rated puzzles)."
                                                    : "Unrated: results stay on your 3DS. Without a\nconnection, the offline pack is used instead.");
    else ui_text(26, 84, 0.45f, C_DIM, 0, HELP[A.pz_sel]);
    ui_textf(26, 140, 0.45f, C_TEXT, 0, "%s  |  %s", PZ_THEMES[S.pz_theme % N_PZ_THEMES].label, PZ_DIFF_LABELS[S.pz_diff % 5]);
    if (A.pz_loading) { draw_spinner(36, 186, 7); ui_text(52, 186, 0.45f, C_DIM, AL_VCENTER, "Loading..."); }
    else if (A.pz_error[0]) ui_text_fit(26, 180, 0.45f, C_RED, 0, 350, A.pz_error);
    ui_hintbar(G_DPAD " Change    " G_A " Play    " G_B " Back");
}

static void bottom_puzzles(void)
{
    if (A.pz_sel < A.pz_scroll) A.pz_scroll = A.pz_sel;
    if (A.pz_sel >= A.pz_scroll + PZ_VISIBLE) A.pz_scroll = A.pz_sel - PZ_VISIBLE + 1;
    for (int i = 0; i < PZ_VISIBLE; i++) draw_row_bg(4 + i * ROW_H, A.pz_scroll + i == PR_PLAY ? 3 : 0);
    draw_row_highlight(A.pz_sel - A.pz_scroll, A.pz_sel == PR_PLAY ? 3 : 0);
    for (int i = 0; i < PZ_VISIBLE; i++) {
        int r = A.pz_scroll + i;
        float y = 4 + i * ROW_H;
        int sel = r == A.pz_sel;
        switch (r) {
        case PR_THEME: draw_row(y, "Theme", PZ_THEMES[S.pz_theme % N_PZ_THEMES].label, sel, 0); break;
        case PR_DIFF: draw_row(y, "Difficulty", PZ_DIFF_LABELS[S.pz_diff % 5], sel, 0); break;
        case PR_PLAY: draw_row(y, "Play Lichess puzzles", NULL, sel, 3); break;
        case PR_OFFLINE: draw_row(y, "Play offline puzzles", NULL, sel, 1); break;
        case PR_LDAILY: draw_row(y, "Lichess daily puzzle", NULL, sel, 1); break;
        case PR_CDAILY: draw_row(y, "Chess.com daily puzzle", NULL, sel, 1); break;
        case PR_CRANDOM: draw_row(y, "Random Chess.com puzzle", NULL, sel, 1); break;
        case PR_BACK: draw_row(y, "Back", NULL, sel, 1); break;
        }
    }
    float track = PZ_VISIBLE * ROW_H - 8, thumb = track * PZ_VISIBLE / PR_COUNT;
    ui_rrect(314, 6, 3, track, 1, C_SURFACE);
    ui_rrect(314, 6 + (track - thumb) * A.pz_scroll / (PR_COUNT - PZ_VISIBLE), 3, thumb, 1, C_FAINT);
}

static void puzzles_change(int r, int d)
{
    if (r == PR_THEME) S.pz_theme = (S.pz_theme + d + N_PZ_THEMES) % N_PZ_THEMES;
    else if (r == PR_DIFF) S.pz_diff = (S.pz_diff + d + 5) % 5;
    else return;
    sound_play(SND_CLICK);
}

static int puzzles_need_net(void)
{
    if (wifi_up()) return 1;
    copy(A.pz_error, sizeof A.pz_error, "No internet connection. Offline puzzles still work.");
    sound_play(SND_ERROR);
    return 0;
}

static void puzzles_activate(int r)
{
    switch (r) {
    case PR_PLAY:
        sound_play(SND_CLICK);
        settings_save();
        if (wifi_up()) fetch_puzzle(PZS_LICHESS_THEME);
        else { toast("No connection: playing the offline puzzle pack"); fetch_puzzle(PZS_OFFLINE); }
        break;
    case PR_OFFLINE: sound_play(SND_CLICK); settings_save(); fetch_puzzle(PZS_OFFLINE); break;
    case PR_LDAILY: if (puzzles_need_net()) { sound_play(SND_CLICK); fetch_puzzle(PZS_LICHESS_DAILY); } break;
    case PR_CDAILY: if (puzzles_need_net()) { sound_play(SND_CLICK); fetch_puzzle(PZS_CHESSCOM_DAILY); } break;
    case PR_CRANDOM: if (puzzles_need_net()) { sound_play(SND_CLICK); fetch_puzzle(PZS_CHESSCOM_RANDOM); } break;
    case PR_BACK: settings_save(); go_menu(); break;
    default: puzzles_change(r, 1); break;
    }
}

static void input_puzzles(u32 kd, u32 kh, const touchPosition *tp)
{
    if (A.pz_loading) { if (kd & KEY_B) A.pz_loading = 0; return; }
    if (repeat_key(kd, kh, KEY_DOWN)) A.pz_sel = (A.pz_sel + 1) % PR_COUNT;
    if (repeat_key(kd, kh, KEY_UP)) A.pz_sel = (A.pz_sel + PR_COUNT - 1) % PR_COUNT;
    if (repeat_key(kd, kh, KEY_LEFT)) puzzles_change(A.pz_sel, -1);
    if (repeat_key(kd, kh, KEY_RIGHT)) puzzles_change(A.pz_sel, 1);
    if (kd & KEY_A) puzzles_activate(A.pz_sel);
    if (kd & KEY_B) { settings_save(); go_menu(); return; }
    if (kd & KEY_TOUCH) {
        int i = (tp->py - 4) / ROW_H;
        if (i < 0 || i >= PZ_VISIBLE || tp->px < 8 || tp->px >= 312) return;
        int r = A.pz_scroll + i;
        if (r >= PR_COUNT) return;
        A.pz_sel = r;
        if (r == PR_THEME || r == PR_DIFF) {
            if (tp->px >= 140 && tp->px < 230) puzzles_change(r, -1);
            else if (tp->px >= 230) puzzles_change(r, 1);
        } else puzzles_activate(r);
    }
}

/* ======================================================================== */
/* Screens: settings                                                         */
/* ======================================================================== */

enum { SR_PIECES, SR_BOARD, SR_SOUND, SR_VOLUME, SR_ANIM, SR_HINTS, SR_COORDS, SR_DRAG, SR_AWAKE, SR_PZRATED, SR_TOKEN, SR_ABOUT, SR_BACK, SR_COUNT };
#define SET_VISIBLE 7

static void settings_value(int r, char *v, size_t n)
{
    static const char *ANIM[] = {"Off", "Fast", "Smooth"};
    v[0] = 0;
    switch (r) {
    case SR_PIECES: copy(v, n, g_nsets ? g_sets[current_set_index()] : "Built-in"); if (v[0] >= 'a' && v[0] <= 'z') v[0] -= 32; break;
    case SR_BOARD: copy(v, n, theme()->name); break;
    case SR_SOUND: copy(v, n, !sound_available() ? "Unavailable" : S.sound ? "On" : "Off"); break;
    case SR_VOLUME: snprintf(v, n, "%d", S.volume); break;
    case SR_ANIM: copy(v, n, ANIM[S.anim]); break;
    case SR_HINTS: copy(v, n, S.legal_hints ? "On" : "Off"); break;
    case SR_COORDS: copy(v, n, S.coords ? "On" : "Off"); break;
    case SR_DRAG: copy(v, n, S.drag ? "On" : "Off"); break;
    case SR_AWAKE: copy(v, n, S.keep_awake ? "On" : "Off"); break;
    case SR_PZRATED: copy(v, n, S.pz_rated ? "On" : "Off"); break;
    case SR_TOKEN: copy(v, n, A.my_name); break;
    default: break;
    }
}

static const char *SETTINGS_LABELS[] = {"Piece set", "Board", "Sounds", "Volume", "Animation", "Move hints",
                                        "Coordinates", "Drag pieces", "Keep awake", "Rated puzzles", "Change token", "About", "Back"};

static void settings_change(int r, int d)
{
    switch (r) {
    case SR_PIECES:
        if (g_nsets > 1) {
            int i = (current_set_index() + d + g_nsets) % g_nsets;
            copy(S.piece_set, sizeof S.piece_set, g_sets[i]);
            load_piece_set(S.piece_set);
        }
        break;
    case SR_BOARD: S.board_theme = (S.board_theme + d + N_THEMES) % N_THEMES; break;
    case SR_SOUND: S.sound ^= 1; sound_set(S.sound, S.volume); break;
    case SR_VOLUME: S.volume += d; if (S.volume < 1) S.volume = 1; if (S.volume > 10) S.volume = 10; sound_set(S.sound, S.volume); break;
    case SR_ANIM: S.anim = (S.anim + d + 3) % 3; break;
    case SR_HINTS: S.legal_hints ^= 1; break;
    case SR_COORDS: S.coords ^= 1; break;
    case SR_DRAG: S.drag ^= 1; break;
    case SR_AWAKE: S.keep_awake ^= 1; break;
    case SR_PZRATED: S.pz_rated ^= 1; A.pz_noauth_retry = 0; break;
    default: return;
    }
    sound_play(r == SR_VOLUME || r == SR_SOUND ? SND_MOVE : SND_CLICK);
}

static void settings_leave(void)
{
    settings_save();
    go_menu();
}

static void settings_activate(int r)
{
    if (r == SR_TOKEN) { A.error[0] = 0; A.state = ST_TOKEN; settings_save(); }
    else if (r == SR_BACK) settings_leave();
    else if (r != SR_ABOUT) settings_change(r, 1);
}

static void draw_preview_board(float x0, float y0, float s)
{
    static Position demo;
    static int init;
    if (!init) { pos_from_fen(&demo, "r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 4 4"); init = 1; }
    ui_rrect(x0 - 2, y0 - 2, 8 * s + 4, 8 * s + 4, 3, C_SURFACE3);
    draw_board_squares(x0, y0, s, 0, S.coords);
    draw_position(&demo, x0, y0, s, 0, -1, -1, -1);
}

static void top_settings(void)
{
    ui_header("Settings", A.offline ? "Offline" : A.my_name);
    int r = A.set_sel;
    if (r == SR_PIECES || r == SR_BOARD || r == SR_COORDS) {
        draw_preview_board(12, 36, 22);
        float x = 200;
        if (r == SR_PIECES) {
            const SetCredit *c = set_credit(S.piece_set);
            char nm[24];
            copy(nm, sizeof nm, S.piece_set);
            if (nm[0] >= 'a' && nm[0] <= 'z') nm[0] -= 32;
            ui_text(x, 44, 0.6f, C_TEXT, 0, nm);
            if (c) { ui_textf(x, 72, 0.45f, C_DIM, 0, "by %s", c->author); ui_textf(x, 92, 0.45f, C_DIM, 0, "License: %s", c->license); }
            ui_textf(x, 124, 0.42f, C_FAINT, 0, "%d sets available", g_nsets);
        } else if (r == SR_BOARD) {
            ui_text(x, 44, 0.6f, C_TEXT, 0, theme()->name);
            ui_text(x, 72, 0.45f, C_DIM, 0, "Board colours");
        } else {
            ui_text(x, 44, 0.6f, C_TEXT, 0, "Coordinates");
            ui_text(x, 72, 0.45f, C_DIM, 0, "Files and ranks on the\nboard edge.");
        }
    } else if (r == SR_ABOUT) {
        ui_card(12, 36, 376, 178, C_SURFACE);
        ui_text(24, 44, 0.55f, C_TEXT, 0, "Lichess 3DS");
        ui_text(24, 66, 0.42f, C_DIM, 0, "Unofficial client using the Lichess Board API.\nNot affiliated with Lichess.");
        ui_text(24, 102, 0.42f, C_TEXT, 0, "Piece sets from the Lichess project:");
        float y = 120;
        for (int i = 0; i < g_nsets && y < 204; i++) {
            const SetCredit *c = set_credit(g_sets[i]);
            if (c) ui_textf(i % 2 ? 206 : 24, y, 0.38f, C_DIM, 0, "%s: %s (%s)", c->set, c->author, c->license);
            if (i % 2) y += 15;
        }
    } else {
        static const char *HELP[SR_COUNT] = {
            "", "", "Move, capture, check and clock sounds.\nNeeds SD:/3ds/dspfirm.cdc (run DSP1 once).",
            "Sound volume.", "How pieces slide when a move is played.", "Show legal moves for the selected piece.",
            "", "Move by dragging pieces with the stylus.\nTapping a piece, then a square, always works.",
            "Keep running when the lid is closed during\na live game, so the connection stays up.",
            "Count Lichess puzzles toward your puzzle rating.\nYour token needs the puzzle:read and\npuzzle:write scopes (create a new one if not).",
            "Use a different Lichess account.", "", "Save settings and return to the menu.",
        };
        ui_card(12, 38, 376, 100, C_SURFACE);
        int signin = r == SR_TOKEN && A.offline;
        ui_text(26, 50, 0.6f, C_TEXT, 0, signin ? "Sign in to Lichess" : SETTINGS_LABELS[r]);
        ui_text(26, 80, 0.45f, C_DIM, 0, signin ? "Enter a Lichess API token to play online.\nYou can come back to offline mode from there." : HELP[r]);
        if (r == SR_SOUND && !sound_available())
            ui_text(26, 150, 0.45f, C_AMBER, 0, "Audio isn't available: dspfirm.cdc is missing.");
    }
    ui_hintbar(G_DPAD " Change    " G_A " Select    " G_B " Save & back");
}

static void bottom_settings(void)
{
    if (A.set_sel < A.set_scroll) A.set_scroll = A.set_sel;
    if (A.set_sel >= A.set_scroll + SET_VISIBLE) A.set_scroll = A.set_sel - SET_VISIBLE + 1;
    char v[48];
    for (int i = 0; i < SET_VISIBLE && A.set_scroll + i < SR_COUNT; i++) draw_row_bg(4 + i * ROW_H, 0);
    draw_row_highlight(A.set_sel - A.set_scroll, 0);
    for (int i = 0; i < SET_VISIBLE && A.set_scroll + i < SR_COUNT; i++) {
        int r = A.set_scroll + i;
        settings_value(r, v, sizeof v);
        int kind = (r == SR_TOKEN || r == SR_ABOUT || r == SR_BACK) ? 1 : 0;
        const char *label = r == SR_TOKEN && A.offline ? "Sign in to Lichess" : SETTINGS_LABELS[r];
        draw_row(4 + i * ROW_H, label, v[0] ? v : NULL, r == A.set_sel, kind);
    }
    /* scroll indicator */
    float track = SET_VISIBLE * ROW_H - 8, thumb = track * SET_VISIBLE / SR_COUNT;
    ui_rrect(314, 6, 3, track, 1, C_SURFACE);
    ui_rrect(314, 6 + (track - thumb) * A.set_scroll / (SR_COUNT - SET_VISIBLE), 3, thumb, 1, C_FAINT);
}

static void input_settings(u32 kd, u32 kh, const touchPosition *tp)
{
    if (repeat_key(kd, kh, KEY_DOWN)) A.set_sel = (A.set_sel + 1) % SR_COUNT;
    if (repeat_key(kd, kh, KEY_UP)) A.set_sel = (A.set_sel + SR_COUNT - 1) % SR_COUNT;
    if (repeat_key(kd, kh, KEY_LEFT)) settings_change(A.set_sel, -1);
    if (repeat_key(kd, kh, KEY_RIGHT)) settings_change(A.set_sel, 1);
    if (kd & KEY_A) settings_activate(A.set_sel);
    if (kd & KEY_B) settings_leave();
    if (kd & KEY_TOUCH) {
        int i = (tp->py - 4) / ROW_H;
        if (i < 0 || i >= SET_VISIBLE || tp->px < 8 || tp->px >= 312) return;
        int r = A.set_scroll + i;
        if (r >= SR_COUNT) return;
        A.set_sel = r;
        if (r == SR_TOKEN || r == SR_ABOUT || r == SR_BACK) settings_activate(r);
        else if (tp->px >= 140 && tp->px < 230) settings_change(r, -1);
        else if (tp->px >= 230) settings_change(r, 1);
    }
}

/* ======================================================================== */
/* Screens: waiting / my games / incoming                                    */
/* ======================================================================== */

static void draw_spinner(float cx, float cy, float r)
{
    float t = (now_ms() % 1200) / 1200.0f;
    for (int i = 0; i < 8; i++) {
        float a = (i / 8.0f + t) * 6.2831853f;
        u8 alpha = (u8)(40 + 215 * i / 7);
        C2D_DrawCircleSolid(cx + r * cosf(a), cy + r * sinf(a), 0.5f, 3.2f, RGBA(0x7F, 0xB8, 0x3A, alpha));
    }
}

static void top_waiting(void)
{
    ui_header("Lichess 3DS", A.my_name);
    ui_card(12, 38, 376, 172, C_SURFACE);
    draw_spinner(200, 84, 18);
    ui_text(200, 140, 0.55f, C_TEXT, AL_CENTER | AL_VCENTER, A.wait_text);
    int secs = (int)((now_ms() - A.wait_started) / 1000);
    ui_textf(200, 186, 0.45f, C_DIM, AL_CENTER | AL_VCENTER, "%d:%02d", secs / 60, secs % 60);
    if (A.wait_kind == WAIT_SEEK || A.wait_kind == WAIT_CHALLENGE) ui_hintbar(G_B " Cancel");
}

static void bottom_waiting(void)
{
    bottom_pattern();
    if (A.wait_kind == WAIT_SEEK || A.wait_kind == WAIT_CHALLENGE) ui_button(40, 86, 240, 64, "Cancel", BTN_DANGER, 0);
}

static void input_waiting(u32 kd, const touchPosition *tp)
{
    if (A.wait_kind != WAIT_SEEK && A.wait_kind != WAIT_CHALLENGE) return;
    if ((kd & KEY_B) || ((kd & KEY_TOUCH) && ui_hit(tp, 40, 86, 240, 64))) cancel_waiting();
}

#define GAMES_VISIBLE 6

static void top_mygames(void)
{
    ui_header("My games", A.my_name);
    ui_card(12, 38, 376, 172, C_SURFACE);
    if (A.games_loading) { draw_spinner(200, 110, 16); ui_hintbar(G_B " Back"); return; }
    if (!A.ngames) {
        ui_text(200, 110, 0.55f, C_DIM, AL_CENTER | AL_VCENTER, "No ongoing games");
        ui_hintbar(G_Y " Refresh    " G_B " Back");
        return;
    }
    GameEntry *g = &A.games[A.games_sel];
    ui_text_fit(26, 50, 0.65f, C_TEXT, 0, 350, g->opp);
    ui_text(26, 84, 0.45f, C_DIM, 0, g->info);
    if (g->my_turn) ui_chip(26, 112, "Your move", C_ACCENT, C_TEXT);
    else ui_chip(26, 112, "Waiting for opponent", C_SURFACE3, C_DIM);
    ui_hintbar(G_A " Open    " G_Y " Refresh    " G_B " Back");
}

static void bottom_mygames(void)
{
    int first = A.games_sel - GAMES_VISIBLE + 1;
    if (first < 0) first = 0;
    for (int i = 0; i < GAMES_VISIBLE && first + i < A.ngames; i++) {
        GameEntry *g = &A.games[first + i];
        float y = 4 + i * ROW_H;
        int sel = (first + i == A.games_sel);
        if (sel) ui_ring(8, y, 304, ROW_H - 4, 7, 2, C_ACCENT, C_SURFACE3);
        else ui_rrect(8, y, 304, ROW_H - 4, 7, C_SURFACE);
        C2D_DrawCircleSolid(22, y + (ROW_H - 4) / 2, 0.5f, 4, g->my_turn ? C_ACCENT : C_FAINT);
        ui_text_fit(34, y + (ROW_H - 4) / 2, 0.48f, C_TEXT, AL_VCENTER, 260, g->opp);
    }
    ui_button(8, 204, 150, 33, "Back", BTN_GHOST, 0);
    ui_button(162, 204, 150, 33, "Refresh", BTN_NORMAL, 0);
}

static void input_mygames(u32 kd, u32 kh, const touchPosition *tp)
{
    if (repeat_key(kd, kh, KEY_DOWN) && A.games_sel + 1 < A.ngames) A.games_sel++;
    if (repeat_key(kd, kh, KEY_UP) && A.games_sel > 0) A.games_sel--;
    if ((kd & KEY_A) && A.ngames && !A.games_loading) { enter_game(A.games[A.games_sel].id); return; }
    if (kd & KEY_Y) { open_mygames(); return; }
    if (kd & KEY_B) { go_menu(); return; }
    if (kd & KEY_X) { open_incoming(); return; }
    if (kd & KEY_TOUCH) {
        if (ui_hit(tp, 8, 204, 150, 33)) { go_menu(); return; }
        if (ui_hit(tp, 162, 204, 150, 33)) { open_mygames(); return; }
        int first = A.games_sel - GAMES_VISIBLE + 1;
        if (first < 0) first = 0;
        int i = (tp->py - 4) / ROW_H;
        if (i >= 0 && i < GAMES_VISIBLE && first + i < A.ngames && !A.games_loading) enter_game(A.games[first + i].id);
    }
}

static void top_incoming(void)
{
    ui_header("Incoming challenge", A.my_name);
    if (!A.ninc) return;
    Incoming *c = &A.inc[0];
    ui_card(12, 38, 376, 172, C_SURFACE);
    if (c->rating) ui_textf(26, 50, 0.7f, C_TEXT, 0, "%s (%d)", c->name, c->rating);
    else ui_text(26, 50, 0.7f, C_TEXT, 0, c->name);
    ui_textf(26, 88, 0.5f, C_TEXT, 0, "%s, %s", c->tc, c->rated ? "rated" : "casual");
    ui_textf(26, 110, 0.5f, C_DIM, 0, "You play: %s", c->your_color);
    float y = 138;
    if (strcmp(c->variant, "standard")) { ui_textf(26, y, 0.45f, C_RED, 0, "Variant '%s' isn't supported here.", c->variant); y += 18; }
    if (!strcmp(c->speed, "bullet") || !strcmp(c->speed, "ultraBullet")) { ui_text(26, y, 0.45f, C_RED, 0, "Too fast: Lichess won't allow it via the Board API."); y += 18; }
    if (game_is_live()) ui_text(26, y, 0.45f, C_AMBER, 0, "You're in a game right now.");
    if (A.ninc > 1) ui_textf(26, 190, 0.42f, C_FAINT, 0, "%d more waiting", A.ninc - 1);
    ui_hintbar(G_A " Accept    " G_Y " Decline    " G_B " Back");
}

static void bottom_incoming(void)
{
    bottom_pattern();
    if (!A.ninc) return;
    ui_button(10, 20, 148, 120, "Accept", BTN_PRIMARY, 0);
    ui_button(162, 20, 148, 120, "Decline", BTN_DANGER, 0);
    ui_button(10, 168, 300, 50, "Back", BTN_GHOST, 0);
}

static void input_incoming(u32 kd, const touchPosition *tp)
{
    int touch = kd & KEY_TOUCH;
    if ((kd & KEY_A) || (touch && ui_hit(tp, 10, 20, 148, 120))) accept_incoming();
    else if ((kd & KEY_Y) || (touch && ui_hit(tp, 162, 20, 148, 120))) decline_incoming();
    else if ((kd & KEY_B) || (touch && ui_hit(tp, 10, 168, 300, 50))) back_from_incoming();
}

/* ======================================================================== */
/* Screens: game                                                             */
/* ======================================================================== */

#define SQS 30

static long clock_ms(int color)
{
    Game *g = &A.game;
    long t = (color == WHITE) ? g->wtime : g->btime;
    int ticking = !g->over && !g->corr && g->ply >= 2 && !strcmp(g->status, "started");
    if (ticking && g->pos.side == color) t -= (long)(now_ms() - g->stamp);
    return t < 0 ? 0 : t;
}

static void result_text(char *title, size_t tn, char *sub, size_t sn)
{
    Game *g = &A.game;
    const char *why = "Game over";
    if (!strcmp(g->status, "mate")) why = "Checkmate";
    else if (!strcmp(g->status, "resign")) why = "Resignation";
    else if (!strcmp(g->status, "stalemate")) why = "Stalemate";
    else if (!strcmp(g->status, "timeout")) why = "Opponent left";
    else if (!strcmp(g->status, "draw")) why = "Draw agreed";
    else if (!strcmp(g->status, "outoftime")) why = "Time out";
    else if (!strcmp(g->status, "aborted")) why = "Game aborted";
    else if (!strcmp(g->status, "noStart")) why = "Game didn't start";
    else if (!strcmp(g->status, "cheat")) why = "Cheat detected";
    if (!strcmp(g->status, "solved")) { copy(title, tn, "Solved!"); copy(sub, sn, g->pz_shown ? "with the solution shown" : "Puzzle complete"); return; }
    if (g->end_reason[0]) why = g->end_reason;
    int aborted = !strcmp(g->status, "aborted") || !strcmp(g->status, "noStart");
    int winner = !strcmp(g->winner, "white") ? WHITE : !strcmp(g->winner, "black") ? BLACK : -1;
    if (aborted) copy(title, tn, "Aborted");
    else if (winner < 0) copy(title, tn, "Draw");
    else if (g->my_color >= 0) copy(title, tn, winner == g->my_color ? "You won!" : "You lost");
    else copy(title, tn, winner == WHITE ? "White wins" : "Black wins");
    copy(sub, sn, why);
}

/* Captured pieces for the player of `color` (pieces of the other colour missing from the board). */
static void draw_captures(float x, float y, int color, const Position *p)
{
    static const int start_count[7] = {0, 8, 2, 2, 2, 1, 0};
    static const int value[7] = {0, 1, 3, 3, 5, 9, 0};
    int count[2][7] = {{0}};
    for (int sq = 0; sq < 64; sq++) if (p->sq[sq]) count[PCOLOR(p->sq[sq])][PTYPE(p->sq[sq])]++;
    int them = color ^ 1, material = 0;
    for (int t = PAWN; t <= QUEEN; t++) material += value[t] * (count[color][t] - count[them][t]);
    static const int order[5] = {PAWN, KNIGHT, BISHOP, ROOK, QUEEN};
    for (int i = 0; i < 5; i++) {
        int t = order[i];
        int missing = start_count[t] - count[them][t];
        for (int k = 0; k < missing && k < 8; k++) { draw_piece(x + 6, y + 6, MKPIECE(them, t), 0.42f); x += 6; }
        if (missing > 0) x += 7;
    }
    if (material > 0) ui_textf(x + 4, y, 0.4f, C_DIM, 0, "+%d", material);
}

static void draw_player_card(float y, int color)
{
    Game *g = &A.game;
    int to_move = !g->over && g->pos.side == color && g->loaded;
    ui_card(4, y, 392, 40, C_SURFACE);
    if (to_move) ui_rrect(9, y + 9, 3, 22, 1.5f, C_ACCENT);
    C2D_DrawCircleSolid(22, y + 20, 0.5f, 8, color == WHITE ? RGBA(0x30, 0x30, 0x30, 0xFF) : RGBA(0xBB, 0xBB, 0xBB, 0xFF));
    C2D_DrawCircleSolid(22, y + 20, 0.5f, 6.5f, color == WHITE ? RGBA(0xF4, 0xF4, 0xF4, 0xFF) : RGBA(0x22, 0x22, 0x22, 0xFF));
    ui_text_fit(36, y + 4, 0.5f, C_TEXT, 0, 250, color == WHITE ? g->wname : g->bname);
    static Position sp;
    static int sp_init;
    if (!sp_init) { pos_startpos(&sp); sp_init = 1; }
    if (!memcmp(g->start.sq, sp.sq, 64)) draw_captures(36, y + 23, color, view_pos()); /* standard start only */

    if (g->corr) {
        if (to_move) ui_chip(318, y + 13, "to move", C_ACCENT, C_TEXT);
        return;
    }
    char clk[16];
    long ms = clock_ms(color);
    fmt_clock(ms, clk, sizeof clk);
    u32 bg = to_move ? C_ACCENT : C_SURFACE2;
    if (to_move && ms < 20000) {
        float k = 0.7f + 0.3f * pulse(ms < 10000 ? 0.02f : 0.01f);
        bg = RGBA((u8)(0xCC * k), (u8)(0x3B * k), (u8)(0x3B * k), 0xFF);
    }
    ui_rrect(300, y + 5, 90, 30, 6, bg);
    ui_text(345, y + 20, 0.68f, to_move ? C_TEXT : C_DIM, AL_CENTER | AL_VCENTER, clk);
}

static u32 cls_color(int c)
{
    switch (c) {
    case CLS_BEST: case CLS_EXCELLENT: return C_ACCENT2;
    case CLS_INACCURACY: return C_AMBER;
    case CLS_MISTAKE: return RGBA(0xE0, 0x7A, 0x2D, 0xFF);
    case CLS_BLUNDER: return C_RED;
    default: return C_DIM;
    }
}

/* SAN of the engine's best move in the position after ply p ("" if unknown). */
static void best_san(int p, char *out)
{
    Game *g = &A.game;
    out[0] = 0;
    if (p < 0 || p > g->ply || !g->best[p][0]) return;
    Position q;
    pos_at(p, &q);
    Move m;
    if (parse_uci(&q, g->best[p], &m)) move_to_san(&q, m, out);
}

static int show_marks(void)
{
    Game *g = &A.game;
    return g->reviewed || (g->local == LOCAL_TRAIN && S.train_rating);
}

static int show_evalbar(void)
{
    Game *g = &A.game;
    return g->reviewed || g->reviewing || (g->local == LOCAL_TRAIN && S.train_evalbar);
}

static float g_eval_frac = 0.5f;

static void draw_eval_bar(float x, float y, float w, float h, int d)
{
    Game *g = &A.game;
    int e = eval_at(d);
    float target = e == EVAL_UNKNOWN ? 0.5f : win_pct(e) / 100.0f;
    g_eval_frac += (target - g_eval_frac) * 0.2f;
    float white_h = h * g_eval_frac;
    ui_rect(x, y, w, h, RGBA(0x30, 0x2E, 0x2B, 0xFF));
    if (g->flipped) ui_rect(x, y, w, white_h, RGBA(0xE8, 0xE6, 0xE2, 0xFF));
    else ui_rect(x, y + h - white_h, w, white_h, RGBA(0xE8, 0xE6, 0xE2, 0xFF));
    ui_rect(x, y + h / 2, w, 1, C_ACCENT);
}

static void top_game(void)
{
    Game *g = &A.game;
    if (!g->loaded) {
        ui_header("Game", NULL);
        draw_spinner(200, 110, 16);
        ui_text(200, 150, 0.5f, C_DIM, AL_CENTER | AL_VCENTER, "Loading game");
        draw_toast(184);
        return;
    }
    int top_color = g->flipped ? WHITE : BLACK;
    draw_player_card(3, top_color);
    draw_player_card(197, top_color ^ 1);

    int d = disp_ply();
    int browsing = g->view_ply >= 0;

    /* Move list */
    ui_card(4, 48, 186, 144, C_SURFACE);
    int start_black = g->start.side == BLACK;
    int total_rows = (g->ply + start_black + 1) / 2;
    int hl = d - 1;                                 /* highlighted ply index */
    int hl_row = hl >= 0 ? (hl + start_black) / 2 : 0;
    const int VIS = 7;
    int first = total_rows > VIS ? total_rows - VIS : 0;
    if (hl_row < first) first = hl_row;
    if (hl_row >= first + VIS) first = hl_row - VIS + 1;
    if (!g->ply) ui_text(97, 120, 0.45f, C_FAINT, AL_CENTER | AL_VCENTER, "No moves yet");
    for (int row = 0; row < VIS && first + row < total_rows; row++) {
        int i = first + row;
        float y = 54 + row * 19;
        int wi = i * 2 - start_black, bi = wi + 1;
        ui_textf(12, y + 1, 0.42f, C_FAINT, 0, "%d.", g->start.fullmove + i);
        int idx[2] = {wi, bi};
        float xs[2] = {44, 114};
        for (int k = 0; k < 2; k++) {
            if (idx[k] < 0 || idx[k] >= g->ply) continue;
            if (idx[k] == hl) ui_rrect(xs[k] - 5, y - 1, 66, 18, 5, browsing ? C_BLUE : C_SURFACE3);
            float w = ui_text(xs[k], y, 0.46f, idx[k] == hl ? C_TEXT : C_DIM, 0, g->san[idx[k]]);
            int c = g->cls[idx[k]];
            if (show_marks() && c && CLS_MARK[c][0] && (g->reviewed || side_at(idx[k]) == g->my_color))
                ui_text(xs[k] + w + 1, y, 0.42f, cls_color(c), 0, CLS_MARK[c]);
        }
    }

    if (show_evalbar()) draw_eval_bar(190.5f, 48, 5, 144, d);

    /* Status panel */
    ui_card(196, 48, 200, 144, C_SURFACE);
    float x = 208, y = 56;
    char title[32], sub[48], tmp[48];
    if (g->reviewing) {
        int done = 0;
        for (int i = 0; i <= g->ply; i++) done += g->eval_cp[i] != EVAL_UNKNOWN && g->best[i][0];
        ui_text(x, y, 0.55f, C_TEXT, 0, "Reviewing game");
        ui_rrect(x, y + 30, 176, 8, 4, C_SURFACE3);
        ui_rrect(x, y + 30, 176.0f * done / (g->ply + 1), 8, 4, C_ACCENT);
        ui_textf(x, y + 44, 0.42f, C_DIM, 0, "Position %d of %d", done, g->ply + 1);
        y += 70;
    } else if (g->reviewed && browsing && d > 0) {
        int c = g->cls[d - 1];
        ui_textf(x, y, 0.5f, C_TEXT, 0, "%d%s %s", g->start.fullmove + (d - 1 + (g->start.side == BLACK)) / 2,
                 side_at(d - 1) == WHITE ? "." : "...", g->san[d - 1]);
        if (c) ui_text(x, y + 22, 0.55f, cls_color(c), 0, CLS_NAME[c]);
        best_san(d - 1, tmp);
        if (c >= CLS_INACCURACY && tmp[0]) ui_textf(x, y + 46, 0.45f, C_DIM, 0, "Best was %s", tmp);
        eval_text(eval_at(d), tmp, sizeof tmp);
        ui_textf(x, y + 66, 0.45f, C_FAINT, 0, "Eval %s", tmp);
        y += 86;
    } else if (g->reviewed && !browsing) {
        ui_text(x, y, 0.55f, C_TEXT, 0, "Review");
        static const char *who[2] = {"White", "Black"};
        for (int c2 = 0; c2 < 2; c2++) {
            int col = g->flipped ? c2 : c2 ^ 1; /* list the top player first */
            ui_textf(x, y + 26 + c2 * 34, 0.45f, C_TEXT, 0, "%s", who[col]);
            if (g->accuracy[col] >= 0)
                ui_textf(x + 178, y + 26 + c2 * 34, 0.45f, col == g->my_color ? C_ACCENT2 : C_TEXT, AL_RIGHT,
                         "%.1f%%", g->accuracy[col]);
            ui_textf(x, y + 42 + c2 * 34, 0.4f, C_DIM, 0, "%d inaccuracies  %d mistakes  %d blunders",
                     g->review_counts[col][CLS_INACCURACY], g->review_counts[col][CLS_MISTAKE], g->review_counts[col][CLS_BLUNDER]);
        }
        y += 96;
    } else if (g->local == LOCAL_PUZZLE) {
        ui_text_fit(x, y, 0.5f, C_TEXT, 0, 180, g->pz_title);
        ui_text_fit(x, y + 20, 0.4f, C_DIM, 0, 180, g->pz_info);
        y += 44;
        if (g->over) { ui_text(x, y, 0.65f, C_ACCENT2, 0, "Solved!"); y += 28; }
        else if (game_my_turn()) { ui_textf(x, y, 0.5f, C_ACCENT2, 0, "Find the best move\nfor %s", g->my_color == WHITE ? "White" : "Black"); y += 40; }
        else { ui_text(x, y, 0.5f, C_DIM, 0, "Opponent replies..."); y += 24; }
        if (g->pz_errors) { ui_textf(x, y, 0.42f, C_AMBER, 0, "%d wrong attempt%s", g->pz_errors, g->pz_errors > 1 ? "s" : ""); y += 18; }
        if (g->pz_shown) { ui_text(x, y, 0.42f, C_DIM, 0, "Solution shown"); y += 18; }
    } else if (g->local == LOCAL_TRAIN && !g->over) {
        int mine = game_my_turn();
        const char *st = mine ? "Your turn" : !engine_ready() ? "Engine starting..." : "Stockfish is thinking...";
        ui_text(x, y, 0.55f, mine ? C_ACCENT2 : C_DIM, 0, st);
        y += 26;
        if (in_check(&g->pos, g->pos.side)) { ui_chip(x, y, "Check!", C_RED, C_TEXT); y += 20; }
        if (g->fb_ply >= 0 && g->fb_ply >= g->ply - 2 && g->cls[g->fb_ply] && !browsing) {
            int c = g->cls[g->fb_ply];
            ui_rrect(x - 4, y, 184, c >= CLS_INACCURACY && S.train_bestmove ? 42 : 24, 6, C_SURFACE2);
            ui_textf(x + 4, y + 4, 0.5f, cls_color(c), 0, "%s %s%s", g->san[g->fb_ply], CLS_MARK[c], c == CLS_BEST ? "" : "");
            ui_text(x + 92, y + 5, 0.45f, cls_color(c), 0, CLS_NAME[c]);
            best_san(g->fb_ply, tmp);
            if (c >= CLS_INACCURACY && S.train_bestmove && tmp[0]) ui_textf(x + 4, y + 24, 0.42f, C_DIM, 0, "Best was %s", tmp);
            y += c >= CLS_INACCURACY && S.train_bestmove ? 48 : 30;
        }
        if (S.train_evalbar) { eval_text(eval_at(g->ply), tmp, sizeof tmp); ui_textf(x, y, 0.45f, C_DIM, 0, "Eval %s", tmp); y += 18; }
    } else if (g->over) {
        result_text(title, sizeof title, sub, sizeof sub);
        ui_text(x, y, 0.7f, C_TEXT, 0, title);
        ui_text(x, y + 30, 0.47f, C_DIM, 0, sub);
        y += 56;
        if (engine_ready() || g->local) { ui_text(x, y, 0.42f, C_FAINT, 0, "Review shows where it was won or lost"); y += 18; }
    } else if (g->my_color < 0) {
        ui_text(x, y, 0.55f, C_DIM, 0, "Spectating");
        y += 26;
    } else {
        int mine = game_my_turn();
        ui_text(x, y, 0.6f, mine ? C_ACCENT2 : C_DIM, 0, g->pending[0] ? "Move sent" : mine ? "Your turn" : "Opponent's turn");
        y += 28;
        if (in_check(&g->pos, g->pos.side)) {
            float k = 0.75f + 0.25f * pulse(0.012f);
            ui_chip(x, y, "Check!", RGBA((u8)(0xCC * k), (u8)(0x3B * k), (u8)(0x3B * k), 0xFF), C_TEXT);
            y += 22;
        }
        int opp_offers = g->my_color == WHITE ? g->bdraw : g->wdraw;
        int i_offered = g->my_color == WHITE ? g->wdraw : g->bdraw;
        int opp_tb = g->my_color == WHITE ? g->btakeback : g->wtakeback;
        int i_tb = g->my_color == WHITE ? g->wtakeback : g->btakeback;
        if (opp_offers) { ui_text(x, y, 0.45f, C_BLUE, 0, "Draw offered"); ui_text(x, y + 16, 0.4f, C_DIM, 0, "\xc2\xbd accepts   " G_Y " declines"); y += 36; }
        if (opp_tb) { ui_text(x, y, 0.45f, C_BLUE, 0, "Takeback requested"); ui_text(x, y + 16, 0.4f, C_DIM, 0, "Undo accepts   " G_Y " declines"); y += 36; }
        else if (i_tb) { ui_text(x, y, 0.42f, C_DIM, 0, "Takeback requested..."); y += 18; }
        else if (i_offered) { ui_text(x, y, 0.42f, C_DIM, 0, "You offered a draw"); y += 18; }
        if (g->opp_gone) { ui_text(x, y, 0.42f, C_AMBER, 0, "Opponent left the game"); y += 18; }
    }
    if (browsing) {
        char b[40];
        snprintf(b, sizeof b, "Viewing move %d of %d", d, g->ply);
        ui_chip(x, 150, b, C_BLUE, C_TEXT);
        ui_text(x, 170, 0.4f, g->new_while_browsing ? C_AMBER : C_DIM, 0, g->new_while_browsing ? "New move! " G_Y " back to live" : G_Y " back to live");
    } else if (!g->local && !g->reviewed && !g->reviewing) {
        char info[48];
        snprintf(info, sizeof info, "%s%s%s", g->speed, g->speed[0] ? " | " : "", g->rated ? "rated" : "casual");
        ui_text(x, 172, 0.4f, C_FAINT, 0, info);
    } else if (g->local == LOCAL_TRAIN && !g->reviewed && !g->reviewing) {
        ui_textf(x, 172, 0.4f, C_FAINT, 0, "Training | level %d | %s", S.train_level + 1, g->speed);
    }
    draw_toast(160);
}

/* Side panel grid: two 38x44 columns, five rows. */
#define PX0 241
#define PX1 281
#define PW 38
#define PH 44
#define PY(r) (2 + (r) * 47.6f)

static int panel_cell(int px, int py)
{
    int col = px >= PX1 ? 1 : 0, row = (int)((py - 2) / 47.6f);
    if (row < 0) row = 0;
    if (row > 4) row = 4;
    return row * 2 + col; /* 0 prev, 1 next, 2 live, 3 flip, 4 draw/again, 5 undo/again, 6-7 resign, 8-9 menu */
}

static void draw_arrow(const char *uci, int flipped, u32 c)
{
    if (!uci || strlen(uci) < 4) return;
    int from = SQ(uci[0] - 'a', uci[1] - '1'), to = SQ(uci[2] - 'a', uci[3] - '1');
    if (from < 0 || from > 63 || to < 0 || to > 63) return;
    float fx, fy, tx, ty;
    sq_xy(from, flipped, 0, 0, SQS, &fx, &fy);
    sq_xy(to, flipped, 0, 0, SQS, &tx, &ty);
    fx += 15; fy += 15; tx += 15; ty += 15;
    float dx = tx - fx, dy = ty - fy, len = sqrtf(dx * dx + dy * dy);
    if (len < 1) return;
    float ux = dx / len, uy = dy / len;
    float hx = tx - ux * 11, hy = ty - uy * 11;           /* base of the head */
    C2D_DrawLine(fx, fy, c, hx, hy, c, 6, 0.5f);
    C2D_DrawTriangle(tx, ty, c, hx - uy * 8, hy + ux * 8, c, hx + uy * 8, hy - ux * 8, c, 0.5f);
}

static void start_anim_if_needed(void)
{
    Game *g = &A.game;
    int d = disp_ply();
    if (d == g->shown_ply) return;
    if (d == g->shown_ply + 1 && S.anim && !g->suppress_anim && d > 0) {
        const Position *p = view_pos();
        Move m = g->hist[d - 1];
        memset(&g->anim, 0, sizeof g->anim);
        g->anim.active = 1;
        g->anim.from = m.from;
        g->anim.to = m.to;
        g->anim.pc = p->sq[m.to];
        g->anim.from2 = g->anim.to2 = -1;
        if (PTYPE(p->sq[m.to]) == KING && abs((int)m.to - (int)m.from) == 2) {
            g->anim.from2 = m.to > m.from ? m.from + 3 : m.from - 4;
            g->anim.to2 = m.to > m.from ? m.from + 1 : m.from - 1;
            g->anim.pc2 = p->sq[g->anim.to2];
        }
        g->anim.t0 = now_ms();
        g->anim.dur = S.anim == 1 ? 90 : 170;
    } else {
        g->anim.active = 0;
    }
    g->shown_ply = d;
    g->suppress_anim = 0;
}

static void bottom_game(void)
{
    Game *g = &A.game;
    start_anim_if_needed();
    const Position *p = view_pos();
    int d = disp_ply();
    int live = g->view_ply < 0;

    draw_board_squares(0, 0, SQS, g->flipped, S.coords);
    /* highlights */
    if (d > 0) {
        Move lm = g->hist[d - 1];
        float x, y;
        sq_xy(lm.from, g->flipped, 0, 0, SQS, &x, &y); ui_rect(x, y, SQS, SQS, RGBA(0xCD, 0xD2, 0x6A, 0x90));
        sq_xy(lm.to, g->flipped, 0, 0, SQS, &x, &y); ui_rect(x, y, SQS, SQS, RGBA(0xCD, 0xD2, 0x6A, 0x90));
    }
    if (live && g->sel >= 0) {
        float x, y;
        sq_xy(g->sel, g->flipped, 0, 0, SQS, &x, &y);
        ui_rect(x, y, SQS, SQS, RGBA(0x14, 0x55, 0x1E, 0x80));
    }
    if (in_check(p, p->side)) {
        int k = king_square(p, p->side);
        float x, y;
        sq_xy(k, g->flipped, 0, 0, SQS, &x, &y);
        float pk = pulse(0.01f);
        C2D_DrawCircleSolid(x + 15, y + 15, 0.5f, 13 + 2 * pk, RGBA(0xE0, 0x30, 0x30, 0x70));
        C2D_DrawCircleSolid(x + 15, y + 15, 0.5f, 9 + pk, RGBA(0xF0, 0x40, 0x40, 0x70));
    }
    int dragging = live && g->drag.active && g->drag.moved;
    if (dragging) {
        int hs = -1;
        if (g->drag.x < 240) {
            int sf = (int)g->drag.x / SQS, sr = (int)g->drag.y / SQS;
            if (sf > 7) sf = 7;
            if (sr > 7) sr = 7;
            hs = SQ(g->flipped ? 7 - sf : sf, g->flipped ? sr : 7 - sr);
        }
        if (hs >= 0) { float x, y; sq_xy(hs, g->flipped, 0, 0, SQS, &x, &y); ui_outline(x, y, SQS, SQS, 2, RGBA(0xFF, 0xFF, 0xFF, 0xB0)); }
    }

    /* pieces */
    float ap = 1;
    if (g->anim.active) {
        ap = (float)(now_ms() - g->anim.t0) / g->anim.dur;
        if (ap >= 1) { ap = 1; g->anim.active = 0; }
    }
    int skip1 = g->anim.active ? g->anim.to : -1;
    int skip2 = g->anim.active ? g->anim.to2 : -1;
    int lifted = (live && g->sel >= 0 && !dragging && !g->anim.active && p->sq[g->sel]) ? g->sel : -1;
    if (dragging) skip1 = g->drag.from;
    draw_position(p, 0, 0, SQS, g->flipped, skip1, skip2, lifted);

    /* legal move hints */
    if (live && g->sel >= 0 && S.legal_hints && game_my_turn()) {
        for (int i = 0; i < g->nlegal; i++) {
            if (g->legal[i].from != g->sel || (i > 0 && g->legal[i].to == g->legal[i - 1].to && g->legal[i].from == g->legal[i - 1].from)) continue;
            float x, y;
            sq_xy(g->legal[i].to, g->flipped, 0, 0, SQS, &x, &y);
            if (p->sq[g->legal[i].to]) {
                u32 c = RGBA(0x14, 0x55, 0x1E, 0x90);
                ui_rect(x, y, 7, 3, c); ui_rect(x, y, 3, 7, c);
                ui_rect(x + SQS - 7, y, 7, 3, c); ui_rect(x + SQS - 3, y, 3, 7, c);
                ui_rect(x, y + SQS - 3, 7, 3, c); ui_rect(x, y + SQS - 7, 3, 7, c);
                ui_rect(x + SQS - 7, y + SQS - 3, 7, 3, c); ui_rect(x + SQS - 3, y + SQS - 7, 3, 7, c);
            } else {
                C2D_DrawCircleSolid(x + 15, y + 15, 0.5f, 5, RGBA(0x14, 0x55, 0x1E, 0x90));
            }
        }
    }

    /* coach overlays: hint, best move after a mistake, best continuation in review */
    if (live && g->hint_level && g->hint_ply == g->ply && !g->over) {
        const char *hint = g->local == LOCAL_PUZZLE ? (g->pz_idx < g->pz_n ? g->pz_sol[g->pz_idx] : NULL) : g->best[g->ply];
        if (hint && hint[0]) {
            if (g->hint_level == 1) {
                float x, y;
                sq_xy(SQ(hint[0] - 'a', hint[1] - '1'), g->flipped, 0, 0, SQS, &x, &y);
                float k = pulse(0.01f);
                ui_outline(x, y, SQS, SQS, 2 + k, RGBA(0x36, 0x86, 0xD6, 0xE0));
            } else draw_arrow(hint, g->flipped, RGBA(0x36, 0x86, 0xD6, 0xB8));
        }
    }
    if (live && g->local == LOCAL_TRAIN && S.train_bestmove && g->fb_ply >= 0 && g->fb_ply >= g->ply - 2 &&
        g->cls[g->fb_ply] >= CLS_INACCURACY && !g->hint_level)
        draw_arrow(g->best[g->fb_ply], g->flipped, RGBA(0xE0, 0x9B, 0x2D, 0xA8));
    if (!live && g->reviewed && d < g->ply) draw_arrow(g->best[d], g->flipped, RGBA(0x7F, 0xB8, 0x3A, 0xA8));

    /* animated pieces (ease-out cubic) */
    if (g->anim.active) {
        float e = 1 - (1 - ap) * (1 - ap) * (1 - ap);
        float fx, fy, tx, ty;
        sq_xy(g->anim.from, g->flipped, 0, 0, SQS, &fx, &fy);
        sq_xy(g->anim.to, g->flipped, 0, 0, SQS, &tx, &ty);
        draw_piece(fx + (tx - fx) * e + 15, fy + (ty - fy) * e + 15, g->anim.pc, 1);
        if (g->anim.from2 >= 0) {
            sq_xy(g->anim.from2, g->flipped, 0, 0, SQS, &fx, &fy);
            sq_xy(g->anim.to2, g->flipped, 0, 0, SQS, &tx, &ty);
            draw_piece(fx + (tx - fx) * e + 15, fy + (ty - fy) * e + 15, g->anim.pc2, 1);
        }
    }

    if (lifted >= 0) {
        float x, y;
        sq_xy(lifted, g->flipped, 0, 0, SQS, &x, &y);
        draw_piece(x + 15, y + 13, p->sq[lifted], 1.12f); /* selected piece lifts slightly */
    }

    if (g->cursor_visible && live) {
        float x, y;
        sq_xy(g->cursor, g->flipped, 0, 0, SQS, &x, &y);
        ui_outline(x, y, SQS, SQS, 2, C_BLUE);
    }
    if (dragging) {
        float dx = g->drag.x, dy = g->drag.y - 10;
        if (dx > 240) dx = 240;
        draw_piece(dx, dy, p->sq[g->drag.from], 1.3f);
    }
    if (!live) {
        ui_rect(0, 0, 240, 15, RGBA(0x36, 0x86, 0xD6, 0xD8));
        ui_textf(120, 7.5f, 0.38f, C_TEXT, AL_CENTER | AL_VCENTER, "Move %d / %d   " G_L G_R " step   tap board: live", d, g->ply);
    }

    /* side panel: 2-column grid of icon buttons */
    ui_rect(240, 0, 80, 240, C_BG);
    int playing = !g->over && g->my_color >= 0 && g->loaded;
    int opp_offers = g->my_color == WHITE ? g->bdraw : g->wdraw;
    int opp_tb = g->my_color == WHITE ? g->btakeback : g->wtakeback;
    ui_icon_button(PX0, PY(0), PW, PH, ICON_PREV, NULL, d > 0 ? BTN_NORMAL : BTN_DISABLED, 0);
    ui_icon_button(PX1, PY(0), PW, PH, ICON_NEXT, NULL, d < g->ply ? BTN_NORMAL : BTN_DISABLED, 0);
    ui_icon_button(PX0, PY(1), PW, PH, ICON_LIVE, NULL, live ? BTN_DISABLED : BTN_BLUE, 0);
    ui_icon_button(PX1, PY(1), PW, PH, ICON_FLIP, NULL, BTN_NORMAL, 0);
    if (g->over) {
        int again = g->local || (A.last_action >= 0 && g->my_color >= 0);
        const char *al = g->local == LOCAL_PUZZLE ? (g_pz.source == PZS_LICHESS_THEME || g_pz.source == PZS_CHESSCOM_RANDOM || g_pz.source == PZS_OFFLINE ? "Next" : "Retry")
                       : g->local == LOCAL_TRAIN ? "New game" : "Again";
        ui_icon_button(PX0, PY(2), PW * 2 + 2, PH, ICON_AGAIN, al, again ? BTN_PRIMARY : BTN_DISABLED, 0);
        int can_review = !g->reviewing && !g->reviewed && g->ply > 0;
        ui_icon_button(PX0, PY(3), PW * 2 + 2, PH, ICON_CHART, g->reviewing ? "Reviewing" : g->reviewed ? "Reviewed" : "Review",
                       can_review ? BTN_NORMAL : BTN_DISABLED, 0);
    } else if (g->local == LOCAL_PUZZLE) {
        ui_icon_button(PX0, PY(2), PW, PH, ICON_BULB, NULL, game_my_turn() ? BTN_NORMAL : BTN_DISABLED, 0);
        ui_icon_button(PX1, PY(2), PW, PH, ICON_EYE, NULL, BTN_NORMAL, 0);
        ui_icon_button(PX0, PY(3), PW * 2 + 2, PH, ICON_AGAIN, "Retry", BTN_NORMAL, 0);
    } else if (g->local == LOCAL_TRAIN) {
        ui_icon_button(PX0, PY(2), PW, PH, ICON_BULB, NULL, S.train_hints && game_my_turn() ? BTN_NORMAL : BTN_DISABLED, 0);
        ui_icon_button(PX1, PY(2), PW, PH, ICON_UNDO, NULL, S.train_takebacks && g->ply ? BTN_NORMAL : BTN_DISABLED, 0);
        ui_icon_button(PX0, PY(3), PW * 2 + 2, PH, ICON_FLAG, "Resign", BTN_NORMAL, 0);
    } else {
        ui_icon_button(PX0, PY(2), PW, PH, ICON_DRAW, NULL, playing ? (opp_offers ? BTN_BLUE : BTN_NORMAL) : BTN_DISABLED, 0);
        ui_icon_button(PX1, PY(2), PW, PH, ICON_UNDO, NULL, playing && g->ply > 0 ? (opp_tb ? BTN_BLUE : BTN_NORMAL) : BTN_DISABLED, 0);
        ui_icon_button(PX0, PY(3), PW * 2 + 2, PH, ICON_FLAG, g->ply < 2 ? "Abort" : "Resign", playing ? BTN_NORMAL : BTN_DISABLED, 0);
    }
    ui_icon_button(PX0, PY(4), PW * 2 + 2, PH, ICON_HOME, "Menu", BTN_GHOST, 0);

    if (g->promo_open) {
        static const int types[4] = {QUEEN, ROOK, BISHOP, KNIGHT};
        ui_rect(0, 0, 240, 240, C_SHADE);
        ui_card(10, 70, 220, 100, C_SURFACE2);
        ui_text(120, 86, 0.5f, C_TEXT, AL_CENTER | AL_VCENTER, "Promote to");
        for (int i = 0; i < 4; i++) {
            float bx = 20 + i * 51, by = 100;
            if (i == g->promo_choice) ui_ring(bx, by, 46, 56, 6, 2, C_TEXT, C_ACCENT);
            else ui_rrect(bx, by, 46, 56, 6, C_SURFACE3);
            draw_piece(bx + 23, by + 28, MKPIECE(g->my_color, types[i]), 1.4f);
        }
    }
}

static int touch_square(int px, int py)
{
    Game *g = &A.game;
    int sf = px / SQS, sr = py / SQS;
    if (sf > 7) sf = 7;
    if (sr > 7) sr = 7;
    if (sf < 0) sf = 0;
    if (sr < 0) sr = 0;
    return SQ(g->flipped ? 7 - sf : sf, g->flipped ? sr : 7 - sr);
}

/* Tries the move sel -> sq. Returns 1 when a move was sent or the promotion picker opened. */
static int try_move(int sq, int dragged)
{
    Game *g = &A.game;
    for (int i = 0; i < g->nlegal; i++) {
        Move m = g->legal[i];
        if (m.from != g->sel || m.to != sq) continue;
        if (m.promo) { g->promo_open = 1; g->promo_choice = 0; g->promo_move = m; g->suppress_anim = dragged; return 1; }
        send_move(m, dragged);
        return 1;
    }
    return 0;
}

static void game_square_tap(int sq)
{
    Game *g = &A.game;
    g->cursor = sq;
    if (!game_my_turn()) return;
    int pc = g->pos.sq[sq];
    int mine = pc && (int)PCOLOR(pc) == g->my_color;
    if (g->sel < 0) { if (mine) { g->sel = sq; sound_play(SND_CLICK); } return; }
    if (sq == g->sel) { g->sel = -1; return; }
    if (mine) { g->sel = sq; sound_play(SND_CLICK); return; }
    if (!try_move(sq, 0)) { g->sel = -1; sound_play(SND_ERROR); }
}

static void game_promote(int choice)
{
    static const int types[4] = {QUEEN, ROOK, BISHOP, KNIGHT};
    Game *g = &A.game;
    Move m = g->promo_move;
    m.promo = (uint8_t)types[choice];
    g->promo_open = 0;
    send_move(m, g->suppress_anim);
}

static void train_hint(void)
{
    Game *g = &A.game;
    if (!S.train_hints || !game_my_turn()) return;
    if (!g->best[g->ply][0]) {
        toast(engine_ready() ? "Stockfish is still thinking..." : "Engine starting...");
        int queued = g->job_inflight;
        for (int i = 0; i < g->jobq_n; i++) queued |= g->jobq[i] == ((JOB_TURN << 16) | g->ply);
        if (!queued) { job_push(JOB_TURN, g->ply); job_dispatch(); }
        return;
    }
    if (g->hint_level < 2) g->hint_level++;
    g->hint_ply = g->ply;
    g->hints_used++;
    sound_play(SND_CLICK);
}

static void game_menu_button(void)
{
    if (A.game.local == LOCAL_PUZZLE) { leave_game(); return; }
    if (game_is_live()) A.modal = MODAL_LEAVE;
    else leave_game();
}

static void input_game(u32 kd, u32 kh, u32 ku, const touchPosition *tp)
{
    Game *g = &A.game;
    static touchPosition last_tp;
    if (kh & KEY_TOUCH) last_tp = *tp;

    if (g->promo_open) {
        if (kd & KEY_LEFT) g->promo_choice = (g->promo_choice + 3) % 4;
        if (kd & KEY_RIGHT) g->promo_choice = (g->promo_choice + 1) % 4;
        if (kd & KEY_A) game_promote(g->promo_choice);
        if (kd & KEY_B) { g->promo_open = 0; g->sel = -1; }
        if (kd & KEY_TOUCH)
            for (int i = 0; i < 4; i++)
                if (ui_hit(tp, 20 + i * 51, 100, 46, 56)) { game_promote(i); return; }
        return;
    }

    if (kd & KEY_START) { game_menu_button(); return; }
    if (kd & KEY_SELECT) g->flipped ^= 1;
    if (kd & KEY_X) { open_incoming(); return; }
    if (kd & KEY_B) { g->sel = -1; g->drag.active = 0; }

    /* history browsing */
    if (repeat_key(kd, kh, KEY_L)) view_step(-1);
    if (repeat_key(kd, kh, KEY_R)) view_step(+1);
    if (kd & KEY_Y) {
        if (g->view_ply >= 0) view_live();
        else if (!g->over && g->my_color >= 0 && (g->my_color == WHITE ? g->bdraw : g->wdraw)) {
            game_action(REQ_DRAW, "draw/no");
            toast("Draw declined");
        } else if (!g->over && g->my_color >= 0 && (g->my_color == WHITE ? g->btakeback : g->wtakeback)) {
            game_action(REQ_TAKEBACK, "takeback/no");
            toast("Takeback declined");
        }
    }

    int live = g->view_ply < 0;
    int f = FILE_OF(g->cursor), r = RANK_OF(g->cursor);
    int dir = g->flipped ? -1 : 1;
    if (kd & (KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT)) {
        if (g->cursor_visible) {
            if (kd & KEY_DUP) r += dir;
            if (kd & KEY_DDOWN) r -= dir;
            if (kd & KEY_DRIGHT) f += dir;
            if (kd & KEY_DLEFT) f -= dir;
            if (f < 0) f = 0;
            if (f > 7) f = 7;
            if (r < 0) r = 0;
            if (r > 7) r = 7;
            g->cursor = SQ(f, r);
        }
        g->cursor_visible = 1;
    }
    if ((kd & KEY_A) && g->cursor_visible) { if (!live) view_live(); else game_square_tap(g->cursor); }

    /* touch: side panel */
    if ((kd & KEY_TOUCH) && tp->px >= 240) {
        int cell = panel_cell(tp->px, tp->py);
        int playing = !g->over && g->my_color >= 0 && g->loaded;
        switch (cell) {
        case 0: view_step(-1); break;
        case 1: view_step(+1); break;
        case 2: view_live(); break;
        case 3: g->flipped ^= 1; sound_play(SND_CLICK); break;
        case 4: case 5:
            if (g->over) {
                if (g->local == LOCAL_PUZZLE) {
                    if (g_pz.source == PZS_OFFLINE) fetch_puzzle(PZS_OFFLINE);
                    else if (g_pz.source == PZS_LICHESS_THEME || g_pz.source == PZS_CHESSCOM_RANDOM) { fetch_puzzle(g_pz.source); toast("Loading the next puzzle..."); }
                    else start_puzzle_from_saved();
                }
                else if (g->local == LOCAL_TRAIN) start_training();
                else if (A.last_action >= 0 && g->my_color >= 0) play_again();
            }
            else if (g->local == LOCAL_PUZZLE) { if (cell == 4) puzzle_hint(); else puzzle_show_solution(); }
            else if (g->local == LOCAL_TRAIN) { if (cell == 4) train_hint(); else train_takeback(); }
            else if (playing && cell == 4) {
                int opp_offers = g->my_color == WHITE ? g->bdraw : g->wdraw;
                game_action(REQ_DRAW, "draw/yes");
                toast(opp_offers ? "Draw accepted" : "Draw offered");
            } else if (playing && cell == 5 && g->ply > 0) {
                int opp_tb = g->my_color == WHITE ? g->btakeback : g->wtakeback;
                game_action(REQ_TAKEBACK, "takeback/yes");
                toast(opp_tb ? "Takeback accepted" : "Takeback requested");
            }
            break;
        case 6: case 7:
            if (g->over) start_review();
            else if (g->local == LOCAL_PUZZLE) start_puzzle_from_saved();
            else if (playing) A.modal = MODAL_RESIGN;
            break;
        default: game_menu_button(); break;
        }
        return;
    }

    /* touch: board */
    if ((kd & KEY_TOUCH) && tp->px < 240) {
        g->cursor_visible = 0;
        if (!live) { view_live(); toast("Back to the current position"); return; }
        int sq = touch_square(tp->px, tp->py);
        g->cursor = sq;
        if (!game_my_turn()) return;
        int pc = g->pos.sq[sq];
        int mine = pc && (int)PCOLOR(pc) == g->my_color;
        if (mine && S.drag) {
            g->drag.active = 1;
            g->drag.from = sq;
            g->drag.moved = 0;
            g->drag.was_selected = (g->sel == sq);
            g->drag.sx = g->drag.x = tp->px;
            g->drag.sy = g->drag.y = tp->py;
            if (g->sel != sq) sound_play(SND_CLICK);
            g->sel = sq;
        } else {
            game_square_tap(sq);
        }
        return;
    }
    if (g->drag.active && (kh & KEY_TOUCH)) {
        g->drag.x = tp->px;
        g->drag.y = tp->py;
        float dx = g->drag.x - g->drag.sx, dy = g->drag.y - g->drag.sy;
        if (dx * dx + dy * dy > 36) g->drag.moved = 1;
    }
    if (g->drag.active && (ku & KEY_TOUCH)) {
        g->drag.active = 0;
        if (!game_my_turn()) return;
        if (!g->drag.moved) {
            if (g->drag.was_selected) g->sel = -1; /* second tap on the same piece deselects */
            return;
        }
        if (last_tp.px >= 240) { g->sel = -1; return; }
        int target = touch_square(last_tp.px, last_tp.py);
        if (target == g->drag.from) return;
        if (!try_move(target, 1)) { g->sel = -1; sound_play(SND_ERROR); }
    }
}

/* Per-frame game upkeep: low-time warnings, sleep policy, connection keep-alive. */
static void game_tick(void)
{
    Game *g = &A.game;
    int live = A.state == ST_GAME && g->id[0] && game_is_live();

    if (live && !g->corr && g->pos.side == g->my_color && g->ply >= 2) {
        long t = clock_ms(g->my_color);
        if (t < 20000 && !(g->lowtime_flags & 1)) { g->lowtime_flags |= 1; sound_play(SND_LOWTIME); }
        if (t < 10000 && !(g->lowtime_flags & 2)) { g->lowtime_flags |= 2; sound_play(SND_LOWTIME); }
        if (t > 22000) g->lowtime_flags = 0;
    }

    /* local games: engine, puzzle replies, local clock */
    if (g->id[0] && (g->local || g->reviewing)) engine_tick();
    puzzle_tick();
    if (live && g->local == LOCAL_TRAIN && !g->corr && g->ply >= 2 && clock_ms(g->pos.side) == 0) {
        g->over = 1;
        copy(g->status, sizeof g->status, "outoftime");
        copy(g->winner, sizeof g->winner, g->pos.side == WHITE ? "black" : "white");
        job_clear();
        save_training();
        sound_play(SND_END);
    }

    int block_sleep = live && !g->corr && S.keep_awake;
    if (block_sleep != A.sleep_blocked) {
        aptSetSleepAllowed(!block_sleep);
        A.sleep_blocked = block_sleep;
        applog("sleep %s", block_sleep ? "blocked (live game)" : "allowed");
    }
    net_keepalive(live && !g->local);
}

/* ======================================================================== */
/* Main                                                                      */
/* ======================================================================== */

int main(void)
{
    gfxInitDefault();
    romfsInit();
    osSetSpeedupEnable(true);
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    C3D_RenderTarget *top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget *bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    ui_init();

    applog_open();
    applog("lichess3ds starting");
    memset(&A, 0, sizeof A);
    A.last_action = -1;
    A.game.sel = -1;
    A.game.view_ply = -1;
    settings_load();
    discover_piece_sets();
    load_piece_set(S.piece_set);
    g_splash = C2D_SpriteSheetLoad("romfs:/gfx/splash.t3x");
    g_splash_until = g_splash ? osGetTime() + 1800 : 0;
    int snd = sound_init();
    sound_set(S.sound, S.volume);
    applog("sets: %d, splash: %s, sound: %s", g_nsets, g_splash ? "ok" : "missing", snd ? "ok" : "unavailable (no dspfirm.cdc?)");

    int nerr = net_init();
    applog("net_init: %d", nerr);
    g_ac_ok = acInit() == 0;
    g_net_ok = nerr == 0;
    int have_token = load_token();
    if (nerr) go_offline("Network unavailable: offline mode");
    else if (have_token && !wifi_up()) go_offline("No internet connection: offline mode");
    else if (have_token) start_loading();
    else A.state = ST_TOKEN;

    State shown_state = A.state;
    u64 perf_t = osGetTime();
    float perf_cpu = 0, perf_gpu = 0;
    int perf_n = 0;
    while (aptMainLoop() && !A.quit) {
        hidScanInput();
        u32 kd = hidKeysDown(), kh = hidKeysHeld(), ku = hidKeysUp();
        touchPosition tp;
        hidTouchRead(&tp);

        if (!nerr) process_net();

        int splash = g_splash_until && now_ms() < g_splash_until;
        if (splash && (kd & (KEY_TOUCH | KEY_A | KEY_B | KEY_X | KEY_Y | KEY_START))) { g_splash_until = 0; splash = 0; kd = 0; }
        if (splash) kd = 0;

        if (kd & KEY_TOUCH) { g_ripple_x = tp.px; g_ripple_y = tp.py; g_ripple_t = now_ms(); }

        if (A.modal != MODAL_NONE) {
            input_modal(kd, &tp);
        } else {
            switch (A.state) {
            case ST_TOKEN: input_token(kd, &tp); break;
            case ST_LOADING: input_loading(kd, &tp); break;
            case ST_MENU: input_menu(kd, kh, &tp); break;
            case ST_SETUP: input_setup(kd, kh, &tp); break;
            case ST_WAITING: input_waiting(kd, &tp); break;
            case ST_MYGAMES: input_mygames(kd, kh, &tp); break;
            case ST_INCOMING: input_incoming(kd, &tp); break;
            case ST_SETTINGS: input_settings(kd, kh, &tp); break;
            case ST_GAME: input_game(kd, kh, ku, &tp); break;
            case ST_PUZZLES: input_puzzles(kd, kh, &tp); break;
            }
        }
        if (A.quit) break;
        if (!nerr) game_tick();

        if (A.state != shown_state) { shown_state = A.state; g_trans_t = now_ms(); g_hl_y = -1; }
        float tp_ = (now_ms() - g_trans_t) / 180.0f;
        if (tp_ > 1) tp_ = 1;
        float te = 1 - (1 - tp_) * (1 - tp_) * (1 - tp_);   /* ease-out */

        /* frame cost, logged every 10 s (helps diagnose network starvation) */
        perf_cpu += C3D_GetProcessingTime();
        perf_gpu += C3D_GetDrawingTime();
        perf_n++;
        if (osGetTime() - perf_t > 10000) {
            applog("frame: cpu %.1f ms, gpu %.1f ms avg over %d frames", perf_cpu / perf_n, perf_gpu / perf_n, perf_n);
            perf_t = osGetTime();
            perf_cpu = perf_gpu = 0;
            perf_n = 0;
        }

        C2D_TextBufClear(g_tb);
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);

        C2D_TargetClear(top, C_BG);
        C2D_SceneBegin(top);
        if (splash) {
            top_splash("Unofficial client for lichess.org");
            C2D_TargetClear(bot, C_BG);
            C2D_SceneBegin(bot);
            bottom_pattern();
            ui_text(160, 120, 0.45f, C_DIM, AL_CENTER | AL_VCENTER, "Tap or press any button");
            C3D_FrameEnd(0);
            continue;
        }
        C2D_ViewReset();
        C2D_ViewTranslate((1 - te) * 14, 0);  /* new screens slide in */
        switch (A.state) {
        case ST_TOKEN: top_token(); break;
        case ST_LOADING: top_loading(); break;
        case ST_MENU: top_menu(); break;
        case ST_SETUP: top_setup(); break;
        case ST_WAITING: top_waiting(); break;
        case ST_MYGAMES: top_mygames(); break;
        case ST_INCOMING: top_incoming(); break;
        case ST_SETTINGS: top_settings(); break;
        case ST_GAME: top_game(); break;
        case ST_PUZZLES: top_puzzles(); break;
        }
        C2D_ViewReset();
        if (te < 1) ui_rect(0, 0, 400, 240, RGBA(0x16, 0x15, 0x12, (u8)(200 * (1 - te))));
        if (A.state != ST_GAME) draw_toast(186);
        if (A.modal != MODAL_NONE) ui_rect(0, 0, 400, 240, C_SHADE);

        C2D_TargetClear(bot, C_BG);
        C2D_SceneBegin(bot);
        C2D_ViewReset();
        C2D_ViewTranslate((1 - te) * 14, 0);
        switch (A.state) {
        case ST_TOKEN: bottom_token(); break;
        case ST_LOADING: bottom_loading(); break;
        case ST_MENU: bottom_menu(); break;
        case ST_SETUP: bottom_setup(); break;
        case ST_WAITING: bottom_waiting(); break;
        case ST_MYGAMES: bottom_mygames(); break;
        case ST_INCOMING: bottom_incoming(); break;
        case ST_SETTINGS: bottom_settings(); break;
        case ST_GAME: bottom_game(); break;
        case ST_PUZZLES: bottom_puzzles(); break;
        }
        C2D_ViewReset();
        if (te < 1) ui_rect(0, 0, 320, 240, RGBA(0x16, 0x15, 0x12, (u8)(200 * (1 - te))));
        if (A.modal != MODAL_NONE) draw_modal_bottom();
        draw_ripple();

        C3D_FrameEnd(0);
    }

    applog("exiting");
    if (A.sleep_blocked) aptSetSleepAllowed(true);
    settings_save();
    engine_shutdown();
    if (!nerr) net_exit();
    sound_exit();
    ui_exit();
    if (g_pieces) C2D_SpriteSheetFree(g_pieces);
    if (g_splash) C2D_SpriteSheetFree(g_splash);
    applog_close();
    C2D_Fini();
    C3D_Fini();
    if (g_ac_ok) acExit();
    romfsExit();
    gfxExit();
    return 0;
}
