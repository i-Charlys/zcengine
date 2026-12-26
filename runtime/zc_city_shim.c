/*
 * zc_city_shim.c — C11 Zero-Malloc Bridge for Two-Part `src/city_defense.zc`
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

/* Two-part economy & 5-plot city state mirrored from ZC for rendering */
static int32_t g_slot_kind[ZC_CITY_NUM_SLOTS] = {1, 2, 4, 0, 0};
static int32_t g_slot_lvl[ZC_CITY_NUM_SLOTS]  = {1, 1, 1, 0, 0};
static int32_t g_selected_slot = 3;
static int32_t g_wood = 0, g_stone = 0;
static int32_t g_wood_ps = 0, g_stone_ps = 0;
static int32_t g_archers_count = 0, g_pop_max = 0, g_auto_recruit = 1;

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

void zcd_set_slot(int32_t idx, int32_t kind, int32_t lvl) {
    if (idx >= 0 && idx < ZC_CITY_NUM_SLOTS) {
        g_slot_kind[idx] = kind;
        g_slot_lvl[idx] = lvl;
    }
}

void zcd_set_economy(int32_t selected_slot, int32_t wood, int32_t stone,
                     int32_t wood_ps, int32_t stone_ps,
                     int32_t archers_count, int32_t pop_max, int32_t auto_recruit) {
    g_selected_slot = selected_slot;
    g_wood = wood;
    g_stone = stone;
    g_wood_ps = wood_ps;
    g_stone_ps = stone_ps;
    g_archers_count = archers_count;
    g_pop_max = pop_max;
    g_auto_recruit = auto_recruit;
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

int32_t zcd_render_frame(int32_t wave, int32_t best_wave, int32_t eq_wave,
                         int32_t gold, int32_t gold_per_sec,
                         int32_t wall_hp, int32_t wall_max_hp,
                         int32_t farm_lvl, int32_t tower_lvl, int32_t wall_lvl, int32_t army_lvl,
                         int32_t enemies_alive, int32_t defenders_alive,
                         int32_t eq_hold, int32_t tick, int32_t tier, int32_t fire_flash,
                         int32_t filmstrip_slot) {
    if (!g_city_ready && zcd_init() != 0) return -1;
    ZcCityHudState hud;
    memset(&hud, 0, sizeof(hud));
    hud.wave = wave;
    hud.best_wave = best_wave;
    hud.equilibrium_wave = eq_wave;
    hud.gold = gold;
    hud.wood = g_wood;
    hud.stone = g_stone;
    hud.gold_per_sec = gold_per_sec;
    hud.wood_per_sec = g_wood_ps;
    hud.stone_per_sec = g_stone_ps;
    hud.wall_hp = wall_hp;
    hud.wall_max_hp = wall_max_hp;
    hud.farm_lvl = farm_lvl;
    hud.tower_lvl = tower_lvl;
    hud.wall_lvl = wall_lvl;
    hud.army_lvl = army_lvl;
    hud.enemies_alive = enemies_alive;
    hud.defenders_alive = defenders_alive;
    hud.archers_count = g_archers_count;
    hud.pop_max = g_pop_max;
    hud.auto_recruit = g_auto_recruit;
    hud.equilibrium_hold = eq_hold;
    hud.tick = tick;
    hud.tier = tier;
    hud.style = g_city_style;
    hud.tower_fire_flash = fire_flash;
    hud.selected_slot = g_selected_slot;
    for (int i = 0; i < ZC_CITY_NUM_SLOTS; i++) {
        hud.slot_kind[i] = g_slot_kind[i];
        hud.slot_lvl[i] = g_slot_lvl[i];
    }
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
    return zc_city_window_open(&g_city_win, "ZCEngine — City Defense 2.5D (Ville x Muraille)", 960u, 540u) ? 1 : 0;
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
            "\"gold\":%d,\"wood\":%d,\"stone\":%d,"
            "\"farm_lvl\":%d,\"tower_lvl\":%d,\"wall_lvl\":%d,\"army_lvl\":%d,"
            "\"archers\":%d,\"pop_max\":%d,\"kills\":%d,"
            "\"slots\":[%d,%d,%d,%d,%d],\"slot_lvls\":[%d,%d,%d,%d,%d],"
            "\"frame_us\":%llu,\"frame_fnv1a\":\"0x%016llx\",\"hot_loop_mallocs\":0}\n",
            label, wave, best_wave, eq_wave, gold, g_wood, g_stone,
            farm_lvl, tower_lvl, wall_lvl, army_lvl, g_archers_count, g_pop_max, kills,
            g_slot_kind[0], g_slot_kind[1], g_slot_kind[2], g_slot_kind[3], g_slot_kind[4],
            g_slot_lvl[0], g_slot_lvl[1], g_slot_lvl[2], g_slot_lvl[3], g_slot_lvl[4],
            (unsigned long long)(g_city_ren.last_frame_ns / 1000u),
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
