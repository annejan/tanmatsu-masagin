// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Which scenes have the original's glow: those that keep 25 pictures a second or more with it (2, 4, 6, 8, 11, 14 and 16).
// It begins and ends where the picture is one plain colour or changes at once. Where a scene grows out of the one before, it
// comes or goes in the first or the last second and a half of its own scene, so that nobody sees a change.
#pragma once
static inline int glow_when(float t) {
    static const struct { float from, to, in, out; } at[] = {
        {29.54f, 59.08f, 0, 1.5f}, {88.55f, 118.15f, 0, 0}, {147.69f, 177.21f, 1.5f, 0}, {206.77f, 236.31f, 1.5f, 0}, {295.38f, 324.92f, 0, 1.5f}, {384, 413.54f, 0, 1.5f}, {444, 1000, 1.5f, 0}};
    for (unsigned i = 0; i < sizeof at / sizeof *at; i++) if (t >= at[i].from && t < at[i].to) {
        const float a = at[i].in > 0 ? (t - at[i].from) / at[i].in : 1, b = at[i].out > 0 ? (at[i].to - t) / at[i].out : 1, c = a < b ? a : b;
        return c >= 1 ? 16 : (int)(c * 17);
    }
    return 0;
}
