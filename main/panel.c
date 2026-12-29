// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The wrap of the driver's callbacks is tanmatsu-port-kit's tpk_panel_refresh.c (MIT), here with a counter and a
// time for each refresh in place of a semaphore only. Below chip revision 3 on_refresh_done comes from the DMA
// interrupt that restarts the refresh with the buffer that was selected last.
#include "panel.h"
#include <stdatomic.h>
#include "bsp/display.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char TAG[] = "panel";
esp_err_t __real_esp_lcd_dpi_panel_register_event_callbacks(esp_lcd_panel_handle_t panel, const esp_lcd_dpi_panel_event_callbacks_t* cbs, void* ctx);
static DRAM_ATTR esp_lcd_dpi_panel_color_trans_done_cb_t bsp_done;
static DRAM_ATTR esp_lcd_dpi_panel_refresh_done_cb_t bsp_refresh;
static DRAM_ATTR void* bsp_ctx;
static DRAM_ATTR SemaphoreHandle_t tick; static StaticSemaphore_t tick_buffer;
static DRAM_ATTR volatile uint32_t count; static DRAM_ATTR volatile int64_t count_at; static DRAM_ATTR volatile int selected = 0, scanned = 0;
static uint16_t* fb[3]; uint32_t panel_period_us = 16700; static bool active;
static atomic_int queued = -1; static uint32_t queued_for; static esp_timer_handle_t flip; static volatile uint32_t flips_late, flips_most, forced;      // a finished picture that waits for its refresh, while the next one is drawn already

static IRAM_ATTR bool on_done(esp_lcd_panel_handle_t p, esp_lcd_dpi_panel_event_data_t* e, void* c) { (void)c; return bsp_done && bsp_done(p, e, bsp_ctx); }
static IRAM_ATTR bool on_refresh(esp_lcd_panel_handle_t p, esp_lcd_dpi_panel_event_data_t* e, void* c) {
    (void)c; const bool y = bsp_refresh && bsp_refresh(p, e, bsp_ctx); BaseType_t woken = pdFALSE;
    count_at = esp_timer_get_time(); count = count + 1; scanned = selected; xSemaphoreGiveFromISR(tick, &woken); return y || woken == pdTRUE;
}
esp_err_t __wrap_esp_lcd_dpi_panel_register_event_callbacks(esp_lcd_panel_handle_t panel, const esp_lcd_dpi_panel_event_callbacks_t* cbs, void* ctx) {
    if (!tick) tick = xSemaphoreCreateBinaryStatic(&tick_buffer);
    bsp_done = cbs ? cbs->on_color_trans_done : NULL; bsp_refresh = cbs ? cbs->on_refresh_done : NULL; bsp_ctx = ctx;
    const esp_lcd_dpi_panel_event_callbacks_t ours = {.on_color_trans_done = on_done, .on_refresh_done = on_refresh};
    const esp_err_t r = __real_esp_lcd_dpi_panel_register_event_callbacks(panel, &ours, NULL); active = r == ESP_OK;
    if (!active) { ESP_LOGE(TAG, "No refresh callback: %s", esp_err_to_name(r)); return __real_esp_lcd_dpi_panel_register_event_callbacks(panel, cbs, ctx); }
    return r;
}
static void choose(int i) { bsp_display_blit(0, 0, 480, 1, fb[i]); selected = i; }    // one row: the cache is written back already
static void flip_now(void* arg) {       // in the timer's task, soon after the refresh before queued_for began
    (void)arg; const int i = atomic_load(&queued); if (i < 0) return;
    if (scanned != selected || (int32_t)(count + 1 - queued_for) < 0) { esp_timer_start_once(flip, 500); return; }
    choose(i); const uint32_t shown = scanned == i ? count : count + 1; const int32_t by = (int32_t)(shown - queued_for); if (by > 0) { flips_late = flips_late + 1; if ((uint32_t)by > flips_most) flips_most = (uint32_t)by; }        // this task was held up past the refresh that panel_show told
    atomic_store(&queued, -1); xSemaphoreGive(tick);          // in this order: panel_free looks at queued first
}
bool panel_init(void) {
    esp_lcd_panel_handle_t p = NULL; if (bsp_display_get_panel(&p) != ESP_OK || !p || !active) return false;
    const esp_timer_create_args_t t = {.callback = flip_now, .name = "flip"}; if (esp_timer_create(&t, &flip) != ESP_OK) return false;
    if (esp_lcd_dpi_panel_get_frame_buffer(p, 3, (void**)&fb[0], (void**)&fb[1], (void**)&fb[2]) != ESP_OK) return false;
    const uint32_t c0 = count; const int64_t t0 = esp_timer_get_time(); while (count - c0 < 12) { if (esp_timer_get_time() - t0 > 1000000) return false; vTaskDelay(1); }
    // the period: over ten whole refreshes
    uint32_t c1; int64_t a, b; do { c1 = count; a = count_at; } while (c1 != count); while (count < c1 + 10) vTaskDelay(1); uint32_t c2; do { c2 = count; b = count_at; } while (c2 != count);
    panel_period_us = (uint32_t)((b - a) / (c2 - c1)); return true;
}
uint16_t* panel_buffer(int i) { return fb[i]; }
uint32_t panel_refreshes(void) { return count; }
int panel_shown(void) { return scanned; }
uint32_t panel_flips_late(void) { return flips_late; }
uint32_t panel_flips_most(void) { return flips_most; }
uint32_t panel_forced(void) { return forced; }
int64_t panel_time(uint32_t refresh) { uint32_t c; int64_t a; do { c = count; a = count_at; } while (c != count); return a + (int64_t)(int32_t)(refresh - c) * panel_period_us; }
int panel_free(void) { for (int k = 0;; k++) { const int q = atomic_load(&queued), s = selected, on = scanned; for (int i = 0; i < 3; i++) if (i != q && i != s && i != on) return i; xSemaphoreTake(tick, pdMS_TO_TICKS(40)); if (k > 100) { forced = forced + 1; return (selected + 1) % 3; } } }
void panel_written(int i) { esp_cache_msync(fb[i], 480 * 800 * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M); }
uint32_t panel_show(int i, uint32_t refresh) {
    for (int k = 0; k < 20 && atomic_load(&queued) >= 0; k++) xSemaphoreTake(tick, pdMS_TO_TICKS(40));
    if (atomic_load(&queued) >= 0) { esp_timer_stop(flip); atomic_store(&queued, -1); forced = forced + 1; }       // the timer's task stood still: the picture that waited is left out, or it would come after this one
    uint32_t c; bool taken; do { c = count; taken = scanned != selected; } while (c != count);        // taken: the next refresh has its picture
    if (!taken && (int32_t)(c + 1 - refresh) >= 0) { choose(i); return count + 1; }
    const uint32_t first = c + (taken ? 2 : 1), got = (int32_t)(refresh - first) > 0 ? refresh : first; const int64_t wait = panel_time(got - 1) + 300 - esp_timer_get_time();
    queued_for = got; atomic_store(&queued, i); esp_timer_start_once(flip, wait > 50 ? (uint64_t)wait : 50); return got;
}
