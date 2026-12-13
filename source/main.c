/*
 * lichess3ds - an unofficial Lichess client for the Nintendo 3DS (homebrew).
 * Uses the Lichess Board API: https://lichess.org/api#tag/Board
 */
#include <3ds.h>
#include <citro2d.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "chess.h"
#include "json.h"
#include "net.h"

/* Main-thread stack (the .3dsx default is only 32 KB). */
u32 __stacksize__ = 0x40000;

#define TOKEN_DIR  "sdmc:/3ds/lichess3ds"
#define TOKEN_PATH TOKEN_DIR "/token.txt"
#define MAX_PLY    1024
#define MAX_INC    8
#define MAX_GAMES  32
#define MAX_KNOWN  64

/* Stream slots */
enum { TAG_EVENTS = 0, TAG_GAME = 1, TAG_WAIT = 2 };
/* Request tags */
enum {
    REQ_ACCOUNT = 10, REQ_MOVE, REQ_RESIGN, REQ_ABORT, REQ_DRAW, REQ_CHALLENGE, REQ_AI,
    REQ_PLAYING, REQ_ACCEPT, REQ_DECLINE, REQ_CANCEL, REQ_SEEK_CORR
};

typedef enum { ST_TOKEN, ST_LOADING, ST_MENU, ST_SETUP, ST_WAITING, ST_MYGAMES, ST_INCOMING, ST_GAME } State;
enum { SETUP_SEEK, SETUP_FRIEND, SETUP_AI };
enum { WAIT_SEEK, WAIT_CHALLENGE, WAIT_AI, WAIT_ACCEPT, WAIT_SIMPLE };
enum { ROW_USER, ROW_LEVEL, ROW_TC, ROW_COLOR, ROW_RATED, ROW_START, ROW_BACK };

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

static const char *RATED_OPTS[] = {"Casual", "Rated"};
static const char *COLOR_OPTS[] = {"Random", "White", "Black"};
static const char *COLOR_KEYS[] = {"random", "white", "black"};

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
    Move last;
    int has_last;
    long wtime, btime;
    u64 stamp;
    char status[20], winner[8], speed[16];
    int rated, corr, over;
    int wdraw, bdraw;
    int opp_gone, claim_secs;
    Move legal[MAX_MOVES];
    int nlegal;
    int sel, cursor, cursor_visible;
    int promo_open, promo_choice;
    Move promo_move;
    u64 confirm_until;
    u64 reconnect_at;
} Game;

static struct {
    State state, prev_state;
    char token[128];
    char my_id[48], my_name[48];
    char toast[200];
    u64 toast_until;
    char error[200];
    int menu_sel;

    int setup_kind, row_sel, tc_sel, rated_sel, color_sel, level_sel;
    char friend_name[40];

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
    int ngames, games_loading, games_sel;

    Game game;
    int game_seq;
    int quit;
} A;

/* ======================================================================== */
/* Utilities                                                                 */
/* ======================================================================== */

static u64 now_ms(void) { return osGetTime(); }

static void copy(char *dst, size_t n, const char *src) { snprintf(dst, n, "%s", src ? src : ""); }

