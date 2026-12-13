#include "ui.h"

#include <math.h>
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
    ui_rrect(x, y, w, h, 7, c); /* flat: drop shadows smear on the low-res screens */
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

/* ---------- vector icons ---------- */

static void tri(float x0, float y0, float x1, float y1, float x2, float y2, u32 c)
{
    C2D_DrawTriangle(x0, y0, c, x1, y1, c, x2, y2, c, 0.5f);
}

static void line(float x0, float y0, float x1, float y1, float t, u32 c)
{
    C2D_DrawLine(x0, y0, c, x1, y1, c, t, 0.5f);
}

static void arc(float cx, float cy, float r, float a0, float a1, float t, u32 c)
{
    const int N = 14;
    float px = cx + r * cosf(a0), py = cy + r * sinf(a0);
    for (int i = 1; i <= N; i++) {
        float a = a0 + (a1 - a0) * i / N;
        float nx = cx + r * cosf(a), ny = cy + r * sinf(a);
        line(px, py, nx, ny, t, c);
        C2D_DrawCircleSolid(nx, ny, 0.5f, t / 2, c);
        px = nx; py = ny;
    }
}

void ui_icon(int icon, float cx, float cy, float s, u32 c, u32 bg)
{
    float h = s / 2, t = s / 8 < 1.5f ? 1.5f : s / 8;
    switch (icon) {
    case ICON_PLAY:
        C2D_DrawCircleSolid(cx, cy, 0.5f, h, c);
        C2D_DrawCircleSolid(cx, cy, 0.5f, h - t, bg);
        tri(cx - h * 0.3f, cy - h * 0.45f, cx - h * 0.3f, cy + h * 0.45f, cx + h * 0.5f, cy, c);
        break;
    case ICON_FRIENDS:
        C2D_DrawCircleSolid(cx - h * 0.4f, cy - h * 0.35f, 0.5f, h * 0.28f, c);
        C2D_DrawCircleSolid(cx + h * 0.45f, cy - h * 0.25f, 0.5f, h * 0.24f, c);
        ui_rrect(cx - h * 0.95f, cy + h * 0.05f, h * 1.1f, h * 0.8f, h * 0.35f, c);
        ui_rrect(cx + h * 0.05f, cy + h * 0.15f, h * 0.85f, h * 0.7f, h * 0.3f, c);
        break;
    case ICON_CPU:
        for (int i = -1; i <= 1; i++) {
            ui_rect(cx + i * h * 0.45f - t / 2, cy - h, t, h * 2, c);
            ui_rect(cx - h, cy + i * h * 0.45f - t / 2, h * 2, t, c);
        }
        ui_rrect(cx - h * 0.7f, cy - h * 0.7f, h * 1.4f, h * 1.4f, 2, c);
        ui_rrect(cx - h * 0.35f, cy - h * 0.35f, h * 0.7f, h * 0.7f, 1, bg);
        break;
    case ICON_LIST:
        for (int i = -1; i <= 1; i++) {
            C2D_DrawCircleSolid(cx - h * 0.75f, cy + i * h * 0.6f, 0.5f, t * 0.75f, c);
            ui_rrect(cx - h * 0.4f, cy + i * h * 0.6f - t / 2, h * 1.35f, t, t / 2, c);
        }
        break;
    case ICON_MAIL:
        ui_rrect(cx - h, cy - h * 0.7f, s, h * 1.4f, 2, c);
        ui_rect(cx - h + t, cy - h * 0.7f + t, s - 2 * t, h * 1.4f - 2 * t, bg);
        line(cx - h + t, cy - h * 0.6f, cx, cy + h * 0.1f, t, c);
        line(cx + h - t, cy - h * 0.6f, cx, cy + h * 0.1f, t, c);
        break;
    case ICON_GEAR:
        for (int i = 0; i < 8; i++) {
            float a = i * 0.785398f;
            C2D_DrawCircleSolid(cx + cosf(a) * h * 0.78f, cy + sinf(a) * h * 0.78f, 0.5f, h * 0.24f, c);
        }
        C2D_DrawCircleSolid(cx, cy, 0.5f, h * 0.72f, c);
        C2D_DrawCircleSolid(cx, cy, 0.5f, h * 0.3f, bg);
        break;
    case ICON_POWER:
        arc(cx, cy + h * 0.08f, h * 0.8f, -1.0f, 4.14f, t, c);
        line(cx, cy - h, cx, cy, t, c);
        break;
    case ICON_FLAG:
        ui_rect(cx - h * 0.6f, cy - h, t, s, c);
        tri(cx - h * 0.6f + t, cy - h, cx - h * 0.6f + t, cy + h * 0.15f, cx + h * 0.9f, cy - h * 0.42f, c);
        break;
    case ICON_DRAW:
        ui_text(cx, cy, s / 26.0f, c, AL_CENTER | AL_VCENTER, "\xc2\xbd"); /* ½ */
        break;
    case ICON_UNDO:
        arc(cx + h * 0.1f, cy + h * 0.1f, h * 0.7f, -2.6f, 1.6f, t, c);
        tri(cx - h * 0.95f, cy - h * 0.55f, cx - h * 0.15f, cy - h * 0.85f, cx - h * 0.35f, cy - h * 0.05f, c);
        break;
    case ICON_FLIP:
        tri(cx - h * 0.45f, cy - h, cx - h * 0.9f, cy - h * 0.35f, cx, cy - h * 0.35f, c);
        ui_rect(cx - h * 0.45f - t / 2, cy - h * 0.4f, t, h * 1.35f, c);
        tri(cx + h * 0.45f, cy + h, cx + h * 0.9f, cy + h * 0.35f, cx, cy + h * 0.35f, c);
        ui_rect(cx + h * 0.45f - t / 2, cy - h * 0.95f, t, h * 1.35f, c);
        break;
    case ICON_HOME:
        tri(cx, cy - h, cx - h, cy - h * 0.05f, cx + h, cy - h * 0.05f, c);
        ui_rect(cx - h * 0.68f, cy - h * 0.1f, h * 1.36f, h * 1.05f, c);
        ui_rect(cx - h * 0.2f, cy + h * 0.35f, h * 0.4f, h * 0.6f, bg);
        break;
    case ICON_LIVE:
        tri(cx - h, cy - h * 0.7f, cx - h, cy + h * 0.7f, cx, cy, c);
        tri(cx, cy - h * 0.7f, cx, cy + h * 0.7f, cx + h, cy, c);
        break;
    case ICON_AGAIN:
        arc(cx, cy, h * 0.75f, -0.6f, 4.3f, t, c);
        tri(cx + h * 0.95f, cy - h * 0.75f, cx + h * 0.95f, cy + h * 0.05f, cx + h * 0.2f, cy - h * 0.3f, c);
        break;
    case ICON_BACK:
        tri(cx - h * 0.8f, cy, cx + h * 0.1f, cy - h * 0.8f, cx + h * 0.1f, cy + h * 0.8f, c);
        ui_rect(cx, cy - t / 2, h * 0.85f, t, c);
        break;
    case ICON_TROPHY:
        ui_rrect(cx - h * 0.65f, cy - h, h * 1.3f, h * 1.05f, h * 0.4f, c);
        arc(cx - h * 0.65f, cy - h * 0.5f, h * 0.32f, 1.57f, 4.71f, t, c);
        arc(cx + h * 0.65f, cy - h * 0.5f, h * 0.32f, -1.57f, 1.57f, t, c);
        ui_rect(cx - t / 2, cy, t, h * 0.6f, c);
        ui_rrect(cx - h * 0.55f, cy + h * 0.6f, h * 1.1f, h * 0.4f, 1, c);
        break;
    case ICON_PREV:
        tri(cx + h * 0.55f, cy - h * 0.75f, cx + h * 0.55f, cy + h * 0.75f, cx - h * 0.55f, cy, c);
        break;
    case ICON_NEXT:
        tri(cx - h * 0.55f, cy - h * 0.75f, cx - h * 0.55f, cy + h * 0.75f, cx + h * 0.55f, cy, c);
        break;
    case ICON_TARGET:
        C2D_DrawCircleSolid(cx, cy, 0.5f, h, c);
        C2D_DrawCircleSolid(cx, cy, 0.5f, h - t, bg);
        C2D_DrawCircleSolid(cx, cy, 0.5f, h * 0.58f, c);
        C2D_DrawCircleSolid(cx, cy, 0.5f, h * 0.58f - t, bg);
        C2D_DrawCircleSolid(cx, cy, 0.5f, h * 0.2f, c);
        break;
    case ICON_PUZZLE:
        ui_rrect(cx - h * 0.8f, cy - h * 0.55f, h * 1.35f, h * 1.35f, 2, c);
        C2D_DrawCircleSolid(cx - h * 0.12f, cy - h * 0.62f, 0.5f, h * 0.28f, c);   /* top knob */
        C2D_DrawCircleSolid(cx + h * 0.62f, cy + h * 0.12f, 0.5f, h * 0.28f, c);   /* right knob */
        C2D_DrawCircleSolid(cx - h * 0.12f, cy + h * 0.82f, 0.5f, h * 0.24f, bg);  /* bottom socket */
        break;
    case ICON_BULB:
        C2D_DrawCircleSolid(cx, cy - h * 0.25f, 0.5f, h * 0.6f, c);
        ui_rect(cx - h * 0.3f, cy + h * 0.2f, h * 0.6f, h * 0.35f, c);
        ui_rect(cx - h * 0.28f, cy + h * 0.62f, h * 0.56f, t, c);
        ui_rect(cx - h * 0.2f, cy + h * 0.85f, h * 0.4f, t, c);
        break;
    case ICON_EYE:
        tri(cx - h, cy, cx, cy - h * 0.6f, cx + h, cy, c);
        tri(cx - h, cy, cx, cy + h * 0.6f, cx + h, cy, c);
        C2D_DrawCircleSolid(cx, cy, 0.5f, h * 0.42f, bg);
        C2D_DrawCircleSolid(cx, cy, 0.5f, h * 0.24f, c);
        break;
    case ICON_CHART:
        ui_rect(cx - h, cy + h * 0.8f, s, t, c);
        ui_rect(cx - h * 0.75f, cy, h * 0.35f, h * 0.8f, c);
        ui_rect(cx - h * 0.18f, cy - h * 0.6f, h * 0.35f, h * 1.4f, c);
        ui_rect(cx + h * 0.4f, cy - h * 0.2f, h * 0.35f, h * 1.0f, c);
        break;
    default: break;
    }
}

void ui_icon_button(float x, float y, float w, float h, int icon, const char *label, int style, int focused)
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
    if (focused) ui_ring(x, y, w, h, 7, 2, C_TEXT, bg);
    else ui_rrect(x, y, w, h, 7, bg);
    if (label && label[0]) {
        ui_icon(icon, x + w / 2, y + h / 2 - 6, 14, fg, bg);
        ui_text(x + w / 2, y + h - 10, 0.38f, fg, AL_CENTER | AL_VCENTER, label);
    } else {
        ui_icon(icon, x + w / 2, y + h / 2, 16, fg, bg);
    }
}
