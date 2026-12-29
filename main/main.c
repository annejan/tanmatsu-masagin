// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Masagin, a demo by Neuro and Farbrausch, on the Tanmatsu. The show's files come from the SD card into PSRAM. The music's
// place at the codec is the clock: each picture is drawn for the moment when the panel will show it, and when drawing takes
// longer than a refresh there are fewer pictures, never a slower show. Esc or the power button leaves; so does the end.
//
// TEST=1 (make build TEST=1) is for runs with nobody there: the amplifier stays off, the codec gets zeros, and the numbers go to
// the console and to /sd/masagin/log.txt. /sd/masagin/run.txt may hold "FROM TO TIME,TIME,...": seconds, and the times to keep the
// panel's own picture of (/sd/masagin/shot-*.rle, tools/rle2png.py); or "bench TIME TIME ..." or "crash" or "hang".
// "shots TIME TIME ...": the panel's own picture at each of those times, and no show.
// "loud" before FROM: the music is heard, at volume 60. "keys" before FROM: keys, headphones and at last Esc come through the
// BSP's queue (press); "power": the power button.
#ifndef TEST
#define TEST 0
#endif
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "bsp/audio.h"
#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/input.h"
#include "bsp/storage.h"
#include "draw.h"
#include "esp_app_desc.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "hal/wdt_hal.h"
#include "nvs_flash.h"
#include "glow_when.h"
#include "panel.h"
#include "say.h"
#include "screen.h"
#include "sound.h"
#include "tpk_crashlog.h"
#include "tpk_heartbeat.h"
#include "tpk_sdlog.h"

#define SD "/sd"
#define OWN SD "/masagin"
#define STORE SD "/apps/com.annejan.masagin"
static const char TAG[] = "masagin";
enum { POOL = 6 << 20, BAR_POOL = 1 << 19, SCENES = 16 };       // the bar while loading takes 98 KB of its pool
#define SCENE_S (64 * 60 / 130.f)
static int scene_of(float t) { const int k = (int)(t / SCENE_S); return k < 0 ? 0 : k < SCENES ? k : SCENES - 1; }
static bool card, crashed; static QueueHandle_t events; static TaskHandle_t film;
#define NOTE(...) do { ESP_LOGI(TAG, __VA_ARGS__); if (TEST) tpk_heartbeat_note(__VA_ARGS__); } while (0)

static void leave(void) {
    tpk_crashlog_pause(true); sound_stop(); if (TEST) { NOTE("AUTORUN done"); vTaskDelay(pdMS_TO_TICKS(1200)); }
    tpk_heartbeat_quit(); tpk_sdlog_stop(); bsp_device_restart_to_launcher(); for (;;) vTaskDelay(1000);
}
static void keys(void) {
    bsp_input_event_t e; tpk_crashlog_progress();
    while (events && xQueueReceive(events, &e, 0) == pdTRUE) {
        if (e.type == INPUT_EVENT_TYPE_ACTION) { if (e.args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON && e.args_action.state) leave(); if (e.args_action.type == BSP_INPUT_ACTION_TYPE_AUDIO_JACK) sound_jack(e.args_action.state); }
        if (e.type == INPUT_EVENT_TYPE_NAVIGATION && e.args_navigation.state) switch (e.args_navigation.key) {
            case BSP_INPUT_NAVIGATION_KEY_ESC: leave(); break;
            case BSP_INPUT_NAVIGATION_KEY_VOLUME_UP: sound_key(5); break;
            case BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN: sound_key(-5); break;
            default: break;
        }
    }
}
// The one task of the BSP that reads the keys and the power button has priority 0: beside two busy cores it would hear nothing.
static void raise_keyboard(void) {
    char name[configMAX_TASK_NAME_LEN]; strlcpy(name, "Tanmatsu coprocessor interrupt task", sizeof name); const TaskHandle_t t = xTaskGetHandle(name);
    if (t) vTaskPrioritySet(t, 7);
    vTaskPrioritySet(xTimerGetTimerDaemonTaskHandle(), 7); NOTE("Keyboard task: %s", t ? "raised" : "NOT FOUND");
}
static void fatal(const char *message) {
    ESP_LOGE(TAG, "%s", message); if (TEST) { NOTE("%s", message); leave(); }
    tpk_crashlog_pause(true); const int i = panel_free(); screen_text(panel_buffer(i), SAY_TITLE, message, SAY_BACK); panel_written(i); panel_show(i, 0);
    vTaskDelay(pdMS_TO_TICKS(500)); if (events) xQueueReset(events);
    bsp_input_event_t e; while (events && xQueueReceive(events, &e, portMAX_DELAY) == pdTRUE) if ((e.type == INPUT_EVENT_TYPE_SCANCODE && !(e.args_scancode.scancode & BSP_INPUT_SCANCODE_RELEASE_MODIFIER)) || (e.type == INPUT_EVENT_TYPE_ACTION && e.args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON && e.args_action.state)) break;
    leave();
}

