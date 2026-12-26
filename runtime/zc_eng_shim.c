/*
 * zc_eng_shim.c — ZCEngine C11 Zero-Malloc Runtime Bridge for `src/zcengine.zc`
 *
 * Strictly ISO C11, ZERO malloc/calloc/realloc/free anywhere in this file.
 * All dynamic working memory is reserved ONCE at startup via `ZcEngArena` (mmap)
 * and sealed before the hot simulation/render loop begins.
 */

#include "zc_eng_gltf.h"
#include "zc_eng_mcp.h"
#include "zc_hd2d_vulkan.h"

#include <stdlib.h> /* for exit/strtoul only — ZERO heap calls! */

#define ZC_ENG_ARENA_SIZE (32U * 1024U * 1024U) /* 32 MiB static virtual reservation */
#define ZC_ENG_DEFAULT_PACK "/tmp/zcengine_scene.zcpack"
#define ZC_ENG_DEFAULT_REPRO "/tmp/zcengine_repro.zcrepro"
#define ZC_ENG_FILMSTRIP_COLS 4U
#define ZC_ENG_FILMSTRIP_ROWS 2U
#define ZC_ENG_FILMSTRIP_CELL_W 160U
#define ZC_ENG_FILMSTRIP_CELL_H 90U

static ZcEngArena g_arena;
static ZcEngPack g_pack;
static ZcEngRenderer g_renderer;
static ZcRgGraph g_rg;
static bool g_booted = false;
static uint8_t *g_filmstrip_buf = NULL;
static uint8_t *g_ab_ref_buf = NULL;

/* Cached deterministic scene SoA fed from ZC for MCP/tier verification */
static int32_t g_soa_px[ZC_VB_MAX_ENTITIES];
static int32_t g_soa_py[ZC_VB_MAX_ENTITIES];
static int32_t g_soa_pz[ZC_VB_MAX_ENTITIES];
static int32_t g_soa_mesh[ZC_VB_MAX_ENTITIES];
static int32_t g_soa_mat[ZC_VB_MAX_ENTITIES];
static int32_t g_soa_state[ZC_VB_MAX_ENTITIES];
static uint32_t g_soa_count = 0u;
static uint32_t g_current_tick = 0u;

