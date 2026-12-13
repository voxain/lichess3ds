#ifndef SETTINGS_H
#define SETTINGS_H

/* Persisted in SD:/3ds/lichess3ds/settings.ini */
typedef struct {
    char piece_set[24];   /* name of romfs:/gfx/pieces_<name>.t3x */
    int board_theme;      /* index into BOARD_THEMES */
    int sound;            /* 0/1 */
    int volume;           /* 1..10 */
    int anim;             /* 0 off, 1 fast, 2 smooth */
    int legal_hints;      /* 0/1 */
    int coords;           /* 0/1 */
    int keep_awake;       /* keep running with the lid closed during live games */
    int drag;             /* allow drag-and-drop moves */

    /* remembered game setup */
    int seek_tc, chal_tc, rated, color, ai_level;
    char friend_name[40];

    /* training mode (offline vs Stockfish on the 3DS); every coach feature is separate */
    int train_level;      /* 0..9 */
    int train_color;      /* 0 random, 1 white, 2 black */
    int train_tc;         /* index into TRAIN_TC, 0 = unlimited */
    int train_rating;     /* rate each of your moves (best ... blunder) */
    int train_evalbar;    /* eval bar */
    int train_hints;      /* hint button */
    int train_bestmove;   /* show the better move after a mistake */
    int train_takebacks;  /* allow takebacks */

    /* puzzles */
    int pz_theme, pz_diff;  /* indices into PZ_THEMES / PZ_DIFFS */
    int pz_rated;           /* send Lichess puzzle results to the account (needs puzzle:write) */
} Settings;

extern Settings S;

void settings_defaults(void);
void settings_load(void);
void settings_save(void);

#endif