// ---- files: next to the app, as the app repository installs them, or in the show's own folder ----
typedef struct { int fd; uint32_t size, at; uint8_t *data; } file_t;
static file_t find(const char *name) {
    static const char *const at[] = {STORE, OWN}; file_t f = {.fd = -1};
    for (int i = 0; i < 2 && f.fd < 0; i++) { char p[96]; struct stat s; snprintf(p, sizeof p, "%s/%s", at[i], name); if (stat(p, &s) == 0 && s.st_size > 0 && (f.fd = open(p, O_RDONLY)) >= 0) { f.size = (uint32_t)s.st_size; ESP_LOGI(TAG, "%s: %u bytes", p, (unsigned)f.size); } }
    if (f.fd >= 0 && !(f.data = heap_caps_aligned_alloc(128, (f.size + 1023) & ~511u, MALLOC_CAP_SPIRAM))) { close(f.fd); f.fd = -1; ESP_LOGE(TAG, "No memory for %s", name); }
    return f;
}
static bool more(file_t *f) {               // the next piece; false on an error
    const uint32_t want = f->size - f->at < 131072 ? f->size - f->at : 131072; const ssize_t n = read(f->fd, f->data + f->at, want);
    if (n <= 0) { ESP_LOGE(TAG, "Read %u of %u: %s", (unsigned)f->at, (unsigned)f->size, strerror(errno)); return false; }
    f->at += (uint32_t)n; if (f->at == f->size) { close(f->fd); f->fd = -1; } return true;
}
// name: the file that is to blame
static void not_whole(const char *name, const char *what) { static char m[320]; snprintf(m, sizeof m, SAY_FILE, name, what); fatal(m); }

// ---- how long a picture stays: whole refreshes, as many as drawing needs, and steady ----
// ahead: how long before the refresh of the last picture (that took us) the next one can begin. The next one is in time if it takes less than hold
// refreshes and that, so a few long pictures do not change the pace: it goes by the mean. Longer only when the next one would come late; shorter when the
// mean of the last twelve, without their longest, fits, and the longest is no more than half a refresh over: else the next one like that brings
// the longer pace back after a few pictures, and such short changes are seen more than a steady slower pace. What to expect is the second longest of
// the last four, or the last one, but of that no more than a quarter over the other: a single very long picture costs one late picture and not
// seconds of a slow show, and no picture counts for more than MOST refreshes.
static int pace_next(int us, int ahead) {
    enum { N = 12, SPARE = 2000, MOST = 5 }; static int last[N]; static unsigned n; static int hold = 1; const int period = (int)panel_period_us; if (us > MOST * period) us = MOST * period;
    last[n++ % N] = us; const int k = n < N ? (int)n : N; int sum = 0, most = 0, a = 0, b = 0;
    for (int i = 0; i < k; i++) { sum += last[i]; if (last[i] > most) most = last[i]; }
    for (int i = 1; i <= 4 && i <= k; i++) { const int v = last[(n - (unsigned)i) % N]; if (v > a) { b = a; a = v; } else if (v > b) b = v; }
    const int mean = k > 1 ? (sum - most) / (k - 1) : us, top = b + b / 4, expect = (k < 2 || (us > b && us < top) ? us : us > b ? top : b) + SPARE;
    if (expect > hold * period + ahead) { const int need = (expect - ahead + period - 1) / period; hold = need > hold ? need : hold + 1; }
    else if (hold > 1 && k == N && mean + 1000 < (hold - 1) * period && most + SPARE < (hold - 1) * period + period / 2 && expect < (hold - 1) * period + ahead) hold--;
    return hold;
}

