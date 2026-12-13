#include "chess.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int KN_OFF[8][2] = {{1,2},{2,1},{2,-1},{1,-2},{-1,-2},{-2,-1},{-2,1},{-1,2}};
static const int KG_OFF[8][2] = {{1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1},{0,-1},{1,-1}};
static const int DIAG[4][2]   = {{1,1},{1,-1},{-1,1},{-1,-1}};
static const int ORTH[4][2]   = {{1,0},{-1,0},{0,1},{0,-1}};

static inline bool on_board(int f, int r) { return f >= 0 && f < 8 && r >= 0 && r < 8; }

void pos_startpos(Position *p)
{
    pos_from_fen(p, "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
}

static int piece_from_char(char c)
{
    int color = isupper((unsigned char)c) ? WHITE : BLACK;
    switch (tolower((unsigned char)c)) {
    case 'p': return MKPIECE(color, PAWN);
    case 'n': return MKPIECE(color, KNIGHT);
    case 'b': return MKPIECE(color, BISHOP);
    case 'r': return MKPIECE(color, ROOK);
    case 'q': return MKPIECE(color, QUEEN);
    case 'k': return MKPIECE(color, KING);
    }
    return -1;
}

bool pos_from_fen(Position *p, const char *fen)
{
    memset(p, 0, sizeof *p);
    p->ep = -1;
    p->fullmove = 1;
    int f = 0, r = 7;
    const char *s = fen;
    for (; *s && *s != ' '; s++) {
        char c = *s;
        if (c == '/') { r--; f = 0; if (r < 0) return false; continue; }
        if (c >= '1' && c <= '8') { f += c - '0'; if (f > 8) return false; continue; }
        int pc = piece_from_char(c);
        if (pc < 0 || f > 7) return false;
        p->sq[SQ(f, r)] = (uint8_t)pc;
        f++;
    }
    if (*s != ' ') return false;
    s++;
    if (*s == 'w') p->side = WHITE;
    else if (*s == 'b') p->side = BLACK;
    else return false;
    s++;
    while (*s == ' ') s++;
    for (; *s && *s != ' '; s++) {
        switch (*s) {
        case 'K': p->castle |= 1; break;
        case 'Q': p->castle |= 2; break;
        case 'k': p->castle |= 4; break;
        case 'q': p->castle |= 8; break;
        case '-': break;
        default: return false;
        }
    }
    while (*s == ' ') s++;
    if (*s && *s != '-') {
        if (s[0] < 'a' || s[0] > 'h' || s[1] < '1' || s[1] > '8') return false;
        p->ep = SQ(s[0] - 'a', s[1] - '1');
        s += 2;
    } else if (*s == '-') {
        s++;
    }
    while (*s == ' ') s++;
    if (*s) p->halfmove = atoi(s);
    while (*s && *s != ' ') s++;
    while (*s == ' ') s++;
    if (*s) p->fullmove = atoi(s);
    if (p->fullmove < 1) p->fullmove = 1;
    return true;
}

int king_square(const Position *p, int color)
{
    int k = MKPIECE(color, KING);
    for (int i = 0; i < 64; i++)
        if (p->sq[i] == k) return i;
    return -1;
}

bool sq_attacked(const Position *p, int sq, int by)
{
    int f = FILE_OF(sq), r = RANK_OF(sq);

    /* Pawns: a white pawn attacks from one rank below. */
    int pr = (by == WHITE) ? r - 1 : r + 1;
    for (int df = -1; df <= 1; df += 2) {
        int pf = f + df;
        if (on_board(pf, pr) && p->sq[SQ(pf, pr)] == MKPIECE(by, PAWN)) return true;
    }
    for (int i = 0; i < 8; i++) {
        int nf = f + KN_OFF[i][0], nr = r + KN_OFF[i][1];
        if (on_board(nf, nr) && p->sq[SQ(nf, nr)] == MKPIECE(by, KNIGHT)) return true;
        nf = f + KG_OFF[i][0]; nr = r + KG_OFF[i][1];
        if (on_board(nf, nr) && p->sq[SQ(nf, nr)] == MKPIECE(by, KING)) return true;
    }
    for (int i = 0; i < 4; i++) {
        int nf = f + DIAG[i][0], nr = r + DIAG[i][1];
        while (on_board(nf, nr)) {
            int pc = p->sq[SQ(nf, nr)];
            if (pc) {
                if (PCOLOR(pc) == by && (PTYPE(pc) == BISHOP || PTYPE(pc) == QUEEN)) return true;
                break;
            }
            nf += DIAG[i][0]; nr += DIAG[i][1];
        }
        nf = f + ORTH[i][0]; nr = r + ORTH[i][1];
        while (on_board(nf, nr)) {
            int pc = p->sq[SQ(nf, nr)];
            if (pc) {
                if (PCOLOR(pc) == by && (PTYPE(pc) == ROOK || PTYPE(pc) == QUEEN)) return true;
                break;
            }
            nf += ORTH[i][0]; nr += ORTH[i][1];
        }
    }
    return false;
}

bool in_check(const Position *p, int color)
{
    int k = king_square(p, color);
    return k >= 0 && sq_attacked(p, k, color ^ 1);
}

static int add(Move *out, int n, int from, int to, int promo)
{
    out[n].from = (uint8_t)from;
    out[n].to = (uint8_t)to;
    out[n].promo = (uint8_t)promo;
    return n + 1;
}

static int add_pawn(Move *out, int n, int from, int to, int us)
{
    int last = (us == WHITE) ? 7 : 0;
    if (RANK_OF(to) == last) {
        n = add(out, n, from, to, QUEEN);
        n = add(out, n, from, to, ROOK);
        n = add(out, n, from, to, BISHOP);
        n = add(out, n, from, to, KNIGHT);
        return n;
    }
    return add(out, n, from, to, 0);
}

static int gen_pseudo(const Position *p, Move *out)
{
    int n = 0, us = p->side, them = us ^ 1;
    for (int s = 0; s < 64; s++) {
        int pc = p->sq[s];
        if (!pc || PCOLOR(pc) != us) continue;
        int f = FILE_OF(s), r = RANK_OF(s), t = PTYPE(pc);
        if (t == PAWN) {
            int dir = (us == WHITE) ? 1 : -1;
            int start = (us == WHITE) ? 1 : 6;
            int r1 = r + dir;
            if (on_board(f, r1) && !p->sq[SQ(f, r1)]) {
                n = add_pawn(out, n, s, SQ(f, r1), us);
                int r2 = r + 2 * dir;
                if (r == start && !p->sq[SQ(f, r2)]) n = add(out, n, s, SQ(f, r2), 0);
            }
            for (int df = -1; df <= 1; df += 2) {
                int cf = f + df;
                if (!on_board(cf, r1)) continue;
                int to = SQ(cf, r1);
                int tp = p->sq[to];
                if ((tp && PCOLOR(tp) == them) || to == p->ep) n = add_pawn(out, n, s, to, us);
            }
        } else if (t == KNIGHT || t == KING) {
            const int (*off)[2] = (t == KNIGHT) ? KN_OFF : KG_OFF;
            for (int i = 0; i < 8; i++) {
                int nf = f + off[i][0], nr = r + off[i][1];
                if (!on_board(nf, nr)) continue;
                int tp = p->sq[SQ(nf, nr)];
                if (!tp || PCOLOR(tp) == them) n = add(out, n, s, SQ(nf, nr), 0);
            }
        } else {
            for (int pass = 0; pass < 2; pass++) {
                const int (*dirs)[2];
                if (pass == 0) { if (t == ROOK) continue; dirs = DIAG; }
                else { if (t == BISHOP) continue; dirs = ORTH; }
                for (int i = 0; i < 4; i++) {
                    int nf = f + dirs[i][0], nr = r + dirs[i][1];
                    while (on_board(nf, nr)) {
                        int tp = p->sq[SQ(nf, nr)];
                        if (tp) {
                            if (PCOLOR(tp) == them) n = add(out, n, s, SQ(nf, nr), 0);
                            break;
                        }
                        n = add(out, n, s, SQ(nf, nr), 0);
                        nf += dirs[i][0]; nr += dirs[i][1];
                    }
                }
            }
        }
    }

    /* Castling (standard chess only) */
    int ks = (us == WHITE) ? 4 : 60;
    if (p->sq[ks] == MKPIECE(us, KING) && !sq_attacked(p, ks, them)) {
        int kbit = (us == WHITE) ? 1 : 4, qbit = (us == WHITE) ? 2 : 8;
        if ((p->castle & kbit) && p->sq[ks + 3] == MKPIECE(us, ROOK) &&
            !p->sq[ks + 1] && !p->sq[ks + 2] &&
            !sq_attacked(p, ks + 1, them) && !sq_attacked(p, ks + 2, them))
            n = add(out, n, ks, ks + 2, 0);
        if ((p->castle & qbit) && p->sq[ks - 4] == MKPIECE(us, ROOK) &&
            !p->sq[ks - 1] && !p->sq[ks - 2] && !p->sq[ks - 3] &&
            !sq_attacked(p, ks - 1, them) && !sq_attacked(p, ks - 2, them))
            n = add(out, n, ks, ks - 2, 0);
    }
    return n;
}

void make_move(Position *p, Move m)
{
    int pc = p->sq[m.from];
    int t = PTYPE(pc);
    int us = p->side;
    bool capture = p->sq[m.to] != 0;

    p->sq[m.to] = (uint8_t)pc;
    p->sq[m.from] = 0;

    if (t == PAWN) {
        if (m.to == p->ep) {
            int cap = (us == WHITE) ? m.to - 8 : m.to + 8;
            p->sq[cap] = 0;
            capture = true;
        }
        if (m.promo) p->sq[m.to] = (uint8_t)MKPIECE(us, m.promo);
    }
    if (t == KING && abs((int)m.to - (int)m.from) == 2) {
        if (m.to > m.from) { p->sq[m.from + 1] = p->sq[m.from + 3]; p->sq[m.from + 3] = 0; }
        else               { p->sq[m.from - 1] = p->sq[m.from - 4]; p->sq[m.from - 4] = 0; }
    }

    p->ep = (t == PAWN && abs((int)m.to - (int)m.from) == 16) ? (m.from + m.to) / 2 : -1;

    int sqs[2] = { m.from, m.to };
    for (int i = 0; i < 2; i++) {
        switch (sqs[i]) {
        case 4:  p->castle &= ~3;  break;
        case 60: p->castle &= ~12; break;
        case 7:  p->castle &= ~1;  break;
        case 0:  p->castle &= ~2;  break;
        case 63: p->castle &= ~4;  break;
        case 56: p->castle &= ~8;  break;
        }
    }

    p->halfmove = (t == PAWN || capture) ? 0 : p->halfmove + 1;
    if (us == BLACK) p->fullmove++;
    p->side = us ^ 1;
}

int gen_legal(const Position *p, Move *out)
{
    Move tmp[MAX_MOVES];
    int n = gen_pseudo(p, tmp), k = 0;
    for (int i = 0; i < n; i++) {
        Position q = *p;
        make_move(&q, tmp[i]);
        if (!in_check(&q, p->side)) out[k++] = tmp[i];
    }
    return k;
}

static int promo_from_char(char c)
{
    switch (tolower((unsigned char)c)) {
    case 'n': return KNIGHT;
    case 'b': return BISHOP;
    case 'r': return ROOK;
    case 'q': return QUEEN;
    }
    return 0;
}

bool parse_uci(const Position *p, const char *u, Move *out)
{
    if (!u || strlen(u) < 4) return false;
    if (u[0] < 'a' || u[0] > 'h' || u[1] < '1' || u[1] > '8' ||
        u[2] < 'a' || u[2] > 'h' || u[3] < '1' || u[3] > '8') return false;
    int from = SQ(u[0] - 'a', u[1] - '1');
    int to = SQ(u[2] - 'a', u[3] - '1');
    int promo = u[4] ? promo_from_char(u[4]) : 0;

    /* King-takes-own-rook castling notation (e1h1) -> standard (e1g1) */
    int pc = p->sq[from], tp = p->sq[to];
    if (PTYPE(pc) == KING && tp && PTYPE(tp) == ROOK && PCOLOR(tp) == PCOLOR(pc) &&
        RANK_OF(from) == RANK_OF(to))
        to = (to > from) ? from + 2 : from - 2;

    Move list[MAX_MOVES];
    int n = gen_legal(p, list);
    for (int i = 0; i < n; i++) {
        if (list[i].from == from && list[i].to == to && list[i].promo == promo) {
            *out = list[i];
            return true;
        }
    }
    return false;
}

void move_to_uci(Move m, char out[6])
{
    static const char pc[] = " pnbrqk";
    out[0] = 'a' + FILE_OF(m.from);
    out[1] = '1' + RANK_OF(m.from);
    out[2] = 'a' + FILE_OF(m.to);
    out[3] = '1' + RANK_OF(m.to);
    out[4] = m.promo ? pc[m.promo] : 0;
    out[5] = 0;
}

void move_to_san(const Position *p, Move m, char out[12])
{
    static const char letters[] = "  NBRQK";
    int pc = p->sq[m.from], t = PTYPE(pc);
    int n = 0;

    if (t == KING && abs((int)m.to - (int)m.from) == 2) {
        n = sprintf(out, (m.to > m.from) ? "O-O" : "O-O-O");
    } else {
        bool capture = p->sq[m.to] != 0 || (t == PAWN && m.to == p->ep);
        if (t != PAWN) {
            out[n++] = letters[t];
            Move list[MAX_MOVES];
            int cnt = gen_legal(p, list);
            bool ambiguous = false, same_file = false, same_rank = false;
            for (int i = 0; i < cnt; i++) {
                if (list[i].to != m.to || list[i].from == m.from) continue;
                if (PTYPE(p->sq[list[i].from]) != t) continue;
                ambiguous = true;
                if (FILE_OF(list[i].from) == FILE_OF(m.from)) same_file = true;
                if (RANK_OF(list[i].from) == RANK_OF(m.from)) same_rank = true;
            }
            if (ambiguous) {
                if (!same_file) out[n++] = 'a' + FILE_OF(m.from);
                else if (!same_rank) out[n++] = '1' + RANK_OF(m.from);
                else { out[n++] = 'a' + FILE_OF(m.from); out[n++] = '1' + RANK_OF(m.from); }
            }
        } else if (capture) {
            out[n++] = 'a' + FILE_OF(m.from);
        }
        if (capture) out[n++] = 'x';
        out[n++] = 'a' + FILE_OF(m.to);
        out[n++] = '1' + RANK_OF(m.to);
        if (m.promo) { out[n++] = '='; out[n++] = letters[m.promo]; }
    }

    Position q = *p;
    make_move(&q, m);
    if (in_check(&q, q.side)) {
        Move list[MAX_MOVES];
        out[n++] = gen_legal(&q, list) ? '+' : '#';
    }
    out[n] = 0;
}

unsigned long long perft(const Position *p, int depth)
{
    Move list[MAX_MOVES];
    int n = gen_legal(p, list);
    if (depth <= 1) return (unsigned long long)n;
    unsigned long long total = 0;
    for (int i = 0; i < n; i++) {
        Position q = *p;
        make_move(&q, list[i]);
        total += perft(&q, depth - 1);
    }
    return total;
}

/* ---------- SAN / FEN / PGN helpers ---------- */

static void san_core(const char *in, char *out, size_t n)
{
    /* drop check/mate marks and annotations; normalise 0-0 to O-O */
    size_t k = 0;
    for (const char *s = in; *s && k + 1 < n; s++) {
        char c = *s;
        if (c == '+' || c == '#' || c == '!' || c == '?') continue;
        if (c == '0') c = 'O';
        out[k++] = c;
    }
    out[k] = 0;
    /* "e8Q" -> "e8=Q" */
    if (k >= 3 && strchr("QRBN", out[k - 1]) && out[k - 2] >= '1' && out[k - 2] <= '8' && k + 1 < n) {
        out[k + 1] = 0;
        out[k] = out[k - 1];
        out[k - 1] = '=';
    }
}

bool parse_san(const Position *p, const char *san, Move *out)
{
    char want[16], have[16], tmp[12];
    san_core(san, want, sizeof want);
    if (!want[0]) return false;
    Move list[MAX_MOVES];
    int n = gen_legal(p, list);
    for (int i = 0; i < n; i++) {
        move_to_san(p, list[i], tmp);
        san_core(tmp, have, sizeof have);
        if (!strcmp(want, have)) { *out = list[i]; return true; }
    }
    /* Lenient fallback: over-disambiguated input such as "Ng1f3" */
    size_t wl = strlen(want);
    if (wl >= 4) {
        for (int i = 0; i < n; i++) {
            char u[6];
            move_to_uci(list[i], u);
            int pc = PTYPE(p->sq[list[i].from]);
            static const char L[] = "  NBRQK";
            if (pc != PAWN && want[0] == L[pc] && !strncmp(want + 1, u, 4)) { *out = list[i]; return true; }
        }
    }
    return false;
}

void pos_to_fen(const Position *p, char *out, int n)
{
    static const char pcs[] = " PNBRQK  pnbrqk";
    char buf[100];
    int k = 0;
    for (int r = 7; r >= 0; r--) {
        int empty = 0;
        for (int f = 0; f < 8; f++) {
            int pc = p->sq[SQ(f, r)];
            if (!pc) { empty++; continue; }
            if (empty) { buf[k++] = (char)('0' + empty); empty = 0; }
            buf[k++] = pcs[pc];
        }
        if (empty) buf[k++] = (char)('0' + empty);
        if (r) buf[k++] = '/';
    }
    buf[k++] = ' ';
    buf[k++] = p->side == WHITE ? 'w' : 'b';
    buf[k++] = ' ';
    if (!p->castle) buf[k++] = '-';
    if (p->castle & 1) buf[k++] = 'K';
    if (p->castle & 2) buf[k++] = 'Q';
    if (p->castle & 4) buf[k++] = 'k';
    if (p->castle & 8) buf[k++] = 'q';
    buf[k++] = ' ';
    if (p->ep >= 0) { buf[k++] = (char)('a' + FILE_OF(p->ep)); buf[k++] = (char)('1' + RANK_OF(p->ep)); }
    else buf[k++] = '-';
    buf[k] = 0;
    snprintf(out, (size_t)n, "%s %d %d", buf, p->halfmove, p->fullmove);
}

int is_insufficient_material(const Position *p)
{
    int minors[2] = {0, 0}, bishops_sq_color[2] = {0, 0}, nb = 0;
    for (int s = 0; s < 64; s++) {
        int pc = p->sq[s];
        if (!pc) continue;
        int t = PTYPE(pc);
        if (t == PAWN || t == ROOK || t == QUEEN) return 0;
        if (t == KNIGHT || t == BISHOP) minors[PCOLOR(pc)]++;
        if (t == BISHOP) { bishops_sq_color[(FILE_OF(s) + RANK_OF(s)) & 1]++; nb++; }
    }
    int total = minors[0] + minors[1];
    if (total <= 1) return 1;                                 /* K v K, K+minor v K */
    if (total == nb && (!bishops_sq_color[0] || !bishops_sq_color[1])) return 1; /* bishops on one colour */
    return 0;
}

void pgn_tokens(const char *pgn, int (*cb)(const char *san, void *ud), void *ud)
{
    const char *s = pgn;
    int depth = 0;
    char tok[24];
    while (*s) {
        char c = *s;
        if (c == '[' && depth == 0) { while (*s && *s != ']') s++; if (*s) s++; continue; }   /* tag pair */
        if (c == '{') { while (*s && *s != '}') s++; if (*s) s++; continue; }                  /* comment */
        if (c == ';') { while (*s && *s != '\n') s++; continue; }
        if (c == '(') { depth++; s++; continue; }
        if (c == ')') { if (depth) depth--; s++; continue; }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { s++; continue; }
        int k = 0;
        while (*s && !strchr(" \t\r\n(){};[", *s) && k < (int)sizeof tok - 1) tok[k++] = *s++;
        while (*s && !strchr(" \t\r\n(){};[", *s)) s++;
        tok[k] = 0;
        if (depth || !k) continue;
        if (tok[0] == '$') continue;                                                           /* NAG */
        if (!strcmp(tok, "*") || !strcmp(tok, "1-0") || !strcmp(tok, "0-1") || !strcmp(tok, "1/2-1/2")) continue;
        /* strip a leading move number: "12." "12..." or "12.Nf3" */
        char *t = tok;
        if (isdigit((unsigned char)*t)) {
            char *q = t;
            while (isdigit((unsigned char)*q)) q++;
            if (*q == '.') { while (*q == '.') q++; t = q; }
        }
        if (!*t) continue;
        if (!cb(t, ud)) return;
    }
}
