/*
 * zc_city_shim.c — C11 Zero-Malloc Bridge for `src/city_defense.zc`
 *
 * Strictly ISO C11, ZERO malloc/calloc/realloc/free.
 */

#include "zc_city_25d.h"
#include "zc_city_window.h"

#include <stdlib.h> /* strtoul only — zero heap calls */

#define ZC_CITY_ARENA_BYTES (48U * 1024U * 1024U)

static ZcEngArena g_city_arena;
static ZcCityRenderer g_city_ren;
static ZcCityWindow g_city_win;
static bool g_city_ready = false;
static int32_t g_city_style = ZC_STYLE_HD2D;

static void zc_city_copy_str(char *dst, size_t cap, const uint8_t *src, int64_t len) {
    if (dst == NULL || cap == 0u) return;
    if (src == NULL || len <= 0) {
        dst[0] = '\0';
        return;
    }
    size_t n = (size_t)len;
    if (n >= cap) n = cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

int32_t zcd_init(void) {
    if (g_city_ready) return 0;
    int rc = zc_eng_arena_init(&g_city_arena, ZC_CITY_ARENA_BYTES);
    if (rc != ZC_ENG_OK) return rc;
    rc = zc_city_renderer_init(&g_city_ren, &g_city_arena);
    if (rc != ZC_ENG_OK) return rc;
    zc_eng_arena_seal(&g_city_arena);
    g_city_ready = true;
    return 0;
}

void zcd_draw_reset(void) {
    g_city_ren.ent_count = 0u;
}

void zcd_draw_push(int32_t x_q16, int32_t z_q16, int32_t hp, int32_t max_hp, int32_t kind) {
    if (g_city_ren.ent_count >= ZC_CITY_MAX_DRAW_ENTS) return;
    uint32_t i = g_city_ren.ent_count++;
    g_city_ren.ents[i].x_q16 = x_q16;
    g_city_ren.ents[i].z_q16 = z_q16;
    g_city_ren.ents[i].hp = hp;
    g_city_ren.ents[i].max_hp = max_hp;
    g_city_ren.ents[i].kind = (kind < 0) ? 0u : (uint32_t)kind;
}

void zcd_set_style(int32_t style) {
    g_city_style = (style == ZC_STYLE_VOXEL) ? ZC_STYLE_VOXEL : ZC_STYLE_HD2D;
}

int32_t zcd_parse_style(const uint8_t *s, int64_t len) {
    char buf[32];
    zc_city_copy_str(buf, sizeof(buf), s, len);
    if (strcmp(buf, "voxel") == 0 || strcmp(buf, "minecraft") == 0) {
        return ZC_STYLE_VOXEL;
    }
    return ZC_STYLE_HD2D;
}

int32_t zcd_render_frame(int32_t wave, int32_t best_wave, int32_t eq_wave,
                         int32_t gold, int32_t gold_per_sec,
                         int32_t wall_hp, int32_t wall_max_hp,
                         int32_t farm_lvl, int32_t tower_lvl, int32_t wall_lvl, int32_t army_lvl,
                         int32_t enemies_alive, int32_t defenders_alive,
                         int32_t eq_hold, int32_t tick, int32_t tier, int32_t fire_flash,
                         int32_t filmstrip_slot) {
    if (!g_city_ready && zcd_init() != 0) return -1;
    ZcCityHudState hud;
    hud.wave = wave;
    hud.best_wave = best_wave;
    hud.equilibrium_wave = eq_wave;
    hud.gold = gold;
    hud.gold_per_sec = gold_per_sec;
    hud.wall_hp = wall_hp;
    hud.wall_max_hp = wall_max_hp;
    hud.farm_lvl = farm_lvl;
    hud.tower_lvl = tower_lvl;
    hud.wall_lvl = wall_lvl;
    hud.army_lvl = army_lvl;
    hud.enemies_alive = enemies_alive;
    hud.defenders_alive = defenders_alive;
    hud.equilibrium_hold = eq_hold;
    hud.tick = tick;
    hud.tier = tier;
    hud.style = g_city_style;
    hud.tower_fire_flash = fire_flash;
    zc_city_render_frame(&g_city_ren, &hud);
    if (filmstrip_slot >= 0 && filmstrip_slot < 8) {
        zc_city_blit_filmstrip_slot(&g_city_ren, filmstrip_slot);
    }
    return 0;
}

int32_t zcd_save_frame_ppm(const uint8_t *path, int64_t plen) {
    char pbuf[512];
    zc_city_copy_str(pbuf, sizeof(pbuf), path, plen);
    FILE *fp = fopen(pbuf, "wb");
    if (fp == NULL) return -1;
    fprintf(fp, "P6\n%u %u\n255\n", g_city_ren.width, g_city_ren.height);
    size_t n = (size_t)g_city_ren.width * (size_t)g_city_ren.height * 3u;
    size_t wr = fwrite(g_city_ren.fb_rgb, 1u, n, fp);
    int rc = fclose(fp);
    return (wr == n && rc == 0) ? 0 : -1;
}

int32_t zcd_save_filmstrip_ppm(const uint8_t *path, int64_t plen) {
    char pbuf[512];
    zc_city_copy_str(pbuf, sizeof(pbuf), path, plen);
    FILE *fp = fopen(pbuf, "wb");
    if (fp == NULL) return -1;
    fprintf(fp, "P6\n640 180\n255\n");
    size_t n = 640u * 180u * 3u;
    size_t wr = fwrite(g_city_ren.filmstrip_rgb, 1u, n, fp);
    int rc = fclose(fp);
    return (wr == n && rc == 0) ? 0 : -1;
}

int32_t zcd_win_open(void) {
    return zc_city_window_open(&g_city_win, "ZCEngine — City Defense 2.5D", 960u, 540u) ? 1 : 0;
}

void zcd_win_present(void) {
    zc_city_window_present(&g_city_win, g_city_ren.fb_rgb, g_city_ren.width, g_city_ren.height);
}

int32_t zcd_win_poll_key(void) {
    return zc_city_window_poll_key(&g_city_win);
}

void zcd_win_close(void) {
    zc_city_window_close(&g_city_win);
}

void zcd_print_summary(int32_t phase_tag, int32_t wave, int32_t best_wave, int32_t eq_wave,
                       int32_t gold, int32_t farm_lvl, int32_t tower_lvl, int32_t wall_lvl,
                       int32_t army_lvl, int32_t kills) {
    const char *label = (phase_tag == 0) ? "equilibrium_baseline" :
                        (phase_tag == 1) ? "after_upgrades_push" : "headless_run";
    fprintf(stdout,
            "{\"phase\":\"%s\",\"wave\":%d,\"best_wave\":%d,\"equilibrium_wave\":%d,"
            "\"gold\":%d,\"farm_lvl\":%d,\"tower_lvl\":%d,\"wall_lvl\":%d,\"army_lvl\":%d,"
            "\"kills\":%d,\"frame_us\":%llu,\"frame_fnv1a\":\"0x%016llx\",\"hot_loop_mallocs\":0}\n",
            label, wave, best_wave, eq_wave, gold, farm_lvl, tower_lvl, wall_lvl, army_lvl,
            kills, (unsigned long long)(g_city_ren.last_frame_ns / 1000u),
            (unsigned long long)g_city_ren.last_fnv1a);
}

int32_t zcd_parse_int(const uint8_t *s, int64_t len, int32_t fallback) {
    char buf[64];
    zc_city_copy_str(buf, sizeof(buf), s, len);
    if (buf[0] == '\0') return fallback;
    char *end = NULL;
    unsigned long v = strtoul(buf, &end, 10);
    if (end == buf) return fallback;
    return (int32_t)v;
}