#if TEST
static void save(const char *name, const uint16_t *p) {     // runs of 16-bit pixels: count, pixel
    FILE *f = fopen(name, "wb"); if (!f) { ESP_LOGE(TAG, "%s not written", name); return; }
    static uint16_t b[2048]; int k = 0; const int n = PANEL_W * PANEL_H; for (int i = 0; i < n;) { int j = i + 1; while (j < n && p[j] == p[i] && j - i < 65535) j++; b[k++] = (uint16_t)(j - i); b[k++] = p[i]; i = j; if (k == 2048) { fwrite(b, 2, 2048, f); k = 0; } } fwrite(b, 2, (size_t)k, f); fclose(f);
}
static void shots(show_t *s, raster_t *r, FILE *f) {
    float t; while (fscanf(f, "%f", &t) == 1) {
        show_rewind(s); draw_glow(glow_when(t)); uint16_t *p = panel_buffer(panel_free()); draw_picture(s, r, t - 1 / 30.f, p, NULL); draw_picture(s, r, t, p, NULL);
        esp_cache_msync(p, PANEL_W * PANEL_H * 2, ESP_CACHE_MSYNC_FLAG_DIR_M2C); char name[48]; snprintf(name, sizeof name, OWN "/shot-%05d.rle", (int)(t * 100 + .5f)); save(name, p); tpk_crashlog_progress(); NOTE("SHOT %s", name);
    }
}
// What a person would press, put in the BSP's own queue: volume, headphones in and out, and at last the way out.
static void press(int seconds, bool power) {
    static int done; static const struct { int at; bsp_input_navigation_key_t key; int jack; } script[] = {{2, BSP_INPUT_NAVIGATION_KEY_VOLUME_UP, 0}, {3, BSP_INPUT_NAVIGATION_KEY_VOLUME_UP, 0}, {4, BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN, 0}, {5, 0, 1}, {6, BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN, 0}, {7, 0, -1}, {9, BSP_INPUT_NAVIGATION_KEY_ESC, 0}};
    if (done >= (int)(sizeof script / sizeof *script) || seconds < script[done].at) return;
    bsp_input_event_t e = {0}; const int k = done++;
    if (script[k].jack || (power && script[k].key == BSP_INPUT_NAVIGATION_KEY_ESC)) { e.type = INPUT_EVENT_TYPE_ACTION; e.args_action.type = script[k].jack ? BSP_INPUT_ACTION_TYPE_AUDIO_JACK : BSP_INPUT_ACTION_TYPE_POWER_BUTTON; e.args_action.state = script[k].jack >= 0; NOTE("PRESS %s", script[k].jack > 0 ? "headphones in" : script[k].jack ? "headphones out" : "power button"); xQueueSend(events, &e, 0); return; }
    e.type = INPUT_EVENT_TYPE_NAVIGATION; e.args_navigation.key = script[k].key; NOTE("PRESS navigation key %d", (int)script[k].key); e.args_navigation.state = true; xQueueSend(events, &e, 0); e.args_navigation.state = false; xQueueSend(events, &e, 0);
}
static void bench(show_t *s, raster_t *r, FILE *f) {        // each time: ten pictures from there on, copied by the DMA and by the cores
    float t; while (fscanf(f, "%f", &t) == 1) for (int cpu = 0; cpu < 2; cpu++) {
        draw_by_cpu(cpu); show_rewind(s); draw_glow(glow_when(t)); uint32_t v[4] = {0}; draw_us_t u = {0};
        for (int i = 0; i < 12; i++) { const int k = panel_free(); const int64_t a = esp_timer_get_time(); draw_picture(s, r, t + (float)i / 30, panel_buffer(k), &u); const uint32_t all = (uint32_t)(esp_timer_get_time() - a); panel_show(k, 0); if (i > 1) { v[0] += all; v[1] += u.play; v[2] += u.geometry; v[3] += u.strips; } tpk_crashlog_progress(); }
        NOTE("BENCH %6.2f s %s: %6.2f ms = play %5.2f + geometry %5.2f + strips %6.2f; %u edges, %u pieces, %u dropped", (double)t, cpu ? "cpu" : "dma", v[0] / 1e4, v[1] / 1e4, v[2] / 1e4, v[3] / 1e4, (unsigned)u.work.edges, (unsigned)u.work.pieces, (unsigned)u.work.dropped);
    }
    draw_by_cpu(false);
}
#endif

