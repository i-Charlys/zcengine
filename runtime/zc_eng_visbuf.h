/*
 * zc_eng_visbuf.h — ZCEngine Deterministic Q16.16 Visibility Buffer & Multi-View Inspector
 *
 * Strictly ISO C11, ZERO malloc/calloc/realloc/free (all buffers carved from ZcEngArena):
 *   - Real 3D perspective projection, backface culling, Z32 depth test, Visibility Buffer
 *   - Optional Directional Shadow Map pass (culled on Low/Potato)
 *   - Tile 8x8 material resolve sampling Morton-tiled textures from `.zcpack`
 *   - Optional SSAO screen-space ambient occlusion pass (culled on Medium/Low/Potato)
 *   - Runara-style 2D HUD overlay with bounding box tracking
 *   - 6 AI-native debug views: final, depth, normals, albedo, overdraw, ui_bounds
 *   - Filmstrip 2x4 contact sheet, anomaly detection, PSNR/max_delta_rgb comparator
 */

#ifndef ZC_ENG_VISBUF_H
#define ZC_ENG_VISBUF_H

#include "zc_eng_rendergraph.h"

#include <math.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_VB_MAX_W 640U
#define ZC_VB_MAX_H 360U
#define ZC_VB_MAX_PIXELS (ZC_VB_MAX_W * ZC_VB_MAX_H)
#define ZC_VB_MAX_SHADOW 256U
#define ZC_VB_MAX_ENTITIES 256U
#define ZC_VB_INVALID_VIS 0xFFFFFFFFU
#define ZC_VB_MAX_UI_BOXES 4U

typedef struct ZcEngEntitySoaView {
    uint32_t count;
    const int32_t *px;
    const int32_t *py;
    const int32_t *pz;
    const int32_t *mesh_id;
    const int32_t *mat_id;
    const int32_t *state; /* 0=Active, 1=Sleeping, 2=Dead */
} ZcEngEntitySoaView;

typedef struct ZcEngBBox {
    uint32_t entity_idx;
    int32_t x0, y0, x1, y1;
    uint32_t visible_pixels;
    bool clipped;
} ZcEngBBox;

typedef struct ZcEngFrameAnomalies {
    bool solid_color_frame;
    bool ui_overlap;
    uint32_t clipped_offscreen_count;
    uint32_t nan_pixel_count;
    uint32_t unique_color_buckets;
    uint64_t final_fnv1a;
} ZcEngFrameAnomalies;

typedef struct ZcEngRenderStats {
    uint32_t width;
    uint32_t height;
    uint32_t shadow_dim;
    uint32_t tris_submitted;
    uint32_t tris_culled;
    uint32_t pixels_shaded;
    uint32_t overdraw_sum;
    uint32_t active_passes;
    uint32_t pso_count;
    uint32_t min_mip_loaded;
    size_t resident_mip_bytes;
    uint64_t frame_total_ns;
} ZcEngRenderStats;

typedef struct ZcEngRenderer {
    uint32_t *visbuf;      /* (inst_idx << 16) | (mat_id << 8) | tri_idx */
    int32_t *depth_q16;    /* Q16.16 view Z (smaller = closer) */
    uint8_t *overdraw;
    int32_t *shadow_z;     /* ZC_VB_MAX_SHADOW * ZC_VB_MAX_SHADOW */
    uint8_t *view_final;   /* RGB8 */
    uint8_t *view_depth;   /* RGB8 */
    uint8_t *view_normals; /* RGB8 */
    uint8_t *view_albedo;  /* RGB8 */
    uint8_t *view_overdraw;/* RGB8 */
    uint8_t *view_ui;      /* RGB8 */
    uint8_t *tri_nx;       /* per-frame face normal cache */
    uint8_t *tri_ny;
    uint8_t *tri_nz;
    uint8_t *ao_buf;       /* SSAO 0..255 */
    uint32_t max_tris_cache;
    uint32_t tri_cache_count;
    ZcEngBBox entity_boxes[ZC_VB_MAX_ENTITIES];
    uint32_t entity_box_count;
    ZcEngBBox ui_boxes[ZC_VB_MAX_UI_BOXES];
    uint32_t ui_box_count;
    ZcEngFrameAnomalies anomalies;
    ZcEngRenderStats stats;
} ZcEngRenderer;

static inline uint32_t zc_eng_tier_width(uint32_t tier) {
    switch (tier) {
        case ZC_TIER_ULTRA: return 640u;
        case ZC_TIER_HIGH: return 512u;
        case ZC_TIER_MEDIUM: return 400u;
        case ZC_TIER_LOW: return 320u;
        default: return 240u;
    }
}

static inline uint32_t zc_eng_tier_height(uint32_t tier) {
    switch (tier) {
        case ZC_TIER_ULTRA: return 360u;
        case ZC_TIER_HIGH: return 288u;
        case ZC_TIER_MEDIUM: return 225u;
        case ZC_TIER_LOW: return 180u;
        default: return 135u;
    }
}

