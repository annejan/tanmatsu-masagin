// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// From tanmatsu-supertux, sx_text.c (MIT). The picture is turned as the panel is.
#include "screen.h"
#include <string.h>
#include "font.h"
enum { W = 800, H = 480, SCALE = 2, CHAR_W = 8 * SCALE, LINE_H = 15 * SCALE, MARGIN = 48, COLUMNS = 44 };
static uint16_t *out;
static void text(int x, int y, const char *s, size_t n, uint16_t colour) {
    for (; n > 0 && *s; n--, s++, x += CHAR_W) {
        const unsigned char c = (unsigned char)*s; const uint8_t *g = font[(c >= 32 && c < 127 ? c : '?') - 32];
        for (int r = 0; r < 16 * SCALE; r++) for (int b = 0; b < 8 * SCALE; b++) if (g[r / SCALE] & (0x80 >> (b / SCALE)) && x + b < W && y + r < H) out[(x + b) * H + H - 1 - (y + r)] = colour;
    }
}
static void paragraph(int y, const char *s, uint16_t colour) {      // broken at a space where a line is too long
    while (*s) {
        size_t n = strcspn(s, "\n"); const char *next = s + n + (s[n] == '\n');
        if (n > COLUMNS) { n = COLUMNS; while (n > 0 && s[n] != ' ') n--; next = s + n + 1; if (!n) { n = COLUMNS; next = s + n; } }
        text(MARGIN, y, s, n, colour); y += LINE_H; s = next;
    }
}
void screen_text(uint16_t *panel, const char *title, const char *message, const char *footer) {
    out = panel; memset(out, 0, W * H * 2); paragraph(32, title, 0xffff); paragraph(32 + 2 * LINE_H, message, 0xffff); text(MARGIN, H - 32 - LINE_H, footer, COLUMNS, 0xa514);
}
