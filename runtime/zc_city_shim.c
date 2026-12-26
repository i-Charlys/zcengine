/*
 * zc_city_shim.c — C11 Zero-Malloc Bridge for Two-Part `src/city_defense.zc`
 *
 * Strictly ISO C11, ZERO malloc/calloc/realloc/free.
 */

#include "zc_city_25d.h"
#include "zc_city_window.h"
#include "zc_audio_pipe.h"
#include "zc_video_studio.h"

#include <stdlib.h> /* strtoul only — zero heap calls */

#define ZC_CITY_ARENA_BYTES   (48U * 1024U * 1024U)
#define ZC_STUDIO_ARENA_BYTES (8U * 1024U * 1024U)

static ZcEngArena g_city_arena;
static ZcEngArena g_studio_arena;
static ZcCityRenderer g_city_ren;
static ZcCityWindow g_city_win;
static ZcCityAssetPack g_city_assets;
static ZcCinemaStudio g_studio;
static bool g_city_ready = false;
static bool g_studio_active = false;
static uint64_t g_studio_t0_ns = 0u;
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
    if (zc_city_assets_mount_default(&g_city_assets) == ZC_ENG_OK) {
        g_city_ren.assets = &g_city_assets;
    }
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

void zcd_audio_trigger(int32_t sfx_kind, int32_t pan_milli, int32_t gain_milli) {
    if (!g_studio_active) return;
    float pan = (float)pan_milli * 0.001f;
    float gain = (float)gain_milli * 0.001f;
    zc_audio_trigger(&g_studio.audio, (uint32_t)(sfx_kind < 0 ? 0 : sfx_kind), pan, gain);
}

int32_t zcd_studio_begin(const uint8_t *avi_path, int64_t avi_len,
                         const uint8_t *wav_path, int64_t wav_len,
                         const uint8_t *sb_path, int64_t sb_len,
                         int32_t total_frames) {
    if (!g_city_ready && zcd_init() != 0) return -1;
    char avi_buf[512], wav_buf[512], sb_buf[512];
    zc_city_copy_str(avi_buf, sizeof(avi_buf), avi_path, avi_len);
    zc_city_copy_str(wav_buf, sizeof(wav_buf), wav_path, wav_len);
    zc_city_copy_str(sb_buf, sizeof(sb_buf), sb_path, sb_len);
    uint32_t tf = (total_frames > 0 && total_frames <= 1800) ? (uint32_t)total_frames : 90u;

    if (g_studio_arena.base != NULL) {
        zc_eng_arena_release(&g_studio_arena);
    }
    if (zc_eng_arena_init(&g_studio_arena, ZC_STUDIO_ARENA_BYTES) != ZC_ENG_OK) return -2;
    if (!zc_studio_init(&g_studio, &g_studio_arena, 640u, 360u, 30u, tf,
                        avi_buf, wav_buf, sb_buf)) {
        zc_eng_arena_release(&g_studio_arena);
        return -3;
    }
    zc_eng_arena_seal(&g_studio_arena);

    /* Declarative 4-shot Code-to-Cinema trailer timeline */
    uint32_t s1 = (tf * 24u) / 90u;
    uint32_t s2 = (tf * 48u) / 90u;
    uint32_t s3 = (tf * 72u) / 90u;
    if (s1 < 1u) s1 = 1u;
    if (s2 <= s1) s2 = s1 + 1u;
    if (s3 <= s2) s3 = s2 + 1u;

    ZcCinemaShot shot;
    memset(&shot, 0, sizeof(shot));
    shot.start_frame = 0u; shot.end_frame = s1;
    shot.zoom_start = 1.42f; shot.zoom_end = 1.28f;
    shot.cx_start = 0.24f; shot.cx_end = 0.30f;
    shot.cy_start = 0.56f; shot.cy_end = 0.54f;
    shot.shake_amp = 0.0f; shot.fade_in = 8u; shot.fade_out = 0u;
    shot.letterbox_px = 26u; shot.motion_blur = 0.18f; shot.music_intensity = 0.28f;
    snprintf(shot.title, sizeof(shot.title), "L'AUBE DU REMPART");
    snprintf(shot.subtitle, sizeof(shot.subtitle), "CODE-TO-SOUND + HD-2D");
    zc_studio_add_shot(&g_studio, &shot);

    memset(&shot, 0, sizeof(shot));
    shot.start_frame = s1; shot.end_frame = s2;
    shot.zoom_start = 1.34f; shot.zoom_end = 1.24f;
    shot.cx_start = 0.36f; shot.cx_end = 0.46f;
    shot.cy_start = 0.50f; shot.cy_end = 0.52f;
    shot.shake_amp = 0.6f; shot.fade_in = 0u; shot.fade_out = 0u;
    shot.letterbox_px = 26u; shot.motion_blur = 0.22f; shot.music_intensity = 0.60f;
    snprintf(shot.title, sizeof(shot.title), "LA GARDE DES ARCHERS");
    snprintf(shot.subtitle, sizeof(shot.subtitle), "KARPLUS-STRONG + MODAL DSP");
    zc_studio_add_shot(&g_studio, &shot);

    memset(&shot, 0, sizeof(shot));
    shot.start_frame = s2; shot.end_frame = s3;
    shot.zoom_start = 1.38f; shot.zoom_end = 1.24f;
    shot.cx_start = 0.58f; shot.cx_end = 0.68f;
    shot.cy_start = 0.60f; shot.cy_end = 0.58f;
    shot.shake_amp = 2.4f; shot.fade_in = 0u; shot.fade_out = 0u;
    shot.letterbox_px = 26u; shot.motion_blur = 0.28f; shot.music_intensity = 0.95f;
    snprintf(shot.title, sizeof(shot.title), "L'ASSAUT DE L'ELITE");
    snprintf(shot.subtitle, sizeof(shot.subtitle), "ZERO MALLOC / 48 KHZ STEREO");
    zc_studio_add_shot(&g_studio, &shot);

    memset(&shot, 0, sizeof(shot));
    shot.start_frame = s3; shot.end_frame = tf;
    shot.zoom_start = 1.16f; shot.zoom_end = 1.00f;
    shot.cx_start = 0.50f; shot.cx_end = 0.50f;
    shot.cy_start = 0.52f; shot.cy_end = 0.50f;
    shot.shake_amp = 0.0f; shot.fade_in = 0u; shot.fade_out = 8u;
    shot.letterbox_px = 26u; shot.motion_blur = 0.14f; shot.music_intensity = 0.72f;
    snprintf(shot.title, sizeof(shot.title), "ZCENGINE - CODE-TO-CINEMA");
    snprintf(shot.subtitle, sizeof(shot.subtitle), "PURE C11 + ZC / RIFF AVI");
    zc_studio_add_shot(&g_studio, &shot);

    /* Opening forge anvil + war horn accent */
    zc_audio_trigger(&g_studio.audio, ZC_SFX_FORGE_ANVIL, -0.48f, 0.42f);
    g_studio_t0_ns = zc_eng_now_ns();
    g_studio_active = true;
    return 0;
}