static inline uint32_t zc_eng_tier_shadow_dim(uint32_t tier) {
    switch (tier) {
        case ZC_TIER_ULTRA: return 256u;
        case ZC_TIER_HIGH: return 128u;
        case ZC_TIER_MEDIUM: return 128u;
        default: return 0u;
    }
}

static inline int zc_eng_renderer_init(ZcEngRenderer *r, ZcEngArena *arena) {
    if (r == NULL || arena == NULL) return ZC_ENG_ERR_ARG;
    memset(r, 0, sizeof(*r));
    size_t px = ZC_VB_MAX_PIXELS;
    r->visbuf = (uint32_t *)(void *)zc_eng_arena_carve(arena, px * sizeof(uint32_t), 128u);
    r->depth_q16 = (int32_t *)(void *)zc_eng_arena_carve(arena, px * sizeof(int32_t), 128u);
    r->overdraw = zc_eng_arena_carve(arena, px, 128u);
    r->ao_buf = zc_eng_arena_carve(arena, px, 128u);
    r->shadow_z = (int32_t *)(void *)zc_eng_arena_carve(
        arena, (size_t)ZC_VB_MAX_SHADOW * (size_t)ZC_VB_MAX_SHADOW * sizeof(int32_t), 128u);
    r->view_final = zc_eng_arena_carve(arena, px * 3u, 128u);
    r->view_depth = zc_eng_arena_carve(arena, px * 3u, 128u);
    r->view_normals = zc_eng_arena_carve(arena, px * 3u, 128u);
    r->view_albedo = zc_eng_arena_carve(arena, px * 3u, 128u);
    r->view_overdraw = zc_eng_arena_carve(arena, px * 3u, 128u);
    r->view_ui = zc_eng_arena_carve(arena, px * 3u, 128u);
    r->max_tris_cache = 4096u;
    r->tri_nx = zc_eng_arena_carve(arena, r->max_tris_cache, 128u);
    r->tri_ny = zc_eng_arena_carve(arena, r->max_tris_cache, 128u);
    r->tri_nz = zc_eng_arena_carve(arena, r->max_tris_cache, 128u);
    if (r->visbuf == NULL || r->depth_q16 == NULL || r->overdraw == NULL ||
        r->ao_buf == NULL || r->shadow_z == NULL || r->view_final == NULL ||
        r->view_depth == NULL || r->view_normals == NULL || r->view_albedo == NULL ||
        r->view_overdraw == NULL || r->view_ui == NULL || r->tri_nx == NULL ||
        r->tri_ny == NULL || r->tri_nz == NULL) {
        return ZC_ENG_ERR_OOM;
    }
    return ZC_ENG_OK;
}