static void toast(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(A.toast, sizeof A.toast, fmt, ap);
    va_end(ap);
    A.toast_until = now_ms() + 4000;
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

static int keyboard(const char *hint, const char *initial, char *out, size_t n, int password)
{
    static SwkbdState kb; /* static: keep the applet state off the stack */
    static char buf[128];
    memset(&kb, 0, sizeof kb);
    memset(buf, 0, sizeof buf);
    int maxlen = (int)n - 1;
    if (maxlen > (int)sizeof buf - 1) maxlen = (int)sizeof buf - 1;
    applog("keyboard: init (max %d)", maxlen);
    swkbdInit(&kb, SWKBD_TYPE_WESTERN, 2, maxlen);
    swkbdSetHintText(&kb, hint);
    if (initial && initial[0]) swkbdSetInitialText(&kb, initial);
    swkbdSetValidation(&kb, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    if (password) swkbdSetPasswordMode(&kb, SWKBD_PASSWORD_HIDE_DELAY);
    applog("keyboard: launching applet");
    SwkbdButton b = swkbdInputText(&kb, buf, sizeof buf);
    applog("keyboard: returned button %d, result %d, %u chars", (int)b, (int)swkbdGetResult(&kb), (unsigned)strlen(buf));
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

/* ======================================================================== */
/* Lichess flows                                                             */
/* ======================================================================== */

static void go_menu(void)
{
    A.state = ST_MENU;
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
    A.game.cursor = SQ(4, 1);
    pos_startpos(&A.game.start);
    A.game.pos = A.game.start;
    A.game_seq++;
    remember_game(id);
    game_stream_connect();
    A.state = ST_GAME;
}

static void leave_game(void)
{
    net_stream_stop(TAG_GAME);
    A.game.id[0] = 0;
    go_menu();
}

static void start_seek(void)
{
    const TimeCtl *tc = &SEEK_TC[A.tc_sel];
    const char *rated = A.rated_sel ? "true" : "false";
    char body[160];
    if (tc->days) {
        snprintf(body, sizeof body, "rated=%s&days=%d&variant=standard", rated, tc->days);
        net_request(REQ_SEEK_CORR, 0, "POST", "/api/board/seek", body);
        start_waiting(WAIT_SIMPLE, "Posting correspondence seek (%s)...", tc->label);
    } else {
        snprintf(body, sizeof body, "rated=%s&time=%d&increment=%d&variant=standard", rated, tc->minutes, tc->inc);
        A.wait_gen = net_stream_start(TAG_WAIT, "POST", "/api/board/seek", body);
        start_waiting(WAIT_SEEK, "Looking for an opponent\n%s %s", tc->label, RATED_OPTS[A.rated_sel]);
    }
}

static void start_friend_challenge(void)
{
    if (!valid_username(A.friend_name)) { toast("Enter a valid Lichess username first"); return; }
    if (!strcasecmp(A.friend_name, A.my_id)) { toast("You can't challenge yourself"); return; }
    const TimeCtl *tc = &CHAL_TC[A.tc_sel];
    const char *rated = A.rated_sel ? "true" : "false";
    char body[200], path[96];
    snprintf(path, sizeof path, "/api/challenge/%s", A.friend_name);
    A.chal_id[0] = 0;
    if (tc->days) {
        snprintf(body, sizeof body, "rated=%s&days=%d&color=%s&variant=standard", rated, tc->days, COLOR_KEYS[A.color_sel]);
        net_request(REQ_CHALLENGE, 0, "POST", path, body);
        start_waiting(WAIT_SIMPLE, "Sending challenge to %s...", A.friend_name);
    } else {
        snprintf(body, sizeof body, "rated=%s&clock.limit=%d&clock.increment=%d&color=%s&variant=standard&keepAliveStream=true",
                 rated, tc->minutes * 60, tc->inc, COLOR_KEYS[A.color_sel]);
        A.wait_gen = net_stream_start(TAG_WAIT, "POST", path, body);
        start_waiting(WAIT_CHALLENGE, "Waiting for %s to accept\n%s %s", A.friend_name, tc->label, RATED_OPTS[A.rated_sel]);
    }
}

static void start_ai(void)
{
    const TimeCtl *tc = &CHAL_TC[A.tc_sel];
    char body[200];
    if (tc->days)
        snprintf(body, sizeof body, "level=%d&days=%d&color=%s&variant=standard", A.level_sel + 1, tc->days, COLOR_KEYS[A.color_sel]);
    else
        snprintf(body, sizeof body, "level=%d&clock.limit=%d&clock.increment=%d&color=%s&variant=standard",
                 A.level_sel + 1, tc->minutes * 60, tc->inc, COLOR_KEYS[A.color_sel]);
    net_request(REQ_AI, 0, "POST", "/api/challenge/ai", body);
    start_waiting(WAIT_AI, "Starting a game against Stockfish level %d...", A.level_sel + 1);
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

static void accept_incoming(void)
{
    if (!A.ninc) return;
    Incoming *c = &A.inc[0];
    char path[96];
    snprintf(path, sizeof path, "/api/challenge/%s/accept", c->id);
    net_request(REQ_ACCEPT, 0, "POST", path, NULL);
    copy(A.chal_id, sizeof A.chal_id, c->id);
    if (A.game.id[0]) { net_stream_stop(TAG_GAME); A.game.id[0] = 0; }
    start_waiting(WAIT_ACCEPT, "Accepting challenge from %s...", c->name);
    remove_incoming(A.chal_id);
}

static void decline_incoming(void)
{
    if (!A.ninc) return;
    char path[96];
    snprintf(path, sizeof path, "/api/challenge/%s/decline", A.inc[0].id);
    net_request(REQ_DECLINE, 0, "POST", path, "reason=generic");
    toast("Declined challenge from %s", A.inc[0].name);
    remove_incoming(A.inc[0].id);
    if (!A.ninc && A.state == ST_INCOMING) A.state = A.prev_state == ST_GAME && A.game.id[0] ? ST_GAME : ST_MENU;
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
    net_request(REQ_PLAYING, 0, "GET", "/api/account/playing?nb=30", NULL);
}

/* ======================================================================== */
/* Game state                                                                */
/* ======================================================================== */

static void game_rebuild(void)
{
    Game *g = &A.game;
    g->pos = g->start;
    g->ply = 0;
    g->has_last = 0;
    static char all[sizeof g->server_moves + 8]; /* static: keep it off the small main stack */
    snprintf(all, sizeof all, "%s%s%s", g->server_moves, (g->pending[0] && g->server_moves[0]) ? " " : "", g->pending);
    char *save = NULL;
    for (char *tok = strtok_r(all, " ", &save); tok; tok = strtok_r(NULL, " ", &save)) {
        Move m;
        if (!parse_uci(&g->pos, tok, &m)) {
            if (g->pending[0] && !strcmp(tok, g->pending)) g->pending[0] = 0;
            break;
        }
        if (g->ply < MAX_PLY) move_to_san(&g->pos, m, g->san[g->ply]);
        make_move(&g->pos, m);
        g->last = m;
        g->has_last = 1;
        g->ply++;
    }
    g->nlegal = gen_legal(&g->pos, g->legal);
    if (g->sel >= 0) {
        int pc = g->pos.sq[g->sel];
        if (!pc || (int)PCOLOR(pc) != g->my_color) g->sel = -1;
    }
}

static int game_my_turn(void)
{
    Game *g = &A.game;
    return g->loaded && !g->over && g->my_color >= 0 && g->pos.side == g->my_color && !g->pending[0];
}

static void game_apply_state(const JNode *st)
{
    Game *g = &A.game;
    if (!st) return;
    copy(g->server_moves, sizeof g->server_moves, json_str(st, "moves", ""));
    g->server_ply = count_tokens(g->server_moves);
    g->wtime = (long)json_num(st, "wtime", 0);
    g->btime = (long)json_num(st, "btime", 0);
    g->stamp = now_ms();
    copy(g->status, sizeof g->status, json_str(st, "status", "started"));
    copy(g->winner, sizeof g->winner, json_str(st, "winner", ""));
    g->wdraw = json_bool(st, "wdraw", 0);
    g->bdraw = json_bool(st, "bdraw", 0);
    if (g->pending[0] && g->server_ply > g->pending_base) g->pending[0] = 0;
    g->over = strcmp(g->status, "started") && strcmp(g->status, "created");
    if (g->over) { g->sel = -1; g->promo_open = 0; g->pending[0] = 0; g->opp_gone = 0; }
    game_rebuild();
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
    if (json_has(j, "error")) {
        toast("Game: %s", json_str(j, "error", "error"));
        return;
    }
    if (!strcmp(type, "gameFull")) {
        JNode *w = json_get(j, "white"), *b = json_get(j, "black");
        player_label(w, g->wname, sizeof g->wname);
        player_label(b, g->bname, sizeof g->bname);
        g->my_color = -1;
        if (w && !strcasecmp(json_str(w, "id", ""), A.my_id)) g->my_color = WHITE;
        else if (b && !strcasecmp(json_str(b, "id", ""), A.my_id)) g->my_color = BLACK;
        g->flipped = (g->my_color == BLACK);
        const char *fen = json_str(j, "initialFen", "startpos");
        if (!strcmp(fen, "startpos") || !pos_from_fen(&g->start, fen)) pos_startpos(&g->start);
        copy(g->speed, sizeof g->speed, json_str(j, "speed", ""));
        g->corr = !strcmp(g->speed, "correspondence") || !strcmp(g->speed, "unlimited");
        g->rated = json_bool(j, "rated", 0);
        JNode *v = json_get(j, "variant");
        const char *vk = json_str(v, "key", "standard");
        if (strcmp(vk, "standard") && strcmp(vk, "fromPosition")) toast("Variant '%s' is not supported", vk);
        g->loaded = 1;
        game_apply_state(json_get(j, "state"));
        if (g->my_color >= 0) {
            int k = king_square(&g->pos, g->my_color);
            if (k >= 0) g->cursor = k;
        }
    } else if (!strcmp(type, "gameState")) {
        game_apply_state(j);
    } else if (!strcmp(type, "chatLine")) {
        if (!strcmp(json_str(j, "room", "player"), "player"))
            toast("%s: %s", json_str(j, "username", "?"), json_str(j, "text", ""));
    } else if (!strcmp(type, "opponentGone")) {
        g->opp_gone = json_bool(j, "gone", 0);
        g->claim_secs = (int)json_num(j, "claimWinInSeconds", -1);
    }
}

static void send_move(Move m)
{
    Game *g = &A.game;
    char uci[6], path[96];
    move_to_uci(m, uci);
    copy(g->pending, sizeof g->pending, uci);
    g->pending_base = g->server_ply;
    g->sel = -1;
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
        JNode *opp = json_get(g, "opponent");
        const char *oname = json_str(opp, "username", "opponent");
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
        if (is_new && now_ms() - A.ev_connected_at > 4000 && !(A.state == ST_GAME && !strcmp(A.game.id, id)))
            toast("New game vs %s - see My games", oname);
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
        toast("Challenge from %s! Press X", in->name);
    } else if (!strcmp(type, "challengeCanceled") || !strcmp(type, "challengeDeclined")) {
        JNode *c = json_get(j, "challenge");
        const char *id = json_str(c, "id", "");
        remove_incoming(id);
        if (A.state == ST_INCOMING && !A.ninc) A.state = (A.prev_state == ST_GAME && A.game.id[0]) ? ST_GAME : ST_MENU;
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
    }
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
        start_events();
        go_menu();
        toast("Signed in as %s", A.my_name);
        break;
    }
    case REQ_MOVE:
        if (m->gen != A.game_seq) break;
        if (!ok) {
            toast("Move rejected: %s", err);
            A.game.pending[0] = 0;
            game_rebuild();
        }
        break;
    case REQ_RESIGN: case REQ_ABORT: case REQ_DRAW:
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
        } else { go_menu(); toast("%s", err); }
        break;
    case REQ_CHALLENGE:
        if (A.state != ST_WAITING) break;
        go_menu();
        if (ok) toast("Challenge sent to %s. It stays open until they answer.", A.friend_name);
        else toast("%s", err);
        break;
    case REQ_SEEK_CORR:
        if (A.state != ST_WAITING) break;
        go_menu();
        if (ok) toast("Seek posted. The game will appear in My games.");
        else toast("%s", err);
        break;
    case REQ_ACCEPT:
        if (A.state != ST_WAITING || A.wait_kind != WAIT_ACCEPT) break;
        if (ok) enter_game(A.chal_id);
        else { go_menu(); toast("%s", err); }
        break;
    case REQ_DECLINE: case REQ_CANCEL:
        if (!ok && m->code != 404) toast("%s", err);
        break;
    case REQ_PLAYING: {
        if (A.state != ST_MYGAMES) break;
        A.games_loading = 0;
        A.ngames = 0;
        if (!ok) { toast("%s", err); break; }
        JNode *j = json_parse(m->data);
        JNode *arr = json_get(j, "nowPlaying");
        for (JNode *e = arr ? arr->child : NULL; e && A.ngames < MAX_GAMES; e = e->next) {
            GameEntry *ge = &A.games[A.ngames];
            const char *id = json_str(e, "gameId", "");
            if (!valid_id(id)) continue;
            copy(ge->id, sizeof ge->id, id);
            JNode *opp = json_get(e, "opponent");
            int r = (int)json_num(opp, "rating", 0);
            if (r) snprintf(ge->opp, sizeof ge->opp, "%s (%d)", json_str(opp, "username", "?"), r);
            else copy(ge->opp, sizeof ge->opp, json_str(opp, "username", "?"));
            ge->my_turn = json_bool(e, "isMyTurn", 0);
            snprintf(ge->info, sizeof ge->info, "%s, %s, you play %s", json_str(e, "speed", ""),
                     json_bool(e, "rated", 0) ? "rated" : "casual", json_str(e, "color", ""));
            remember_game(id);
            A.ngames++;
        }
        json_free(j);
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
/* Drawing helpers                                                           */
/* ======================================================================== */

#define RGBA(r, g, b, a) C2D_Color32(r, g, b, a)
#define C_BG      RGBA(0x16, 0x15, 0x12, 0xFF)
#define C_PANEL   RGBA(0x2B, 0x29, 0x26, 0xFF)
#define C_PANEL2  RGBA(0x3A, 0x37, 0x33, 0xFF)
#define C_TEXT    RGBA(0xE6, 0xE6, 0xE6, 0xFF)
#define C_DIM     RGBA(0x9A, 0x9A, 0x9A, 0xFF)
#define C_ACCENT  RGBA(0x62, 0x99, 0x24, 0xFF)
#define C_BLUE    RGBA(0x3B, 0x7B, 0xC8, 0xFF)
#define C_RED     RGBA(0xC3, 0x40, 0x40, 0xFF)
#define C_LIGHT   RGBA(0xF0, 0xD9, 0xB5, 0xFF)
#define C_DARK    RGBA(0xB5, 0x88, 0x63, 0xFF)
#define C_LASTMV  RGBA(0xCD, 0xD2, 0x6A, 0x99)
#define C_SELECT  RGBA(0x14, 0x55, 0x1E, 0x88)
#define C_DOT     RGBA(0x14, 0x55, 0x1E, 0xAA)
#define C_CHECK   RGBA(0xE0, 0x30, 0x30, 0xB0)
#define C_SHADE   RGBA(0x00, 0x00, 0x00, 0xA0)

enum { AL_LEFT = 0, AL_CENTER = 1, AL_RIGHT = 2, AL_VCENTER = 4 };

static C2D_TextBuf g_tb;
static C2D_SpriteSheet g_splash; /* romfs:/gfx/splash.t3x; NULL -> plain background */
static u64 g_splash_until;

static float text(float x, float y, float s, u32 col, int align, const char *str)
{
    if (!str || !str[0]) return 0;
    C2D_Text t;
    C2D_TextParse(&t, g_tb, str);
    C2D_TextOptimize(&t);
    float w = 0, h = 0;
    C2D_TextGetDimensions(&t, s, s, &w, &h);
    if (align & AL_CENTER) x -= w / 2;
    else if (align & AL_RIGHT) x -= w;
    if (align & AL_VCENTER) y -= h / 2;
    C2D_DrawText(&t, C2D_WithColor, x, y, 0.5f, s, s, col);
    return w;
}

static float textf(float x, float y, float s, u32 col, int align, const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return text(x, y, s, col, align, buf);
}

static void rect(float x, float y, float w, float h, u32 c) { C2D_DrawRectSolid(x, y, 0.5f, w, h, c); }

static void outline(float x, float y, float w, float h, float t, u32 c)
{
    rect(x, y, w, t, c);
    rect(x, y + h - t, w, t, c);
    rect(x, y, t, h, c);
    rect(x + w - t, y, t, h, c);
}

static void button(float x, float y, float w, float h, const char *label, u32 bg, int highlighted)
{
    rect(x + 1, y + 1, w - 2, h - 2, bg);
    if (highlighted) outline(x + 1, y + 1, w - 2, h - 2, 2, C_TEXT);
    text(x + w / 2, y + h / 2, 0.5f, C_TEXT, AL_CENTER | AL_VCENTER, label);
}

static int hit(const touchPosition *t, float x, float y, float w, float h)
{
    return t->px >= x && t->px < x + w && t->py >= y && t->py < y + h;
}

static void draw_toast(void)
{
    if (!A.toast[0] || now_ms() > A.toast_until) return;
    rect(0, 212, 400, 28, RGBA(0, 0, 0, 0xD0));
    text(200, 226, 0.45f, C_TEXT, AL_CENTER | AL_VCENTER, A.toast);
}

static void draw_header(const char *title)
{
    rect(0, 0, 400, 28, C_PANEL);
    text(10, 14, 0.55f, C_TEXT, AL_VCENTER, title);
    if (A.my_name[0]) text(390, 14, 0.45f, C_DIM, AL_RIGHT | AL_VCENTER, A.my_name);
    if (A.ninc) {
        rect(0, 28, 400, 18, C_BLUE);
        textf(200, 37, 0.42f, C_TEXT, AL_CENTER | AL_VCENTER, "%d incoming challenge%s - press X", A.ninc, A.ninc > 1 ? "s" : "");
    }
}

/* ======================================================================== */
/* Screens: token / loading                                                  */
/* ======================================================================== */

static void top_token(void)
{
    draw_header("Lichess for 3DS - setup");
    text(12, 48, 0.5f, C_TEXT, 0,
         "This app needs a Lichess personal API token.\n\n"
         "1. On a computer, sign in to lichess.org and open:\n"
         "   lichess.org/account/oauth/token\n"
         "2. Create a token with these scopes:\n"
         "   board:play, challenge:read, challenge:write\n"
         "3. Either save it as SD:/3ds/lichess3ds/token.txt\n"
         "   or tap 'Type token' below.");
    if (A.error[0]) text(12, 196, 0.45f, C_RED, 0, A.error);
}

static void bottom_token(void)
{
    button(20, 20, 280, 56, "Type token", C_ACCENT, 0);
    button(20, 90, 280, 56, "Reload token.txt", C_PANEL2, 0);
    button(20, 160, 280, 56, "Exit", C_PANEL2, 0);
}

static void input_token(u32 kd, const touchPosition *tp)
{
    int touch = kd & KEY_TOUCH;
    if ((touch && hit(tp, 20, 20, 280, 56)) || (kd & KEY_A)) {
        char t[128];
        if (keyboard("Lichess API token (lip_...)", NULL, t, sizeof t, 0)) {
            copy(A.token, sizeof A.token, t);
            int saved = save_token(t);
            applog("token entered (%u chars), saved: %d", (unsigned)strlen(t), saved);
            if (!saved) toast("Couldn't save token to SD card");
            start_loading();
        }
    } else if ((touch && hit(tp, 20, 90, 280, 56)) || (kd & KEY_Y)) {
        if (load_token()) start_loading();
        else copy(A.error, sizeof A.error, "No token found at SD:/3ds/lichess3ds/token.txt");
    } else if ((touch && hit(tp, 20, 160, 280, 56)) || (kd & KEY_START)) {
        A.quit = 1;
    }
}

static void draw_splash_image(void)
{
    if (g_splash) C2D_DrawImageAt(C2D_SpriteSheetGetImage(g_splash, 0), 0, 0, 0.5f, NULL, 1.0f, 1.0f);
}

static void top_splash(void)
{
    draw_splash_image();
    text(388, 180, 0.9f, C_TEXT, AL_RIGHT, "Lichess 3DS");
    text(388, 212, 0.45f, C_DIM, AL_RIGHT, "Unofficial client for lichess.org");
}

static void bottom_splash(void)
{
    /* Quiet checkerboard with a hint to skip */
    for (int r = 0; r < 8; r++)
        for (int f = 0; f < 11; f++)
            rect(f * 30 - 5, r * 30, 30, 30, ((r + f) & 1) ? RGBA(0x26, 0x24, 0x21, 0xFF) : RGBA(0x1F, 0x1D, 0x1A, 0xFF));
    text(160, 120, 0.45f, C_DIM, AL_CENTER | AL_VCENTER, "Tap or press any button");
}

static void top_loading(void)
{
    if (g_splash && !A.error[0]) {
        draw_splash_image();
        int dots = (int)(now_ms() / 400) % 4;
        text(388, 180, 0.9f, C_TEXT, AL_RIGHT, "Lichess 3DS");
        textf(388, 212, 0.45f, C_DIM, AL_RIGHT, "Connecting to lichess.org%.*s", dots, "...");
        return;
    }
    draw_header("Lichess for 3DS");
    if (A.error[0]) {
        text(200, 100, 0.55f, C_RED, AL_CENTER | AL_VCENTER, "Couldn't connect");
        text(200, 130, 0.45f, C_TEXT, AL_CENTER | AL_VCENTER, A.error);
        text(200, 170, 0.45f, C_DIM, AL_CENTER | AL_VCENTER, "Check Wi-Fi, then press A to retry.");
    } else {
        int dots = (int)(now_ms() / 400) % 4;
        textf(200, 120, 0.6f, C_TEXT, AL_CENTER | AL_VCENTER, "Connecting to lichess.org%.*s", dots, "...");
    }
}

static void bottom_loading(void)
{
    if (!A.error[0]) return;
    button(20, 40, 280, 60, "Retry", C_ACCENT, 0);
    button(20, 130, 280, 60, "Change token", C_PANEL2, 0);
}

static void input_loading(u32 kd, const touchPosition *tp)
{
    if (!A.error[0]) return;
    int touch = kd & KEY_TOUCH;
    if ((kd & KEY_A) || (touch && hit(tp, 20, 40, 280, 60))) start_loading();
    else if (touch && hit(tp, 20, 130, 280, 60)) { A.error[0] = 0; A.state = ST_TOKEN; }
    else if (kd & KEY_START) A.quit = 1;
}

/* ======================================================================== */
/* Screens: main menu                                                        */
/* ======================================================================== */

enum { MI_SEEK, MI_FRIEND, MI_AI, MI_GAMES, MI_INCOMING, MI_TOKEN, MI_EXIT, MI_COUNT };
#define ROW_H 34

static void menu_label(int i, char *buf, size_t n)
{
    static const char *labels[] = {"Play online (seek)", "Challenge a friend", "Play Stockfish", "My games",
                                   "", "Change token", "Exit"};
    if (i == MI_INCOMING) snprintf(buf, n, "Incoming challenges (%d)", A.ninc);
    else copy(buf, n, labels[i]);
}

static void top_menu(void)
{
    draw_header("Lichess for 3DS");
    static const char *help[] = {
        "Find a rapid, classical or correspondence opponent\nin the Lichess lobby.\n\n(Lichess limits third-party clients to these speeds.)",
        "Send a challenge to a Lichess user.\nBlitz is allowed for direct challenges.",
        "Play the Lichess Stockfish AI, levels 1-8.",
        "Resume your ongoing games, including\ncorrespondence games.",
        "Accept or decline challenges sent to you.",
        "Enter a different Lichess API token.",
        "Quit to the Homebrew Launcher.",
    };
    text(14, 70, 0.5f, C_TEXT, 0, help[A.menu_sel]);
    text(14, 186, 0.42f, C_DIM, 0, "D-pad/touch: select   A: open   START: exit");
}

static void bottom_menu(void)
{
    char buf[64];
    for (int i = 0; i < MI_COUNT; i++) {
        menu_label(i, buf, sizeof buf);
        u32 bg = (i == A.menu_sel) ? C_ACCENT : C_PANEL;
        if (i == MI_INCOMING && A.ninc && i != A.menu_sel) bg = C_BLUE;
        button(10, 1 + i * ROW_H, 300, ROW_H, buf, bg, 0);
    }
}

static void open_setup(int kind)
{
    A.setup_kind = kind;
    A.row_sel = 0;
    int n = (kind == SETUP_SEEK) ? N_SEEK_TC : N_CHAL_TC;
    if (A.tc_sel >= n) A.tc_sel = 0;
    A.state = ST_SETUP;
}

static void menu_activate(int i)
{
    switch (i) {
    case MI_SEEK: open_setup(SETUP_SEEK); break;
    case MI_FRIEND: open_setup(SETUP_FRIEND); break;
    case MI_AI: open_setup(SETUP_AI); break;
    case MI_GAMES: open_mygames(); break;
    case MI_INCOMING: open_incoming(); break;
    case MI_TOKEN: A.error[0] = 0; A.state = ST_TOKEN; break;
    case MI_EXIT: A.quit = 1; break;
    }
}

static void input_menu(u32 kd, const touchPosition *tp)
{
    if (kd & KEY_DOWN) A.menu_sel = (A.menu_sel + 1) % MI_COUNT;
    if (kd & KEY_UP) A.menu_sel = (A.menu_sel + MI_COUNT - 1) % MI_COUNT;
    if (kd & KEY_A) menu_activate(A.menu_sel);
    if (kd & KEY_X) open_incoming();
    if (kd & KEY_START) A.quit = 1;
    if (kd & KEY_TOUCH) {
        int i = (tp->py - 1) / ROW_H;
        if (i >= 0 && i < MI_COUNT && tp->px >= 10 && tp->px < 310) { A.menu_sel = i; menu_activate(i); }
    }
}

/* ======================================================================== */
/* Screens: game setup                                                       */
/* ======================================================================== */

static int setup_rows(int *rows)
{
    int n = 0;
    if (A.setup_kind == SETUP_FRIEND) rows[n++] = ROW_USER;
    if (A.setup_kind == SETUP_AI) rows[n++] = ROW_LEVEL;
    rows[n++] = ROW_TC;
    if (A.setup_kind != SETUP_SEEK) rows[n++] = ROW_COLOR;
    if (A.setup_kind != SETUP_AI) rows[n++] = ROW_RATED;
    rows[n++] = ROW_START;
    rows[n++] = ROW_BACK;
    return n;
}

static const TimeCtl *setup_tc_list(int *n)
{
    if (A.setup_kind == SETUP_SEEK) { *n = N_SEEK_TC; return SEEK_TC; }
    *n = N_CHAL_TC;
    return CHAL_TC;
}

static void row_text(int row, char *label, char *value, size_t n)
{
    int ntc;
    const TimeCtl *tcs = setup_tc_list(&ntc);
    switch (row) {
    case ROW_USER: copy(label, n, "Opponent"); copy(value, n, A.friend_name[0] ? A.friend_name : "(tap to type)"); break;
    case ROW_LEVEL: copy(label, n, "AI level"); snprintf(value, n, "%d", A.level_sel + 1); break;
    case ROW_TC: copy(label, n, "Time"); copy(value, n, tcs[A.tc_sel].label); break;
    case ROW_COLOR: copy(label, n, "Your color"); copy(value, n, COLOR_OPTS[A.color_sel]); break;
    case ROW_RATED: copy(label, n, "Mode"); copy(value, n, RATED_OPTS[A.rated_sel]); break;
    case ROW_START:
        copy(label, n, A.setup_kind == SETUP_FRIEND ? "Send challenge" : A.setup_kind == SETUP_AI ? "Start game" : "Start seeking");
        value[0] = 0;
        break;
    case ROW_BACK: copy(label, n, "Back"); value[0] = 0; break;
    }
}

static void row_change(int row, int d)
{
    int ntc;
    setup_tc_list(&ntc);
    switch (row) {
    case ROW_LEVEL: A.level_sel = (A.level_sel + d + 8) % 8; break;
    case ROW_TC: A.tc_sel = (A.tc_sel + d + ntc) % ntc; break;
    case ROW_COLOR: A.color_sel = (A.color_sel + d + 3) % 3; break;
    case ROW_RATED: A.rated_sel ^= 1; break;
    }
}

static void row_activate(int row)
{
    switch (row) {
    case ROW_USER: keyboard("Lichess username", A.friend_name, A.friend_name, sizeof A.friend_name, 0); break;
    case ROW_START:
        if (A.setup_kind == SETUP_SEEK) start_seek();
        else if (A.setup_kind == SETUP_FRIEND) start_friend_challenge();
        else start_ai();
        break;
    case ROW_BACK: go_menu(); break;
    default: row_change(row, 1); break;
    }
}

static void top_setup(void)
{
    static const char *titles[] = {"Play online", "Challenge a friend", "Play Stockfish"};
    draw_header(titles[A.setup_kind]);
    int ntc;
    const TimeCtl *tcs = setup_tc_list(&ntc);
    const TimeCtl *tc = &tcs[A.tc_sel];
    if (tc->days) textf(14, 70, 0.5f, C_TEXT, 0, "Correspondence: %d day%s per move.", tc->days, tc->days > 1 ? "s" : "");
    else textf(14, 70, 0.5f, C_TEXT, 0, "%d minute%s + %d second%s per move.", tc->minutes, tc->minutes > 1 ? "s" : "",
               tc->inc, tc->inc == 1 ? "" : "s");
    if (A.setup_kind == SETUP_SEEK)
        text(14, 100, 0.45f, C_DIM, 0, "Lichess only lets apps like this one seek rapid,\nclassical and correspondence games.\nClosing the seek (B) cancels it.");
    else if (A.setup_kind == SETUP_FRIEND)
        text(14, 100, 0.45f, C_DIM, 0, "Real-time challenges stay open while you wait.\nCorrespondence challenges stay open until answered.");
    else
        text(14, 100, 0.45f, C_DIM, 0, "Level 1 is gentle, level 8 is full-strength Stockfish.");
    text(14, 186, 0.42f, C_DIM, 0, "Up/Down: row   Left/Right: change   A: select   B: back");
}

static void bottom_setup(void)
{
    int rows[8], n = setup_rows(rows);
    char label[48], value[48];
    for (int i = 0; i < n; i++) {
        float y = 1 + i * ROW_H;
        row_text(rows[i], label, value, sizeof label);
        int selected = (i == A.row_sel);
        if (rows[i] == ROW_START) { button(10, y, 300, ROW_H, label, C_ACCENT, selected); continue; }
        if (rows[i] == ROW_BACK) { button(10, y, 300, ROW_H, label, C_PANEL2, selected); continue; }
        rect(11, y + 1, 298, ROW_H - 2, selected ? C_PANEL2 : C_PANEL);
        if (selected) outline(11, y + 1, 298, ROW_H - 2, 2, C_TEXT);
        text(20, y + ROW_H / 2, 0.5f, C_DIM, AL_VCENTER, label);
        if (rows[i] == ROW_USER) text(235, y + ROW_H / 2, 0.5f, C_TEXT, AL_CENTER | AL_VCENTER, value);
        else {
            text(160, y + ROW_H / 2, 0.5f, C_DIM, AL_CENTER | AL_VCENTER, "<");
            text(235, y + ROW_H / 2, 0.5f, C_TEXT, AL_CENTER | AL_VCENTER, value);
            text(300, y + ROW_H / 2, 0.5f, C_DIM, AL_CENTER | AL_VCENTER, ">");
        }
    }
}

static void input_setup(u32 kd, const touchPosition *tp)
{
    int rows[8], n = setup_rows(rows);
    if (kd & KEY_DOWN) A.row_sel = (A.row_sel + 1) % n;
    if (kd & KEY_UP) A.row_sel = (A.row_sel + n - 1) % n;
    if (kd & KEY_LEFT) row_change(rows[A.row_sel], -1);
    if (kd & KEY_RIGHT) row_change(rows[A.row_sel], 1);
    if (kd & KEY_A) { row_activate(rows[A.row_sel]); return; }
    if (kd & KEY_B) { go_menu(); return; }
    if (kd & KEY_TOUCH) {
        int i = (tp->py - 1) / ROW_H;
        if (i < 0 || i >= n || tp->px < 10 || tp->px >= 310) return;
        A.row_sel = i;
        int r = rows[i];
        if (r == ROW_START || r == ROW_BACK || r == ROW_USER) row_activate(r);
        else if (tp->px >= 140 && tp->px < 200) row_change(r, -1);
        else if (tp->px >= 200) row_change(r, 1);
    }
}

/* ======================================================================== */
/* Screens: waiting / my games / incoming                                    */
/* ======================================================================== */

static void top_waiting(void)
{
    draw_header("Lichess for 3DS");
    text(200, 100, 0.55f, C_TEXT, AL_CENTER | AL_VCENTER, A.wait_text);
    int secs = (int)((now_ms() - A.wait_started) / 1000);
    textf(200, 160, 0.45f, C_DIM, AL_CENTER | AL_VCENTER, "%d:%02d", secs / 60, secs % 60);
}

static void bottom_waiting(void)
{
    if (A.wait_kind == WAIT_SEEK || A.wait_kind == WAIT_CHALLENGE)
        button(40, 80, 240, 70, "Cancel (B)", C_RED, 0);
}

static void input_waiting(u32 kd, const touchPosition *tp)
{
    if (A.wait_kind != WAIT_SEEK && A.wait_kind != WAIT_CHALLENGE) return;
    if ((kd & KEY_B) || ((kd & KEY_TOUCH) && hit(tp, 40, 80, 240, 70))) cancel_waiting();
}

#define GAMES_VISIBLE 6

static void top_mygames(void)
{
    draw_header("My games");
    if (A.games_loading) { text(200, 120, 0.5f, C_TEXT, AL_CENTER | AL_VCENTER, "Loading..."); return; }
    if (!A.ngames) { text(200, 120, 0.5f, C_DIM, AL_CENTER | AL_VCENTER, "No ongoing games."); return; }
    GameEntry *g = &A.games[A.games_sel];
    textf(14, 60, 0.6f, C_TEXT, 0, "vs %s", g->opp);
    text(14, 92, 0.45f, C_DIM, 0, g->info);
    text(14, 116, 0.5f, g->my_turn ? C_ACCENT : C_DIM, 0, g->my_turn ? "Your move" : "Waiting for opponent");
    text(14, 186, 0.42f, C_DIM, 0, "A: open   Y: refresh   B: back");
}

static void bottom_mygames(void)
{
    int first = A.games_sel - GAMES_VISIBLE + 1;
    if (first < 0) first = 0;
    for (int i = 0; i < GAMES_VISIBLE && first + i < A.ngames; i++) {
        GameEntry *g = &A.games[first + i];
        float y = 1 + i * ROW_H;
        int sel = (first + i == A.games_sel);
        rect(11, y + 1, 298, ROW_H - 2, sel ? C_PANEL2 : C_PANEL);
        if (sel) outline(11, y + 1, 298, ROW_H - 2, 2, C_TEXT);
        if (g->my_turn) rect(11, y + 1, 6, ROW_H - 2, C_ACCENT);
        text(24, y + ROW_H / 2, 0.48f, C_TEXT, AL_VCENTER, g->opp);
    }
    button(10, 206, 148, 33, "Back", C_PANEL2, 0);
    button(162, 206, 148, 33, "Refresh", C_PANEL2, 0);
}

static void input_mygames(u32 kd, const touchPosition *tp)
{
    if ((kd & KEY_DOWN) && A.games_sel + 1 < A.ngames) A.games_sel++;
    if ((kd & KEY_UP) && A.games_sel > 0) A.games_sel--;
    if ((kd & KEY_A) && A.ngames) { enter_game(A.games[A.games_sel].id); return; }
    if (kd & KEY_Y) { open_mygames(); return; }
    if (kd & KEY_B) { go_menu(); return; }
    if (kd & KEY_X) { open_incoming(); return; }
    if (kd & KEY_TOUCH) {
        if (hit(tp, 10, 206, 148, 33)) { go_menu(); return; }
        if (hit(tp, 162, 206, 148, 33)) { open_mygames(); return; }
        int first = A.games_sel - GAMES_VISIBLE + 1;
        if (first < 0) first = 0;
        int i = (tp->py - 1) / ROW_H;
        if (i >= 0 && i < GAMES_VISIBLE && first + i < A.ngames) enter_game(A.games[first + i].id);
    }
}

static void top_incoming(void)
{
    draw_header("Incoming challenge");
    if (!A.ninc) return;
    Incoming *c = &A.inc[0];
    if (c->rating) textf(14, 60, 0.65f, C_TEXT, 0, "%s (%d)", c->name, c->rating);
    else text(14, 60, 0.65f, C_TEXT, 0, c->name);
    textf(14, 96, 0.5f, C_TEXT, 0, "%s, %s, %s", c->tc, c->rated ? "rated" : "casual", c->speed);
    textf(14, 120, 0.5f, C_TEXT, 0, "You play: %s", c->your_color);
    int warn_y = 146;
    if (strcmp(c->variant, "standard")) { textf(14, warn_y, 0.45f, C_RED, 0, "Variant '%s' isn't supported here.", c->variant); warn_y += 20; }
    if (!strcmp(c->speed, "bullet") || !strcmp(c->speed, "ultraBullet"))
        text(14, warn_y, 0.45f, C_RED, 0, "Too fast: Lichess won't allow it via the Board API.");
    if (A.ninc > 1) textf(14, 186, 0.42f, C_DIM, 0, "%d more waiting", A.ninc - 1);
}

static void bottom_incoming(void)
{
    if (!A.ninc) return;
    button(10, 20, 145, 120, "Accept (A)", C_ACCENT, 0);
    button(165, 20, 145, 120, "Decline (Y)", C_RED, 0);
    button(10, 170, 300, 50, "Back (B)", C_PANEL2, 0);
}

static void input_incoming(u32 kd, const touchPosition *tp)
{
    int touch = kd & KEY_TOUCH;
    if ((kd & KEY_A) || (touch && hit(tp, 10, 20, 145, 120))) accept_incoming();
    else if ((kd & KEY_Y) || (touch && hit(tp, 165, 20, 145, 120))) decline_incoming();
    else if ((kd & KEY_B) || (touch && hit(tp, 10, 170, 300, 50)))
        A.state = (A.prev_state == ST_GAME && A.game.id[0]) ? ST_GAME : ST_MENU;
}

/* ======================================================================== */
/* Screens: game                                                             */
/* ======================================================================== */

#define SQS 30

static void sq_to_screen(int sq, int flipped, float *x, float *y)
{
    int f = FILE_OF(sq), r = RANK_OF(sq);
    *x = (float)((flipped ? 7 - f : f) * SQS);
    *y = (float)((flipped ? r : 7 - r) * SQS);
}

static C2D_SpriteSheet g_pieces; /* romfs:/gfx/pieces.t3x; NULL -> fallback discs */

static void draw_piece_scaled(float cx, float cy, int pc, float scale)
{
    /* Atlas order (gfx/pieces.t3s): wP wN wB wR wQ wK bP bN bB bR bQ bK */
    C2D_Image img = C2D_SpriteSheetGetImage(g_pieces, PCOLOR(pc) * 6 + PTYPE(pc) - 1);
    float half = 15.0f * scale;
    C2D_DrawImageAt(img, cx - half, cy - half, 0.5f, NULL, scale, scale);
}

static void draw_piece(float cx, float cy, int pc)
{
    if (g_pieces) { draw_piece_scaled(cx, cy, pc, 1.0f); return; }
    static const char *letters[] = {"", "", "N", "B", "R", "Q", "K"};
    int white = PCOLOR(pc) == WHITE;
    u32 fill = white ? RGBA(0xFA, 0xFA, 0xFA, 0xFF) : RGBA(0x24, 0x24, 0x24, 0xFF);
    u32 edge = white ? RGBA(0x30, 0x30, 0x30, 0xFF) : RGBA(0xDD, 0xDD, 0xDD, 0xFF);
    if (PTYPE(pc) == PAWN) {
        C2D_DrawCircleSolid(cx, cy, 0.5f, 8.0f, edge);
        C2D_DrawCircleSolid(cx, cy, 0.5f, 6.5f, fill);
        return;
    }
    C2D_DrawCircleSolid(cx, cy, 0.5f, 13.0f, edge);
    C2D_DrawCircleSolid(cx, cy, 0.5f, 11.5f, fill);
    if (PTYPE(pc) == KING) C2D_DrawCircleSolid(cx, cy, 0.5f, 9.5f, edge), C2D_DrawCircleSolid(cx, cy, 0.5f, 8.5f, fill);
    text(cx, cy + 1, 0.55f, edge, AL_CENTER | AL_VCENTER, letters[PTYPE(pc)]);
}

static long clock_ms(int color)
{
    Game *g = &A.game;
    long t = (color == WHITE) ? g->wtime : g->btime;
    int ticking = !g->over && !g->corr && g->ply >= 2 && !strcmp(g->status, "started");
    if (ticking && g->pos.side == color) t -= (long)(now_ms() - g->stamp);
    return t < 0 ? 0 : t;
}

static void result_text(char *out, size_t n)
{
    Game *g = &A.game;
    const char *why = "Game over";
    if (!strcmp(g->status, "mate")) why = "Checkmate";
    else if (!strcmp(g->status, "resign")) why = "Resignation";
    else if (!strcmp(g->status, "stalemate")) why = "Stalemate";
    else if (!strcmp(g->status, "timeout")) why = "Opponent left";
    else if (!strcmp(g->status, "draw")) why = "Draw";
    else if (!strcmp(g->status, "outoftime")) why = "Time out";
    else if (!strcmp(g->status, "aborted")) why = "Game aborted";
    else if (!strcmp(g->status, "noStart")) why = "Game didn't start";
    else if (!strcmp(g->status, "cheat")) why = "Cheat detected";
    const char *who = !strcmp(g->winner, "white") ? "White wins" : !strcmp(g->winner, "black") ? "Black wins"
                    : (!strcmp(g->status, "aborted") || !strcmp(g->status, "noStart")) ? "" : "Draw";
    if (who[0] && strcmp(why, "Draw")) snprintf(out, n, "%s - %s", why, who);
    else snprintf(out, n, "%s", why);
}

static void draw_player_bar(float y, int color)
{
    Game *g = &A.game;
    int to_move = !g->over && g->pos.side == color;
    rect(0, y, 400, 30, C_PANEL);
    if (to_move) rect(0, y, 4, 30, C_ACCENT);
    text(12, y + 15, 0.5f, C_TEXT, AL_VCENTER, color == WHITE ? g->wname : g->bname);
    if (g->corr) {
        text(390, y + 15, 0.45f, C_DIM, AL_RIGHT | AL_VCENTER, color == g->pos.side && !g->over ? "to move" : "");
        return;
    }
    char clk[16];
    fmt_clock(clock_ms(color), clk, sizeof clk);
    long ms = clock_ms(color);
    u32 bg = to_move ? (ms < 20000 ? C_RED : C_ACCENT) : C_PANEL2;
    rect(300, y + 2, 96, 26, bg);
    text(348, y + 15, 0.6f, C_TEXT, AL_CENTER | AL_VCENTER, clk);
}

static void top_game(void)
{
    Game *g = &A.game;
    if (!g->loaded) {
        text(200, 120, 0.55f, C_TEXT, AL_CENTER | AL_VCENTER, "Loading game...");
        draw_toast();
        return;
    }
    int top_color = g->flipped ? WHITE : BLACK;
    draw_player_bar(0, top_color);
    draw_player_bar(210, top_color ^ 1);

    /* Move list: last 8 full moves */
    int start_black = g->start.side == BLACK; /* positions that begin with black to move */
    int total_full = (g->ply + start_black + 1) / 2;
    int first = total_full > 8 ? total_full - 8 : 0;
    for (int i = first, row = 0; i < total_full && row < 8; i++, row++) {
        int wi = i * 2 - start_black, bi = wi + 1;
        float y = 36 + row * 21;
        textf(12, y, 0.45f, C_DIM, 0, "%d.", g->start.fullmove + i);
        if (wi >= 0 && wi < g->ply) text(44, y, 0.45f, C_TEXT, 0, g->san[wi]);
        if (bi >= 0 && bi < g->ply) text(110, y, 0.45f, C_TEXT, 0, g->san[bi]);
    }

    /* Status column */
    float x = 190, y = 40;
    char buf[96];
    if (g->over) {
        result_text(buf, sizeof buf);
        text(x, y, 0.55f, C_ACCENT, 0, buf);
        y += 26;
        text(x, y, 0.42f, C_DIM, 0, "START: back to menu");
        y += 22;
    } else if (g->my_color < 0) {
        text(x, y, 0.5f, C_DIM, 0, "Spectating");
        y += 24;
    } else if (g->pending[0]) {
        text(x, y, 0.5f, C_DIM, 0, "Sending move...");
        y += 24;
    } else {
        int mine = game_my_turn();
        text(x, y, 0.55f, mine ? C_ACCENT : C_DIM, 0, mine ? "Your turn" : "Opponent's turn");
        y += 24;
        if (in_check(&g->pos, g->pos.side)) { text(x, y, 0.5f, C_RED, 0, "Check!"); y += 22; }
    }
    if (!g->over && g->my_color >= 0) {
        int opp_offers = g->my_color == WHITE ? g->bdraw : g->wdraw;
        int i_offered = g->my_color == WHITE ? g->wdraw : g->bdraw;
        if (opp_offers) { text(x, y, 0.45f, C_BLUE, 0, "Draw offered!\nDraw: accept   Y: decline"); y += 40; }
        else if (i_offered) { text(x, y, 0.45f, C_DIM, 0, "You offered a draw"); y += 20; }
        if (g->opp_gone) { text(x, y, 0.45f, C_RED, 0, "Opponent left the game"); y += 20; }
    }
    textf(x, 186, 0.42f, C_DIM, 0, "%s%s%s", g->speed, g->speed[0] ? ", " : "", g->rated ? "rated" : "casual");
    draw_toast();
}

static void bottom_game(void)
{
    Game *g = &A.game;
    int check_sq = in_check(&g->pos, g->pos.side) ? king_square(&g->pos, g->pos.side) : -1;
    for (int sq = 0; sq < 64; sq++) {
        float x, y;
        sq_to_screen(sq, g->flipped, &x, &y);
        rect(x, y, SQS, SQS, ((FILE_OF(sq) + RANK_OF(sq)) & 1) ? C_LIGHT : C_DARK);
        if (g->has_last && (sq == g->last.from || sq == g->last.to)) rect(x, y, SQS, SQS, C_LASTMV);
        if (sq == g->sel) rect(x, y, SQS, SQS, C_SELECT);
        if (sq == check_sq) C2D_DrawCircleSolid(x + 15, y + 15, 0.5f, 15, C_CHECK);
    }
    /* coordinates */
    for (int i = 0; i < 8; i++) {
        char fl[2] = {(char)('a' + (g->flipped ? 7 - i : i)), 0};
        char rk[2] = {(char)('1' + (g->flipped ? i : 7 - i)), 0};
        text(i * SQS + 26, 229, 0.3f, RGBA(0x50, 0x40, 0x30, 0xFF), AL_CENTER, fl);
        text(2, i * SQS + 1, 0.3f, RGBA(0x50, 0x40, 0x30, 0xFF), 0, rk);
    }
    for (int sq = 0; sq < 64; sq++) {
        if (!g->pos.sq[sq]) continue;
        float x, y;
        sq_to_screen(sq, g->flipped, &x, &y);
        draw_piece(x + 15, y + 15, g->pos.sq[sq]);
    }
    if (g->sel >= 0) {
        for (int i = 0; i < g->nlegal; i++) {
            if (g->legal[i].from != g->sel) continue;
            float x, y;
            sq_to_screen(g->legal[i].to, g->flipped, &x, &y);
            if (g->pos.sq[g->legal[i].to]) outline(x, y, SQS, SQS, 3, C_DOT);
            else C2D_DrawCircleSolid(x + 15, y + 15, 0.5f, 5, C_DOT);
        }
    }
    if (g->cursor_visible) {
        float x, y;
        sq_to_screen(g->cursor, g->flipped, &x, &y);
        outline(x, y, SQS, SQS, 2, C_BLUE);
    }

    /* Side buttons */
    int opp_offers = g->my_color == WHITE ? g->bdraw : g->wdraw;
    int confirming = now_ms() < g->confirm_until;
    int playing = !g->over && g->my_color >= 0 && g->loaded;
    rect(240, 0, 80, 240, C_BG);
    button(240, 0, 80, 60, opp_offers ? "Accept\ndraw" : "Offer\ndraw", playing ? (opp_offers ? C_BLUE : C_PANEL2) : C_PANEL, 0);
    button(240, 60, 80, 60, confirming ? "Sure?" : (g->ply < 2 ? "Abort" : "Resign"), playing ? (confirming ? C_RED : C_PANEL2) : C_PANEL, 0);
    button(240, 120, 80, 60, "Flip", C_PANEL2, 0);
    button(240, 180, 80, 60, "Menu", C_PANEL2, 0);

    if (g->promo_open) {
        static const int types[4] = {QUEEN, ROOK, BISHOP, KNIGHT};
        rect(0, 0, 240, 240, C_SHADE);
        text(120, 70, 0.5f, C_TEXT, AL_CENTER | AL_VCENTER, "Promote to:");
        for (int i = 0; i < 4; i++) {
            float x = 12 + i * 56, y = 95;
            rect(x, y, 48, 48, i == g->promo_choice ? C_ACCENT : C_PANEL2);
            if (g_pieces) draw_piece_scaled(x + 24, y + 24, MKPIECE(g->my_color, types[i]), 1.5f);
            else draw_piece(x + 24, y + 24, MKPIECE(g->my_color, types[i]));
        }
        text(120, 165, 0.42f, C_DIM, AL_CENTER | AL_VCENTER, "B: cancel");
    }
}

static void game_square(int sq)
{
    Game *g = &A.game;
    g->cursor = sq;
    if (!game_my_turn()) return;
    int pc = g->pos.sq[sq];
    int mine = pc && (int)PCOLOR(pc) == g->my_color;
    if (g->sel < 0) { if (mine) g->sel = sq; return; }
    if (sq == g->sel) { g->sel = -1; return; }
    if (mine) { g->sel = sq; return; }
    for (int i = 0; i < g->nlegal; i++) {
        Move m = g->legal[i];
        if (m.from != g->sel || m.to != sq) continue;
        if (m.promo) { g->promo_open = 1; g->promo_choice = 0; g->promo_move = m; return; }
        send_move(m);
        return;
    }
    g->sel = -1;
}

static void game_promote(int choice)
{
    static const int types[4] = {QUEEN, ROOK, BISHOP, KNIGHT};
    Game *g = &A.game;
    Move m = g->promo_move;
    m.promo = (uint8_t)types[choice];
    g->promo_open = 0;
    send_move(m);
}

static void game_draw_button(void)
{
    Game *g = &A.game;
    if (g->over || g->my_color < 0) return;
    int opp_offers = g->my_color == WHITE ? g->bdraw : g->wdraw;
    game_action(REQ_DRAW, "draw/yes");
    toast(opp_offers ? "Draw accepted" : "Draw offered");
}

static void game_resign_button(void)
{
    Game *g = &A.game;
    if (g->over || g->my_color < 0) return;
    if (now_ms() < g->confirm_until) {
        g->confirm_until = 0;
        if (g->ply < 2) game_action(REQ_ABORT, "abort");
        else game_action(REQ_RESIGN, "resign");
    } else {
        g->confirm_until = now_ms() + 3000;
    }
}

static void input_game(u32 kd, const touchPosition *tp)
{
    Game *g = &A.game;
    if (g->promo_open) {
        if (kd & KEY_LEFT) g->promo_choice = (g->promo_choice + 3) % 4;
        if (kd & KEY_RIGHT) g->promo_choice = (g->promo_choice + 1) % 4;
        if (kd & KEY_A) game_promote(g->promo_choice);
        if (kd & KEY_B) { g->promo_open = 0; g->sel = -1; }
        if (kd & KEY_TOUCH) {
            for (int i = 0; i < 4; i++)
                if (hit(tp, 12 + i * 56, 95, 48, 48)) { game_promote(i); return; }
        }
        return;
    }
    if (kd & KEY_START) { leave_game(); return; }
    if (kd & KEY_SELECT) g->flipped ^= 1;
    if (kd & KEY_X) { open_incoming(); return; }
    if (kd & KEY_B) g->sel = -1;
    if ((kd & KEY_Y) && !g->over && g->my_color >= 0 && (g->my_color == WHITE ? g->bdraw : g->wdraw)) {
        game_action(REQ_DRAW, "draw/no");
        toast("Draw declined");
    }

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
    if ((kd & KEY_A) && g->cursor_visible) game_square(g->cursor);

    if (kd & KEY_TOUCH) {
        if (tp->px < 240) {
            g->cursor_visible = 0;
            int sf = tp->px / SQS, sr = tp->py / SQS;
            if (sf > 7) sf = 7;
            if (sr > 7) sr = 7;
            int file = g->flipped ? 7 - sf : sf;
            int rank = g->flipped ? sr : 7 - sr;
            game_square(SQ(file, rank));
        } else {
            int b = tp->py / 60;
            if (b == 0) game_draw_button();
            else if (b == 1) game_resign_button();
            else if (b == 2) g->flipped ^= 1;
            else leave_game();
        }
    }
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
    g_tb = C2D_TextBufNew(8192);
    applog_open();
    applog("lichess3ds starting");
    g_pieces = C2D_SpriteSheetLoad("romfs:/gfx/pieces.t3x");
    g_splash = C2D_SpriteSheetLoad("romfs:/gfx/splash.t3x");
    applog("pieces: %s, splash: %s", g_pieces ? "ok" : "missing", g_splash ? "ok" : "missing");
    g_splash_until = g_splash ? osGetTime() + 2000 : 0;

    memset(&A, 0, sizeof A);
    A.tc_sel = 0;
    A.level_sel = 2;
    A.game.sel = -1;

    int nerr = net_init();
    applog("net_init: %d", nerr);
    if (nerr) { A.state = ST_LOADING; snprintf(A.error, sizeof A.error, "Network init failed (%d)", nerr); }
    else if (load_token()) start_loading();
    else A.state = ST_TOKEN;

    while (aptMainLoop() && !A.quit) {
        hidScanInput();
        u32 kd = hidKeysDown();
        touchPosition tp;
        hidTouchRead(&tp);

        if (!nerr) process_net();

        /* Splash: shown for 2 s at launch (skippable), unless loading continues behind it. */
        int splash = g_splash_until && now_ms() < g_splash_until;
        if (splash && (kd & (KEY_TOUCH | KEY_A | KEY_B | KEY_X | KEY_Y | KEY_START))) { g_splash_until = 0; splash = 0; kd = 0; }
        if (splash) kd = 0;

        switch (A.state) {
        case ST_TOKEN: input_token(kd, &tp); break;
        case ST_LOADING: input_loading(kd, &tp); break;
        case ST_MENU: input_menu(kd, &tp); break;
        case ST_SETUP: input_setup(kd, &tp); break;
        case ST_WAITING: input_waiting(kd, &tp); break;
        case ST_MYGAMES: input_mygames(kd, &tp); break;
        case ST_INCOMING: input_incoming(kd, &tp); break;
        case ST_GAME: input_game(kd, &tp); break;
        }
        if (A.quit) break;

        C2D_TextBufClear(g_tb);
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);

        C2D_TargetClear(top, C_BG);
        C2D_SceneBegin(top);
        if (splash) {
            top_splash();
            C2D_TargetClear(bot, C_BG);
            C2D_SceneBegin(bot);
            bottom_splash();
            C3D_FrameEnd(0);
            continue;
        }
        switch (A.state) {
        case ST_TOKEN: top_token(); break;
        case ST_LOADING: top_loading(); break;
        case ST_MENU: top_menu(); break;
        case ST_SETUP: top_setup(); break;
        case ST_WAITING: top_waiting(); break;
        case ST_MYGAMES: top_mygames(); break;
        case ST_INCOMING: top_incoming(); break;
        case ST_GAME: top_game(); break;
        }
        if (A.state != ST_GAME) draw_toast();

        C2D_TargetClear(bot, C_BG);
        C2D_SceneBegin(bot);
        switch (A.state) {
        case ST_TOKEN: bottom_token(); break;
        case ST_LOADING: bottom_loading(); break;
        case ST_MENU: bottom_menu(); break;
        case ST_SETUP: bottom_setup(); break;
        case ST_WAITING: bottom_waiting(); break;
        case ST_MYGAMES: bottom_mygames(); break;
        case ST_INCOMING: bottom_incoming(); break;
        case ST_GAME: bottom_game(); break;
        }

        C3D_FrameEnd(0);
    }

    applog("exiting");
    if (!nerr) net_exit();
    C2D_TextBufDelete(g_tb);
    if (g_pieces) C2D_SpriteSheetFree(g_pieces);
    if (g_splash) C2D_SpriteSheetFree(g_splash);
    applog_close();
    C2D_Fini();
    C3D_Fini();
    romfsExit();
    gfxExit();
    return 0;
}