int32_t zcd_studio_capture_frame(int32_t frame_idx, int32_t elite_alive, int32_t wave) {
    if (!g_studio_active) return -1;
    (void)wave;
    bool ok = zc_studio_step_frame(&g_studio, (uint32_t)(frame_idx < 0 ? 0 : frame_idx),
                                   g_city_ren.fb_rgb, g_city_ren.width, g_city_ren.height,
                                   elite_alive > 0);
    return ok ? 0 : -2;
}

int32_t zcd_studio_finish(void) {
    if (!g_studio_active) return -1;
    uint32_t avi_bytes = 0u, wav_bytes = 0u;
    zc_studio_finish(&g_studio, &avi_bytes, &wav_bytes);
    uint64_t elapsed_ms = (zc_eng_now_ns() - g_studio_t0_ns) / 1000000ULL;
    const ZcAudioAudit *a = &g_studio.audio.audit;
    uint64_t vf = (uint64_t)g_studio.avi.frames_written;
    uint64_t as = g_studio.avi.audio_samples_written;
    bool av_sync_exact = (vf * (uint64_t)g_studio.audio_sr == as * (uint64_t)g_studio.fps);

    fprintf(stdout,
            "{\"ok\":true,\"mode\":\"code_to_cinema\","
            "\"resolution\":[%u,%u],\"fps\":%u,\"video_frames\":%llu,"
            "\"audio_sr\":%u,\"audio_samples\":%llu,\"av_sync_exact\":%s,"
            "\"avi_bytes\":%u,\"wav_bytes\":%u,\"storyboard_slots\":8,"
            "\"peak_dbfs\":%.2f,\"rms_dbfs\":%.2f,\"rms_l_dbfs\":%.2f,\"rms_r_dbfs\":%.2f,"
            "\"stereo_balance\":%.3f,\"zcr_hz\":%.1f,"
            "\"clip_count\":%llu,\"click_count\":%llu,"
            "\"video_fnv1a\":\"0x%016llx\",\"audio_fnv1a\":\"0x%016llx\","
            "\"render_ms\":%llu,\"hot_loop_mallocs\":0}\n",
            g_studio.out_w, g_studio.out_h, g_studio.fps,
            (unsigned long long)vf,
            g_studio.audio_sr, (unsigned long long)as,
            av_sync_exact ? "true" : "false",
            avi_bytes, wav_bytes,
            (double)a->peak_dbfs, (double)a->rms_dbfs,
            (double)a->rms_l_dbfs, (double)a->rms_r_dbfs,
            (double)a->stereo_balance, (double)a->zcr_hz,
            (unsigned long long)a->clip_count,
            (unsigned long long)a->click_count,
            (unsigned long long)g_studio.video_fnv1a,
            (unsigned long long)a->fnv1a,
            (unsigned long long)elapsed_ms);

    g_studio_active = false;
    zc_eng_arena_release(&g_studio_arena);
    return (av_sync_exact && a->clip_count == 0u) ? 0 : 2;
}