static inline int32_t zc_eng_clamp_i32(int32_t v, int32_t lo, int32_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline uint8_t zc_eng_clamp_u8(int32_t v) {
    if (v < 0) return 0u;
    if (v > 255) return 255u;
    return (uint8_t)v;
}

static inline int64_t zc_eng_edge_fn(int64_t ax, int64_t ay, int64_t bx, int64_t by,
                                     int64_t px, int64_t py) {
    return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

static inline void zc_eng_draw_rect_outline(uint8_t *rgb, uint32_t w, uint32_t h,
                                            int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                            uint8_t cr, uint8_t cg, uint8_t cb) {
    if (x1 < x0 || y1 < y0) return;
    int32_t cx0 = zc_eng_clamp_i32(x0, 0, (int32_t)w - 1);
    int32_t cy0 = zc_eng_clamp_i32(y0, 0, (int32_t)h - 1);
    int32_t cx1 = zc_eng_clamp_i32(x1, 0, (int32_t)w - 1);
    int32_t cy1 = zc_eng_clamp_i32(y1, 0, (int32_t)h - 1);
    for (int32_t x = cx0; x <= cx1; x++) {
        size_t top = ((size_t)cy0 * (size_t)w + (size_t)x) * 3u;
        size_t bot = ((size_t)cy1 * (size_t)w + (size_t)x) * 3u;
        rgb[top + 0u] = cr; rgb[top + 1u] = cg; rgb[top + 2u] = cb;
        rgb[bot + 0u] = cr; rgb[bot + 1u] = cg; rgb[bot + 2u] = cb;
    }
    for (int32_t y = cy0; y <= cy1; y++) {
        size_t lft = ((size_t)y * (size_t)w + (size_t)cx0) * 3u;
        size_t rgt = ((size_t)y * (size_t)w + (size_t)cx1) * 3u;
        rgb[lft + 0u] = cr; rgb[lft + 1u] = cg; rgb[lft + 2u] = cb;
        rgb[rgt + 0u] = cr; rgb[rgt + 1u] = cg; rgb[rgt + 2u] = cb;
    }
}

static inline void zc_eng_draw_rect_fill_alpha(uint8_t *rgb, uint32_t w, uint32_t h,
                                               int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                               uint8_t cr, uint8_t cg, uint8_t cb, uint32_t alpha256) {
    int32_t cx0 = zc_eng_clamp_i32(x0, 0, (int32_t)w - 1);
    int32_t cy0 = zc_eng_clamp_i32(y0, 0, (int32_t)h - 1);
    int32_t cx1 = zc_eng_clamp_i32(x1, 0, (int32_t)w - 1);
    int32_t cy1 = zc_eng_clamp_i32(y1, 0, (int32_t)h - 1);
    uint32_t inv = 256u - alpha256;
    for (int32_t y = cy0; y <= cy1; y++) {
        for (int32_t x = cx0; x <= cx1; x++) {
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            rgb[o + 0u] = (uint8_t)(((uint32_t)rgb[o + 0u] * inv + (uint32_t)cr * alpha256) >> 8u);
            rgb[o + 1u] = (uint8_t)(((uint32_t)rgb[o + 1u] * inv + (uint32_t)cg * alpha256) >> 8u);
            rgb[o + 2u] = (uint8_t)(((uint32_t)rgb[o + 2u] * inv + (uint32_t)cb * alpha256) >> 8u);
        }
    }
}

/* Integer square root for deterministic Q16 normalization */
static inline uint64_t zc_eng_isqrt64(uint64_t n) {
    uint64_t x = n;
    uint64_t y = 0u;
    uint64_t bit = 1ULL << 62u;
    while (bit > x) bit >>= 2u;
    while (bit != 0u) {
        if (x >= y + bit) {
            x -= y + bit;
            y = (y >> 1u) + bit;
        } else {
            y >>= 1u;
        }
        bit >>= 2u;
    }
    return y;
}

static inline void zc_eng_render_frame(ZcEngRenderer *r,
                                       const ZcEngPack *pack,
                                       ZcRgGraph *rg,
                                       const ZcEngEntitySoaView *soa,
                                       uint32_t tick,
                                       bool build_debug_views) {
    uint64_t t_frame0 = zc_eng_now_ns();
    uint32_t tier = rg->active_tier;
    uint32_t w = zc_eng_tier_width(tier);
    uint32_t h = zc_eng_tier_height(tier);
    uint32_t pixels = w * h;
    uint32_t shadow_dim = zc_eng_tier_shadow_dim(tier);

    memset(&r->stats, 0, sizeof(r->stats));
    memset(&r->anomalies, 0, sizeof(r->anomalies));
    r->stats.width = w;
    r->stats.height = h;
    r->stats.shadow_dim = shadow_dim;
    r->stats.active_passes = rg->active_pass_count;
    r->stats.pso_count = rg->pso_count;
    r->stats.min_mip_loaded = pack->min_mip_loaded;
    r->stats.resident_mip_bytes = pack->resident_mip_bytes;
    r->tri_cache_count = 0u;
    r->entity_box_count = 0u;

    /* Camera constants (Q16.16) — elevated slight downward angle looking toward +Z */
    const int64_t cam_x = 0;
    const int64_t cam_y = (int64_t)(4 * 65536);         /* y = 4.0 */
    const int64_t cam_z = (int64_t)(-9 * 65536);        /* z = -9.0 */
    const int64_t focal = (int64_t)w * 72 / 100;
    const int64_t half_w = (int64_t)w / 2;
    const int64_t half_h = (int64_t)h / 2;

    /* Downward pitch tilt (look down ~ 9 deg toward scene center) */
    const int64_t cos_p = 64768;
    const int64_t sin_p = 10000;

    /* --- Pass 0: HiZCull (if enabled) --- */
    bool visible_mask[ZC_VB_MAX_ENTITIES];
    uint32_t ent_count = soa->count < ZC_VB_MAX_ENTITIES ? soa->count : ZC_VB_MAX_ENTITIES;
    {
        uint64_t t0 = zc_eng_now_ns();
        for (uint32_t e = 0u; e < ent_count; e++) {
            if (soa->state[e] == 2) {
                visible_mask[e] = false;
                continue;
            }
            if (rg->passes[ZC_RG_PASS_HIZ_CULL].enabled) {
                int64_t vz = (int64_t)soa->pz[e] - cam_z;
                visible_mask[e] = (vz > 65536 && vz < 40 * 65536);
            } else {
                visible_mask[e] = true;
            }
        }
        rg->passes[ZC_RG_PASS_HIZ_CULL].last_cpu_ns = zc_eng_now_ns() - t0;
    }

    /* --- Pass 1: VisBufferRaster --- */
    {
        uint64_t t0 = zc_eng_now_ns();
        for (uint32_t p = 0u; p < pixels; p++) {
            r->visbuf[p] = ZC_VB_INVALID_VIS;
            r->depth_q16[p] = 0x7FFFFFFF;
            r->overdraw[p] = 0u;
        }

        uint32_t total_items = ent_count + 1u; /* +1 for ground plane */
        for (uint32_t item = 0u; item < total_items; item++) {
            bool is_ground = (item == ent_count);
            uint32_t mesh_id = 0u;
            uint32_t mat_id = 0u;
            int64_t ox = 0, oy = 0, oz = 0;
            uint32_t inst_tag = item;

            if (is_ground) {
                mesh_id = ZC_MESH_GROUND;
                mat_id = 0u;
                ox = 0; oy = 0; oz = 6 * 65536;
            } else {
                if (!visible_mask[item]) continue;
                mesh_id = (uint32_t)soa->mesh_id[item] % ZC_PACK_MESH_COUNT;
                mat_id = (uint32_t)soa->mat_id[item] % ZC_PACK_MAT_COUNT;
                ox = (int64_t)soa->px[item];
                oy = (int64_t)soa->py[item];
                oz = (int64_t)soa->pz[item];
            }

            ZcEngMeshDesc md = zc_eng_pack_get_mesh(pack, mesh_id);
            uint32_t idx_count = (tier >= ZC_TIER_LOW && !is_ground)
                                     ? md.lod_coarse_idx_count
                                     : md.idx_count;
            uint32_t tri_count = idx_count / 3u;

            ZcEngBBox box;
            box.entity_idx = item;
            box.x0 = (int32_t)w;
            box.y0 = (int32_t)h;
            box.x1 = -1;
            box.y1 = -1;
            box.visible_pixels = 0u;
            box.clipped = false;

            for (uint32_t t = 0u; t < tri_count; t++) {
                r->stats.tris_submitted++;
                uint16_t i0 = zc_eng_pack_get_index(pack, &md, t * 3u + 0u);
                uint16_t i1 = zc_eng_pack_get_index(pack, &md, t * 3u + 1u);
                uint16_t i2 = zc_eng_pack_get_index(pack, &md, t * 3u + 2u);
                ZcEngVertexQ16 v0 = zc_eng_pack_get_vertex(pack, &md, i0);
                ZcEngVertexQ16 v1 = zc_eng_pack_get_vertex(pack, &md, i1);
                ZcEngVertexQ16 v2 = zc_eng_pack_get_vertex(pack, &md, i2);

                int64_t wx[3] = { ox + v0.x, ox + v1.x, ox + v2.x };
                int64_t wy[3] = { oy + v0.y, oy + v1.y, oy + v2.y };
                int64_t wz[3] = { oz + v0.z, oz + v1.z, oz + v2.z };

                /* Face normal in world space */
                int64_t e1x = wx[1] - wx[0], e1y = wy[1] - wy[0], e1z = wz[1] - wz[0];
                int64_t e2x = wx[2] - wx[0], e2y = wy[2] - wy[0], e2z = wz[2] - wz[0];
                int64_t nx = ((e1y >> 8) * (e2z >> 8)) - ((e1z >> 8) * (e2y >> 8));
                int64_t ny = ((e1z >> 8) * (e2x >> 8)) - ((e1x >> 8) * (e2z >> 8));
                int64_t nz = ((e1x >> 8) * (e2y >> 8)) - ((e1y >> 8) * (e2x >> 8));

                /* View-space projection */
                int64_t sx[3], sy[3], vz[3];
                bool behind = false;
                for (int k = 0; k < 3; k++) {
                    int64_t rx = wx[k] - cam_x;
                    int64_t ry = wy[k] - cam_y;
                    int64_t rz = wz[k] - cam_z;
                    int64_t vy = (ry * cos_p + rz * sin_p) >> 16;
                    int64_t pz_v = (rz * cos_p - ry * sin_p) >> 16;
                    if (pz_v < 32768) {
                        behind = true;
                        break;
                    }
                    vz[k] = pz_v;
                    sx[k] = half_w + (rx * focal) / pz_v;
                    sy[k] = half_h - (vy * focal) / pz_v;
                }
                if (behind) {
                    r->stats.tris_culled++;
                    continue;
                }

                int64_t area = zc_eng_edge_fn(sx[0], sy[0], sx[1], sy[1], sx[2], sy[2]);
                if (!is_ground && area <= 0) {
                    r->stats.tris_culled++;
                    continue;
                }
                if (area == 0) {
                    r->stats.tris_culled++;
                    continue;
                }
                if (area < 0) {
                    /* Ensure CCW winding for ground */
                    int64_t tmp;
                    tmp = sx[1]; sx[1] = sx[2]; sx[2] = tmp;
                    tmp = sy[1]; sy[1] = sy[2]; sy[2] = tmp;
                    tmp = vz[1]; vz[1] = vz[2]; vz[2] = tmp;
                    area = -area;
                }

                int64_t minx = sx[0]; if (sx[1] < minx) minx = sx[1]; if (sx[2] < minx) minx = sx[2];
                int64_t maxx = sx[0]; if (sx[1] > maxx) maxx = sx[1]; if (sx[2] > maxx) maxx = sx[2];
                int64_t miny = sy[0]; if (sy[1] < miny) miny = sy[1]; if (sy[2] < miny) miny = sy[2];
                int64_t maxy = sy[0]; if (sy[1] > maxy) maxy = sy[1]; if (sy[2] > maxy) maxy = sy[2];

                if (!is_ground && (minx < 0 || miny < 0 || maxx >= (int64_t)w || maxy >= (int64_t)h)) {
                    box.clipped = true;
                }

                int32_t x0 = zc_eng_clamp_i32((int32_t)minx, 0, (int32_t)w - 1);
                int32_t x1 = zc_eng_clamp_i32((int32_t)maxx, 0, (int32_t)w - 1);
                int32_t y0 = zc_eng_clamp_i32((int32_t)miny, 0, (int32_t)h - 1);
                int32_t y1 = zc_eng_clamp_i32((int32_t)maxy, 0, (int32_t)h - 1);

                /* Encode quantized normal into cache */
                uint32_t cache_id = r->tri_cache_count;
                if (cache_id >= r->max_tris_cache) {
                    r->stats.tris_culled++;
                    continue;
                }
                uint64_t nlen_sq = (uint64_t)(nx * nx + ny * ny + nz * nz);
                uint64_t nlen = zc_eng_isqrt64(nlen_sq);
                if (nlen == 0u) nlen = 1u;
                int32_t qnx = (int32_t)((nx * 127) / (int64_t)nlen) + 128;
                int32_t qny = (int32_t)((ny * 127) / (int64_t)nlen) + 128;
                int32_t qnz = (int32_t)((nz * 127) / (int64_t)nlen) + 128;
                if (is_ground && qny < 128) { qnx = 128; qny = 255; qnz = 128; }
                r->tri_nx[cache_id] = zc_eng_clamp_u8(qnx);
                r->tri_ny[cache_id] = zc_eng_clamp_u8(qny);
                r->tri_nz[cache_id] = zc_eng_clamp_u8(qnz);
                r->tri_cache_count++;

                uint32_t vis_id = ((cache_id & 0xFFFFu) << 16u) | ((mat_id & 0xFu) << 12u) | (inst_tag & 0xFFFu);

                for (int32_t py = y0; py <= y1; py++) {
                    for (int32_t px = x0; px <= x1; px++) {
                        int64_t w0 = zc_eng_edge_fn(sx[1], sy[1], sx[2], sy[2], px, py);
                        int64_t w1 = zc_eng_edge_fn(sx[2], sy[2], sx[0], sy[0], px, py);
                        int64_t w2 = zc_eng_edge_fn(sx[0], sy[0], sx[1], sy[1], px, py);
                        if (w0 >= 0 && w1 >= 0 && w2 >= 0) {
                            int64_t z_val = (w0 * vz[0] + w1 * vz[1] + w2 * vz[2]) / area;
                            if (z_val < 0) z_val = 0;
                            if (z_val > 0x7FFFFFFE) z_val = 0x7FFFFFFE;
                            uint32_t pidx = (uint32_t)py * w + (uint32_t)px;
                            if (r->overdraw[pidx] < 255u) r->overdraw[pidx]++;
                            r->stats.overdraw_sum++;
                            if ((int32_t)z_val < r->depth_q16[pidx]) {
                                r->depth_q16[pidx] = (int32_t)z_val;
                                r->visbuf[pidx] = vis_id;
                                if (!is_ground) {
                                    if (px < box.x0) box.x0 = px;
                                    if (px > box.x1) box.x1 = px;
                                    if (py < box.y0) box.y0 = py;
                                    if (py > box.y1) box.y1 = py;
                                    box.visible_pixels++;
                                }
                            }
                        }
                    }
                }
            }

            if (!is_ground && box.visible_pixels > 0u && r->entity_box_count < ZC_VB_MAX_ENTITIES) {
                r->entity_boxes[r->entity_box_count++] = box;
                if (box.clipped) r->anomalies.clipped_offscreen_count++;
            }
        }
        rg->passes[ZC_RG_PASS_VISBUF_RASTER].last_cpu_ns = zc_eng_now_ns() - t0;
    }

    /* --- Pass 2: Directional ShadowMap (culled on Low/Potato!) --- */
    if (rg->passes[ZC_RG_PASS_SHADOW_MAP].enabled && shadow_dim > 0u) {
        uint64_t t0 = zc_eng_now_ns();
        uint32_t s_px = shadow_dim * shadow_dim;
        for (uint32_t i = 0u; i < s_px; i++) {
            r->shadow_z[i] = 0x7FFFFFFF;
        }
        for (uint32_t e = 0u; e < ent_count; e++) {
            if (!visible_mask[e]) continue;
            /* Project entity shadow disc onto XZ ground plane (light from +X/+Y) */
            int32_t sx_c = (int32_t)(((int64_t)soa->px[e] + 8 * 65536) * (int64_t)shadow_dim / (16 * 65536));
            int32_t sz_c = (int32_t)(((int64_t)soa->pz[e] + 2 * 65536) * (int64_t)shadow_dim / (16 * 65536));
            int32_t rad = (int32_t)(shadow_dim / 18u);
            int32_t y_h = soa->py[e];
            for (int32_t dz = -rad; dz <= rad; dz++) {
                for (int32_t dx = -rad; dx <= rad; dx++) {
                    if (dx * dx + dz * dz > rad * rad) continue;
                    int32_t x = sx_c + dx;
                    int32_t z = sz_c + dz;
                    if (x >= 0 && x < (int32_t)shadow_dim && z >= 0 && z < (int32_t)shadow_dim) {
                        uint32_t si = (uint32_t)z * shadow_dim + (uint32_t)x;
                        if (y_h < r->shadow_z[si]) r->shadow_z[si] = y_h;
                    }
                }
            }
        }
        rg->passes[ZC_RG_PASS_SHADOW_MAP].last_cpu_ns = zc_eng_now_ns() - t0;
    } else {
        rg->passes[ZC_RG_PASS_SHADOW_MAP].last_cpu_ns = 0u;
    }

    /* --- Pass 3: Tile 8x8 Material Resolve --- */
    {
        uint64_t t0 = zc_eng_now_ns();
        for (uint32_t ty = 0u; ty < h; ty += 8u) {
            for (uint32_t tx = 0u; tx < w; tx += 8u) {
                uint32_t y_end = (ty + 8u < h) ? (ty + 8u) : h;
                uint32_t x_end = (tx + 8u < w) ? (tx + 8u) : w;
                for (uint32_t py = ty; py < y_end; py++) {
                    for (uint32_t px = tx; px < x_end; px++) {
                        uint32_t pidx = py * w + px;
                        size_t o = (size_t)pidx * 3u;
                        uint32_t vis = r->visbuf[pidx];
                        if (vis == ZC_VB_INVALID_VIS) {
                            /* Sovereign twilight sky gradient */
                            uint32_t g = (py * 180u) / h;
                            uint8_t sr = (uint8_t)(12u + g / 6u);
                            uint8_t sg = (uint8_t)(18u + g / 4u);
                            uint8_t sb = (uint8_t)(34u + g / 3u);
                            r->view_final[o + 0u] = sr;
                            r->view_final[o + 1u] = sg;
                            r->view_final[o + 2u] = sb;
                            if (build_debug_views) {
                                r->view_depth[o + 0u] = 0u; r->view_depth[o + 1u] = 0u; r->view_depth[o + 2u] = 0u;
                                r->view_normals[o + 0u] = 16u; r->view_normals[o + 1u] = 16u; r->view_normals[o + 2u] = 28u;
                                r->view_albedo[o + 0u] = sr; r->view_albedo[o + 1u] = sg; r->view_albedo[o + 2u] = sb;
                                r->view_overdraw[o + 0u] = 0u; r->view_overdraw[o + 1u] = 0u; r->view_overdraw[o + 2u] = 0u;
                            }
                            continue;
                        }

                        r->stats.pixels_shaded++;
                        uint32_t cache_id = (vis >> 16u) & 0xFFFFu;
                        uint32_t mat_id = (vis >> 12u) & 0xFu;
                        uint8_t nrx = r->tri_nx[cache_id];
                        uint8_t nry = r->tri_ny[cache_id];
                        uint8_t nrz = r->tri_nz[cache_id];

                        /* Screen-derived UV tiled for crisp procedural Morton sampling */
                        uint16_t u16 = (uint16_t)(((px * 7u + tick) & 255u) * 257u);
                        uint16_t v16 = (uint16_t)(((py * 7u + cache_id * 19u) & 255u) * 257u);
                        uint8_t alb[3];
                        (void)zc_eng_pack_sample_morton(pack, mat_id, u16, v16, alb);

                        /* Deterministic directional light (normalize ~ [0.45, 0.78, -0.43]) */
                        int32_t dot = ((int32_t)nrx - 128) * 115 +
                                      ((int32_t)nry - 128) * 199 +
                                      ((int32_t)nrz - 128) * (-110);
                        int32_t diff = dot / 128;
                        if (diff < 0) diff = 0;
                        if (diff > 255) diff = 255;
                        int32_t light = 76 + (diff * 180) / 255;

                        /* Sample shadow map on Ultra..Medium */
                        if (rg->passes[ZC_RG_PASS_SHADOW_MAP].enabled && shadow_dim > 0u && mat_id == 0u) {
                            uint32_t sx_s = (px * shadow_dim) / w;
                            uint32_t sz_s = (py * shadow_dim) / h;
                            if (sx_s < shadow_dim && sz_s < shadow_dim &&
                                r->shadow_z[sz_s * shadow_dim + sx_s] < 0x7FFFFFFF) {
                                light = (light * 155) / 256;
                            }
                        }

                        uint8_t fr = zc_eng_clamp_u8(((int32_t)alb[0] * light) / 255);
                        uint8_t fg = zc_eng_clamp_u8(((int32_t)alb[1] * light) / 255);
                        uint8_t fb = zc_eng_clamp_u8(((int32_t)alb[2] * light) / 255);

                        r->view_final[o + 0u] = fr;
                        r->view_final[o + 1u] = fg;
                        r->view_final[o + 2u] = fb;

                        if (build_debug_views) {
                            int32_t dz = r->depth_q16[pidx] >> 12;
                            uint8_t dv = zc_eng_clamp_u8(255 - (dz * 220) / 480);
                            r->view_depth[o + 0u] = dv; r->view_depth[o + 1u] = dv; r->view_depth[o + 2u] = dv;
                            r->view_normals[o + 0u] = nrx; r->view_normals[o + 1u] = nry; r->view_normals[o + 2u] = nrz;
                            r->view_albedo[o + 0u] = alb[0]; r->view_albedo[o + 1u] = alb[1]; r->view_albedo[o + 2u] = alb[2];
                            uint32_t ov = (uint32_t)r->overdraw[pidx] * 48u;
                            r->view_overdraw[o + 0u] = zc_eng_clamp_u8((int32_t)ov);
                            r->view_overdraw[o + 1u] = zc_eng_clamp_u8((int32_t)(ov > 128u ? 255u - (ov - 128u) : ov * 2u));
                            r->view_overdraw[o + 2u] = zc_eng_clamp_u8((int32_t)(ov < 128u ? 180u - ov : 0u));
                        }
                    }
                }
            }
        }
        rg->passes[ZC_RG_PASS_TILE_RESOLVE].last_cpu_ns = zc_eng_now_ns() - t0;
    }

    /* --- Pass 4: SSAO + Volumetric Fog (Ultra/High ONLY — culled Medium/Low/Potato!) --- */
    if (rg->passes[ZC_RG_PASS_SSAO_VOL].enabled) {
        uint64_t t0 = zc_eng_now_ns();
        int32_t rad = (tier == ZC_TIER_ULTRA) ? 4 : 2;
        int32_t taps = (tier == ZC_TIER_ULTRA) ? 8 : 4;
        static const int32_t kdx[8] = {1, -1, 0, 0, 1, -1, 1, -1};
        static const int32_t kdy[8] = {0, 0, 1, -1, 1, -1, -1, 1};
        for (uint32_t py = 0u; py < h; py++) {
            for (uint32_t px = 0u; px < w; px++) {
                uint32_t pidx = py * w + px;
                int32_t cz = r->depth_q16[pidx];
                if (cz == 0x7FFFFFFF) continue;
                int32_t occ = 0;
                for (int32_t k = 0; k < taps; k++) {
                    int32_t nx = zc_eng_clamp_i32((int32_t)px + kdx[k] * rad, 0, (int32_t)w - 1);
                    int32_t ny = zc_eng_clamp_i32((int32_t)py + kdy[k] * rad, 0, (int32_t)h - 1);
                    int32_t nz = r->depth_q16[(uint32_t)ny * w + (uint32_t)nx];
                    if (nz < cz - 12000 && nz > cz - 4 * 65536) {
                        occ++;
                    }
                }
                int32_t ao = 255 - (occ * 140) / taps;
                int32_t fog = (cz >> 16) * 5;
                if (fog > 90) fog = 90;
                size_t o = (size_t)pidx * 3u;
                int32_t vr = ((int32_t)r->view_final[o + 0u] * ao) / 255;
                int32_t vg = ((int32_t)r->view_final[o + 1u] * ao) / 255;
                int32_t vb = ((int32_t)r->view_final[o + 2u] * ao) / 255;
                r->view_final[o + 0u] = zc_eng_clamp_u8(vr + (fog * 18) / 90);
                r->view_final[o + 1u] = zc_eng_clamp_u8(vg + (fog * 28) / 90);
                r->view_final[o + 2u] = zc_eng_clamp_u8(vb + (fog * 46) / 90);
            }
        }
        rg->passes[ZC_RG_PASS_SSAO_VOL].last_cpu_ns = zc_eng_now_ns() - t0;
    } else {
        rg->passes[ZC_RG_PASS_SSAO_VOL].last_cpu_ns = 0u;
    }

    /* --- Pass 5: PostFX ToneMap + Runara 2D HUD (Ultra..Low — bypassed on Potato!) --- */
    r->ui_box_count = 0u;
    if (rg->passes[ZC_RG_PASS_POSTFX_UI].enabled) {
        uint64_t t0 = zc_eng_now_ns();
        /* Soft contrast boost */
        for (uint32_t i = 0u; i < pixels * 3u; i++) {
            int32_t v = (int32_t)r->view_final[i];
            v = ((v - 128) * 268) / 256 + 132;
            r->view_final[i] = zc_eng_clamp_u8(v);
        }
        /* Two clean Runara-style HUD panels (top-left telemetry pill, bottom-left minimap bar) */
        ZcEngBBox p0 = {1000u, 8, 8, (int32_t)(w / 3u), 24, 0u, false};
        ZcEngBBox p1 = {1001u, 8, (int32_t)h - 22, (int32_t)(w / 4u), (int32_t)h - 8, 0u, false};
        zc_eng_draw_rect_fill_alpha(r->view_final, w, h, p0.x0, p0.y0, p0.x1, p0.y1, 14u, 22u, 36u, 180u);
        zc_eng_draw_rect_outline(r->view_final, w, h, p0.x0, p0.y0, p0.x1, p0.y1, 64u, 210u, 232u);
        zc_eng_draw_rect_fill_alpha(r->view_final, w, h, p1.x0, p1.y0, p1.x1, p1.y1, 20u, 26u, 38u, 170u);
        zc_eng_draw_rect_outline(r->view_final, w, h, p1.x0, p1.y0, p1.x1, p1.y1, 232u, 140u, 52u);
        r->ui_boxes[r->ui_box_count++] = p0;
        r->ui_boxes[r->ui_box_count++] = p1;
        rg->passes[ZC_RG_PASS_POSTFX_UI].last_cpu_ns = zc_eng_now_ns() - t0;
    } else {
        rg->passes[ZC_RG_PASS_POSTFX_UI].last_cpu_ns = 0u;
    }

    if (build_debug_views) {
        memcpy(r->view_ui, r->view_final, (size_t)pixels * 3u);
        for (uint32_t i = 0u; i < r->entity_box_count; i++) {
            const ZcEngBBox *b = &r->entity_boxes[i];
            zc_eng_draw_rect_outline(r->view_ui, w, h, b->x0, b->y0, b->x1, b->y1, 80u, 255u, 120u);
        }
        for (uint32_t i = 0u; i < r->ui_box_count; i++) {
            const ZcEngBBox *b = &r->ui_boxes[i];
            zc_eng_draw_rect_outline(r->view_ui, w, h, b->x0, b->y0, b->x1, b->y1, 255u, 80u, 220u);
        }
    }

    /* Check UI overlap & frame anomalies + FNV-1a digest */
    for (uint32_t i = 0u; i < r->ui_box_count; i++) {
        for (uint32_t j = i + 1u; j < r->ui_box_count; j++) {
            const ZcEngBBox *a = &r->ui_boxes[i];
            const ZcEngBBox *b = &r->ui_boxes[j];
            if (a->x0 <= b->x1 && a->x1 >= b->x0 && a->y0 <= b->y1 && a->y1 >= b->y0) {
                r->anomalies.ui_overlap = true;
            }
        }
    }
    uint64_t fh = zc_eng_fnv1a_init();
    uint8_t seen_bucket[64];
    memset(seen_bucket, 0, sizeof(seen_bucket));
    uint32_t buckets = 0u;
    for (uint32_t p = 0u; p < pixels; p++) {
        size_t o = (size_t)p * 3u;
        uint8_t cr = r->view_final[o + 0u];
        uint8_t cg = r->view_final[o + 1u];
        uint8_t cb = r->view_final[o + 2u];
        uint32_t bk = (((uint32_t)cr >> 6u) << 4u) | (((uint32_t)cg >> 6u) << 2u) | ((uint32_t)cb >> 6u);
        if (seen_bucket[bk] == 0u) {
            seen_bucket[bk] = 1u;
            buckets++;
        }
    }
    fh = zc_eng_fnv1a_update(fh, r->view_final, (size_t)pixels * 3u);
    r->anomalies.final_fnv1a = fh;
    r->anomalies.unique_color_buckets = buckets;
    r->anomalies.solid_color_frame = (buckets <= 1u);
    r->anomalies.nan_pixel_count = 0u; /* Pure integer Q16.16 renderer: NaN impossible by construction */

    r->stats.frame_total_ns = zc_eng_now_ns() - t_frame0;
}

static inline int zc_eng_write_ppm(const char *path, const uint8_t *rgb, uint32_t w, uint32_t h) {
    if (path == NULL || rgb == NULL || w == 0u || h == 0u) return ZC_ENG_ERR_ARG;
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) return ZC_ENG_ERR_OS;
    fprintf(fp, "P6\n%u %u\n255\n", w, h);
    size_t n = (size_t)w * (size_t)h * 3u;
    size_t wr = fwrite(rgb, 1u, n, fp);
    int rc = fclose(fp);
    return (wr == n && rc == 0) ? ZC_ENG_OK : ZC_ENG_ERR_OS;
}

static inline void zc_eng_compute_diff_metrics(const uint8_t *a, uint32_t aw, uint32_t ah,
                                               const uint8_t *b, uint32_t bw, uint32_t bh,
                                               uint32_t *out_max_delta, double *out_psnr_db) {
    uint32_t max_d = 0u;
    uint64_t sum_sq = 0u;
    uint32_t samples = aw * ah * 3u;
    for (uint32_t y = 0u; y < ah; y++) {
        uint32_t by = (y * bh) / ah;
        for (uint32_t x = 0u; x < aw; x++) {
            uint32_t bx = (x * bw) / aw;
            size_t oa = ((size_t)y * (size_t)aw + (size_t)x) * 3u;
            size_t ob = ((size_t)by * (size_t)bw + (size_t)bx) * 3u;
            for (uint32_t c = 0u; c < 3u; c++) {
                int32_t d = (int32_t)a[oa + c] - (int32_t)b[ob + c];
                uint32_t ad = (uint32_t)(d < 0 ? -d : d);
                if (ad > max_d) max_d = ad;
                sum_sq += (uint64_t)ad * (uint64_t)ad;
            }
        }
    }
    *out_max_delta = max_d;
    if (sum_sq == 0u) {
        *out_psnr_db = 99.99;
    } else {
        double mse = (double)sum_sq / (double)samples;
        *out_psnr_db = 10.0 * log10((255.0 * 255.0) / mse);
    }
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_ENG_VISBUF_H */
