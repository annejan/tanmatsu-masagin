// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// say OUTDIR: every page of main/say.h as the badge draws it.
#include "../main/say.h"
#include "../main/screen.h"
#include <stdio.h>
#include <string.h>
int main(int c, char **a) {
    if (c < 2) return 1;
    char m[3][320]; const char *how[3] = {SAY_GONE, SAY_READ, SAY_BROKEN}; for (int i = 0; i < 3; i++) snprintf(m[i], sizeof m[i], SAY_FILE, "masagin.dat", how[i]);
    const char *all[] = {SAY_NO_CARD, SAY_MEMORY, SAY_SOUND, m[0], m[1], m[2]}; static uint16_t p[800 * 480];
    for (int i = 0; i < 6; i++) {
        screen_text(p, SAY_TITLE, all[i], SAY_BACK); char n[300]; snprintf(n, sizeof n, "%s/say%d.ppm", a[1], i); FILE *f = fopen(n, "wb"); if (!f) return 1; fprintf(f, "P6 800 480 255\n");
        for (int y = 0; y < 480; y++) for (int x = 0; x < 800; x++) { const uint16_t v = p[x * 480 + 479 - y]; const uint8_t o[3] = {(uint8_t)((v >> 11) * 255 / 31), (uint8_t)((v >> 5 & 63) * 255 / 63), (uint8_t)((v & 31) * 255 / 31)}; fwrite(o, 1, 3, f); }
        fclose(f);
    }
    return 0;
}