// Joining the triangles of the show (raster_open) takes a core about 1.2 s. It is done while the music still loads and the bar moves: in a task of the lowest
// priority on the helper's core, so that the bar's pictures go before it. The whole of masagin.dat is there by then, and nobody else has these two.
static struct { const file_t *dat; show_t *show; raster_t *raster; SemaphoreHandle_t done; } opened;
static void open_show(void) { opened.show = show_open(opened.dat->data, opened.dat->size, PANEL_H, PANEL_W); if (opened.show) opened.raster = raster_open(opened.show, POOL); xSemaphoreGive(opened.done); }
static void open_task(void *arg) { (void)arg; open_show(); vTaskDelete(NULL); }

static struct { uint32_t n, late, worst, refreshes, dropped, changes, brief; uint64_t us, play, geometry, strips; } sum[SCENES];
static void film_task(void *arg) {
    (void)arg; const int64_t born = esp_timer_get_time(); bsp_input_get_queue(&events); raise_keyboard();
    if (!panel_init()) { ESP_LOGE(TAG, "No panel"); leave(); }
    for (int i = 0; i < 3; i++) { memset(panel_buffer(i), 0, PANEL_W * PANEL_H * 2); panel_written(i); }
    panel_show(panel_free(), 0);
    if (!card) fatal(SAY_NO_CARD);
    if (!draw_init()) fatal(SAY_MEMORY);

    // the original's own bar while the show loads
    file_t bar = find("loader.dat"), dat = find("masagin.dat"), ogg = find("masagin.ogg"); 
    if (bar.fd < 0) { if (bar.size) fatal(SAY_MEMORY); not_whole("loader.dat", SAY_GONE); }
    if (dat.fd < 0) { if (dat.size) fatal(SAY_MEMORY); not_whole("masagin.dat", SAY_GONE); }
    if (ogg.fd < 0) { if (ogg.size) fatal(SAY_MEMORY); not_whole("masagin.ogg", SAY_GONE); }
    while (bar.fd >= 0) if (!more(&bar)) not_whole("loader.dat", SAY_READ);
    show_t *loader = show_open(bar.data, bar.size, PANEL_H, PANEL_W); if (!loader) not_whole("loader.dat", SAY_BROKEN);
    raster_t *r = raster_open(loader, BAR_POOL); if (!r) fatal(SAY_MEMORY);
    const uint32_t opening = 5 << 20, all = dat.size + ogg.size + opening; opened.dat = &dat;          // opening takes about as long as reading so many bytes: the bar counts it too
    int read_in = 0; bool ready = false; int64_t drawn = 0; if (!(opened.done = xSemaphoreCreateBinary())) fatal(SAY_MEMORY);
    while (dat.fd >= 0 || ogg.fd >= 0 || !ready) {
        const bool first = dat.fd >= 0; if (dat.fd < 0 && ogg.fd < 0) { if (!read_in) read_in = (int)((esp_timer_get_time() - born) / 1000); } else if (!more(first ? &dat : &ogg)) not_whole(first ? "masagin.dat" : "masagin.ogg", SAY_READ);
        if (first && dat.fd < 0 && xTaskCreatePinnedToCore(open_task, "open", 6144, NULL, 1, NULL, 1) != pdPASS) open_show();
        if (!first && !ready) ready = xSemaphoreTake(opened.done, 0) == pdTRUE;
        const int64_t now = esp_timer_get_time(); if (!first && !ready && now - drawn < 100000) { if (ogg.fd < 0) vTaskDelay(1); continue; }       // the bar ten times a second: more would take time from the opening
        drawn = now; keys(); const uint32_t past = dat.at + ogg.at + (ready ? opening : opening / 1000 * atomic_load(&raster_opened)); const float t = 100.f * (float)((uint64_t)past * 1000 / all) / 1000; const int i = panel_free(); draw_picture(loader, r, t < .1f ? .1f : t, panel_buffer(i), NULL); panel_show(i, 0);
    }
    const int loaded = (int)((esp_timer_get_time() - born) / 1000); if (!read_in) read_in = loaded;
    raster_close(r); show_close(loader); heap_caps_free(bar.data); show_t *s = opened.show; if (!s) not_whole("masagin.dat", SAY_BROKEN);
    if (!(r = opened.raster)) fatal(SAY_MEMORY);
    if (!sound_open(ogg.data, ogg.size) || sound_length() < 470) not_whole("masagin.ogg", SAY_BROKEN);
    float from = 0, end = sound_length();
#if TEST
    NOTE("RESULT vector instructions: wrong %d times", draw_test(panel_buffer(panel_free())));
    bool loud = false, pressing = false, power = false; static float stop[24]; static uint16_t *kept[24]; int stops = 0, at = 0;
    { FILE *f = fopen(OWN "/run.txt", "r"); char word[8] = "", list[200] = "";
      if (f && fscanf(f, "%7s", word) == 1) {
          if (!strcmp(word, "bench")) { bench(s, r, f); fclose(f); leave(); }
          if (!strcmp(word, "shots")) { shots(s, r, f); fclose(f); leave(); }
          if (!strcmp(word, "crash")) abort();
          if (!strcmp(word, "hang")) for (;;) vTaskDelay(1);
          loud = !strcmp(word, "loud"); power = !strcmp(word, "power"); pressing = power || !strcmp(word, "keys"); if (!loud && !pressing) rewind(f);
          float to = 0; if (fscanf(f, "%f %f %199s", &from, &to, list) >= 2 && to > from && to < end) end = to;
          for (char *c = list; *c && stops < 24;) { char *e; stop[stops] = strtof(c, &e); if (e == c) break; if ((kept[stops] = heap_caps_malloc(PANEL_W * PANEL_H * 2, MALLOC_CAP_SPIRAM))) stops++; c = *e == ',' ? e + 1 : e; }
      }
      if (f) fclose(f); NOTE("AUTORUN from %.1f s to %.1f s, %d pictures kept", (double)from, (double)end, stops); }
#endif
#if TEST
    const bool started = sound_start(from, !loud); if (loud) sound_volume(60);
#else
    const bool started = sound_start(from, false);
#endif
    if (!started) fatal(SAY_SOUND);
    while (!sound_ready()) vTaskDelay(1);
    NOTE("Loaded in %d ms, %d of them after the last file; refresh %u us; internal %u free, largest %u; PSRAM %u free", loaded, loaded - read_in, (unsigned)panel_period_us, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    uint32_t last = panel_refreshes() + 1, plan = last, pictures = 0, late = 0, second = 0, second_us = 0; int hold = 1; int64_t beat = esp_timer_get_time(); const int64_t began = beat; float slowest = 1e9f, planned = -1; uint32_t us = 0, stay = 0, stays = 0;      // stay: the refreshes of the last picture; stays: how many pictures in a row had as many
    for (;;) {
        keys(); const int i = panel_free(); if (pictures) hold = pace_next((int)us, (int)(panel_time(last) - esp_timer_get_time()));
        uint32_t want = last + (uint32_t)hold; if (planned >= 0 && (int32_t)(want - plan) < 0) want = plan;       // its script is worked out already
        const uint32_t c = panel_refreshes(); if ((int32_t)(want - c) < 2) want = c + 2;
        float t = sound_time(panel_time(want)); if (t >= end) break;
        if (t < 0) t = 0;
        if (planned >= 0 && (want == plan || t < planned)) t = planned;      // the clock differs by microseconds from call to call
        plan = want + (uint32_t)hold; planned = sound_time(panel_time(plan)); if (planned > t && planned < end) draw_next(s, planned); else planned = -1;
        int k = scene_of(t); draw_glow(glow_when(t)); const int64_t a = esp_timer_get_time(); draw_us_t u; draw_picture(s, r, t, panel_buffer(i), &u); us = (uint32_t)(esp_timer_get_time() - a);
        const uint32_t got = panel_show(i, want);
        const bool behind = got != want && pictures > 3; sum[k].n++; sum[k].us += us; sum[k].play += u.play; sum[k].geometry += u.geometry; sum[k].strips += u.strips; sum[k].late += behind; sum[k].refreshes += got - last; sum[k].dropped += u.work.dropped; if (us > sum[k].worst) sum[k].worst = us;
        if (got - last != stay) { sum[k].changes += stays > 0; sum[k].brief += stays > 0 && stays <= 5; stay = got - last; stays = 0; }
        stays++; late += behind; last = got; pictures++; second++; second_us += us; tpk_heartbeat_frame();
#if TEST
        if (pressing) press((int)((esp_timer_get_time() - began) / 1000000), power);
        if (at < stops && t >= stop[at]) { esp_cache_msync(panel_buffer(i), PANEL_W * PANEL_H * 2, ESP_CACHE_MSYNC_FLAG_DIR_M2C); memcpy(kept[at++], panel_buffer(i), PANEL_W * PANEL_H * 2); }
#endif
        const int64_t n = esp_timer_get_time(); if (n - beat >= 1000000) {
            if (TEST) ESP_LOGI(TAG, "SYNC %.4f s on the panel in %d us; music %u ms ahead", (double)t, (int)(panel_time(got) - esp_timer_get_time()), (unsigned)sound_ahead());
             const float fps = (float)second * 1e6f / (float)(n - beat); if (fps < slowest) slowest = fps; ESP_LOGI(TAG, "%5.1f s, scene %d: %.1f pictures a second, %.1f ms, late %u, late flips %u, held %d", (double)t, k + 1, (double)fps, second_us / 1e3 / second, (unsigned)late, (unsigned)panel_flips_late(), hold); beat = n; second = second_us = 0; }
    }
    uint32_t gaps, longest, stack; float share; sound_stats(&gaps, &longest, &share, &stack); const double took = (double)(esp_timer_get_time() - began) / 1e6;
    NOTE("RESULT %u pictures in %.1f s: %.2f a second, %u late, %u more flips after their refresh (by %u at the most), %u waits given up, the slowest second %.1f", (unsigned)pictures, took, pictures / took, (unsigned)late, (unsigned)panel_flips_late(), (unsigned)panel_flips_most(), (unsigned)panel_forced(), (double)slowest);
    NOTE("RESULT sound: %u gaps, %.1f %% of a core taken from the pictures, longest block %u us, %u blocks not decoded ahead", (unsigned)gaps, (double)share, (unsigned)longest, (unsigned)sound_late_blocks());
    for (int k = 0; k < SCENES; k++) if (sum[k].n) { const double n = sum[k].n * 1e3; NOTE("RESULT scene %2d: %4u pictures, %4.1f a second, %u late, mean %.2f ms = play %.2f + geometry %.2f + strips %.2f, worst %.1f, %u dropped, %u changes of pace, %u after five pictures or fewer", k + 1, (unsigned)sum[k].n, sum[k].n * 1e6 / ((double)sum[k].refreshes * panel_period_us), (unsigned)sum[k].late, sum[k].us / n, sum[k].play / n, sum[k].geometry / n, sum[k].strips / n, sum[k].worst / 1e3, (unsigned)sum[k].dropped, (unsigned)sum[k].changes, (unsigned)sum[k].brief); }
    NOTE("RESULT internal %u free, %u at the least; PSRAM %u free; stacks left: film %u, helper %u, sound %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)uxTaskGetStackHighWaterMark(film), (unsigned)draw_helper_stack(), (unsigned)stack);
#if TEST
    for (int i = 0; i < at; i++) { char p[48]; snprintf(p, sizeof p, OWN "/shot-%05d.rle", (int)(stop[i] * 100 + .5f)); save(p, kept[i]); tpk_crashlog_progress(); }
#endif
    leave();
}

// The bootloader's watchdog stayed on once in tanmatsu-supertux (main/main.c, MIT, from there): look, and repeat.
static int stop_boot_watchdog(void) {
    wdt_hal_context_t rtc = RWDT_HAL_CONTEXT_DEFAULT(); int n = 0;
    while (wdt_hal_is_enabled(&rtc) && n < 1000) { wdt_hal_write_protect_disable(&rtc); wdt_hal_disable(&rtc); esp_rom_delay_us(20); wdt_hal_write_protect_enable(&rtc); esp_rom_delay_us(20); n++; }
    return n;
}
void app_main(void) {
    const int watchdog = stop_boot_watchdog(); crashed = tpk_crashlog_pending(); nvs_flash_init();       // never erased: the launcher's settings live there
    const bsp_configuration_t cfg = {.display = {.requested_color_format = BSP_DISPLAY_COLOR_FORMAT_16_565RGB, .num_fbs = 3}}; const esp_err_t r = bsp_device_initialize(&cfg);
    if (r != ESP_OK) { ESP_LOGE(TAG, "BSP: %s", esp_err_to_name(r)); vTaskDelay(100); bsp_device_restart_to_launcher(); return; }
    bsp_audio_set_amplifier(false); for (int i = 0; i < 3 && !card; i++) { if (i) vTaskDelay(pdMS_TO_TICKS(300)); card = bsp_storage_mount(BSP_STORAGE_TYPE_SDCARD, SD) == ESP_OK; }
    if (card) {
        mkdir(OWN, 0777);
#ifndef RELEASE
        tpk_sdlog_start(OWN "/log.txt", OWN "/log.old.txt");
#endif
    }
    char elf[17]; esp_app_get_elf_sha256(elf, sizeof elf); ESP_LOGI(TAG, "Masagin %s, ELF %s%s", esp_app_get_description()->version, elf, TEST ? ", a silent test build" : "");
    tpk_crashlog_report(); tpk_crashlog_report_stall(); tpk_sdlog_flush();
    if (crashed) { if (TEST) tpk_heartbeat_note_crash(OWN "/test.txt"); ESP_LOGW(TAG, "The last run crashed: to the launcher"); vTaskDelay(pdMS_TO_TICKS(1200)); tpk_sdlog_stop(); bsp_device_restart_to_launcher(); return; }
    if (TEST && card) tpk_heartbeat_record(OWN "/test.txt");
    NOTE("Boot watchdog: off after %d tries", watchdog); tpk_crashlog_watch();
    if (xTaskCreatePinnedToCore(film_task, "film", 12288, NULL, 5, &film, 0) != pdPASS) { ESP_LOGE(TAG, "No memory for the task"); bsp_device_restart_to_launcher(); }
}
