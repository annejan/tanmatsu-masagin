// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Each core draws strips in internal memory; a DMA copies them to the panel's buffer while the core draws the next one.
#include "draw.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_async_memcpy.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char TAG[] = "draw";
enum { STRIP = PANEL_W * STRIP_ROWS };
typedef struct { raster_work_t *work; uint16_t *strip[2]; async_memcpy_handle_t dma; SemaphoreHandle_t idle; } worker_t;     // idle: strips that no copy reads
static worker_t worker[2]; static TaskHandle_t helper, owner; static void (*volatile job)(int); static atomic_int next; static raster_t *now; static uint16_t *to; static bool by_cpu;

static void *fast(size_t n) { void *p = heap_caps_aligned_calloc(128, 1, (n + 127) & ~(size_t)127, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); if (p) return p; ESP_LOGW(TAG, "%u bytes went to PSRAM", (unsigned)n); return heap_caps_aligned_calloc(128, 1, (n + 127) & ~(size_t)127, MALLOC_CAP_SPIRAM); }
static IRAM_ATTR bool copied(async_memcpy_handle_t h, async_memcpy_event_t *e, void *arg) { (void)h; (void)e; BaseType_t up = pdFALSE; xSemaphoreGiveFromISR((SemaphoreHandle_t)arg, &up); return up == pdTRUE; }
static void helper_task(void *arg) { (void)arg; for (;;) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); job(1); xTaskNotifyGive(owner); } }
static void both(void (*f)(int)) { atomic_store(&next, 0); job = f; xTaskNotifyGive(helper); f(0); ulTaskNotifyTake(pdTRUE, portMAX_DELAY); }

bool draw_init(void) {
    owner = xTaskGetCurrentTaskHandle();
    for (int i = 0; i < 2; i++) {
        worker_t *w = &worker[i]; w->work = fast(raster_work_size()); w->strip[0] = fast(STRIP * 2); w->strip[1] = fast(STRIP * 2); w->idle = xSemaphoreCreateCounting(2, 2); if (!w->work || !w->strip[0] || !w->strip[1] || !w->idle) return false;
        void *more = fast(raster_more_size()); if (!more) return false;
        raster_work_init(w->work, more); async_memcpy_config_t c = ASYNC_MEMCPY_DEFAULT_CONFIG(); c.backlog = 2; c.dma_burst_size = 128;
        const esp_err_t r = esp_async_memcpy_install_gdma_axi(&c, &w->dma); if (r != ESP_OK) { w->dma = NULL; ESP_LOGE(TAG, "No DMA copy: %s", esp_err_to_name(r)); }
    }
    return xTaskCreatePinnedToCore(helper_task, "helper", 6144, NULL, 5, &helper, 1) == pdPASS;
}
void draw_by_cpu(bool on) { by_cpu = on; }
uint32_t draw_helper_stack(void) { return uxTaskGetStackHighWaterMark(helper); }

static void geometry(int core) { (void)core; for (int i; (i = atomic_fetch_add(&next, 1)) < RASTER_PARTS;) raster_geometry(now, i); }
static void strips(int core) {
    worker_t *w = &worker[core]; int turn = 0;
    for (int i; (i = atomic_fetch_add(&next, 1)) < STRIPS; turn ^= 1) {
        xSemaphoreTake(w->idle, portMAX_DELAY);         // copies end in the order they began: this one is free
        uint16_t *s = w->strip[turn]; raster_strip(now, w->work, i, s);
        if (by_cpu || !w->dma || esp_async_memcpy(w->dma, to + i * STRIP, s, STRIP * 2, copied, w->idle) != ESP_OK) { memcpy(to + i * STRIP, s, STRIP * 2); xSemaphoreGive(w->idle); }
    }
    xSemaphoreTake(w->idle, portMAX_DELAY); xSemaphoreTake(w->idle, portMAX_DELAY); xSemaphoreGive(w->idle); xSemaphoreGive(w->idle);
}
void draw_picture(show_t *s, raster_t *r, float time, uint16_t *panel, draw_us_t *us) {
    const int64_t a = esp_timer_get_time(); const show_draw_t *d; uint32_t bg; const int n = show_picture(s, time, &d, &bg);
    const int64_t b = esp_timer_get_time(); now = r; to = panel; raster_begin(r, d, n, bg); both(geometry);
    const int64_t c = esp_timer_get_time(); both(strips);
    if (us) { us->play = (uint32_t)(b - a); us->geometry = (uint32_t)(c - b); us->strips = (uint32_t)(esp_timer_get_time() - c); us->work = raster_stats(r); }
}
