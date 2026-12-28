// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The music from an Ogg Vorbis file in memory, and the show's clock: what the codec plays now.
#pragma once
#include <stdbool.h>
#include <stdint.h>
bool  sound_open(const void *ogg, uint32_t size);           // decodes nothing yet
float sound_length(void);                                   // seconds
bool  sound_start(float from, bool silent);                 // decodes ahead whenever a core is idle; silent: the amplifier stays off and the codec gets zeros
bool  sound_ready(void);                                    // the clock can be read
float sound_time(int64_t us);                               // the song's time that is heard at that moment of esp_timer
void  sound_stop(void);
void  sound_key(int step);                                  // volume, in percent
void  sound_volume(int to);         // 0 to 100
void  sound_jack(bool phones);                              // headphones went in or out
uint32_t sound_ahead(void);                                 // milliseconds of music that are decoded already
uint32_t sound_late_blocks(void);                           // blocks that were decoded only when the codec needed them
void  sound_stats(uint32_t *gaps, uint32_t *longest_us, float *share, uint32_t *stack);
