#ifndef UI_H
#define UI_H

#include <3ds.h>
#include <citro2d.h>

/* 3DS system font button glyphs (private use area of the shared font) */
#define G_A     ""
#define G_B     ""
#define G_X     ""
#define G_Y     ""
#define G_L     ""
#define G_R     ""
#define G_DPAD  ""

#define RGBA(r, g, b, a) C2D_Color32(r, g, b, a)

/* Palette */
#define C_BG       RGBA(0x16, 0x15, 0x12, 0xFF)
#define C_SURFACE  RGBA(0x26, 0x24, 0x21, 0xFF)
#define C_SURFACE2 RGBA(0x33, 0x30, 0x2C, 0xFF)
#define C_SURFACE3 RGBA(0x42, 0x3E, 0x39, 0xFF)
#define C_SHADOW   RGBA(0x0A, 0x09, 0x08, 0xFF)
#define C_TEXT     RGBA(0xEE, 0xEC, 0xE8, 0xFF)
#define C_DIM      RGBA(0x9E, 0x9A, 0x94, 0xFF)
#define C_FAINT    RGBA(0x6A, 0x66, 0x60, 0xFF)
#define C_ACCENT   RGBA(0x62, 0x99, 0x24, 0xFF)
#define C_ACCENT2  RGBA(0x7F, 0xB8, 0x3A, 0xFF)
#define C_BLUE     RGBA(0x36, 0x86, 0xD6, 0xFF)
#define C_RED      RGBA(0xCC, 0x3B, 0x3B, 0xFF)
#define C_AMBER    RGBA(0xE0, 0x9B, 0x2D, 0xFF)
#define C_SHADE    RGBA(0x00, 0x00, 0x00, 0xA8)

enum { AL_LEFT = 0, AL_CENTER = 1, AL_RIGHT = 2, AL_VCENTER = 4 };
enum { BTN_NORMAL, BTN_PRIMARY, BTN_DANGER, BTN_BLUE, BTN_GHOST, BTN_DISABLED };

extern C2D_TextBuf g_tb;

void  ui_init(void);
void  ui_exit(void);

float ui_text(float x, float y, float s, u32 col, int align, const char *str);
float ui_textf(float x, float y, float s, u32 col, int align, const char *fmt, ...) __attribute__((format(printf, 6, 7)));
float ui_text_width(float s, const char *str);
/* Draws text clipped with an ellipsis to max_w. */
void  ui_text_fit(float x, float y, float s, u32 col, int align, float max_w, const char *str);

void  ui_rect(float x, float y, float w, float h, u32 c);
void  ui_rrect(float x, float y, float w, float h, float r, u32 c);
void  ui_card(float x, float y, float w, float h, u32 c);          /* rounded with soft drop shadow */
void  ui_outline(float x, float y, float w, float h, float t, u32 c);
void  ui_ring(float x, float y, float w, float h, float r, float t, u32 c, u32 inner);
void  ui_button(float x, float y, float w, float h, const char *label, int style, int focused);

void  ui_header(const char *title, const char *right);
void  ui_hintbar(const char *hints);
int   ui_hit(const touchPosition *t, float x, float y, float w, float h);

enum {
    ICON_PLAY, ICON_FRIENDS, ICON_CPU, ICON_LIST, ICON_MAIL, ICON_GEAR, ICON_POWER, ICON_FLAG, ICON_DRAW,
    ICON_UNDO, ICON_FLIP, ICON_HOME, ICON_LIVE, ICON_AGAIN, ICON_BACK, ICON_TROPHY, ICON_PREV, ICON_NEXT,
    ICON_TARGET, ICON_PUZZLE, ICON_BULB, ICON_EYE, ICON_CHART
};
/* s = icon box size in px; bg is used for cut-outs (e.g. the hole in the gear). */
void  ui_icon(int icon, float cx, float cy, float s, u32 c, u32 bg);
void  ui_icon_button(float x, float y, float w, float h, int icon, const char *label, int style, int focused);

/* Toggle / chip helpers */
void  ui_chip(float x, float y, const char *label, u32 bg, u32 fg);

#endif
