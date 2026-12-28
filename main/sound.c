// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The way the clock is read from the codec's DMA is tanmatsu-unbroken's (main/main.c, MIT).
#include "sound.h"
#include <stdatomic.h>
#include <string.h>
#include "bsp/audio.h"
#include "bsp/input.h"
#include "driver/i2s_common.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

static const char TAG[] = "sound";
enum { BLOCK = 512, ROOM = 384 * 1024, RING = 1 << 20 };      // RING: 24 seconds in 4 MB
static stb_vorbis *song; static i2s_chan_handle_t i2s; static TaskHandle_t task, ahead; static SemaphoreHandle_t lock; static int16_t *ring; static atomic_uint made, played; static uint32_t late_blocks; static volatile bool run, clock_ok, quiet; static volatile int64_t base_us;
static int rate, first, volume = 50; static bool phones; static uint32_t gaps, longest; static uint64_t busy_us, all_us;

bool sound_open(const void *ogg, uint32_t size) {
    static stb_vorbis_alloc room; int error = 0; room.alloc_buffer_length_in_bytes = ROOM; room.alloc_buffer = heap_caps_aligned_alloc(128, ROOM, MALLOC_CAP_SPIRAM);
    if (!room.alloc_buffer || !(song = stb_vorbis_open_memory(ogg, (int)size, &error, &room))) { ESP_LOGE(TAG, "The music does not open: %d", error); return false; }
    const stb_vorbis_info i = stb_vorbis_get_info(song); rate = (int)i.sample_rate; ESP_LOGI(TAG, "%d Hz, %d channels, needs %u + %u bytes", rate, i.channels, i.setup_memory_required, i.setup_temp_memory_required + i.temp_memory_required); return true;
}
float sound_length(void) { return song ? stb_vorbis_stream_length_in_seconds(song) : 0; }

// The next block goes to the ring, from whichever task holds the lock.
static void produce(void) {
    int16_t *to = ring + (made % RING) * 2; const int n = stb_vorbis_get_samples_short_interleaved(song, 2, to, BLOCK * 2);
    if (n < BLOCK) memset(to + n * 2, 0, (size_t)(BLOCK - n) * 4);
    atomic_fetch_add(&made, BLOCK);
}
// Decodes ahead while a core has nothing else to do, so that the heavy scenes have both cores for themselves.
static void ahead_task(void *arg) {
    (void)arg;
    for (int n = 0; run;) {
        if (made - played > RING - 2 * BLOCK) { vTaskDelay(pdMS_TO_TICKS(50)); continue; }
        xSemaphoreTake(lock, portMAX_DELAY); produce(); xSemaphoreGive(lock); if (!(++n & 63)) vTaskDelay(1);
    }
    ahead = NULL; vTaskSuspend(NULL);       // the app leaves by a restart
}
static void sound_task(void *arg) {
    (void)arg; static int16_t block[BLOCK * 2]; i2s_chan_info_t info = {0}; i2s_channel_get_info(i2s, &info); const int dma = (int)(info.total_dma_buf_size / 4);
    int64_t written = 0, began = esp_timer_get_time(), last = 0; int blocks = 0;
    while (run) {
        const int64_t a = esp_timer_get_time();
        if (made - played < 4 * BLOCK) { xSemaphoreTake(lock, portMAX_DELAY); if (made - played < 4 * BLOCK) { produce(); late_blocks++; } xSemaphoreGive(lock); }
        memcpy(block, ring + (played % RING) * 2, sizeof block); atomic_fetch_add(&played, BLOCK); if (quiet) memset(block, 0, sizeof block);
        const uint32_t us = (uint32_t)(esp_timer_get_time() - a); busy_us += us; if (us > longest) longest = us;       // what the pictures lose to the music
        if (last && esp_timer_get_time() - last > (int64_t)dma * 1000000 / rate) gaps++;           // the codec had played everything before this block came
        size_t left = sizeof block; const uint8_t *p = (const uint8_t *)block;
        while (left && run) { size_t w = 0; const esp_err_t r = i2s_channel_write(i2s, p, left, &w, 100); if (r != ESP_OK && !w) vTaskDelay(1); p += w; left -= w; }
        last = esp_timer_get_time(); written += BLOCK; blocks++;
        // when the song's first sample was heard, by the last write; smoothed
        const int64_t base = last - (written - dma) * 1000000 / rate - (int64_t)first * 1000000 / rate;
        if (blocks * BLOCK > dma + 4 * BLOCK) { if (!clock_ok) { base_us = base; clock_ok = true; } else base_us += (base - base_us) / 64; }
        all_us = (uint64_t)(last - began);
    }
    task = NULL; vTaskDelete(NULL);
}
static int launcher_volume(void) { nvs_handle_t h; uint8_t v = 60; if (nvs_open("system", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, phones ? "hp.volume" : "speaker.volume", &v); nvs_close(h); } return v > 100 ? 100 : v; }
static void apply(void) { ESP_LOGI(TAG, "Volume %d, %s", volume, phones ? "headphones" : "loudspeaker"); bsp_audio_set_volume(quiet ? 0 : (float)volume); bsp_audio_set_amplifier(!quiet && !phones); }
bool sound_start(float from, bool silent) {
    quiet = silent; bsp_audio_set_amplifier(false); if (!song || bsp_audio_get_i2s_handle(&i2s) != ESP_OK) return false;
    first = (int)(from * (float)rate); if (first > 0) { if (!stb_vorbis_seek(song, (unsigned)first)) return false; } else first = 0;
    if (i2s_channel_disable(i2s) == ESP_OK) { bsp_audio_set_rate((uint32_t)rate); i2s_channel_enable(i2s); }
    bsp_input_read_action(BSP_INPUT_ACTION_TYPE_AUDIO_JACK, &phones); volume = launcher_volume(); run = true; bsp_audio_set_volume(quiet ? 0 : (float)volume);
    if (!ring && !(ring = heap_caps_aligned_alloc(128, RING * 4, MALLOC_CAP_SPIRAM))) return false;
    if (!lock && !(lock = xSemaphoreCreateMutex())) return false;
    if (xTaskCreatePinnedToCoreWithCaps(ahead_task, "ahead", 16384, NULL, 1, &ahead, 1, MALLOC_CAP_SPIRAM) != pdPASS) return false;
    if (xTaskCreatePinnedToCore(sound_task, "sound", 12288, NULL, 20, &task, 1) != pdPASS) return false;
    apply(); return true;
}
bool  sound_ready(void) { return clock_ok; }
float sound_time(int64_t us) { return (float)(us - base_us) / 1e6f; }
void  sound_stop(void) { bsp_audio_set_amplifier(false); run = false; for (int i = 0; i < 40 && (task || ahead); i++) vTaskDelay(pdMS_TO_TICKS(10)); }
void  sound_key(int step) { volume += step; volume = volume < 0 ? 0 : volume > 100 ? 100 : volume; apply(); }
void  sound_volume(int to) { volume = to; apply(); }
void  sound_jack(bool in) { if (in == phones) return; phones = in; volume = launcher_volume(); apply(); }
void  sound_stats(uint32_t *g, uint32_t *l, float *share, uint32_t *stack) { *g = gaps; *l = longest; *share = all_us ? 100.f * (float)busy_us / (float)all_us : 0; *stack = task ? uxTaskGetStackHighWaterMark(task) : 0; }
uint32_t sound_ahead(void) { return (made - played) * 1000 / (uint32_t)(rate ? rate : 1); }
uint32_t sound_late_blocks(void) { return late_blocks; }
