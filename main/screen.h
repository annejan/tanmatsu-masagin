// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// A page of text, only for when the show cannot start.
#pragma once
#include <stdint.h>
void screen_text(uint16_t *panel, const char *title, const char *message, const char *footer);