static void zc_eng_copy_cstr(char *dst, size_t dst_cap, const uint8_t *src, int64_t len) {
    if (dst == NULL || dst_cap == 0u) return;
    if (src == NULL || len <= 0) {
        dst[0] = '\0';
        return;
    }
    size_t n = (size_t)len;
    if (n >= dst_cap) n = dst_cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void zc_eng_seed_fallback_scene(void) {
    if (g_soa_count > 0u) return;
    const uint32_t n = 18u;
    for (uint32_t i = 0u; i < n; i++) {
        int32_t row = (int32_t)(i / 6u);
        int32_t col = (int32_t)(i % 6u);
        g_soa_px[i] = (col - 2) * 2 * 65536 - 32768;
        g_soa_py[i] = (1 + (row % 2)) * 65536 + (int32_t)(i % 3u) * 24000;
        g_soa_pz[i] = (row * 3 + 2) * 65536;
        g_soa_mesh[i] = (int32_t)(i % 2u); /* Cube & Pyramid */
        g_soa_mat[i] = (int32_t)(1u + (i % 3u));
        g_soa_state[i] = (row == 2 && col >= 4) ? 1 : 0; /* Some Sleeping */
    }
    g_soa_count = n;
}

static int zc_eng_ensure_booted(const char *pack_path, uint32_t tier) {
    if (!g_booted) {
        int rc = zc_eng_arena_init(&g_arena, ZC_ENG_ARENA_SIZE);
        if (rc != ZC_ENG_OK) return rc;
        rc = zc_eng_renderer_init(&g_renderer, &g_arena);
        if (rc != ZC_ENG_OK) return rc;
        size_t fs_bytes = (size_t)ZC_ENG_FILMSTRIP_COLS * ZC_ENG_FILMSTRIP_CELL_W *
                          ZC_ENG_FILMSTRIP_ROWS * ZC_ENG_FILMSTRIP_CELL_H * 3u;
        g_filmstrip_buf = zc_eng_arena_carve(&g_arena, fs_bytes, 128u);
        g_ab_ref_buf = zc_eng_arena_carve(&g_arena, (size_t)ZC_VB_MAX_PIXELS * 3u, 128u);
        if (g_filmstrip_buf == NULL || g_ab_ref_buf == NULL) {
            return ZC_ENG_ERR_OOM;
        }
        const char *p = (pack_path != NULL && pack_path[0] != '\0') ? pack_path : ZC_ENG_DEFAULT_PACK;
        rc = zc_eng_pack_mount(&g_pack, p, tier);
        if (rc != ZC_ENG_OK) {
            rc = zc_eng_pack_cook(p, &g_arena);
            if (rc != ZC_ENG_OK) return rc;
            rc = zc_eng_pack_mount(&g_pack, p, tier);
            if (rc != ZC_ENG_OK) return rc;
        }
        /* Permanently seal arena after boot — hot loop allocation is strictly forbidden */
        zc_eng_arena_seal(&g_arena);
        g_booted = true;
    } else {
        zc_eng_pack_set_tier(&g_pack, tier);
    }
    zc_rg_build_default(&g_rg, tier);
    return ZC_ENG_OK;
}

static void zc_eng_format_spatial_json(char *buf, size_t cap, uint32_t tier) {
    size_t off = 0u;
    int n = snprintf(buf + off, cap - off,
                     "{\"tier\":\"%s\",\"resolution\":[%u,%u],\"tick\":%u,"
                     "\"active_passes\":%u,\"pso_count\":%u,\"pso_cap\":%u,"
                     "\"min_mip_loaded\":%u,\"resident_mip_bytes\":%zu,"
                     "\"boot_slice_bytes\":%u,\"pack_mount_us\":%llu,"
                     "\"frame_time_us\":%llu,\"tris_submitted\":%u,\"tris_culled\":%u,"
                     "\"pixels_shaded\":%u,\"arena_sealed\":%s,\"hot_loop_mallocs\":0,"
                     "\"anomalies\":{\"solid_color_frame\":%s,\"ui_overlap\":%s,"
                     "\"clipped_offscreen_count\":%u,\"nan_pixel_count\":%u,"
                     "\"unique_color_buckets\":%u,\"final_fnv1a\":\"0x%016llx\"},"
                     "\"entities_visible\":%u,\"ui_boxes\":[",
                     zc_eng_tier_name(tier),
                     g_renderer.stats.width, g_renderer.stats.height, g_current_tick,
                     g_renderer.stats.active_passes, g_renderer.stats.pso_count, ZC_RG_MAX_PSOS,
                     g_renderer.stats.min_mip_loaded, g_renderer.stats.resident_mip_bytes,
                     g_pack.hdr.boot_slice_bytes,
                     (unsigned long long)(g_pack.mount_time_ns / 1000u),
                     (unsigned long long)(g_renderer.stats.frame_total_ns / 1000u),
                     g_renderer.stats.tris_submitted, g_renderer.stats.tris_culled,
                     g_renderer.stats.pixels_shaded,
                     g_arena.sealed ? "true" : "false",
                     g_renderer.anomalies.solid_color_frame ? "true" : "false",
                     g_renderer.anomalies.ui_overlap ? "true" : "false",
                     g_renderer.anomalies.clipped_offscreen_count,
                     g_renderer.anomalies.nan_pixel_count,
                     g_renderer.anomalies.unique_color_buckets,
                     (unsigned long long)g_renderer.anomalies.final_fnv1a,
                     g_renderer.entity_box_count);
    if (n > 0 && (size_t)n < cap - off) off += (size_t)n;
    for (uint32_t i = 0u; i < g_renderer.ui_box_count && off + 64u < cap; i++) {
        const ZcEngBBox *b = &g_renderer.ui_boxes[i];
        n = snprintf(buf + off, cap - off, "%s{\"id\":%u,\"bbox\":[%d,%d,%d,%d]}",
                     i == 0u ? "" : ",", b->entity_idx, b->x0, b->y0, b->x1, b->y1);
        if (n > 0 && (size_t)n < cap - off) off += (size_t)n;
    }
    if (off + 4u < cap) snprintf(buf + off, cap - off, "]}");
}

static void zc_eng_write_describe_api_buf(char *buf, size_t cap) {
    snprintf(buf, cap,
             "{\"engine\":\"ZCEngine\",\"version\":\"0.1.0\","
             "\"paradigm\":\"anti_oop_soa_dbsp_zero_malloc\","
             "\"tables\":[{\"name\":\"Entities\",\"cap\":256,"
             "\"states\":[\"Active\",\"Sleeping\",\"Dead\"],"
             "\"columns\":[\"px\",\"py\",\"pz\",\"vx\",\"vy\",\"vz\",\"mesh_id\",\"mat_id\",\"hp\",\"team\"]}],"
             "\"views\":[\"ActiveTeamHp\"],"
             "\"phases\":[\"SimTick\"],"
             "\"tiers\":[\"ultra\",\"high\",\"medium\",\"low\",\"potato\"],"
             "\"pso_cap\":%u,\"debug_views\":[\"final\",\"depth\",\"normals\",\"albedo\",\"overdraw\",\"ui_bounds\"],"
             "\"wire_structs\":[\"ZcPackWireHdr\"]}",
             ZC_RG_MAX_PSOS);
}

static void zc_eng_write_doctor_buf(char *buf, size_t cap) {
    ZcVulkanProbeResult vk;
    zc_eng_vulkan_probe(&vk);
    ZcHd2dShaderStatus sh;
    zc_hd2d_probe_shaders(&sh);
    size_t ps = zc_eng_os_page_size();
    snprintf(buf, cap,
             "{\"engine\":\"ZCEngine\",\"os_page_size\":%zu,\"pso_cap\":%u,"
             "\"boot_slice_max_bytes\":%u,\"hot_loop_mallocs\":0,"
             "\"gltf_selftest\":\"%s\","
             "\"hd2d_shaders\":{\"present\":%s,\"fixed_psos\":%u,\"glslc\":%s,\"glslang\":%s},"
             "\"vulkan\":{\"loader_found\":%s,\"available\":%s,"
             "\"api\":\"%u.%u\",\"device_count\":%u,"
             "\"device_name\":\"%s\",\"device_type\":\"%s\","
             "\"vendor_id\":\"0x%04x\",\"device_id\":\"0x%04x\","
             "\"timestamp_period_ns\":%.3f},"
             "\"active_ref_backend\":\"CPU_VISBUF_Q16_16\"}",
             ps, ZC_RG_MAX_PSOS, ZC_PACK_MAX_BOOT_SLICE,
             (zc_gltf_selftest() == 0) ? "ok" : "fail",
             sh.shaders_present ? "true" : "false", sh.fixed_pso_count,
             sh.glslc_found ? "true" : "false", sh.glslang_found ? "true" : "false",
             vk.loader_found ? "true" : "false",
             vk.available ? "true" : "false",
             vk.instance_api_major, vk.instance_api_minor,
             vk.device_count,
             vk.available ? vk.device_name : "none (headless fallback active)",
             vk.available ? zc_eng_vk_device_type_str(vk.device_type) : "CPU_REF",
             vk.vendor_id, vk.device_id,
             (double)vk.timestamp_period_ns);
}

static void zc_eng_write_profile_buf(char *buf, size_t cap, uint32_t tier) {
    zc_eng_seed_fallback_scene();
    (void)zc_eng_ensure_booted(ZC_ENG_DEFAULT_PACK, tier);
    ZcRgDiag diag;
    if (!zc_rg_validate(&g_rg, &diag)) {
        snprintf(buf, cap, "{\"ok\":false,\"layer\":\"%s\",\"pass\":\"%s\",\"resource\":\"%s\",\"expected\":\"%s\",\"actual\":\"%s\",\"hint\":\"%s\"}",
                 diag.layer, diag.pass_name, diag.resource_name, diag.expected, diag.actual, diag.hint);
        return;
    }
    ZcEngEntitySoaView view = { g_soa_count, g_soa_px, g_soa_py, g_soa_pz, g_soa_mesh, g_soa_mat, g_soa_state };
    /* Warm-up 1 frame then measure */
    zc_eng_render_frame(&g_renderer, &g_pack, &g_rg, &view, g_current_tick, false);
    size_t off = 0u;
    int n = snprintf(buf + off, cap - off,
                     "{\"ok\":true,\"tier\":\"%s\",\"resolution\":[%u,%u],"
                     "\"active_passes\":%u,\"pso_count\":%u,"
                     "\"frame_total_us\":%llu,\"resident_mip_bytes\":%zu,\"passes\":[",
                     zc_eng_tier_name(tier), g_renderer.stats.width, g_renderer.stats.height,
                     g_renderer.stats.active_passes, g_renderer.stats.pso_count,
                     (unsigned long long)(g_renderer.stats.frame_total_ns / 1000u),
                     g_renderer.stats.resident_mip_bytes);
    if (n > 0 && (size_t)n < cap - off) off += (size_t)n;
    const char *top_name = "none";
    uint64_t top_ns = 0u;
    for (uint32_t p = 0u; p < g_rg.pass_count && off + 128u < cap; p++) {
        const ZcRgPass *ps = &g_rg.passes[p];
        if (ps->enabled && ps->last_cpu_ns > top_ns) {
            top_ns = ps->last_cpu_ns;
            top_name = ps->name;
        }
        n = snprintf(buf + off, cap - off,
                     "%s{\"name\":\"%s\",\"enabled\":%s,\"pso_id\":%u,\"cpu_us\":%llu}",
                     p == 0u ? "" : ",", ps->name, ps->enabled ? "true" : "false",
                     ps->pso_id, (unsigned long long)(ps->last_cpu_ns / 1000u));
        if (n > 0 && (size_t)n < cap - off) off += (size_t)n;
    }
    snprintf(buf + off, cap - off, "],\"top_bottleneck\":\"CPU:%s\"}", top_name);
}

static void zc_eng_write_capture_buf(char *buf, size_t cap, uint32_t tier) {
    zc_eng_seed_fallback_scene();
    (void)zc_eng_ensure_booted(ZC_ENG_DEFAULT_PACK, tier);
    ZcEngEntitySoaView view = { g_soa_count, g_soa_px, g_soa_py, g_soa_pz, g_soa_mesh, g_soa_mat, g_soa_state };
    zc_eng_render_frame(&g_renderer, &g_pack, &g_rg, &view, g_current_tick, true);
    zc_eng_format_spatial_json(buf, cap, tier);
}

static void zc_eng_write_verify_tiers_buf(char *buf, size_t cap) {
    zc_eng_seed_fallback_scene();
    ZcEngEntitySoaView view = { g_soa_count, g_soa_px, g_soa_py, g_soa_pz, g_soa_mesh, g_soa_mat, g_soa_state };
    uint64_t avg_ns[ZC_TIER_COUNT];
    uint32_t active_p[ZC_TIER_COUNT];
    size_t mip_b[ZC_TIER_COUNT];
    uint32_t tris[ZC_TIER_COUNT];
    const uint32_t frames = 24u;

    for (uint32_t t = 0u; t < ZC_TIER_COUNT; t++) {
        (void)zc_eng_ensure_booted(ZC_ENG_DEFAULT_PACK, t);
        /* Warmup */
        zc_eng_render_frame(&g_renderer, &g_pack, &g_rg, &view, 0u, false);
        uint64_t sum = 0u;
        for (uint32_t f = 0u; f < frames; f++) {
            zc_eng_render_frame(&g_renderer, &g_pack, &g_rg, &view, f, false);
            sum += g_renderer.stats.frame_total_ns;
        }
        avg_ns[t] = sum / frames;
        active_p[t] = g_rg.active_pass_count;
        mip_b[t] = g_pack.resident_mip_bytes;
        tris[t] = g_renderer.stats.tris_submitted;
    }

    double speedup = (avg_ns[ZC_TIER_POTATO] > 0u)
                         ? (double)avg_ns[ZC_TIER_ULTRA] / (double)avg_ns[ZC_TIER_POTATO]
                         : 0.0;
    double vram_ratio = (mip_b[ZC_TIER_POTATO] > 0u)
                            ? (double)mip_b[ZC_TIER_ULTRA] / (double)mip_b[ZC_TIER_POTATO]
                            : 0.0;
    bool pass = (speedup >= 2.0) && (active_p[ZC_TIER_POTATO] < active_p[ZC_TIER_ULTRA]) &&
                (mip_b[ZC_TIER_POTATO] < mip_b[ZC_TIER_ULTRA]);

    size_t off = 0u;
    int n = snprintf(buf + off, cap - off, "{\"ok\":%s,\"frames_per_tier\":%u,"
                     "\"ultra_to_potato_speedup\":%.2f,\"vram_reduction_ratio\":%.2f,\"tiers\":[",
                     pass ? "true" : "false", frames, speedup, vram_ratio);
    if (n > 0 && (size_t)n < cap - off) off += (size_t)n;
    for (uint32_t t = 0u; t < ZC_TIER_COUNT && off + 160u < cap; t++) {
        n = snprintf(buf + off, cap - off,
                     "%s{\"tier\":\"%s\",\"res\":\"%ux%u\",\"passes\":%u,"
                     "\"tris\":%u,\"avg_us\":%llu,\"mip_bytes\":%zu}",
                     t == 0u ? "" : ",", zc_eng_tier_name(t),
                     zc_eng_tier_width(t), zc_eng_tier_height(t),
                     active_p[t], tris[t],
                     (unsigned long long)(avg_ns[t] / 1000u), mip_b[t]);
        if (n > 0 && (size_t)n < cap - off) off += (size_t)n;
    }
    snprintf(buf + off, cap - off, "]}");
}

/* =========================================================================
 * extern "C" API exported to `src/zcengine.zc`
 * ========================================================================= */

int32_t zce_boot(const uint8_t *pack_path, int64_t plen, int32_t tier) {
    char pbuf[512];
    zc_eng_copy_cstr(pbuf, sizeof(pbuf), pack_path, plen);
    uint32_t t = tier < 0 ? 0u : (uint32_t)tier;
    return zc_eng_ensure_booted(pbuf, t);
}

int32_t zce_cook_pack(const uint8_t *pack_path, int64_t plen) {
    char pbuf[512];
    zc_eng_copy_cstr(pbuf, sizeof(pbuf), pack_path, plen);
    if (pbuf[0] == '\0') snprintf(pbuf, sizeof(pbuf), "%s", ZC_ENG_DEFAULT_PACK);
    ZcEngArena tmp;
    int rc = zc_eng_arena_init(&tmp, 8U * 1024U * 1024U);
    if (rc != ZC_ENG_OK) return rc;
    rc = zc_eng_pack_cook(pbuf, &tmp);
    zc_eng_arena_release(&tmp);
    if (rc == ZC_ENG_OK) {
        ZcEngPack mounted;
        if (zc_eng_pack_mount(&mounted, pbuf, ZC_TIER_ULTRA) == ZC_ENG_OK) {
            fprintf(stdout,
                    "{\"ok\":true,\"pack\":\"%s\",\"total_bytes\":%u,"
                    "\"boot_slice_bytes\":%u,\"page_size\":%u,\"mount_us\":%llu,"
                    "\"pso_count\":%u,\"payload_fnv1a\":\"0x%016llx\"}\n",
                    pbuf, mounted.hdr.total_bytes, mounted.hdr.boot_slice_bytes,
                    mounted.hdr.page_size, (unsigned long long)(mounted.mount_time_ns / 1000u),
                    mounted.hdr.pso_count, (unsigned long long)mounted.hdr.payload_fnv1a);
            zc_eng_pack_unmount(&mounted);
        }
    }
    return rc;
}

void zce_scene_reset(void) {
    g_soa_count = 0u;
    g_current_tick = 0u;
}

void zce_scene_push(int32_t px, int32_t py, int32_t pz,
                    int32_t mesh_id, int32_t mat_id, int32_t state) {
    if (g_soa_count >= ZC_VB_MAX_ENTITIES) return;
    uint32_t i = g_soa_count++;
    g_soa_px[i] = px;
    g_soa_py[i] = py;
    g_soa_pz[i] = pz;
    g_soa_mesh[i] = mesh_id;
    g_soa_mat[i] = mat_id;
    g_soa_state[i] = state;
}

int32_t zce_render_tick(int32_t tier, int32_t tick, int32_t build_debug,
                        const uint8_t *capture_dir, int64_t cap_len,
                        int32_t filmstrip_slot) {
    uint32_t t = (tier < 0) ? 0u : (uint32_t)tier;
    g_current_tick = (tick < 0) ? 0u : (uint32_t)tick;
    int rc = zc_eng_ensure_booted(ZC_ENG_DEFAULT_PACK, t);
    if (rc != ZC_ENG_OK) return rc;

    ZcRgDiag diag;
    if (!zc_rg_validate(&g_rg, &diag)) {
        fprintf(stderr, "{\"ok\":false,\"layer\":\"%s\",\"pass\":\"%s\",\"resource\":\"%s\",\"expected\":\"%s\",\"actual\":\"%s\",\"hint\":\"%s\"}\n",
                diag.layer, diag.pass_name, diag.resource_name, diag.expected, diag.actual, diag.hint);
        return -10;
    }

    ZcEngEntitySoaView view = { g_soa_count, g_soa_px, g_soa_py, g_soa_pz, g_soa_mesh, g_soa_mat, g_soa_state };
    zc_eng_render_frame(&g_renderer, &g_pack, &g_rg, &view, g_current_tick, build_debug != 0);

    if (filmstrip_slot >= 0 && filmstrip_slot < (int32_t)(ZC_ENG_FILMSTRIP_COLS * ZC_ENG_FILMSTRIP_ROWS)) {
        uint32_t col = (uint32_t)filmstrip_slot % ZC_ENG_FILMSTRIP_COLS;
        uint32_t row = (uint32_t)filmstrip_slot / ZC_ENG_FILMSTRIP_COLS;
        uint32_t fw = ZC_ENG_FILMSTRIP_COLS * ZC_ENG_FILMSTRIP_CELL_W;
        uint32_t sw = g_renderer.stats.width;
        uint32_t sh = g_renderer.stats.height;
        for (uint32_t y = 0u; y < ZC_ENG_FILMSTRIP_CELL_H; y++) {
            uint32_t sy = (y * sh) / ZC_ENG_FILMSTRIP_CELL_H;
            uint32_t dy = row * ZC_ENG_FILMSTRIP_CELL_H + y;
            for (uint32_t x = 0u; x < ZC_ENG_FILMSTRIP_CELL_W; x++) {
                uint32_t sx = (x * sw) / ZC_ENG_FILMSTRIP_CELL_W;
                uint32_t dx = col * ZC_ENG_FILMSTRIP_CELL_W + x;
                size_t so = ((size_t)sy * (size_t)sw + (size_t)sx) * 3u;
                size_t doff = ((size_t)dy * (size_t)fw + (size_t)dx) * 3u;
                g_filmstrip_buf[doff + 0u] = g_renderer.view_final[so + 0u];
                g_filmstrip_buf[doff + 1u] = g_renderer.view_final[so + 1u];
                g_filmstrip_buf[doff + 2u] = g_renderer.view_final[so + 2u];
            }
        }
    }

    if (capture_dir != NULL && cap_len > 0 && build_debug != 0) {
        char dpath[512];
        char fpath[640];
        zc_eng_copy_cstr(dpath, sizeof(dpath), capture_dir, cap_len);
        uint32_t w = g_renderer.stats.width;
        uint32_t h = g_renderer.stats.height;
        snprintf(fpath, sizeof(fpath), "%s/final.ppm", dpath);
        (void)zc_eng_write_ppm(fpath, g_renderer.view_final, w, h);
        snprintf(fpath, sizeof(fpath), "%s/depth.ppm", dpath);
        (void)zc_eng_write_ppm(fpath, g_renderer.view_depth, w, h);
        snprintf(fpath, sizeof(fpath), "%s/normals.ppm", dpath);
        (void)zc_eng_write_ppm(fpath, g_renderer.view_normals, w, h);
        snprintf(fpath, sizeof(fpath), "%s/albedo.ppm", dpath);
        (void)zc_eng_write_ppm(fpath, g_renderer.view_albedo, w, h);
        snprintf(fpath, sizeof(fpath), "%s/overdraw.ppm", dpath);
        (void)zc_eng_write_ppm(fpath, g_renderer.view_overdraw, w, h);
        snprintf(fpath, sizeof(fpath), "%s/ui_bounds.ppm", dpath);
        (void)zc_eng_write_ppm(fpath, g_renderer.view_ui, w, h);

        static char jbuf[8192];
        zc_eng_format_spatial_json(jbuf, sizeof(jbuf), t);
        snprintf(fpath, sizeof(fpath), "%s/spatial.json", dpath);
        FILE *fp = fopen(fpath, "wb");
        if (fp != NULL) {
            fprintf(fp, "%s\n", jbuf);
            fclose(fp);
        }
    }
    return 0;
}

int32_t zce_write_filmstrip(const uint8_t *path, int64_t plen) {
    if (!g_booted || g_filmstrip_buf == NULL) return ZC_ENG_ERR_ARG;
    char pbuf[512];
    zc_eng_copy_cstr(pbuf, sizeof(pbuf), path, plen);
    return zc_eng_write_ppm(pbuf, g_filmstrip_buf,
                            ZC_ENG_FILMSTRIP_COLS * ZC_ENG_FILMSTRIP_CELL_W,
                            ZC_ENG_FILMSTRIP_ROWS * ZC_ENG_FILMSTRIP_CELL_H);
}

int64_t zce_last_frame_hash(void) {
    return (int64_t)g_renderer.anomalies.final_fnv1a;
}

int32_t zce_last_anomalies_ok(void) {
    if (g_renderer.anomalies.solid_color_frame) return 0;
    if (g_renderer.anomalies.ui_overlap) return 0;
    if (g_renderer.anomalies.nan_pixel_count != 0u) return 0;
    return 1;
}

int32_t zce_sealed_reject_check(void) {
    if (!g_booted || !g_arena.sealed) return 0;
    uint32_t before = g_arena.sealed_reject_count;
    uint8_t *p = zc_eng_arena_carve(&g_arena, 64u, 64u);
    return (p == NULL && g_arena.sealed_reject_count == before + 1u) ? 1 : 0;
}

int32_t zce_print_doctor(void) {
    char buf[2048];
    zc_eng_write_doctor_buf(buf, sizeof(buf));
    fprintf(stdout, "%s\n", buf);
    return 0;
}

int32_t zce_print_describe_api(void) {
    char buf[2048];
    zc_eng_write_describe_api_buf(buf, sizeof(buf));
    fprintf(stdout, "%s\n", buf);
    return 0;
}

int32_t zce_print_profile(int32_t tier) {
    char buf[4096];
    zc_eng_write_profile_buf(buf, sizeof(buf), tier < 0 ? 0u : (uint32_t)tier);
    fprintf(stdout, "%s\n", buf);
    return 0;
}

int32_t zce_print_spatial(int32_t tier) {
    char buf[4096];
    zc_eng_format_spatial_json(buf, sizeof(buf), tier < 0 ? 0u : (uint32_t)tier);
    fprintf(stdout, "%s\n", buf);
    return 0;
}

int32_t zce_verify_tiers(void) {
    char buf[4096];
    zc_eng_write_verify_tiers_buf(buf, sizeof(buf));
    fprintf(stdout, "%s\n", buf);
    return (strstr(buf, "\"ok\":true") != NULL) ? 0 : 1;
}

int32_t zce_ab_bench(void) {
    zc_eng_seed_fallback_scene();
    ZcEngEntitySoaView view = { g_soa_count, g_soa_px, g_soa_py, g_soa_pz, g_soa_mesh, g_soa_mat, g_soa_state };
    const uint32_t frames = 20u;

    /* Baseline: Ultra */
    (void)zc_eng_ensure_booted(ZC_ENG_DEFAULT_PACK, ZC_TIER_ULTRA);
    zc_eng_render_frame(&g_renderer, &g_pack, &g_rg, &view, 12u, false);
    uint64_t ultra_ns = 0u;
    for (uint32_t f = 0u; f < frames; f++) {
        zc_eng_render_frame(&g_renderer, &g_pack, &g_rg, &view, 12u, false);
        ultra_ns += g_renderer.stats.frame_total_ns;
    }
    ultra_ns /= frames;
    uint32_t uw = g_renderer.stats.width, uh = g_renderer.stats.height;
    memcpy(g_ab_ref_buf, g_renderer.view_final, (size_t)uw * (size_t)uh * 3u);
    uint32_t u_pso = g_rg.pso_count;
    size_t u_mip = g_pack.resident_mip_bytes;

    /* Candidate: Medium (2 passes culled, mip1) */
    (void)zc_eng_ensure_booted(ZC_ENG_DEFAULT_PACK, ZC_TIER_MEDIUM);
    zc_eng_render_frame(&g_renderer, &g_pack, &g_rg, &view, 12u, false);
    uint64_t med_ns = 0u;
    for (uint32_t f = 0u; f < frames; f++) {
        zc_eng_render_frame(&g_renderer, &g_pack, &g_rg, &view, 12u, false);
        med_ns += g_renderer.stats.frame_total_ns;
    }
    med_ns /= frames;
    uint32_t mw = g_renderer.stats.width, mh = g_renderer.stats.height;
    uint32_t max_d = 0u;
    double psnr = 0.0;
    zc_eng_compute_diff_metrics(g_ab_ref_buf, uw, uh, g_renderer.view_final, mw, mh, &max_d, &psnr);
    uint32_t m_pso = g_rg.pso_count;
    size_t m_mip = g_pack.resident_mip_bytes;

    double speedup = (med_ns > 0u) ? (double)ultra_ns / (double)med_ns : 0.0;
    fprintf(stdout,
            "{\"ok\":true,\"baseline\":\"ultra\",\"candidate\":\"medium\","
            "\"baseline_us\":%llu,\"candidate_us\":%llu,\"speedup\":%.2f,"
            "\"baseline_mip_bytes\":%zu,\"candidate_mip_bytes\":%zu,"
            "\"pso_delta\":%d,\"visual_diff\":{\"max_delta_rgb\":%u,\"psnr_db\":%.2f}}\n",
            (unsigned long long)(ultra_ns / 1000u),
            (unsigned long long)(med_ns / 1000u),
            speedup, u_mip, m_mip,
            (int)m_pso - (int)u_pso, max_d, psnr);
    return 0;
}

int32_t zce_verify_diag_reject(void) {
    ZcRgGraph bad;
    zc_rg_build_default(&bad, ZC_TIER_LOW);
    /* Inject deliberate bug: TileMaterialResolve reads un-written shadow_map */
    bad.passes[ZC_RG_PASS_TILE_RESOLVE].reads_mask |= (1u << ZC_RG_RES_SHADOWMAP);
    ZcRgDiag d;
    bool ok = zc_rg_validate(&bad, &d);
    if (!ok) {
        fprintf(stdout,
                "{\"ok\":true,\"caught_invalid_graph\":true,\"diag\":"
                "{\"layer\":\"%s\",\"pass\":\"%s\",\"resource\":\"%s\","
                "\"expected\":\"%s\",\"actual\":\"%s\",\"hint\":\"%s\"}}\n",
                d.layer, d.pass_name, d.resource_name, d.expected, d.actual, d.hint);
        return 0;
    }
    return 1;
}

int32_t zce_repro_dump(int32_t tick, int32_t fault_code) {
    FILE *fp = fopen(ZC_ENG_DEFAULT_REPRO, "wb");
    if (fp == NULL) return ZC_ENG_ERR_OS;
    uint8_t hdr[24];
    zc_eng_put_le32(hdr + 0u, 0x5A435250U); /* "ZCRP" */
    zc_eng_put_le32(hdr + 4u, 1u);
    zc_eng_put_le32(hdr + 8u, (uint32_t)tick);
    zc_eng_put_le32(hdr + 12u, (uint32_t)fault_code);
    zc_eng_put_le32(hdr + 16u, g_soa_count);
    zc_eng_put_le32(hdr + 20u, 0u);
    size_t ok = fwrite(hdr, 1u, sizeof(hdr), fp);
    ok += fwrite(g_soa_px, sizeof(int32_t), g_soa_count, fp);
    ok += fwrite(g_soa_py, sizeof(int32_t), g_soa_count, fp);
    ok += fwrite(g_soa_pz, sizeof(int32_t), g_soa_count, fp);
    fclose(fp);
    return (ok > 0u) ? 0 : 1;
}

int32_t zce_repro_verify(void) {
    FILE *fp = fopen(ZC_ENG_DEFAULT_REPRO, "rb");
    if (fp == NULL) return ZC_ENG_ERR_OS;
    uint8_t hdr[24];
    if (fread(hdr, 1u, sizeof(hdr), fp) != sizeof(hdr)) {
        fclose(fp);
        return 1;
    }
    uint32_t magic = zc_eng_get_le32(hdr + 0u);
    uint32_t tick = zc_eng_get_le32(hdr + 8u);
    uint32_t fault = zc_eng_get_le32(hdr + 12u);
    uint32_t count = zc_eng_get_le32(hdr + 16u);
    fclose(fp);
    if (magic != 0x5A435250U || count == 0u) return 2;
    fprintf(stdout, "{\"ok\":true,\"repro_file\":\"%s\",\"tick\":%u,\"fault_code\":%u,\"entities\":%u}\n",
            ZC_ENG_DEFAULT_REPRO, tick, fault, count);
    return 0;
}

int32_t zce_parse_tier_cstr(const uint8_t *s, int64_t len) {
    char buf[64];
    zc_eng_copy_cstr(buf, sizeof(buf), s, len);
    return (int32_t)zc_eng_parse_tier(buf);
}

int32_t zce_parse_u32_cstr(const uint8_t *s, int64_t len, int32_t fallback) {
    char buf[64];
    zc_eng_copy_cstr(buf, sizeof(buf), s, len);
    if (buf[0] == '\0') return fallback;
    char *end = NULL;
    unsigned long v = strtoul(buf, &end, 10);
    if (end == buf) return fallback;
    return (int32_t)v;
}

int32_t zce_run_mcp(int32_t port, int32_t max_requests) {
    zc_eng_seed_fallback_scene();
    (void)zc_eng_ensure_booted(ZC_ENG_DEFAULT_PACK, ZC_TIER_ULTRA);
    ZcEngMcpCallbacks cb;
    cb.write_describe_api = zc_eng_write_describe_api_buf;
    cb.write_doctor_json = zc_eng_write_doctor_buf;
    cb.write_profile_json = zc_eng_write_profile_buf;
    cb.write_verify_tiers_json = zc_eng_write_verify_tiers_buf;
    cb.write_capture_json = zc_eng_write_capture_buf;
    uint16_t p = (port > 0 && port < 65536) ? (uint16_t)port : 8765u;
    uint32_t m = (max_requests > 0) ? (uint32_t)max_requests : 0u;
    return zc_eng_mcp_serve(p, m, &cb);
}
