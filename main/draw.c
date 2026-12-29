// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Each core draws strips in internal memory; a DMA copies them to the panel's buffer while the core draws the next one.
#include "draw.h"
#include "glow.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_async_memcpy.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "vec.h"

static const char TAG[] = "draw";
enum { STRIP = PANEL_W * STRIP_ROWS };
typedef struct { raster_work_t *work; uint16_t *strip[3]; int strips; glow_room_t *room; async_memcpy_handle_t dma; SemaphoreHandle_t idle; } worker_t;     // idle: strips that no copy reads
static worker_t worker[2]; static TaskHandle_t helper, owner; static void (*volatile job)(int); static atomic_int next; static raster_t *now; static uint16_t *to; static bool by_cpu; static int glows; static glow_t *cells; static atomic_bool ready[STRIPS];

static void *inside(size_t n) { return heap_caps_aligned_calloc(128, 1, (n + 127) & ~(size_t)127, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
static void *fast(size_t n) { void *p = inside(n); if (p) return p; ESP_LOGW(TAG, "%u bytes went to PSRAM", (unsigned)n); return heap_caps_aligned_calloc(128, 1, (n + 127) & ~(size_t)127, MALLOC_CAP_SPIRAM); }
static IRAM_ATTR bool copied(async_memcpy_handle_t h, async_memcpy_event_t *e, void *arg) { (void)h; (void)e; BaseType_t up = pdFALSE; xSemaphoreGiveFromISR((SemaphoreHandle_t)arg, &up); return up == pdTRUE; }
static void helper_task(void *arg) { (void)arg; for (;;) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); job(1); xTaskNotifyGive(owner); } }
static void both(void (*f)(int)) { atomic_store(&next, 0); job = f; xTaskNotifyGive(helper); f(0); ulTaskNotifyTake(pdTRUE, portMAX_DELAY); }

bool draw_init(void) {
    owner = xTaskGetCurrentTaskHandle();
    for (int i = 0; i < 2; i++) {
        worker_t *w = &worker[i]; w->work = fast(raster_work_size()); w->strip[0] = fast(STRIP * 2); w->strip[1] = fast(STRIP * 2); w->strips = 2; w->idle = xSemaphoreCreateCounting(3, 2); if (!w->work || !w->strip[0] || !w->strip[1] || !w->idle) return false;
        void *more = fast(raster_more_size()); if (!more) return false;
        raster_work_init(w->work, more); async_memcpy_config_t c = ASYNC_MEMCPY_DEFAULT_CONFIG(); c.backlog = 4; c.dma_burst_size = 128;
        const esp_err_t r = esp_async_memcpy_install_gdma_axi(&c, &w->dma); if (r != ESP_OK) { w->dma = NULL; ESP_LOGE(TAG, "No DMA copy: %s", esp_err_to_name(r)); }
    }
    // What the glow needs. Without the third strip a core waits for its copy; without the rest there is no glow.
    // What is taken in the chip after this (sound, tasks, the card) came to 25 KB in a whole show: with 35 KB left behind the third strips, 10 KB stay free.
    cells = heap_caps_aligned_calloc(128, STRIPS, sizeof *cells, MALLOC_CAP_SPIRAM); for (int i = 0; i < 2; i++) if (!(worker[i].room = inside(sizeof(glow_room_t)))) { ESP_LOGW(TAG, "No memory for the glow"); cells = NULL; }
    if (cells) { const int bad = glow_test(worker[0].strip[0], worker[0].strip[1], worker[0].room); ESP_LOGI(TAG, "Glow: %d values differ from C", bad); if (bad) cells = NULL; }
    if (cells && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) > 2 * STRIP * 2 + 35 * 1024) for (int i = 0; i < 2; i++) if ((worker[i].strip[2] = inside(STRIP * 2))) { worker[i].strips = 3; xSemaphoreGive(worker[i].idle); }
    ESP_LOGI(TAG, "Strips for each core: %d and %d; %u bytes left in the chip", worker[0].strips, worker[1].strips, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return xTaskCreatePinnedToCore(helper_task, "helper", 6656, NULL, 5, &helper, 1) == pdPASS;
}
void draw_by_cpu(bool on) { by_cpu = on; }
uint32_t draw_helper_stack(void) { return uxTaskGetStackHighWaterMark(helper); }

