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
} Settings;

extern Settings S;

void settings_defaults(void);
void settings_load(void);
void settings_save(void);

#endif
