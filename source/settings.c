#include "settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define SETTINGS_PATH "sdmc:/3ds/lichess3ds/settings.ini"

Settings S;

void settings_defaults(void)
{
    memset(&S, 0, sizeof S);
    snprintf(S.piece_set, sizeof S.piece_set, "cburnett");
    S.board_theme = 0;
    S.sound = 1;
    S.volume = 7;
    S.anim = 2;
    S.legal_hints = 1;
    S.coords = 1;
    S.keep_awake = 1;
    S.drag = 1;
    S.ai_level = 2;
    S.train_level = 4;
    S.train_rating = S.train_evalbar = S.train_hints = S.train_bestmove = S.train_takebacks = 1;
    S.pz_diff = 2;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void settings_load(void)
{
    settings_defaults();
    FILE *f = fopen(SETTINGS_PATH, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *key = line, *val = eq + 1;
        val[strcspn(val, "\r\n")] = 0;
        int n = atoi(val);
        if (!strcmp(key, "piece_set")) snprintf(S.piece_set, sizeof S.piece_set, "%s", val);
        else if (!strcmp(key, "board_theme")) S.board_theme = n;
        else if (!strcmp(key, "sound")) S.sound = n;
        else if (!strcmp(key, "volume")) S.volume = n;
        else if (!strcmp(key, "anim")) S.anim = n;
        else if (!strcmp(key, "legal_hints")) S.legal_hints = n;
        else if (!strcmp(key, "coords")) S.coords = n;
        else if (!strcmp(key, "keep_awake")) S.keep_awake = n;
        else if (!strcmp(key, "drag")) S.drag = n;
        else if (!strcmp(key, "seek_tc")) S.seek_tc = n;
        else if (!strcmp(key, "chal_tc")) S.chal_tc = n;
        else if (!strcmp(key, "rated")) S.rated = n;
        else if (!strcmp(key, "color")) S.color = n;
        else if (!strcmp(key, "ai_level")) S.ai_level = n;
        else if (!strcmp(key, "friend_name")) snprintf(S.friend_name, sizeof S.friend_name, "%s", val);
        else if (!strcmp(key, "train_level")) S.train_level = n;
        else if (!strcmp(key, "train_color")) S.train_color = n;
        else if (!strcmp(key, "train_tc")) S.train_tc = n;
        else if (!strcmp(key, "train_rating")) S.train_rating = n;
        else if (!strcmp(key, "train_evalbar")) S.train_evalbar = n;
        else if (!strcmp(key, "train_hints")) S.train_hints = n;
        else if (!strcmp(key, "train_bestmove")) S.train_bestmove = n;
        else if (!strcmp(key, "train_takebacks")) S.train_takebacks = n;
        else if (!strcmp(key, "pz_theme")) S.pz_theme = n;
        else if (!strcmp(key, "pz_diff")) S.pz_diff = n;
        else if (!strcmp(key, "pz_rated")) S.pz_rated = n;
    }
    fclose(f);
    S.volume = clampi(S.volume, 1, 10);
    S.anim = clampi(S.anim, 0, 2);
    S.ai_level = clampi(S.ai_level, 0, 7);
    S.color = clampi(S.color, 0, 2);
    S.rated = clampi(S.rated, 0, 1);
    if (S.seek_tc < 0) S.seek_tc = 0;
    if (S.chal_tc < 0) S.chal_tc = 0;
    if (S.board_theme < 0) S.board_theme = 0;
    S.train_level = clampi(S.train_level, 0, 9);
    S.train_color = clampi(S.train_color, 0, 2);
    if (S.train_tc < 0) S.train_tc = 0;
    if (S.pz_theme < 0) S.pz_theme = 0;
    S.pz_diff = clampi(S.pz_diff, 0, 4);
}

void settings_save(void)
{
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/lichess3ds", 0777);
    FILE *f = fopen(SETTINGS_PATH, "w");
    if (!f) return;
    fprintf(f, "piece_set=%s\nboard_theme=%d\nsound=%d\nvolume=%d\nanim=%d\nlegal_hints=%d\ncoords=%d\n"
               "keep_awake=%d\ndrag=%d\nseek_tc=%d\nchal_tc=%d\nrated=%d\ncolor=%d\nai_level=%d\nfriend_name=%s\n"
               "train_level=%d\ntrain_color=%d\ntrain_tc=%d\ntrain_rating=%d\ntrain_evalbar=%d\ntrain_hints=%d\n"
               "train_bestmove=%d\ntrain_takebacks=%d\npz_theme=%d\npz_diff=%d\npz_rated=%d\n",
            S.piece_set, S.board_theme, S.sound, S.volume, S.anim, S.legal_hints, S.coords,
            S.keep_awake, S.drag, S.seek_tc, S.chal_tc, S.rated, S.color, S.ai_level, S.friend_name,
            S.train_level, S.train_color, S.train_tc, S.train_rating, S.train_evalbar, S.train_hints,
            S.train_bestmove, S.train_takebacks, S.pz_theme, S.pz_diff, S.pz_rated);
    fclose(f);
}