// The parts of the geometry in the order of what they took in the last picture, the longest first: one that begins last lets the other core wait for all of it.
static uint32_t took[RASTER_PARTS]; static uint8_t order[RASTER_PARTS];      // took: microseconds
static void longest_first(void) { for (int i = 0; i < RASTER_PARTS; i++) { int j = i; for (; j && took[order[j - 1]] < took[i]; j--) order[j] = order[j - 1]; order[j] = (uint8_t)i; } }
static void geometry(int core) { (void)core; for (int i; (i = atomic_fetch_add(&next, 1)) < RASTER_PARTS;) { const int part = order[i]; const int64_t from = esp_timer_get_time(); raster_geometry(now, part); took[part] = (uint32_t)(esp_timer_get_time() - from); } }
static void send(worker_t *w, int i, uint16_t *s) { if (by_cpu || !w->dma || esp_async_memcpy(w->dma, to + i * STRIP, s, STRIP * 2, copied, w->idle) != ESP_OK) { memcpy(to + i * STRIP, s, STRIP * 2); esp_cache_msync(to + i * STRIP, STRIP * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M); xSemaphoreGive(w->idle); } }
static void all_sent(worker_t *w) { for (int i = 0; i < w->strips; i++) xSemaphoreTake(w->idle, portMAX_DELAY); for (int i = 0; i < w->strips; i++) xSemaphoreGive(w->idle); }
static uint16_t *strip_of(worker_t *w, int *turn) { xSemaphoreTake(w->idle, portMAX_DELAY); uint16_t *s = w->strip[*turn]; if (++*turn == w->strips) *turn = 0; return s; }      // copies end in the order they began: this one is free
static void strips(int core) {
    worker_t *w = &worker[core]; int turn = 0;
    for (int i; (i = atomic_fetch_add(&next, 1)) < STRIPS;) { uint16_t *s = strip_of(w, &turn); raster_strip(now, w->work, i, s); send(w, i, s); }
    all_sent(w);
}
// The glow of a strip needs the strips on both sides. The cores begin at the two ends of the picture and meet, so each has them
// itself but for one: there it waits for the other core.
static void mixed(worker_t *w, int i, uint16_t *s) {
    const int a = i ? i - 1 : i, b = i < STRIPS - 1 ? i + 1 : i; while (!atomic_load(&ready[a]) || !atomic_load(&ready[b])) {}
    glow_mix(s, &cells[a], &cells[i], &cells[b], w->room, glows); send(w, i, s);
}
static void glowing_strips(int core) {
    worker_t *w = &worker[core]; int turn = 0, wait = -1; uint16_t *waits = NULL;
    for (int n = 0; atomic_fetch_add(&next, 1) < STRIPS; n++) {
        const int i = core ? STRIPS - 1 - n : n; uint16_t *s = strip_of(w, &turn); raster_strip(now, w->work, i, s); glow_shrink(s, &cells[i], w->room); atomic_store(&ready[i], true);
        if (waits) mixed(w, wait, waits);
        wait = i; waits = s;
    }
    if (waits) mixed(w, wait, waits);
    all_sent(w);
}
#if TEST
// vec_test on both cores for a second and a half, first alone and then with the DMA beside it as in a picture: a store that is loaded again too soon was wrong only then.
static uint32_t wrong[2][VEC_WAYS], tested[2];
static void test_job(int core) {
    worker_t *w = &worker[core]; int turn = 0; uint16_t a[64] __attribute__((aligned(16))), b[64] __attribute__((aligned(16))); const int64_t from = esp_timer_get_time();
    for (int k = 0; esp_timer_get_time() - from < 1500000; k++) { uint16_t *s = to ? strip_of(w, &turn) : NULL; vec_test_each(a, b, (uint32_t)k * 77 + 1, 8, wrong[core]); tested[core] += 8; if (s) send(w, k % (STRIPS / 2) + core * (STRIPS / 2), s); }
    if (to) all_sent(w);
}
int draw_test(uint16_t *panel) {
    int all = 0; for (int dma = 0; dma < 2; dma++) { memset(wrong, 0, sizeof wrong); memset(tested, 0, sizeof tested); to = dma ? panel : NULL; both(test_job);
        for (int i = 0; i < VEC_WAYS; i++) { const uint32_t n = wrong[0][i] + wrong[1][i]; all += (int)n; if (n) ESP_LOGE(TAG, "Vector function %d: wrong %u times%s", i, (unsigned)n, dma ? " beside the DMA" : ""); }
        ESP_LOGI(TAG, "Vector instructions%s: %u rounds", dma ? " beside the DMA" : "", (unsigned)(tested[0] + tested[1])); }
    return all;
}
#endif
// The script of the next picture is worked out by one core while the other fills strips already. Nothing that fills strips reads it.
static struct { show_t *show; float time; const show_draw_t *d; uint32_t bg, us; int n; } played, asked;
void draw_next(show_t *s, float time) { asked.show = s; asked.time = time; }
static void play(show_t *s, float time) { const int64_t a = esp_timer_get_time(); played.n = show_picture(s, time, &played.d, &played.bg); played.show = s; played.time = time; played.us = (uint32_t)(esp_timer_get_time() - a); }
static void strips_and_next(int core) { if (!core && asked.show) { play(asked.show, asked.time); asked.show = NULL; } if (glows) glowing_strips(core); else strips(core); }
void draw_glow(int strength) { glows = cells ? strength : 0; }
void draw_picture(show_t *s, raster_t *r, float time, uint16_t *panel, draw_us_t *us) {
    if (played.show != s || played.time != time) play(s, time);
    played.show = NULL; const uint32_t script = played.us;
    const int64_t b = esp_timer_get_time(); now = r; to = panel; raster_begin(r, played.d, played.n, played.bg); longest_first(); both(geometry);
    const int64_t c = esp_timer_get_time(); if (glows) for (int i = 0; i < STRIPS; i++) atomic_store(&ready[i], false);
    both(strips_and_next);
    if (us) { us->play = script; us->geometry = (uint32_t)(c - b); us->strips = (uint32_t)(esp_timer_get_time() - c); us->work = raster_stats(r); }
}
