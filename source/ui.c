#include "ui.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

C2D_TextBuf g_tb;

void ui_init(void) { g_tb = C2D_TextBufNew(8192); }
void ui_exit(void) { C2D_TextBufDelete(g_tb); }

static void parse(C2D_Text *t, const char *str)
{
    C2D_TextParse(t, g_tb, str);
    C2D_TextOptimize(t);
}

float ui_text_width(float s, const char *str)
{
    if (!str || !str[0]) return 0;
    C2D_Text t;
    parse(&t, str);
    float w = 0, h = 0;
    C2D_TextGetDimensions(&t, s, s, &w, &h);
    return w;
}

float ui_text(float x, float y, float s, u32 col, int align, const char *str)
{
    if (!str || !str[0]) return 0;
    C2D_Text t;
    parse(&t, str);
    float w = 0, h = 0;
    C2D_TextGetDimensions(&t, s, s, &w, &h);
    if (align & AL_CENTER) x -= w / 2;
    else if (align & AL_RIGHT) x -= w;
    if (align & AL_VCENTER) y -= h / 2;
    C2D_DrawText(&t, C2D_WithColor, x, y, 0.5f, s, s, col);
    return w;
}

float ui_textf(float x, float y, float s, u32 col, int align, const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return ui_text(x, y, s, col, align, buf);
}

void ui_text_fit(float x, float y, float s, u32 col, int align, float max_w, const char *str)
{
    if (!str) return;
    if (ui_text_width(s, str) <= max_w) { ui_text(x, y, s, col, align, str); return; }
    char buf[128];
    size_t n = strlen(str);
    if (n > sizeof buf - 4) n = sizeof buf - 4;
    while (n > 1) {
        n--;
        while (n > 1 && ((unsigned char)str[n] & 0xC0) == 0x80) n--; /* stay on UTF-8 boundaries */
        memcpy(buf, str, n);
        memcpy(buf + n, "...", 4);
        if (ui_text_width(s, buf) <= max_w) break;
    }
    ui_text(x, y, s, col, align, buf);
}

void ui_rect(float x, float y, float w, float h, u32 c) { C2D_DrawRectSolid(x, y, 0.5f, w, h, c); }

void ui_rrect(float x, float y, float w, float h, float r, u32 c)
{
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r < 1) { ui_rect(x, y, w, h, c); return; }
    C2D_DrawRectSolid(x + r, y, 0.5f, w - 2 * r, h, c);
    C2D_DrawRectSolid(x, y + r, 0.5f, r, h - 2 * r, c);
    C2D_DrawRectSolid(x + w - r, y + r, 0.5f, r, h - 2 * r, c);
    C2D_DrawCircleSolid(x + r, y + r, 0.5f, r, c);
    C2D_DrawCircleSolid(x + w - r, y + r, 0.5f, r, c);
    C2D_DrawCircleSolid(x + r, y + h - r, 0.5f, r, c);
    C2D_DrawCircleSolid(x + w - r, y + h - r, 0.5f, r, c);
}

void ui_card(float x, float y, float w, float h, u32 c)
{
    ui_rrect(x + 1, y + 2, w, h, 7, C_SHADOW);
    ui_rrect(x, y, w, h, 7, c);
}

void ui_outline(float x, float y, float w, float h, float t, u32 c)
{
    ui_rect(x, y, w, t, c);
    ui_rect(x, y + h - t, w, t, c);
    ui_rect(x, y, t, h, c);
    ui_rect(x + w - t, y, t, h, c);
}

void ui_ring(float x, float y, float w, float h, float r, float t, u32 c, u32 inner)
{
    ui_rrect(x, y, w, h, r, c);
    ui_rrect(x + t, y + t, w - 2 * t, h - 2 * t, r > t ? r - t : 0, inner);
}

void ui_button(float x, float y, float w, float h, const char *label, int style, int focused)
{
    u32 bg, fg = C_TEXT;
    switch (style) {
    case BTN_PRIMARY:  bg = C_ACCENT; break;
    case BTN_DANGER:   bg = C_RED; break;
    case BTN_BLUE:     bg = C_BLUE; break;
    case BTN_GHOST:    bg = C_SURFACE; fg = C_DIM; break;
    case BTN_DISABLED: bg = C_SURFACE; fg = C_FAINT; break;
    default:           bg = C_SURFACE2; break;
    }
    float r = h < 30 ? h / 2 - 1 : 8;
    if (style != BTN_GHOST && style != BTN_DISABLED) ui_rrect(x + 1, y + 2, w - 2, h - 2, r, C_SHADOW);
    if (focused) ui_ring(x, y, w - 2, h - 2, r, 2, C_TEXT, bg);
    else ui_rrect(x, y, w - 2, h - 2, r, bg);
    ui_text(x + (w - 2) / 2, y + (h - 2) / 2, 0.5f, fg, AL_CENTER | AL_VCENTER, label);
}

void ui_header(const char *title, const char *right)
{
    ui_rect(0, 0, 400, 26, C_SURFACE);
    ui_rect(0, 26, 400, 1, C_SURFACE3);
    C2D_DrawCircleSolid(14, 13, 0.5f, 4, C_ACCENT);
    ui_text(24, 13, 0.52f, C_TEXT, AL_VCENTER, title);
    if (right && right[0]) ui_text_fit(392, 13, 0.45f, C_DIM, AL_RIGHT | AL_VCENTER, 170, right);
}

void ui_hintbar(const char *hints)
{
    ui_rect(0, 220, 400, 20, C_SURFACE);
    ui_rect(0, 219, 400, 1, C_SURFACE3);
    ui_text(200, 230, 0.44f, C_DIM, AL_CENTER | AL_VCENTER, hints);
}

int ui_hit(const touchPosition *t, float x, float y, float w, float h)
{
    return t->px >= x && t->px < x + w && t->py >= y && t->py < y + h;
}

void ui_chip(float x, float y, const char *label, u32 bg, u32 fg)
{
    float w = ui_text_width(0.4f, label) + 12;
    ui_rrect(x, y, w, 15, 7, bg);
    ui_text(x + w / 2, y + 7.5f, 0.4f, fg, AL_CENTER | AL_VCENTER, label);
}
