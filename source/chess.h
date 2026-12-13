#ifndef CHESS_H
#define CHESS_H

#include <stdbool.h>
#include <stdint.h>

/* Squares: a1 = 0, b1 = 1, ... h8 = 63 */
#define FILE_OF(s) ((s) & 7)
#define RANK_OF(s) ((s) >> 3)
#define SQ(f, r)   ((r) * 8 + (f))

enum { WHITE = 0, BLACK = 1 };
enum { NONE = 0, PAWN = 1, KNIGHT = 2, BISHOP = 3, ROOK = 4, QUEEN = 5, KING = 6 };

#define MKPIECE(color, type) (((color) << 3) | (type))
#define PTYPE(p)  ((p) & 7)
#define PCOLOR(p) (((p) >> 3) & 1)

#define MAX_MOVES 256

typedef struct {
    uint8_t sq[64];
    int side;     /* WHITE or BLACK to move */
    int castle;   /* 1 = K, 2 = Q, 4 = k, 8 = q */
    int ep;       /* en-passant target square or -1 */
    int halfmove;
    int fullmove;
} Position;

typedef struct {
    uint8_t from, to, promo; /* promo: 0 or KNIGHT..QUEEN */
} Move;

void pos_startpos(Position *p);
bool pos_from_fen(Position *p, const char *fen);

bool sq_attacked(const Position *p, int sq, int by_color);
bool in_check(const Position *p, int color);
int  king_square(const Position *p, int color);

int  gen_legal(const Position *p, Move *out);
void make_move(Position *p, Move m);

/* Parses a UCI move and checks it is legal. Accepts king-takes-rook castling too. */
bool parse_uci(const Position *p, const char *uci, Move *out);
void move_to_uci(Move m, char out[6]);
/* SAN of a legal move m in position p (before the move is made). */
void move_to_san(const Position *p, Move m, char out[12]);

unsigned long long perft(const Position *p, int depth);

#endif
