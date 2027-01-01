/*
 * zc_city_25d.h — ZCEngine HD-2D HDR PBR + Mirror Water + Bloom + ACES & Voxel Style Renderer
 *
 * Strictly ISO C11, ZERO malloc/calloc/realloc/free (all buffers carved from ZcEngArena):
 *   - Multi-pass HD-2D pipeline mirroring `shaders/hd2d_*.{vert,frag,comp}`:
 *       1. G-Buffer pass: Albedo (RGB8), Normal Map (XY int8), Roughness/Metallic, Emissive (HDR float)
 *       2. PBR Lighting pass: directional moon/sun + up to 16 dynamic flickering point lights
 *          (torches, flaming arrows, muzzle flash, elite ember eyes) + atmospheric fog & god rays
 *       3. Animated Mirror Water reflection pass (Kingdom: Two Crowns style planar rippled moat)
 *       4. Particle overlay (fireflies on farm side, embers on torches/battlefront)
 *       5. 1/4-res Separable Gaussian Bloom + ACES Filmic Tone Mapping + Vignette + sRGB LUT
 *       6. Crisp 5x7 HUD & floating name badges (drawn post-tonemap so text stays razor sharp)
 *   - Live style switch (`ZC_STYLE_HD2D` Option B vs `ZC_STYLE_VOXEL` Minecraft-inspired daytime)
 *   - Genuine quality tier scaling (`ultra` -> `medium` -> `low` -> `potato`)
 */

#ifndef ZC_CITY_25D_H
#define ZC_CITY_25D_H

#include "zc_city_assets.h"
#include "zc_eng_arena.h"
#include "zc_eng_rendergraph.h"

#include <math.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_CITY_MAX_W 960U
#define ZC_CITY_MAX_H 540U
#define ZC_CITY_MAX_PIXELS (ZC_CITY_MAX_W * ZC_CITY_MAX_H)
#define ZC_CITY_BLOOM_W (ZC_CITY_MAX_W / 4U)
#define ZC_CITY_BLOOM_H (ZC_CITY_MAX_H / 4U)
#define ZC_CITY_BLOOM_PIXELS (ZC_CITY_BLOOM_W * ZC_CITY_BLOOM_H)
#define ZC_CITY_MAX_DRAW_ENTS 384U
#define ZC_CITY_MAX_LIGHTS 16U
#define ZC_CITY_NUM_SLOTS 5

#define ZC_BLD_EMPTY 0
#define ZC_BLD_FARM 1
#define ZC_BLD_LUMBER 2
#define ZC_BLD_QUARRY 3
#define ZC_BLD_BARRACKS 4
#define ZC_BLD_FORGE 5

#define ZC_CITY_ENT_ENEMY 0U
#define ZC_CITY_ENT_ELITE 1U
#define ZC_CITY_ENT_DEFENDER 2U
#define ZC_CITY_ENT_PROJECTILE 3U

#define ZC_STYLE_HD2D 0
#define ZC_STYLE_VOXEL 1

typedef struct ZcCityDrawEnt {
    int32_t x_q16;   /* World X: -10..+12 in Q16.16 */
    int32_t z_q16;   /* Depth lane Z: -1..+1 in Q16.16 (2.5D parallax) */
    int32_t hp;
    int32_t max_hp;
    uint32_t kind;   /* ENEMY, ELITE, DEFENDER, PROJECTILE */
} ZcCityDrawEnt;

typedef struct ZcCityLight {
    float x;
    float y;
    float z_h;
    float radius;
    float r;
    float g;
    float b;
    float intensity;
} ZcCityLight;

typedef struct ZcCityHudState {
    int32_t wave;
    int32_t best_wave;
    int32_t equilibrium_wave;
    int32_t gold;
    int32_t wood;
    int32_t stone;
    int32_t gold_per_sec;
    int32_t wood_per_sec;
    int32_t stone_per_sec;
    int32_t wall_hp;
    int32_t wall_max_hp;
    int32_t farm_lvl;
    int32_t tower_lvl;
    int32_t wall_lvl;
    int32_t army_lvl;
    int32_t enemies_alive;
    int32_t defenders_alive;
    int32_t archers_count;
    int32_t pop_max;
    int32_t auto_recruit;
    int32_t equilibrium_hold;
    int32_t tick;
    int32_t tier;
    int32_t style; /* ZC_STYLE_HD2D or ZC_STYLE_VOXEL */
    int32_t tower_fire_flash;
    int32_t selected_slot;
    int32_t slot_kind[ZC_CITY_NUM_SLOTS];
    int32_t slot_lvl[ZC_CITY_NUM_SLOTS];
} ZcCityHudState;

typedef struct ZcCityRenderer {
    /* G-Buffer (carved from ZcEngArena — ZERO malloc) */
    uint8_t *albedo_rgb;   /* RGB8 */
    int8_t *normal_xy;     /* 2 bytes/px: [-127, 127] */
    uint8_t *rough_metal;  /* 2 bytes/px: R=roughness, G=metallic */
    uint8_t *emissive_rgb; /* RGB8 scaled (4x HDR headroom in lighting pass) */
    /* HDR linear & 1/4-res Bloom ping-pong */
    float *hdr_rgb;
    float *bloom_a;
    float *bloom_b;
    /* Final LDR output */
    uint8_t *fb_rgb;
    uint8_t *filmstrip_rgb; /* 2x4 contact sheet (640x180) */
    uint8_t srgb_lut[4096];
    float lin_lut[256];
    /* Dynamic point lights per frame */
    ZcCityLight lights[ZC_CITY_MAX_LIGHTS];
    uint32_t light_count;
    ZcCityDrawEnt ents[ZC_CITY_MAX_DRAW_ENTS];
    uint32_t ent_count;
    /* Optional mmap-mounted painted HD-2D sprite/background pack (NULL = procedural fallback) */
    const ZcCityAssetPack *assets;
    uint32_t width;
    uint32_t height;
    uint64_t last_frame_ns;
    uint64_t last_fnv1a;
} ZcCityRenderer;

static inline uint32_t zc_city_tier_w(uint32_t tier) {
    switch (tier) {
        case ZC_TIER_ULTRA: return 960u;
        case ZC_TIER_HIGH: return 800u;
        case ZC_TIER_MEDIUM: return 640u;
        case ZC_TIER_LOW: return 480u;
        default: return 320u;
    }
}

static inline uint32_t zc_city_tier_h(uint32_t tier) {
    switch (tier) {
        case ZC_TIER_ULTRA: return 540u;
        case ZC_TIER_HIGH: return 450u;
        case ZC_TIER_MEDIUM: return 360u;
        case ZC_TIER_LOW: return 270u;
        default: return 180u;
    }
}

static inline const char *zc_city_style_name(int32_t style) {
    return (style == ZC_STYLE_VOXEL) ? "VOXEL" : "HD2D";
}

static inline int zc_city_renderer_init(ZcCityRenderer *r, ZcEngArena *arena) {
    if (r == NULL || arena == NULL) return ZC_ENG_ERR_ARG;
    memset(r, 0, sizeof(*r));
    size_t px = ZC_CITY_MAX_PIXELS;
    size_t bp = ZC_CITY_BLOOM_PIXELS;

    r->albedo_rgb = zc_eng_arena_carve(arena, px * 3u, 128u);
    r->normal_xy = (int8_t *)(void *)zc_eng_arena_carve(arena, px * 2u, 128u);
    r->rough_metal = zc_eng_arena_carve(arena, px * 2u, 128u);
    r->emissive_rgb = zc_eng_arena_carve(arena, px * 3u, 128u);
    r->hdr_rgb = (float *)(void *)zc_eng_arena_carve(arena, px * 3u * sizeof(float), 128u);
    r->bloom_a = (float *)(void *)zc_eng_arena_carve(arena, bp * 3u * sizeof(float), 128u);
    r->bloom_b = (float *)(void *)zc_eng_arena_carve(arena, bp * 3u * sizeof(float), 128u);
    r->fb_rgb = zc_eng_arena_carve(arena, px * 3u, 128u);
    r->filmstrip_rgb = zc_eng_arena_carve(arena, 640u * 180u * 3u, 128u);

    if (r->albedo_rgb == NULL || r->normal_xy == NULL || r->rough_metal == NULL ||
        r->emissive_rgb == NULL || r->hdr_rgb == NULL || r->bloom_a == NULL ||
        r->bloom_b == NULL || r->fb_rgb == NULL || r->filmstrip_rgb == NULL) {
        return ZC_ENG_ERR_OOM;
    }

    /* Precompute sRGB <-> Linear LUTs once at boot */
    for (int i = 0; i < 256; i++) {
        float c = (float)i / 255.0f;
        r->lin_lut[i] = powf(c, 2.2f);
    }
    for (int i = 0; i < 4096; i++) {
        float lin = (float)i / 4095.0f;
        float s = powf(lin, 1.0f / 2.2f) * 255.0f + 0.5f;
        if (s < 0.0f) s = 0.0f;
        if (s > 255.0f) s = 255.0f;
        r->srgb_lut[i] = (uint8_t)s;
    }
    return ZC_ENG_OK;
}

/* =========================================================================
 * Deterministic Hashing & G-Buffer Drawing Primitives
 * ========================================================================= */

static inline uint32_t zc_city_hash2d(int32_t x, int32_t y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return h ^ (h >> 16u);
}

static inline uint8_t zc_city_clamp_u8(int32_t v) {
    if (v < 0) return 0u;
    if (v > 255) return 255u;
    return (uint8_t)v;
}

static inline int8_t zc_city_clamp_i8(int32_t v) {
    if (v < -127) return -127;
    if (v > 127) return 127;
    return (int8_t)v;
}

static inline void zc_city_add_light(ZcCityRenderer *r, float x, float y, float z_h,
                                     float radius, float lr, float lg, float lb, float intensity) {
    if (r->light_count >= ZC_CITY_MAX_LIGHTS) return;
    ZcCityLight *l = &r->lights[r->light_count++];
    l->x = x; l->y = y; l->z_h = z_h; l->radius = radius;
    l->r = lr; l->g = lg; l->b = lb; l->intensity = intensity;
}

static inline void zc_gbuf_put(ZcCityRenderer *r, int32_t x, int32_t y,
                               uint8_t ar, uint8_t ag, uint8_t ab,
                               int8_t nx, int8_t ny, uint8_t rough, uint8_t metal,
                               uint8_t er, uint8_t eg, uint8_t eb) {
    if (x < 0 || y < 0 || x >= (int32_t)r->width || y >= (int32_t)r->height) return;
    size_t idx = (size_t)y * (size_t)r->width + (size_t)x;
    size_t o3 = idx * 3u;
    size_t o2 = idx * 2u;
    r->albedo_rgb[o3 + 0u] = ar; r->albedo_rgb[o3 + 1u] = ag; r->albedo_rgb[o3 + 2u] = ab;
    r->normal_xy[o2 + 0u] = nx; r->normal_xy[o2 + 1u] = ny;
    r->rough_metal[o2 + 0u] = rough; r->rough_metal[o2 + 1u] = metal;
    r->emissive_rgb[o3 + 0u] = er; r->emissive_rgb[o3 + 1u] = eg; r->emissive_rgb[o3 + 2u] = eb;
}

static inline void zc_gbuf_fill_rect(ZcCityRenderer *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                     uint8_t ar, uint8_t ag, uint8_t ab,
                                     int8_t nx, int8_t ny, uint8_t rough, uint8_t metal,
                                     uint8_t er, uint8_t eg, uint8_t eb) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= (int32_t)r->width) x1 = (int32_t)r->width - 1;
    if (y1 >= (int32_t)r->height) y1 = (int32_t)r->height - 1;
    if (x1 < x0 || y1 < y0) return;
    for (int32_t y = y0; y <= y1; y++) {
        for (int32_t x = x0; x <= x1; x++) {
            zc_gbuf_put(r, x, y, ar, ag, ab, nx, ny, rough, metal, er, eg, eb);
        }
    }
}

static inline void zc_gbuf_border(ZcCityRenderer *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                  uint8_t ar, uint8_t ag, uint8_t ab, uint8_t rough, uint8_t metal) {
    zc_gbuf_fill_rect(r, x0, y0, x1, y0, ar, ag, ab, 0, -40, rough, metal, 0, 0, 0);
    zc_gbuf_fill_rect(r, x0, y1, x1, y1, ar, ag, ab, 0, 40, rough, metal, 0, 0, 0);
    zc_gbuf_fill_rect(r, x0, y0, x0, y1, ar, ag, ab, -40, 0, rough, metal, 0, 0, 0);
    zc_gbuf_fill_rect(r, x1, y0, x1, y1, ar, ag, ab, 40, 0, rough, metal, 0, 0, 0);
}

static inline void zc_gbuf_circle_emi(ZcCityRenderer *r, int32_t cx, int32_t cy, int32_t rad,
                                      uint8_t ar, uint8_t ag, uint8_t ab,
                                      uint8_t er, uint8_t eg, uint8_t eb) {
    int32_t r2 = rad * rad;
    for (int32_t dy = -rad; dy <= rad; dy++) {
        for (int32_t dx = -rad; dx <= rad; dx++) {
            if (dx * dx + dy * dy <= r2) {
                zc_gbuf_put(r, cx + dx, cy + dy, ar, ag, ab, 0, 0, 200u, 0u, er, eg, eb);
            }
        }
    }
}

/* Stone masonry with REAL normal-mapped mortar joints & bevels! */
static inline void zc_gbuf_stone_bricks(ZcCityRenderer *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                        int32_t bw, int32_t bh, uint8_t br, uint8_t bg, uint8_t bb,
                                        bool is_voxel) {
    if (bw < 4) bw = 4;
    if (bh < 3) bh = 3;
    int32_t sx0 = x0 < 0 ? 0 : x0;
    int32_t sy0 = y0 < 0 ? 0 : y0;
    int32_t sx1 = x1 >= (int32_t)r->width ? (int32_t)r->width - 1 : x1;
    int32_t sy1 = y1 >= (int32_t)r->height ? (int32_t)r->height - 1 : y1;
    for (int32_t y = sy0; y <= sy1; y++) {
        int32_t ly = y - y0;
        int32_t row = ly / bh;
        int32_t ry = ly % bh;
        int32_t roff = (row & 1) ? (bw / 2) : 0;
        for (int32_t x = sx0; x <= sx1; x++) {
            int32_t lx = x - x0 + roff;
            int32_t col = lx / bw;
            int32_t rx = lx % bw;
            if (ry == 0 || rx == 0) {
                /* Recessed mortar groove */
                int8_t nx = (rx == 0) ? -48 : 0;
                int8_t ny = (ry == 0) ? -48 : 0;
                zc_gbuf_put(r, x, y,
                            zc_city_clamp_u8((int32_t)br - (is_voxel ? 28 : 52)),
                            zc_city_clamp_u8((int32_t)bg - (is_voxel ? 28 : 50)),
                            zc_city_clamp_u8((int32_t)bb - (is_voxel ? 26 : 46)),
                            nx, ny, 240u, 0u, 0u, 0u, 0u);
            } else {
                int32_t bvar = (int32_t)(zc_city_hash2d(col, row) & 31u) - 16;
                int32_t grain = is_voxel ? 0 : ((int32_t)(zc_city_hash2d(x, y) & 15u) - 8);
                int8_t nx = (rx == 1) ? -72 : ((rx == bw - 1) ? 72 : (int8_t)(grain * 2));
                int8_t ny = (ry == 1) ? -72 : ((ry == bh - 1) ? 72 : (int8_t)(grain * 2));
                int32_t d = bvar + grain;
                zc_gbuf_put(r, x, y,
                            zc_city_clamp_u8((int32_t)br + d),
                            zc_city_clamp_u8((int32_t)bg + d),
                            zc_city_clamp_u8((int32_t)bb + d),
                            nx, ny, 205u, 16u, 0u, 0u, 0u);
            }
        }
    }
}

/* Horizontal wood planks with normal-mapped seams */
static inline void zc_gbuf_wood(ZcCityRenderer *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                int32_t plank_h, uint8_t br, uint8_t bg, uint8_t bb) {
    if (plank_h < 3) plank_h = 3;
    int32_t sx0 = x0 < 0 ? 0 : x0;
    int32_t sy0 = y0 < 0 ? 0 : y0;
    int32_t sx1 = x1 >= (int32_t)r->width ? (int32_t)r->width - 1 : x1;
    int32_t sy1 = y1 >= (int32_t)r->height ? (int32_t)r->height - 1 : y1;
    for (int32_t y = sy0; y <= sy1; y++) {
        int32_t ly = y - y0;
        int32_t plank = ly / plank_h;
        int32_t ry = ly % plank_h;
        int32_t pvar = (int32_t)(zc_city_hash2d(plank, 91) & 15u) - 8;
        for (int32_t x = sx0; x <= sx1; x++) {
            if (ry == 0) {
                zc_gbuf_put(r, x, y,
                            zc_city_clamp_u8((int32_t)br - 38),
                            zc_city_clamp_u8((int32_t)bg - 30),
                            zc_city_clamp_u8((int32_t)bb - 24),
                            0, -56, 230u, 0u, 0u, 0u, 0u);
            } else {
                int32_t g = (int32_t)(zc_city_hash2d(x / 5, y) & 15u) - 8;
                int8_t ny = (ry == 1) ? -32 : ((ry == plank_h - 1) ? 32 : 0);
                zc_gbuf_put(r, x, y,
                            zc_city_clamp_u8((int32_t)br + pvar + g),
                            zc_city_clamp_u8((int32_t)bg + pvar + g),
                            zc_city_clamp_u8((int32_t)bb + pvar + g),
                            (int8_t)g, ny, 210u, 0u, 0u, 0u, 0u);
            }
        }
    }
}

/* Extruded 2.5D pitched shingled roof with angled roof normals */
static inline void zc_gbuf_roof(ZcCityRenderer *r, int32_t x0, int32_t base_y, int32_t rw, int32_t rh,
                                int32_t depth, uint8_t rr, uint8_t rg, uint8_t rb) {
    if (rh < 2) rh = 2;
    for (int32_t dy = 0; dy < rh; dy++) {
        int32_t y = base_y - dy;
        int32_t inset = (dy * (rw / 2)) / rh;
        int32_t lx = x0 + inset;
        int32_t rx = x0 + rw - inset;
        int32_t sh = ((dy % 4) == 0) ? -30 : (((dy / 4) & 1) ? 10 : 0);
        int8_t ny = ((dy % 4) == 0) ? -80 : -36;
        zc_gbuf_fill_rect(r, lx, y, rx, y,
                          zc_city_clamp_u8((int32_t)rr + sh),
                          zc_city_clamp_u8((int32_t)rg + sh),
                          zc_city_clamp_u8((int32_t)rb + sh),
                          -24, ny, 165u, 28u, 0u, 0u, 0u);
        for (int32_t d = 1; d <= depth; d++) {
            zc_gbuf_put(r, rx + d, y - d / 2,
                        zc_city_clamp_u8((int32_t)rr * 165 / 256 + sh / 2),
                        zc_city_clamp_u8((int32_t)rg * 165 / 256 + sh / 2),
                        zc_city_clamp_u8((int32_t)rb * 165 / 256 + sh / 2),
                        68, -42, 180u, 24u, 0u, 0u, 0u);
        }
    }
}

/* Flickering emissive torch + live dynamic HDR point light */
static inline void zc_gbuf_torch(ZcCityRenderer *r, int32_t x, int32_t y, int32_t tick,
                                 int32_t seed, float radius, bool is_voxel) {
    /* Bracket & wood stick */
    zc_gbuf_fill_rect(r, x - 1, y, x + 1, y + 6, 98u, 66u, 36u, 0, 0, 220u, 0u, 0u, 0u, 0u);
    int32_t flk = ((tick / 3 + seed) & 3);
    int32_t fh = 3 + (flk & 1);
    zc_gbuf_fill_rect(r, x - 2, y - fh, x + 2, y, 255u, 152u, 44u, 0, 0, 128u, 0u, 255u, 138u, 32u);
    zc_gbuf_put(r, x, y - 2, 255u, 244u, 168u, 0, 0, 128u, 0u, 255u, 240u, 152u);
    if (!is_voxel) {
        float power = 1.65f + 0.14f * (float)(flk - 1);
        zc_city_add_light(r, (float)x, (float)(y - 2), 46.0f, radius, 1.0f, 0.56f, 0.18f, power);
    }
}

/* =========================================================================
 * LDR Post-Tonemap Drawing (Crisp 5x7 Font & Floating Badges)
 * ========================================================================= */

static inline void zc_ldr_fill_rect(uint8_t *fb, uint32_t w, uint32_t h,
                                    int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                    uint8_t r, uint8_t g, uint8_t b) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= (int32_t)w) x1 = (int32_t)w - 1;
    if (y1 >= (int32_t)h) y1 = (int32_t)h - 1;
    if (x1 < x0 || y1 < y0) return;
    for (int32_t y = y0; y <= y1; y++) {
        for (int32_t x = x0; x <= x1; x++) {
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            fb[o + 0u] = r; fb[o + 1u] = g; fb[o + 2u] = b;
        }
    }
}

static inline void zc_ldr_fill_rect_alpha(uint8_t *fb, uint32_t w, uint32_t h,
                                          int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                          uint8_t r, uint8_t g, uint8_t b, uint32_t alpha256) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= (int32_t)w) x1 = (int32_t)w - 1;
    if (y1 >= (int32_t)h) y1 = (int32_t)h - 1;
    if (x1 < x0 || y1 < y0) return;
    uint32_t inv = 256u - alpha256;
    for (int32_t y = y0; y <= y1; y++) {
        for (int32_t x = x0; x <= x1; x++) {
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            fb[o + 0u] = (uint8_t)(((uint32_t)fb[o + 0u] * inv + (uint32_t)r * alpha256) >> 8u);
            fb[o + 1u] = (uint8_t)(((uint32_t)fb[o + 1u] * inv + (uint32_t)g * alpha256) >> 8u);
            fb[o + 2u] = (uint8_t)(((uint32_t)fb[o + 2u] * inv + (uint32_t)b * alpha256) >> 8u);
        }
    }
}

static inline void zc_ldr_border(uint8_t *fb, uint32_t w, uint32_t h,
                                 int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                 uint8_t r, uint8_t g, uint8_t b) {
    zc_ldr_fill_rect(fb, w, h, x0, y0, x1, y0, r, g, b);
    zc_ldr_fill_rect(fb, w, h, x0, y1, x1, y1, r, g, b);
    zc_ldr_fill_rect(fb, w, h, x0, y0, x0, y1, r, g, b);
    zc_ldr_fill_rect(fb, w, h, x1, y0, x1, y1, r, g, b);
}

static inline void zc_city_glyph_5x7(char c, uint8_t rows[7]) {
    static const uint8_t blank[7] = {0, 0, 0, 0, 0, 0, 0};
    static const uint8_t digits[10][7] = {
        {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},
        {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
        {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},
        {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
        {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},
        {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
        {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
        {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},
        {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
    };
    static const uint8_t letters[26][7] = {
        {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
        {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},
        {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},
        {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C},
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
        {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F},
        {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
        {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},
        {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C},
        {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},
        {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
        {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11},
        {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11},
        {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
        {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},
        {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D},
        {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
        {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E},
        {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},
        {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11},
        {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},
        {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04},
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F},
    };
    const uint8_t *src = blank;
    static const uint8_t g_colon[7] = {0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00};
    static const uint8_t g_slash[7] = {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10};
    static const uint8_t g_plus[7]  = {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00};
    static const uint8_t g_minus[7] = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
    static const uint8_t g_lbr[7]   = {0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E};
    static const uint8_t g_rbr[7]   = {0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E};
    static const uint8_t g_dot[7]   = {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C};
    static const uint8_t g_lpar[7]  = {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02};
    static const uint8_t g_rpar[7]  = {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08};
    static const uint8_t g_lt[7]    = {0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02};
    static const uint8_t g_gt[7]    = {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08};

    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c >= '0' && c <= '9') src = digits[c - '0'];
    else if (c >= 'A' && c <= 'Z') src = letters[c - 'A'];
    else if (c == ':') src = g_colon;
    else if (c == '/') src = g_slash;
    else if (c == '+') src = g_plus;
    else if (c == '-') src = g_minus;
    else if (c == '[') src = g_lbr;
    else if (c == ']') src = g_rbr;
    else if (c == '.') src = g_dot;
    else if (c == '(') src = g_lpar;
    else if (c == ')') src = g_rpar;
    else if (c == '<') src = g_lt;
    else if (c == '>') src = g_gt;
    memcpy(rows, src, 7u);
}

static inline int32_t zc_city_text_width(const char *s, int32_t scale) {
    int32_t len = (int32_t)strlen(s);
    return (len > 0) ? (len * 6 * scale - scale) : 0;
}

static inline void zc_city_draw_text(uint8_t *fb, uint32_t w, uint32_t h,
                                     int32_t x, int32_t y, int32_t scale,
                                     const char *s, uint8_t r, uint8_t g, uint8_t b) {
    int32_t cx = x;
    uint8_t rows[7];
    for (size_t i = 0u; s[i] != '\0'; i++) {
        zc_city_glyph_5x7(s[i], rows);
        for (int32_t row = 0; row < 7; row++) {
            uint8_t mask = rows[row];
            for (int32_t col = 0; col < 5; col++) {
                if (((mask >> (4 - col)) & 1u) != 0u) {
                    zc_ldr_fill_rect(fb, w, h,
                                     cx + col * scale, y + row * scale,
                                     cx + (col + 1) * scale - 1, y + (row + 1) * scale - 1,
                                     r, g, b);
                }
            }
        }
        cx += 6 * scale;
    }
}

static inline void zc_city_draw_badge(uint8_t *fb, uint32_t w, uint32_t h,
                                      int32_t center_x, int32_t bottom_y,
                                      const char *text,
                                      uint8_t tr, uint8_t tg, uint8_t tb,
                                      uint8_t br, uint8_t bg, uint8_t bb) {
    int32_t tw = zc_city_text_width(text, 1);
    int32_t x0 = center_x - tw / 2 - 4;
    int32_t x1 = center_x + tw / 2 + 4;
    int32_t y1 = bottom_y;
    int32_t y0 = y1 - 11;
    if (x0 < 2) { int32_t dx = 2 - x0; x0 += dx; x1 += dx; }
    if (x1 >= (int32_t)w - 2) { int32_t dx = x1 - ((int32_t)w - 3); x0 -= dx; x1 -= dx; }
    if (y0 < 24) { int32_t dy = 24 - y0; y0 += dy; y1 += dy; }
    zc_ldr_fill_rect_alpha(fb, w, h, x0, y0, x1, y1, 8u, 12u, 22u, 212u);
    zc_ldr_border(fb, w, h, x0, y0, x1, y1, br, bg, bb);
    zc_city_draw_text(fb, w, h, x0 + 4, y0 + 2, 1, text, tr, tg, tb);
}

static inline int32_t zc_city_world_to_sx(int32_t x_q16, uint32_t w) {
    int64_t num = ((int64_t)x_q16 + 10LL * 65536LL) * (int64_t)w;
    return (int32_t)(num / (22LL * 65536LL));
}

static inline int32_t zc_city_depth_to_sy(int32_t z_q16, uint32_t h) {
    int32_t lane_top = (int32_t)(h * 64u / 100u);
    int32_t lane_h = (int32_t)(h * 14u / 100u);
    int64_t t = ((int64_t)z_q16 + 65536LL) * (int64_t)lane_h / (2LL * 65536LL);
    return lane_top + (int32_t)t;
}

/* =========================================================================
 * Detailed 2.5D Units into G-Buffer (Metallic Armor, Flaming Arrows, Elites)
 * ========================================================================= */

static inline void zc_gbuf_draw_unit(ZcCityRenderer *r, const ZcCityDrawEnt *e,
                                     int32_t unit, int32_t tick, bool is_voxel) {
    int32_t sx = zc_city_world_to_sx(e->x_q16, r->width);
    int32_t sy = zc_city_depth_to_sy(e->z_q16, r->height);

    if (e->kind == ZC_CITY_ENT_PROJECTILE) {
        int32_t py = sy - unit * 2;
        /* Flaming arrow tip with strong HDR emissive + dynamic moving light! */
        zc_gbuf_fill_rect(r, sx - 12, py, sx - 4, py, 255u, 180u, 64u, 0, 0, 128u, 0u, 220u, 140u, 40u);
        zc_gbuf_fill_rect(r, sx - 6, py, sx + 5, py + 1, 158u, 108u, 52u, 0, -24, 210u, 0u, 0u, 0u, 0u);
        zc_gbuf_fill_rect(r, sx + 5, py - 2, sx + 8, py + 3, 255u, 224u, 112u, 20, 0, 80u, 180u, 255u, 200u, 68u);
        zc_gbuf_fill_rect(r, sx - 8, py - 2, sx - 6, py - 1, 240u, 244u, 252u, 0, 0, 200u, 0u, 0u, 0u, 0u);
        zc_gbuf_fill_rect(r, sx - 8, py + 2, sx - 6, py + 3, 240u, 244u, 252u, 0, 0, 200u, 0u, 0u, 0u, 0u);
        if (!is_voxel) {
            zc_city_add_light(r, (float)(sx + 6), (float)py, 32.0f, 92.0f, 1.0f, 0.68f, 0.24f, 1.35f);
        }
        return;
    }

    int32_t stride = ((tick / 4 + sx) & 1) ? 2 : -2;
    int32_t sc = (e->kind == ZC_CITY_ENT_ELITE) ? (unit * 3 / 2) : unit;
    if (sc < 6) sc = 6;

    if (e->kind == ZC_CITY_ENT_DEFENDER) {
        int32_t leg_h = sc * 2 / 3;
        int32_t body_y = sy - leg_h - sc;
        int32_t head_y = body_y - sc * 3 / 4;
        /* Legs */
        zc_gbuf_fill_rect(r, sx - sc / 3 + stride, sy - leg_h, sx - 1 + stride, sy, 48u, 58u, 76u, -20, 0, 150u, 140u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx + 1 - stride, sy - leg_h, sx + sc / 3 - stride, sy, 58u, 70u, 92u, 20, 0, 150u, 140u, 0, 0, 0);
        /* Glossy blue/steel armor cuirass */
        zc_gbuf_fill_rect(r, sx - sc / 2, body_y, sx + sc / 2, body_y + sc, 48u, 128u, 212u, 0, -24, 92u, 195u, 0, 0, 0);
        zc_gbuf_border(r, sx - sc / 2, body_y, sx + sc / 2, body_y + sc, 158u, 198u, 242u, 72u, 220u);
        /* Gold belt */
        zc_gbuf_fill_rect(r, sx - sc / 2, body_y + sc - 3, sx + sc / 2, body_y + sc - 1, 228u, 190u, 72u, 0, 0, 64u, 235u, 0, 0, 0);
        /* Polished steel helm + plume */
        zc_gbuf_fill_rect(r, sx - sc / 3, head_y, sx + sc / 3, body_y, 196u, 208u, 224u, 24, -40, 56u, 238u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx, head_y + 3, sx + sc / 3, head_y + 5, 22u, 32u, 48u, 0, 0, 180u, 0u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx - sc / 3 - 2, head_y - 4, sx + 2, head_y, 64u, 198u, 255u, 0, -32, 180u, 0u, 20u, 72u, 110u);
        /* Shield with metallic trim */
        zc_gbuf_fill_rect(r, sx + sc / 4, body_y + 1, sx + sc * 3 / 4, body_y + sc, 32u, 86u, 168u, 36, 0, 110u, 160u, 0, 0, 0);
        zc_gbuf_border(r, sx + sc / 4, body_y + 1, sx + sc * 3 / 4, body_y + sc, 224u, 236u, 250u, 58u, 240u);
        zc_gbuf_fill_rect(r, sx + sc / 2, body_y + 3, sx + sc / 2 + 1, body_y + sc - 2, 244u, 250u, 255u, 40, 0, 60u, 240u, 0, 0, 0);
        /* Gleaming steel blade */
        zc_gbuf_fill_rect(r, sx + sc * 3 / 4, body_y - sc, sx + sc * 3 / 4 + 2, body_y + 2, 224u, 236u, 252u, 48, -32, 32u, 250u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx + sc * 3 / 4 - 2, body_y + 1, sx + sc * 3 / 4 + 4, body_y + 3, 232u, 192u, 76u, 0, 0, 64u, 240u, 0, 0, 0);
    } else if (e->kind == ZC_CITY_ENT_ELITE) {
        int32_t leg_h = sc * 2 / 3;
        int32_t body_y = sy - leg_h - sc * 5 / 4;
        int32_t head_y = body_y - sc * 2 / 3;
        zc_gbuf_fill_rect(r, sx - sc / 2 - stride, sy - leg_h, sx - 2 - stride, sy, 68u, 44u, 36u, -24, 0, 140u, 150u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx + 2 + stride, sy - leg_h, sx + sc / 2 + stride, sy, 56u, 36u, 30u, 24, 0, 140u, 150u, 0, 0, 0);
        /* Heavy bronze plate with glowing ember core cracks */
        zc_gbuf_fill_rect(r, sx - sc * 2 / 3, body_y, sx + sc * 2 / 3, body_y + sc * 5 / 4, 188u, 88u, 34u, 0, -28, 92u, 200u, 0, 0, 0);
        zc_gbuf_border(r, sx - sc * 2 / 3, body_y, sx + sc * 2 / 3, body_y + sc * 5 / 4, 248u, 172u, 68u, 64u, 235u);
        zc_gbuf_fill_rect(r, sx - 3, body_y + 6, sx + 3, body_y + 12, 255u, 142u, 32u, 0, 0, 128u, 0u, 255u, 120u, 24u);
        /* Spiked pauldrons */
        zc_gbuf_fill_rect(r, sx - sc, body_y - 3, sx - sc / 3, body_y + 8, 96u, 52u, 36u, -40, -24, 110u, 190u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx + sc / 3, body_y - 3, sx + sc, body_y + 8, 96u, 52u, 36u, 40, -24, 110u, 190u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx - sc + 1, body_y - 8, sx - sc + 4, body_y - 3, 224u, 228u, 236u, -30, -30, 56u, 240u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx + sc - 4, body_y - 8, sx + sc - 1, body_y - 3, 224u, 228u, 236u, 30, -30, 56u, 240u, 0, 0, 0);
        /* Horned iron helm + fiery HDR eyes + dynamic light */
        zc_gbuf_fill_rect(r, sx - sc / 2, head_y, sx + sc / 2, body_y, 76u, 48u, 44u, 0, -40, 88u, 210u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx - sc / 2 + 2, head_y + 4, sx - sc / 2 + 7, head_y + 7, 255u, 228u, 72u, 0, 0, 128u, 0u, 255u, 212u, 56u);
        zc_gbuf_fill_rect(r, sx - sc / 2 - 4, head_y - 6, sx - sc / 2, head_y + 2, 232u, 222u, 198u, -30, -30, 160u, 0u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx + sc / 2, head_y - 6, sx + sc / 2 + 4, head_y + 2, 232u, 222u, 198u, 30, -30, 160u, 0u, 0, 0, 0);
        /* Siege hammer */
        zc_gbuf_fill_rect(r, sx - sc - 2, body_y - sc / 2, sx - sc + 1, body_y + sc, 132u, 88u, 48u, -24, 0, 210u, 0u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx - sc - 8, body_y - sc / 2 - 4, sx - sc + 6, body_y - sc / 2 + 6, 158u, 166u, 184u, -48, -24, 68u, 235u, 0, 0, 0);
        if (!is_voxel) {
            zc_city_add_light(r, (float)sx, (float)(body_y + 8), 38.0f, 110.0f, 1.0f, 0.36f, 0.12f, 1.25f);
        }
    } else {
        int32_t leg_h = sc * 2 / 3;
        int32_t body_y = sy - leg_h - sc;
        int32_t head_y = body_y - sc * 3 / 4;
        zc_gbuf_fill_rect(r, sx - sc / 3 - stride, sy - leg_h, sx - 1 - stride, sy, 58u, 36u, 36u, -20, 0, 220u, 0u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx + 1 + stride, sy - leg_h, sx + sc / 3 + stride, sy, 48u, 30u, 32u, 20, 0, 220u, 0u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx - sc / 2, body_y, sx + sc / 2, body_y + sc, 192u, 44u, 52u, 0, -24, 185u, 24u, 0, 0, 0);
        zc_gbuf_border(r, sx - sc / 2, body_y, sx + sc / 2, body_y + sc, 118u, 22u, 30u, 200u, 0u);
        zc_gbuf_fill_rect(r, sx - sc / 2, body_y + sc / 2, sx + sc / 2, body_y + sc / 2 + 2, 74u, 48u, 34u, 0, 0, 220u, 0u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx - sc / 3, head_y, sx + sc / 3, body_y, 82u, 74u, 86u, -24, -40, 88u, 200u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx - sc / 3 + 1, head_y + 3, sx - sc / 3 + 4, head_y + 5, 255u, 212u, 64u, 0, 0, 128u, 0u, 255u, 188u, 44u);
        zc_gbuf_fill_rect(r, sx - 1, head_y - 4, sx + 1, head_y, 214u, 216u, 228u, 0, -40, 60u, 235u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx - sc * 3 / 4, body_y - sc / 2, sx - sc * 3 / 4 + 2, body_y + sc / 2, 128u, 82u, 44u, 0, 0, 220u, 0u, 0, 0, 0);
        zc_gbuf_fill_rect(r, sx - sc * 3 / 4 - 5, body_y - sc / 2, sx - sc * 3 / 4, body_y - sc / 2 + 7, 212u, 222u, 238u, -56, -24, 48u, 245u, 0, 0, 0);
    }
}

/* =========================================================================
 * 5 Buildable City Plots Inside the Wall (Left Side Economy)
 * ========================================================================= */

static inline int32_t zc_city_plot_cx(int32_t idx, uint32_t w) {
    /* Evenly distribute 5 plots across left city district x in [-8.7 .. -1.9] */
    int32_t world_x = -570000 + idx * 108000;
    return zc_city_world_to_sx(world_x, w);
}

static inline void zc_gbuf_draw_city_plot(ZcCityRenderer *r, int32_t cx, int32_t base_y,
                                          int32_t unit, int32_t kind, int32_t lvl,
                                          int32_t tick, bool is_voxel) {
    int32_t bw = unit * 3 + 4;
    int32_t x0 = cx - bw / 2;
    int32_t extra = (lvl > 4 ? 3 : (lvl > 0 ? lvl - 1 : 0)) * (unit / 4);

    if (kind == ZC_BLD_EMPTY) {
        /* Cleared dirt pad with 4 wooden corner stakes ready to build */
        zc_gbuf_wood(r, x0 + 2, base_y - 6, x0 + bw - 2, base_y + 2, 4, 118u, 96u, 62u);
        zc_gbuf_fill_rect(r, x0 + 4, base_y - 16, x0 + 7, base_y, 136u, 96u, 56u, 0, 0, 210u, 0u, 0, 0, 0);
        zc_gbuf_fill_rect(r, x0 + bw - 7, base_y - 16, x0 + bw - 4, base_y, 136u, 96u, 56u, 0, 0, 210u, 0u, 0, 0, 0);
        return;
    }

    if (kind == ZC_BLD_FARM) {
        /* Wooden barn + shingled red roof + animated golden wheat plot right in front */
        int32_t bh = unit * 2 + extra;
        int32_t top = base_y - bh;
        zc_gbuf_wood(r, x0 + 2, top, x0 + bw - 2, base_y, 5, 162u, 74u, 52u);
        zc_gbuf_roof(r, x0 - 2, top, bw + 4, unit + 4, unit / 2, 182u, 56u, 44u);
        zc_gbuf_fill_rect(r, cx - 5, base_y - unit, cx + 5, base_y, 68u, 42u, 28u, 0, 0, 230u, 0u, 0, 0, 0);
        zc_gbuf_torch(r, x0 + 6, top + 6, tick, 11, 108.0f, is_voxel);
        /* Waving golden wheat field right below road curb (computed separately below) */
        return;
    }

    if (kind == ZC_BLD_LUMBER) {
        /* Timber sawmill + green roof + stacked cut logs + spinning saw glint */
        int32_t bh = unit * 2 + extra;
        int32_t top = base_y - bh;
        zc_gbuf_wood(r, x0, top, x0 + bw, base_y, 5, 128u, 92u, 54u);
        zc_gbuf_roof(r, x0 - 3, top, bw + 6, unit + 2, unit / 2, 68u, 118u, 62u);
        /* Stacked logs in front */
        for (int32_t row = 0; row < 2; row++) {
            for (int32_t l = 0; l < 3 - row; l++) {
                int32_t lx = x0 + 6 + l * 10 + row * 5;
                int32_t ly = base_y - 4 - row * 6;
                zc_gbuf_circle_emi(r, lx, ly, 4, 184u, 134u, 82u, 0, 0, 0);
                zc_gbuf_circle_emi(r, lx, ly, 2, 138u, 92u, 48u, 0, 0, 0);
            }
        }
        /* Metallic sawblade */
        zc_gbuf_circle_emi(r, x0 + bw - 8, base_y - 10, 5, 198u, 208u, 224u, 24, 28, 36);
        zc_gbuf_torch(r, x0 + 4, top + 6, tick, 23, 100.0f, is_voxel);
        return;
    }

    if (kind == ZC_BLD_QUARRY) {
        /* Stone masonry workshop + crane beam + stacked dressed stone blocks */
        int32_t bh = unit * 2 + extra;
        int32_t top = base_y - bh;
        zc_gbuf_stone_bricks(r, x0, top, x0 + bw, base_y, unit, 6, 128u, 134u, 146u, is_voxel);
        zc_gbuf_stone_bricks(r, x0 + 2, top - 6, x0 + bw - 2, top, 8, 4, 148u, 154u, 166u, is_voxel);
        /* Wooden crane arm rising above quarry */
        zc_gbuf_fill_rect(r, cx + 6, top - unit - 8, cx + 9, top, 124u, 86u, 48u, 0, 0, 210u, 0u, 0, 0, 0);
        zc_gbuf_fill_rect(r, cx - 8, top - unit - 8, cx + 10, top - unit - 5, 138u, 98u, 56u, 0, 0, 210u, 0u, 0, 0, 0);
        zc_gbuf_fill_rect(r, cx - 7, top - unit - 5, cx - 6, top - 6, 180u, 184u, 192u, 0, 0, 120u, 180u, 0, 0, 0);
        /* Cut stone pile */
        zc_gbuf_stone_bricks(r, x0 + 4, base_y - 10, x0 + 24, base_y, 9, 5, 166u, 174u, 188u, is_voxel);
        zc_gbuf_torch(r, x0 + bw - 6, top + 6, tick, 37, 108.0f, is_voxel);
        return;
    }

    if (kind == ZC_BLD_BARRACKS) {
        /* Stone base + half-timbered upper + blue pitched roof + shield crest */
        int32_t bh = unit * 3 + extra;
        int32_t top = base_y - bh;
        zc_gbuf_stone_bricks(r, x0, base_y - unit, x0 + bw, base_y, unit, 6, 134u, 140u, 152u, is_voxel);
        zc_gbuf_wood(r, x0, top, x0 + bw, base_y - unit, 6, 198u, 184u, 156u);
        zc_gbuf_border(r, x0, top, x0 + bw, base_y - unit, 84u, 56u, 36u, 210u, 0u);
        zc_gbuf_roof(r, x0 - 4, top, bw + 8, unit + unit / 2, unit / 2, 52u, 108u, 188u);
        zc_gbuf_fill_rect(r, cx - 5, top + 4, cx + 5, top + 14, 52u, 136u, 236u, 0, -24, 90u, 180u, 0, 0, 0);
        zc_gbuf_border(r, cx - 5, top + 4, cx + 5, top + 14, 224u, 236u, 250u, 64u, 235u);
        zc_gbuf_wood(r, cx - 6, base_y - unit + 2, cx + 6, base_y, 5, 92u, 58u, 34u);
        zc_gbuf_torch(r, x0 + bw - 5, base_y - unit - 2, tick, 43, 128.0f, is_voxel);
        return;
    }

    if (kind == ZC_BLD_FORGE) {
        /* Dark masonry smithy + chimney + blazing HDR furnace hearth + metallic anvil */
        int32_t bh = unit * 2 + unit / 2 + extra;
        int32_t top = base_y - bh;
        zc_gbuf_stone_bricks(r, x0, top, x0 + bw, base_y, unit, 6, 86u, 82u, 94u, is_voxel);
        /* Chimney */
        zc_gbuf_stone_bricks(r, x0 + bw - 14, top - unit - 6, x0 + bw - 2, top, 6, 5, 72u, 68u, 78u, is_voxel);
        /* Glowing forge furnace arch */
        int32_t flk = ((tick / 3) & 3);
        zc_gbuf_fill_rect(r, cx - 9, base_y - 16, cx + 9, base_y - 2, 255u, 118u, 28u, 0, 0, 120u, 0u, 255u, 128u, 24u);
        zc_gbuf_fill_rect(r, cx - 5, base_y - 12 - (flk & 1), cx + 5, base_y - 2, 255u, 236u, 112u, 0, 0, 120u, 0u, 255u, 224u, 84u);
        /* Steel anvil */
        zc_gbuf_fill_rect(r, x0 + 4, base_y - 7, x0 + 16, base_y - 4, 154u, 164u, 184u, 0, -40, 48u, 240u, 0, 0, 0);
        zc_gbuf_fill_rect(r, x0 + 7, base_y - 4, x0 + 13, base_y, 112u, 118u, 134u, 0, 0, 72u, 230u, 0, 0, 0);
        if (!is_voxel) {
            zc_city_add_light(r, (float)cx, (float)(base_y - 10), 42.0f, 160.0f, 1.0f, 0.45f, 0.12f, 2.0f + 0.18f * (float)flk);
        }
        return;
    }
}

/* Archer perched on the wall battlements facing RIGHT -> firing flaming arrows */
static inline void zc_gbuf_draw_wall_archer(ZcCityRenderer *r, int32_t ax, int32_t foot_y,
                                            int32_t unit, bool firing, bool is_voxel) {
    int32_t sc = unit * 4 / 5;
    if (sc < 6) sc = 6;
    int32_t body_y = foot_y - sc - sc / 2;
    int32_t head_y = body_y - sc * 2 / 3;
    zc_gbuf_fill_rect(r, ax - 3, foot_y - sc / 2, ax + 3, foot_y, 44u, 52u, 62u, 0, 0, 200u, 0u, 0, 0, 0);
    zc_gbuf_fill_rect(r, ax - 4, body_y, ax + 4, body_y + sc, 48u, 148u, 88u, 0, -24, 175u, 40u, 0, 0, 0);
    zc_gbuf_fill_rect(r, ax - 3, head_y, ax + 3, body_y, 198u, 186u, 164u, 0, -32, 160u, 80u, 0, 0, 0);
    /* Green archer hood */
    zc_gbuf_fill_rect(r, ax - 4, head_y - 2, ax + 3, head_y + 2, 36u, 128u, 72u, 0, -40, 190u, 0u, 0, 0, 0);
    /* Wooden bow facing right */
    zc_gbuf_fill_rect(r, ax + 5, body_y - 2, ax + 7, body_y + sc - 1, 164u, 112u, 58u, 24, 0, 200u, 0u, 0, 0, 0);
    if (firing) {
        zc_gbuf_put(r, ax + 10, body_y + 2, 255u, 232u, 112u, 0, 0, 128u, 0u, 255u, 212u, 72u);
        if (!is_voxel) {
            zc_city_add_light(r, (float)(ax + 10), (float)(body_y + 2), 36.0f, 80.0f, 1.0f, 0.72f, 0.25f, 1.15f);
        }
    }
}

/* =========================================================================
 * Painted HD-2D Asset Pack Blitters (mmap G-Buffer: 7 B/px + Sobel Normals)
 * ========================================================================= */

static inline bool zc_city_blit_bg_asset(ZcCityRenderer *r, uint32_t asset_id) {
    const ZcCityAssetEntry *e = zc_city_assets_find(r->assets, asset_id);
    if (e == NULL || e->w == 0u || e->h == 0u) return false;
    const uint8_t *src = r->assets->mapped + e->off;
    uint32_t w = r->width, h = r->height;
    for (uint32_t y = 0u; y < h; y++) {
        uint32_t sy = (y * e->h) / h;
        const uint8_t *row = src + (size_t)sy * (size_t)e->w * 7u;
        for (uint32_t x = 0u; x < w; x++) {
            uint32_t sx = (x * e->w) / w;
            const uint8_t *p = row + (size_t)sx * 7u;
            uint8_t meta = p[6];
            uint8_t emi_k = (uint8_t)((meta >> 4u) & 0x0Fu);
            uint8_t met_k = (uint8_t)(meta & 0x0Fu);
            /* Base emissive boost for moon/stars in the painted twilight sky */
            uint8_t er = (uint8_t)(emi_k > 0u ? ((uint32_t)p[0] * (uint32_t)(emi_k + 4u) / 16u) : (p[0] >> 2u));
            uint8_t eg = (uint8_t)(emi_k > 0u ? ((uint32_t)p[1] * (uint32_t)(emi_k + 4u) / 16u) : (p[1] >> 2u));
            uint8_t eb = (uint8_t)(emi_k > 0u ? ((uint32_t)p[2] * (uint32_t)(emi_k + 4u) / 16u) : (p[2] >> 2u));
            int8_t nx = (int8_t)p[4];
            int8_t ny = (int8_t)p[5];
            zc_gbuf_put(r, (int32_t)x, (int32_t)y, p[0], p[1], p[2],
                        nx, ny, (uint8_t)(230u - met_k * 10u), (uint8_t)(met_k * 17u), er, eg, eb);
        }
    }
    return true;
}

static inline bool zc_city_blit_sprite_asset(ZcCityRenderer *r, uint32_t asset_id,
                                             int32_t center_x, int32_t foot_y,
                                             int32_t target_h, bool contact_shadow) {
    const ZcCityAssetEntry *e = zc_city_assets_find(r->assets, asset_id);
    if (e == NULL || e->w == 0u || e->h == 0u || target_h <= 2) return false;
    int32_t dw = (int32_t)(((int64_t)e->w * (int64_t)target_h) / (int64_t)e->h);
    if (dw < 2) dw = 2;
    int32_t x0 = center_x - dw / 2;
    int32_t y0 = foot_y - target_h;
    const uint8_t *src = r->assets->mapped + e->off;

    /* Soft contact shadow oval right under feet/foundation */
    if (contact_shadow) {
        int32_t sh_y0 = foot_y - 3;
        int32_t sh_y1 = foot_y + 4;
        int32_t sh_x0 = x0 + dw / 8;
        int32_t sh_x1 = x0 + dw - dw / 8;
        if (sh_x0 < 0) sh_x0 = 0;
        if (sh_y0 < 0) sh_y0 = 0;
        if (sh_x1 >= (int32_t)r->width) sh_x1 = (int32_t)r->width - 1;
        if (sh_y1 >= (int32_t)r->height) sh_y1 = (int32_t)r->height - 1;
        for (int32_t y = sh_y0; y <= sh_y1; y++) {
            for (int32_t x = sh_x0; x <= sh_x1; x++) {
                size_t o3 = ((size_t)y * (size_t)r->width + (size_t)x) * 3u;
                r->albedo_rgb[o3 + 0u] = (uint8_t)(r->albedo_rgb[o3 + 0u] >> 1u);
                r->albedo_rgb[o3 + 1u] = (uint8_t)(r->albedo_rgb[o3 + 1u] >> 1u);
                r->albedo_rgb[o3 + 2u] = (uint8_t)(r->albedo_rgb[o3 + 2u] >> 1u);
            }
        }
    }

    int32_t cy0 = y0 < 0 ? 0 : y0;
    int32_t cy1 = (y0 + target_h) > (int32_t)r->height ? (int32_t)r->height : (y0 + target_h);
    int32_t cx0 = x0 < 0 ? 0 : x0;
    int32_t cx1 = (x0 + dw) > (int32_t)r->width ? (int32_t)r->width : (x0 + dw);
    for (int32_t y = cy0; y < cy1; y++) {
        uint32_t sy = (uint32_t)(((int64_t)(y - y0) * (int64_t)e->h) / (int64_t)target_h);
        if (sy >= e->h) sy = e->h - 1u;
        const uint8_t *row = src + (size_t)sy * (size_t)e->w * 7u;
        for (int32_t x = cx0; x < cx1; x++) {
            uint32_t sx = (uint32_t)(((int64_t)(x - x0) * (int64_t)e->w) / (int64_t)dw);
            if (sx >= e->w) sx = e->w - 1u;
            const uint8_t *p = row + (size_t)sx * 7u;
            uint8_t a = p[3];
            if (a < 28u) continue;
            uint8_t meta = p[6];
            uint8_t emi_k = (uint8_t)((meta >> 4u) & 0x0Fu);
            uint8_t met_k = (uint8_t)(meta & 0x0Fu);
            uint8_t er = (uint8_t)((uint32_t)p[0] * (uint32_t)emi_k / 15u);
            uint8_t eg = (uint8_t)((uint32_t)p[1] * (uint32_t)emi_k / 15u);
            uint8_t eb = (uint8_t)((uint32_t)p[2] * (uint32_t)emi_k / 15u);
            if (a >= 215u) {
                zc_gbuf_put(r, x, y, p[0], p[1], p[2],
                            (int8_t)p[4], (int8_t)p[5],
                            (uint8_t)(210u - met_k * 10u), (uint8_t)(met_k * 17u),
                            er, eg, eb);
            } else {
                /* Soft anti-aliased edge blend */
                size_t idx = (size_t)y * (size_t)r->width + (size_t)x;
                size_t o3 = idx * 3u;
                uint32_t ia = 255u - (uint32_t)a;
                uint8_t br = (uint8_t)(((uint32_t)p[0] * a + (uint32_t)r->albedo_rgb[o3 + 0u] * ia) / 255u);
                uint8_t bg = (uint8_t)(((uint32_t)p[1] * a + (uint32_t)r->albedo_rgb[o3 + 1u] * ia) / 255u);
                uint8_t bb = (uint8_t)(((uint32_t)p[2] * a + (uint32_t)r->albedo_rgb[o3 + 2u] * ia) / 255u);
                zc_gbuf_put(r, x, y, br, bg, bb,
                            (int8_t)p[4], (int8_t)p[5],
                            (uint8_t)(210u - met_k * 10u), (uint8_t)(met_k * 17u),
                            er, eg, eb);
            }
        }
    }
    return true;
}

/* =========================================================================
 * Main Multi-Pass HD-2D / Voxel Renderer
 * ========================================================================= */

static inline void zc_city_render_frame(ZcCityRenderer *r, const ZcCityHudState *hud) {
    uint64_t t0 = zc_eng_now_ns();
    uint32_t tier = (hud->tier < 0) ? 0u : (uint32_t)hud->tier;
    uint32_t w = zc_city_tier_w(tier);
    uint32_t h = zc_city_tier_h(tier);
    r->width = w;
    r->height = h;
    r->light_count = 0u;

    bool is_voxel = (hud->style == ZC_STYLE_VOXEL);
    bool use_painted = (!is_voxel) && (r->assets != NULL) && r->assets->valid;
    bool do_fog = (tier <= ZC_TIER_MEDIUM) && !is_voxel;
    bool do_water = (tier <= ZC_TIER_MEDIUM);
    bool do_bloom = (tier <= ZC_TIER_HIGH) && !is_voxel;
    bool do_point_lights = (tier <= ZC_TIER_LOW) && !is_voxel;

    int32_t horizon_y = (int32_t)(h * 56u / 100u);
    int32_t road_y0 = (int32_t)(h * 66u / 100u);
    int32_t road_y1 = (int32_t)(h * 75u / 100u);
    int32_t water_y = use_painted ? (int32_t)(h * 83u / 100u) : (int32_t)(h * 81u / 100u);
    int32_t wall_sx = zc_city_world_to_sx(0, w);
    int32_t unit = (int32_t)(h / 30u);
    if (unit < 6) unit = 6;

    /* === PASS 1: G-BUFFER (Painted HD-2D ZCH2 pack or Procedural/Voxel fallback) === */
    if (use_painted && zc_city_blit_bg_asset(r, ZCH2_ASSET_BG)) {
        /* Hand-painted HD-2D landscape + Sobel Normal Map + Moon/Stars Emissive ready! */
    } else {
        for (uint32_t y = 0u; y < (uint32_t)horizon_y; y++) {
        uint32_t t = (y * 255u) / (uint32_t)horizon_y;
        uint8_t sr, sg, sb;
        if (is_voxel) {
            /* Bright Minecraft-style daytime sky gradient */
            sr = (uint8_t)(86u + (t * 68u) / 255u);
            sg = (uint8_t)(164u + (t * 56u) / 255u);
            sb = (uint8_t)(242u + (t * 12u) / 255u);
        } else {
            /* Rich HD-2D twilight sky */
            sr = (uint8_t)(14u + (t * 36u) / 255u);
            sg = (uint8_t)(24u + (t * 48u) / 255u);
            sb = (uint8_t)(58u + (t * 74u) / 255u);
        }
        for (uint32_t x = 0u; x < w; x++) {
            zc_gbuf_put(r, (int32_t)x, (int32_t)y, sr, sg, sb, 0, 0, 255u, 0u,
                        (uint8_t)(sr / (is_voxel ? 1u : 2u)),
                        (uint8_t)(sg / (is_voxel ? 1u : 2u)),
                        (uint8_t)(sb / (is_voxel ? 1u : 2u)));
        }
    }

    if (is_voxel) {
        /* Square Minecraft sun + blocky white clouds */
        int32_t sx_sun = (int32_t)(w * 78u / 100u);
        int32_t sy_sun = (int32_t)(h * 16u / 100u);
        zc_gbuf_fill_rect(r, sx_sun - unit * 2, sy_sun - unit * 2, sx_sun + unit * 2, sy_sun + unit * 2,
                          255u, 248u, 156u, 0, 0, 255u, 0u, 240u, 232u, 128u);
        for (int32_t c = 0; c < 4; c++) {
            int32_t cx = ((c * 240 + hud->tick) % (int32_t)w);
            int32_t cy = (int32_t)(h * (14u + (uint32_t)(c % 2) * 10u) / 100u);
            zc_gbuf_fill_rect(r, cx, cy, cx + 68, cy + 16, 244u, 248u, 255u, 0, -20, 255u, 0u, 160u, 168u, 180u);
            zc_gbuf_fill_rect(r, cx + 12, cy - 10, cx + 52, cy, 255u, 255u, 255u, 0, -20, 255u, 0u, 180u, 186u, 198u);
        }
    } else {
        /* Twinkling HDR stars + glowing crescent moon */
        for (int32_t i = 0; i < 64; i++) {
            uint32_t sh = zc_city_hash2d(i, 777);
            int32_t sx = (int32_t)(sh % w);
            int32_t sy = 24 + (int32_t)((sh >> 10u) % (uint32_t)(horizon_y / 2 + 12));
            uint8_t br = (uint8_t)(160u + (((sh >> 20u) + (uint32_t)hud->tick / 5u) & 95u));
            zc_gbuf_put(r, sx, sy, br, br, 255u, 0, 0, 255u, 0u, br, br, 255u);
        }
        int32_t mx = (int32_t)(w * 78u / 100u);
        int32_t my = (int32_t)(h * 18u / 100u);
        zc_gbuf_circle_emi(r, mx, my, unit + 6, 250u, 244u, 214u, 255u, 242u, 198u);
        zc_gbuf_circle_emi(r, mx + 6, my - 4, unit + 3, 18u, 32u, 72u, 8u, 14u, 34u);
    }

    /* 2-layer parallax mountains (snow caps) */
    for (uint32_t x = 0u; x < w; x++) {
        int32_t bx = is_voxel ? (int32_t)((x / 16u) * 16u) : (int32_t)x;
        int32_t p1 = (int32_t)((bx * 2 + 30) % 240);
        if (p1 > 120) p1 = 240 - p1;
        int32_t ridge1 = horizon_y - (int32_t)(h / 10u) - (p1 * (int32_t)h) / 900;
        uint8_t m1r = is_voxel ? 88u : 38u, m1g = is_voxel ? 128u : 54u, m1b = is_voxel ? 98u : 88u;
        zc_gbuf_fill_rect(r, (int32_t)x, ridge1, (int32_t)x, horizon_y, m1r, m1g, m1b, -20, -40, 240u, 0u, 0, 0, 0);
        if (ridge1 < horizon_y - (int32_t)(h / 6u)) {
            zc_gbuf_fill_rect(r, (int32_t)x, ridge1, (int32_t)x, ridge1 + 10,
                              is_voxel ? 236u : 188u, is_voxel ? 244u : 206u, is_voxel ? 250u : 232u,
                              0, -56, 180u, 20u, is_voxel ? 80u : 24u, is_voxel ? 85u : 30u, is_voxel ? 95u : 46u);
        }
        int32_t p2 = (int32_t)((bx * 3 + 110) % 180);
        if (p2 > 90) p2 = 180 - p2;
        int32_t ridge2 = horizon_y - (int32_t)(h / 24u) - (p2 * (int32_t)h) / 1300;
        zc_gbuf_fill_rect(r, (int32_t)x, ridge2, (int32_t)x, horizon_y,
                          is_voxel ? 72u : 26u, is_voxel ? 118u : 42u, is_voxel ? 64u : 64u,
                          12, -32, 245u, 0u, 0, 0, 0);
    }

    /* Ground plane: LEFT = pasture + cobblestone lane, RIGHT = scorched dirt battleground */
    for (uint32_t y = (uint32_t)horizon_y; y < h; y++) {
        bool on_road = ((int32_t)y >= road_y0 && (int32_t)y <= road_y1);
        for (uint32_t x = 0u; x < w; x++) {
            int32_t qx = is_voxel ? (int32_t)((x / 12u) * 12u) : (int32_t)x;
            int32_t qy = is_voxel ? (int32_t)((y / 12u) * 12u) : (int32_t)y;
            uint32_t nh = zc_city_hash2d(qx, qy);
            int32_t grain = (int32_t)(nh & 15u) - 8;
            bool is_city = ((int32_t)x < wall_sx);
            if (on_road) {
                if (is_city) {
                    int32_t cob = (((int32_t)x % 14 == 0) || ((int32_t)y % 8 == 0)) ? -26 : grain;
                    int8_t nx = ((int32_t)x % 14 == 1) ? -52 : (((int32_t)x % 14 == 13) ? 52 : (int8_t)grain);
                    int8_t ny = ((int32_t)y % 8 == 1) ? -52 : -18;
                    zc_gbuf_put(r, (int32_t)x, (int32_t)y,
                                zc_city_clamp_u8(136 + cob), zc_city_clamp_u8(132 + cob), zc_city_clamp_u8(124 + cob),
                                nx, ny, 195u, 22u, 0, 0, 0);
                } else {
                    int32_t trk = ((nh & 63u) == 0u) ? -22 : grain;
                    zc_gbuf_put(r, (int32_t)x, (int32_t)y,
                                zc_city_clamp_u8((is_voxel ? 148 : 112) + trk),
                                zc_city_clamp_u8((is_voxel ? 112 : 88) + trk),
                                zc_city_clamp_u8((is_voxel ? 72 : 68) + trk),
                                (int8_t)(grain * 2), -24, 232u, 0u, 0, 0, 0);
                }
            } else if (is_city) {
                int32_t bl = is_voxel ? (((nh & 3u) == 0u) ? 14 : -8)
                                      : (((nh & 31u) < 4u) ? 20 : grain / 2);
                zc_gbuf_put(r, (int32_t)x, (int32_t)y,
                            zc_city_clamp_u8((is_voxel ? 84 : 52) + bl),
                            zc_city_clamp_u8((is_voxel ? 168 : 118) + bl),
                            zc_city_clamp_u8((is_voxel ? 62 : 52) + bl / 2),
                            (int8_t)grain, -36, 235u, 0u, 0, 0, 0);
            } else {
                int32_t rk = ((nh & 127u) == 0u) ? 32 : grain;
                zc_gbuf_put(r, (int32_t)x, (int32_t)y,
                            zc_city_clamp_u8((is_voxel ? 128 : 74) + rk),
                            zc_city_clamp_u8((is_voxel ? 98 : 60) + rk),
                            zc_city_clamp_u8((is_voxel ? 68 : 58) + rk),
                            (int8_t)(grain * 3), -24, 240u, 0u, 0, 0, 0);
            }
        }
    }
    } /* end procedural/voxel background & ground fallback */

    int32_t base_y = use_painted ? (int32_t)(h * 66u / 100u) : (int32_t)(h * 64u / 100u);
    int32_t wall_w = unit * 2 + 8;
    int32_t wall_h = unit * (4 + (hud->wall_lvl > 4 ? 3 : 2));
    int32_t wall_top = base_y - wall_h + unit * 2;
    int32_t wall_x0 = wall_sx - wall_w;
    int32_t tw_w = unit * 2 + 4;
    int32_t tw_h = unit * (3 + (hud->tower_lvl > 5 ? 4 : hud->tower_lvl / 2 + 1));
    int32_t tw_x0 = wall_sx - tw_w;
    int32_t tw_top = wall_top - tw_h;

    if (use_painted) {
        /* === PAINTED HD-2D CITY PLOTS (LEFT SIDE) === */
        for (int32_t si = 0; si < ZC_CITY_NUM_SLOTS; si++) {
            int32_t pcx = (int32_t)(w * 6u / 100u) + si * ((wall_sx - (int32_t)(w * 17u / 100u)) / 4);
            int32_t k = hud->slot_kind[si];
            int32_t lv = hud->slot_lvl[si];
            int32_t grow = (lv > 5 ? 5 : (lv > 0 ? lv - 1 : 0)) * (int32_t)(h / 240u);
            if (k == ZC_BLD_EMPTY) {
                int32_t bw_p = unit * 3 + 4;
                zc_gbuf_wood(r, pcx - bw_p / 2 + 4, base_y - 6, pcx + bw_p / 2 - 4, base_y + 2, 4, 108u, 88u, 54u);
                zc_gbuf_fill_rect(r, pcx - bw_p / 2 + 6, base_y - 16, pcx - bw_p / 2 + 9, base_y, 128u, 92u, 52u, 0, 0, 210u, 0u, 0, 0, 0);
                zc_gbuf_fill_rect(r, pcx + bw_p / 2 - 9, base_y - 16, pcx + bw_p / 2 - 6, base_y, 128u, 92u, 52u, 0, 0, 210u, 0u, 0, 0, 0);
            } else if (k == ZC_BLD_FARM) {
                int32_t th = (int32_t)(h * 13u / 100u) + grow;
                (void)zc_city_blit_sprite_asset(r, ZCH2_ASSET_FARM, pcx, base_y, th, true);
                zc_city_add_light(r, (float)pcx, (float)(base_y - th / 3), 48.0f, 118.0f, 1.0f, 0.72f, 0.28f, 0.95f);
            } else if (k == ZC_BLD_LUMBER) {
                int32_t th = (int32_t)(h * 12u / 100u) + grow;
                (void)zc_city_blit_sprite_asset(r, ZCH2_ASSET_LUMBER, pcx, base_y, th, true);
                zc_city_add_light(r, (float)pcx, (float)(base_y - th / 3), 44.0f, 92.0f, 1.0f, 0.68f, 0.30f, 0.55f);
            } else if (k == ZC_BLD_QUARRY) {
                int32_t th = (int32_t)(h * 14u / 100u) + grow;
                (void)zc_city_blit_sprite_asset(r, ZCH2_ASSET_QUARRY, pcx, base_y, th, true);
                zc_city_add_light(r, (float)pcx + 8.0f, (float)(base_y - th / 2), 48.0f, 108.0f, 1.0f, 0.66f, 0.28f, 0.65f);
            } else if (k == ZC_BLD_BARRACKS) {
                int32_t th = (int32_t)(h * 15u / 100u) + grow;
                (void)zc_city_blit_sprite_asset(r, ZCH2_ASSET_BARRACKS, pcx, base_y, th, true);
                zc_city_add_light(r, (float)pcx, (float)(base_y - th / 3), 46.0f, 130.0f, 1.0f, 0.64f, 0.22f, 0.95f);
            } else if (k == ZC_BLD_FORGE) {
                int32_t th = (int32_t)(h * 14u / 100u) + grow;
                int32_t flk = ((hud->tick / 3) & 3);
                (void)zc_city_blit_sprite_asset(r, ZCH2_ASSET_FORGE, pcx, base_y, th, true);
                zc_city_add_light(r, (float)(pcx + 12), (float)(base_y - th / 4), 48.0f, 165.0f, 1.0f, 0.44f, 0.12f, 1.75f + 0.16f * (float)flk);
            }
        }

        /* === PAINTED HD-2D WATCHTOWER & CURTAIN WALL GATEHOUSE === */
        int32_t tower_th = (int32_t)(h * 45u / 100u);
        int32_t tower_foot = (int32_t)(h * 75u / 100u);
        int32_t wall_x_center = wall_sx - (int32_t)(w / 55u);
        (void)zc_city_blit_sprite_asset(r, ZCH2_ASSET_WALL_TOWER, wall_x_center, tower_foot, tower_th, true);
        tw_top = tower_foot - tower_th + (int32_t)(h / 18u);
        tw_w = (int32_t)(w / 7u);
        wall_top = tower_foot - (int32_t)(h * 20u / 100u);
        wall_x0 = wall_sx - tw_w / 2;
        zc_city_add_light(r, (float)(wall_sx + 10), (float)(tower_foot - (int32_t)(h / 10u)), 48.0f, 168.0f, 1.0f, 0.56f, 0.18f, 1.35f);
        if (hud->tower_fire_flash > 0) {
            int32_t fx = wall_sx + (int32_t)(w / 32u);
            int32_t fy = wall_top - (int32_t)(h / 24u);
            int32_t fr = unit / 4;
            if (fr < 3) fr = 3;
            zc_gbuf_circle_emi(r, fx, fy, fr, 255u, 214u, 96u, 224u, 152u, 48u);
            zc_city_add_light(r, (float)fx, (float)fy, 48.0f, 130.0f, 1.0f, 0.72f, 0.24f, 1.45f);
        }

        /* Painted Archers perched cleanly on the crenellated wall ramparts & balcony */
        int32_t draw_archers = hud->archers_count > 4 ? 4 : hud->archers_count;
        int32_t arch_h = (int32_t)(h * 7u / 100u);
        for (int32_t ai = 0; ai < draw_archers; ai++) {
            int32_t ax = wall_x_center + 28;
            int32_t ay = tower_foot - (int32_t)(h * 15u / 100u);
            if (ai == 1) {
                ax = wall_x_center + 54;
                ay = tower_foot - (int32_t)(h * 15u / 100u);
            } else if (ai == 2) {
                ax = wall_x_center - 44;
                ay = tower_foot - (int32_t)(h * 15u / 100u);
            } else if (ai == 3) {
                ax = wall_x_center - 4;
                ay = tower_foot - (int32_t)(h * 27u / 100u);
            }
            (void)zc_city_blit_sprite_asset(r, ZCH2_ASSET_ARCHER, ax, ay, arch_h, false);
        }

        /* Entities sorted back-to-front by Z (painted HD-2D Knight / Raider / Elite!) */
        uint32_t order[ZC_CITY_MAX_DRAW_ENTS];
        uint32_t n = r->ent_count < ZC_CITY_MAX_DRAW_ENTS ? r->ent_count : ZC_CITY_MAX_DRAW_ENTS;
        for (uint32_t i = 0u; i < n; i++) order[i] = i;
        for (uint32_t i = 1u; i < n; i++) {
            uint32_t key = order[i];
            int32_t kz = r->ents[key].z_q16;
            uint32_t j = i;
            while (j > 0u && r->ents[order[j - 1u]].z_q16 > kz) {
                order[j] = order[j - 1u];
                j--;
            }
            order[j] = key;
        }
        for (uint32_t idx = 0u; idx < n; idx++) {
            const ZcCityDrawEnt *e = &r->ents[order[idx]];
            int32_t sx = zc_city_world_to_sx(e->x_q16, w);
            int32_t sy = zc_city_depth_to_sy(e->z_q16, h) + (int32_t)(h / 18u);
            int32_t bob = ((hud->tick / 5 + sx) & 1) ? -2 : 0;
            if (e->kind == ZC_CITY_ENT_PROJECTILE) {
                zc_gbuf_draw_unit(r, e, unit, hud->tick, false);
            } else if (e->kind == ZC_CITY_ENT_DEFENDER) {
                (void)zc_city_blit_sprite_asset(r, ZCH2_ASSET_KNIGHT, sx, sy + bob, (int32_t)(h * 13u / 100u), true);
            } else if (e->kind == ZC_CITY_ENT_ELITE) {
                int32_t eh = (int32_t)(h * 19u / 100u);
                (void)zc_city_blit_sprite_asset(r, ZCH2_ASSET_ELITE, sx, sy + bob, eh, true);
                zc_city_add_light(r, (float)sx, (float)(sy - eh / 2), 44.0f, 130.0f, 1.0f, 0.36f, 0.10f, 1.45f);
            } else {
                (void)zc_city_blit_sprite_asset(r, ZCH2_ASSET_RAIDER, sx, sy + bob, (int32_t)(h * 12u / 100u), true);
            }
        }
    } else {
        /* LEFT SIDE — 5 BUILDABLE CITY PLOTS INSIDE THE WALL (Procedural / Voxel) */
        for (int32_t si = 0; si < ZC_CITY_NUM_SLOTS; si++) {
            int32_t pcx = zc_city_plot_cx(si, w);
            zc_gbuf_draw_city_plot(r, pcx, base_y, unit, hud->slot_kind[si], hud->slot_lvl[si], hud->tick, is_voxel);
            if (hud->slot_kind[si] == ZC_BLD_FARM) {
                int32_t fw = unit * 2 + 12, fh = unit - 2;
                int32_t fx = pcx - fw / 2;
                int32_t fy = road_y1 + 5;
                if (fy + fh >= water_y - 2) fy = water_y - fh - 4;
                zc_gbuf_wood(r, fx, fy, fx + fw, fy + fh, 4, 96u, 68u, 36u);
                int32_t sway = ((hud->tick / 8 + si) & 1) ? 1 : -1;
                for (int32_t sx_w = fx + 2; sx_w < fx + fw - 1; sx_w += 3) {
                    uint8_t wr = (uint8_t)(224u + (zc_city_hash2d(sx_w, si) & 31u));
                    zc_gbuf_fill_rect(r, sx_w + sway, fy - 4, sx_w + sway + 1, fy + fh - 3, wr, 192u, 52u, -24, -40, 200u, 10u, 24u, 18u, 0u);
                }
                if (((hud->tick / 6 + si) & 3) == 0) {
                    zc_gbuf_fill_rect(r, pcx - 2, fy - 9, pcx + 2, fy - 6, 255u, 242u, 128u, 0, 0, 128u, 0u, 255u, 224u, 80u);
                }
            }
        }

        /* REMPART & TOUR (stone masonry + iron portcullis + hoarding + slate roof + muzzle flash) */
        zc_gbuf_stone_bricks(r, wall_x0, wall_top, wall_sx, base_y + unit * 2, unit, 7, 148u, 156u, 174u, is_voxel);
        zc_gbuf_stone_bricks(r, wall_sx + 1, wall_top + 2, wall_sx + unit, base_y + unit * 2 - 2, 8, 7, 102u, 110u, 128u, is_voxel);
        for (int32_t m = 0; m < 3; m++) {
            int32_t mx = wall_x0 + m * (wall_w / 3) + 1;
            zc_gbuf_stone_bricks(r, mx, wall_top - 8, mx + wall_w / 3 - 4, wall_top, 8, 4, 168u, 176u, 194u, is_voxel);
        }
        zc_gbuf_fill_rect(r, wall_x0 + 8, base_y - unit / 2, wall_sx - 6, base_y + unit * 2, 34u, 30u, 32u, 0, 0, 220u, 40u, 0, 0, 0);
        for (int32_t gx = wall_x0 + 11; gx < wall_sx - 6; gx += 5) {
            zc_gbuf_fill_rect(r, gx, base_y - unit / 2, gx + 1, base_y + unit * 2, 132u, 140u, 156u, 20, 0, 72u, 235u, 0, 0, 0);
        }
        zc_gbuf_torch(r, wall_sx + 4, base_y - unit, hud->tick, 9, 175.0f, is_voxel);

        zc_gbuf_stone_bricks(r, tw_x0, tw_top, tw_x0 + tw_w, wall_top - 1, unit / 2 + 4, 6, 154u, 162u, 180u, is_voxel);
        zc_gbuf_wood(r, tw_x0 - 4, tw_top, tw_x0 + tw_w + 4, tw_top + unit, 4, 136u, 92u, 52u);
        zc_gbuf_roof(r, tw_x0 - 6, tw_top, tw_w + 12, unit * 2, unit / 2 + 2, 68u, 92u, 148u);
        if (hud->tower_fire_flash > 0) {
            zc_gbuf_circle_emi(r, tw_x0 + tw_w + 6, tw_top + unit / 2, unit, 255u, 218u, 88u, 255u, 200u, 64u);
            if (!is_voxel) {
                zc_city_add_light(r, (float)(tw_x0 + tw_w + 6), (float)(tw_top + unit / 2), 62.0f, 195.0f, 1.0f, 0.78f, 0.30f, 2.5f);
            }
        } else {
            zc_gbuf_fill_rect(r, tw_x0 + tw_w / 2 - 2, tw_top + unit + 4, tw_x0 + tw_w / 2 + 2, tw_top + unit * 2, 24u, 28u, 40u, 0, 0, 220u, 0u, 0, 0, 0);
        }

        int32_t draw_archers = hud->archers_count > 4 ? 4 : hud->archers_count;
        for (int32_t ai = 0; ai < draw_archers; ai++) {
            int32_t ax = wall_x0 + 10 + (ai % 2) * 18;
            int32_t ay = wall_top - (ai / 2) * (unit * 2);
            zc_gbuf_draw_wall_archer(r, ax, ay, unit, hud->tower_fire_flash > 0 && ai == 0, is_voxel);
        }

        uint32_t order[ZC_CITY_MAX_DRAW_ENTS];
        uint32_t n = r->ent_count < ZC_CITY_MAX_DRAW_ENTS ? r->ent_count : ZC_CITY_MAX_DRAW_ENTS;
        for (uint32_t i = 0u; i < n; i++) order[i] = i;
        for (uint32_t i = 1u; i < n; i++) {
            uint32_t key = order[i];
            int32_t kz = r->ents[key].z_q16;
            uint32_t j = i;
            while (j > 0u && r->ents[order[j - 1u]].z_q16 > kz) {
                order[j] = order[j - 1u];
                j--;
            }
            order[j] = key;
        }
        for (uint32_t idx = 0u; idx < n; idx++) {
            zc_gbuf_draw_unit(r, &r->ents[order[idx]], unit, hud->tick, is_voxel);
        }
    }
    uint32_t n = r->ent_count < ZC_CITY_MAX_DRAW_ENTS ? r->ent_count : ZC_CITY_MAX_DRAW_ENTS;

    /* Ambient particles (fireflies on farm side, rising torch embers on right) */
    if (!is_voxel && tier <= ZC_TIER_MEDIUM) {
        for (int32_t p = 0; p < 36; p++) {
            uint32_t ph = zc_city_hash2d(p, 313);
            bool firefly = (p < 18);
            int32_t px = firefly
                ? (int32_t)((ph + (uint32_t)(hud->tick * ((p & 1) ? 1 : -1))) % (uint32_t)(wall_sx > 8 ? wall_sx : 8))
                : (int32_t)(wall_sx + (int32_t)((ph % (uint32_t)(w - (uint32_t)wall_sx > 8u ? w - (uint32_t)wall_sx : 8u))));
            int32_t py = (int32_t)(horizon_y + (int32_t)(((ph >> 8u) - (uint32_t)(hud->tick * (firefly ? 1 : 2))) % (uint32_t)(water_y - horizon_y > 8 ? water_y - horizon_y : 8)));
            if (firefly) {
                zc_gbuf_put(r, px, py, 240u, 255u, 148u, 0, 0, 128u, 0u, 200u, 240u, 96u);
            } else {
                zc_gbuf_put(r, px, py, 255u, 168u, 64u, 0, 0, 128u, 0u, 255u, 140u, 36u);
            }
        }
    }

    /* === PASS 2: PBR LIGHTING + NORMAL MAPS + ATMOSPHERIC FOG (HDR LINEAR) === */
    const float ldx = is_voxel ? -0.35f : 0.42f;
    const float ldy = is_voxel ? -0.78f : -0.58f;
    const float ldz = is_voxel ? 0.52f : 0.69f;
    const float lcr = is_voxel ? 1.18f : (use_painted ? 0.44f : 0.34f);
    const float lcg = is_voxel ? 1.16f : (use_painted ? 0.50f : 0.48f);
    const float lcb = is_voxel ? 1.10f : (use_painted ? 0.72f : 0.88f);
    const float amr = is_voxel ? 0.46f : (use_painted ? 0.42f : 0.14f);
    const float amg = is_voxel ? 0.50f : (use_painted ? 0.46f : 0.18f);
    const float amb = is_voxel ? 0.54f : (use_painted ? 0.56f : 0.30f);

    uint32_t active_lights = do_point_lights ? r->light_count : 0u;
    /* Longest step of a frame. Each row only writes its own pixels. */
#ifdef _OPENMP
    #pragma omp parallel for schedule(dynamic, 8)
#endif
    for (uint32_t y = 0u; y < h; y++) {
        float fog_t = 0.0f;
        if (do_fog) {
            float d = fabsf((float)((int32_t)y - horizon_y)) / (float)(h / 5u);
            if (d < 1.0f) {
                float s = 1.0f - d;
                fog_t = s * s * (use_painted ? 0.22f : 0.28f);
            }
        }
        for (uint32_t x = 0u; x < w; x++) {
            size_t idx = (size_t)y * (size_t)w + (size_t)x;
            size_t o3 = idx * 3u;
            size_t o2 = idx * 2u;

            float ar = r->lin_lut[r->albedo_rgb[o3 + 0u]];
            float ag = r->lin_lut[r->albedo_rgb[o3 + 1u]];
            float ab = r->lin_lut[r->albedo_rgb[o3 + 2u]];
            float er = r->lin_lut[r->emissive_rgb[o3 + 0u]] * 2.2f;
            float eg = r->lin_lut[r->emissive_rgb[o3 + 1u]] * 2.2f;
            float eb = r->lin_lut[r->emissive_rgb[o3 + 2u]] * 2.2f;

            float nx = (float)r->normal_xy[o2 + 0u] / 127.0f;
            float ny = (float)r->normal_xy[o2 + 1u] / 127.0f;
            float nz = 1.0f - (nx * nx + ny * ny);
            nz = (nz > 0.05f) ? sqrtf(nz) : 0.22f;
            float metal = (float)r->rough_metal[o2 + 1u] / 255.0f;

            float ndl = nx * ldx + ny * ldy + nz * ldz;
            if (ndl < 0.0f) ndl = 0.0f;

            float hr = ar * (amr + lcr * ndl) + er;
            float hg = ag * (amg + lcg * ndl) + eg;
            float hb = ab * (amb + lcb * ndl) + eb;

            if (metal > 0.35f) {
                float spec = ndl * ndl * ndl * metal * 0.65f;
                hr += (ar * metal + (1.0f - metal)) * lcr * spec;
                hg += (ag * metal + (1.0f - metal)) * lcg * spec;
                hb += (ab * metal + (1.0f - metal)) * lcb * spec;
            }

            /* Dynamic flickering point lights (torches, arrows, flash, elites) */
            for (uint32_t li = 0u; li < active_lights; li++) {
                const ZcCityLight *l = &r->lights[li];
                float dx = l->x - (float)x;
                float dy = l->y - (float)y;
                float d2 = dx * dx + dy * dy;
                float rad2 = l->radius * l->radius;
                if (d2 < rad2) {
                    float dist = sqrtf(d2);
                    float att = 1.0f - dist / l->radius;
                    att *= att;
                    float inv_d = 1.0f / (dist + l->z_h);
                    float pndl = (nx * dx + ny * dy + nz * l->z_h) * inv_d;
                    if (pndl < 0.15f) pndl = 0.15f;
                    float k = l->intensity * att * pndl;
                    hr += ar * l->r * k + l->r * k * 0.12f * metal;
                    hg += ag * l->g * k + l->g * k * 0.12f * metal;
                    hb += ab * l->b * k + l->b * k * 0.12f * metal;
                }
            }

            if (fog_t > 0.0f) {
                hr = hr * (1.0f - fog_t) + 0.08f * fog_t;
                hg = hg * (1.0f - fog_t) + 0.13f * fog_t;
                hb = hb * (1.0f - fog_t) + 0.24f * fog_t;
            }

            r->hdr_rgb[o3 + 0u] = hr;
            r->hdr_rgb[o3 + 1u] = hg;
            r->hdr_rgb[o3 + 2u] = hb;
        }
    }

    /* === PASS 3: ANIMATED MIRROR WATER REFLECTION (Kingdom: Two Crowns style) === */
    if (do_water && (uint32_t)water_y < h) {
        /* Shoreline stone curb */
        for (uint32_t x = 0u; x < w; x++) {
            size_t o = ((size_t)water_y * (size_t)w + (size_t)x) * 3u;
            r->hdr_rgb[o + 0u] = is_voxel ? 0.55f : (use_painted ? 0.07f : 0.24f);
            r->hdr_rgb[o + 1u] = is_voxel ? 0.72f : (use_painted ? 0.11f : 0.34f);
            r->hdr_rgb[o + 2u] = is_voxel ? 0.85f : (use_painted ? 0.18f : 0.48f);
        }
        float time_phase = (float)hud->tick * 0.22f;
        for (uint32_t y = (uint32_t)water_y + 1u; y < h; y++) {
            int32_t dy = (int32_t)y - water_y;
            float wave_f = sinf((float)dy * 0.34f + time_phase) * (1.5f + (float)dy * 0.05f);
            int32_t wave_dx = (int32_t)wave_f;
            int32_t ry = water_y - (dy * 3) / 2;
            if (ry < 0) ry = 0;
            float tint_k = 0.26f + (float)dy * 0.005f;
            if (tint_k > 0.72f) tint_k = 0.72f;
            float tr = is_voxel ? 0.14f : 0.03f;
            float tg = is_voxel ? 0.36f : 0.08f;
            float tb = is_voxel ? 0.72f : 0.18f;
            for (uint32_t x = 0u; x < w; x++) {
                int32_t rx = (int32_t)x + wave_dx;
                if (rx < 0) rx = 0;
                if (rx >= (int32_t)w) rx = (int32_t)w - 1;
                float shim = 0.0f;
                if (use_painted) {
                    float s = sinf((float)dy * 0.65f - time_phase * 1.3f) *
                              sinf((float)x * 0.055f + (float)dy * 0.17f + time_phase * 0.4f);
                    if (s > 0.65f) shim = (s - 0.65f) * 0.14f;
                } else {
                    if (sinf((float)dy * 0.85f - time_phase * 1.4f) > 0.90f) shim = 0.12f;
                }
                size_t so = ((size_t)ry * (size_t)w + (size_t)rx) * 3u;
                size_t doff = ((size_t)y * (size_t)w + (size_t)x) * 3u;
                r->hdr_rgb[doff + 0u] = r->hdr_rgb[so + 0u] * (1.0f - tint_k) + tr * tint_k + shim * 0.4f;
                r->hdr_rgb[doff + 1u] = r->hdr_rgb[so + 1u] * (1.0f - tint_k) + tg * tint_k + shim * 0.6f;
                r->hdr_rgb[doff + 2u] = r->hdr_rgb[so + 2u] * (1.0f - tint_k) + tb * tint_k + shim;
            }
        }
    }

    /* === PASS 4: 1/4-RES SEPARABLE GAUSSIAN BLOOM (Ultra/High HD-2D ONLY) === */
    uint32_t bw = w / 4u, bh = h / 4u;
    if (do_bloom && bw > 2u && bh > 2u) {
        /* Downsample bright pixels (> 0.65 linear) */
        for (uint32_t y = 0u; y < bh; y++) {
            uint32_t sy = y * 4u;
            for (uint32_t x = 0u; x < bw; x++) {
                uint32_t sx = x * 4u;
                float br = 0.0f, bg = 0.0f, bb = 0.0f;
                for (uint32_t ky = 0u; ky < 4u; ky += 2u) {
                    for (uint32_t kx = 0u; kx < 4u; kx += 2u) {
                        size_t o = ((size_t)(sy + ky) * (size_t)w + (size_t)(sx + kx)) * 3u;
                        br += r->hdr_rgb[o + 0u];
                        bg += r->hdr_rgb[o + 1u];
                        bb += r->hdr_rgb[o + 2u];
                    }
                }
                br *= 0.25f; bg *= 0.25f; bb *= 0.25f;
                float lum = br * 0.299f + bg * 0.587f + bb * 0.114f;
                float k = (lum > 0.65f) ? ((lum - 0.65f) / lum) : 0.0f;
                size_t bo = ((size_t)y * (size_t)bw + (size_t)x) * 3u;
                r->bloom_a[bo + 0u] = br * k;
                r->bloom_a[bo + 1u] = bg * k;
                r->bloom_a[bo + 2u] = bb * k;
            }
        }
        /* Horizontal 5-tap blur */
        static const float wts[5] = {0.06f, 0.24f, 0.40f, 0.24f, 0.06f};
        for (uint32_t y = 0u; y < bh; y++) {
            for (uint32_t x = 0u; x < bw; x++) {
                float sr = 0.0f, sg = 0.0f, sb = 0.0f;
                for (int k = -2; k <= 2; k++) {
                    int32_t ix = (int32_t)x + k;
                    if (ix < 0) ix = 0;
                    if (ix >= (int32_t)bw) ix = (int32_t)bw - 1;
                    size_t bo = ((size_t)y * (size_t)bw + (size_t)ix) * 3u;
                    float wt = wts[k + 2];
                    sr += r->bloom_a[bo + 0u] * wt;
                    sg += r->bloom_a[bo + 1u] * wt;
                    sb += r->bloom_a[bo + 2u] * wt;
                }
                size_t doff = ((size_t)y * (size_t)bw + (size_t)x) * 3u;
                r->bloom_b[doff + 0u] = sr;
                r->bloom_b[doff + 1u] = sg;
                r->bloom_b[doff + 2u] = sb;
            }
        }
        /* Vertical 5-tap blur */
        for (uint32_t y = 0u; y < bh; y++) {
            for (uint32_t x = 0u; x < bw; x++) {
                float sr = 0.0f, sg = 0.0f, sb = 0.0f;
                for (int k = -2; k <= 2; k++) {
                    int32_t iy = (int32_t)y + k;
                    if (iy < 0) iy = 0;
                    if (iy >= (int32_t)bh) iy = (int32_t)bh - 1;
                    size_t bo = ((size_t)iy * (size_t)bw + (size_t)x) * 3u;
                    float wt = wts[k + 2];
                    sr += r->bloom_b[bo + 0u] * wt;
                    sg += r->bloom_b[bo + 1u] * wt;
                    sb += r->bloom_b[bo + 2u] * wt;
                }
                size_t doff = ((size_t)y * (size_t)bw + (size_t)x) * 3u;
                r->bloom_a[doff + 0u] = sr;
                r->bloom_a[doff + 1u] = sg;
                r->bloom_a[doff + 2u] = sb;
            }
        }
    }

    /* === PASS 5: ACES FILMIC TONE MAPPING + VIGNETTE + sRGB LUT === */
    float exposure = is_voxel ? 1.00f : (use_painted ? 1.08f : 1.15f);
    float vig_str = is_voxel ? 0.0f : (use_painted ? 0.18f : 0.28f);
    for (uint32_t y = 0u; y < h; y++) {
        float vy = ((float)y / (float)h) * 2.0f - 1.0f;
        uint32_t by = y / 4u;
        if (by >= bh) by = bh > 0u ? bh - 1u : 0u;
        for (uint32_t x = 0u; x < w; x++) {
            float vx = ((float)x / (float)w) * 2.0f - 1.0f;
            float vig = 1.0f - (vx * vx + vy * vy) * vig_str;
            if (vig < 0.45f) vig = 0.45f;
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            float hr = r->hdr_rgb[o + 0u];
            float hg = r->hdr_rgb[o + 1u];
            float hb = r->hdr_rgb[o + 2u];
            if (do_bloom) {
                uint32_t bx = x / 4u;
                if (bx >= bw) bx = bw - 1u;
                size_t bo = ((size_t)by * (size_t)bw + (size_t)bx) * 3u;
                hr += r->bloom_a[bo + 0u] * 0.95f;
                hg += r->bloom_a[bo + 1u] * 0.95f;
                hb += r->bloom_a[bo + 2u] * 0.95f;
            }
            hr *= exposure * vig;
            hg *= exposure * vig;
            hb *= exposure * vig;
            /* ACES curve */
            float mr = (hr * (2.51f * hr + 0.03f)) / (hr * (2.43f * hr + 0.59f) + 0.14f);
            float mg = (hg * (2.51f * hg + 0.03f)) / (hg * (2.43f * hg + 0.59f) + 0.14f);
            float mb = (hb * (2.51f * hb + 0.03f)) / (hb * (2.43f * hb + 0.59f) + 0.14f);
            int32_t ir = (int32_t)(mr * 4095.0f); if (ir < 0) ir = 0; if (ir > 4095) ir = 4095;
            int32_t ig = (int32_t)(mg * 4095.0f); if (ig < 0) ig = 0; if (ig > 4095) ig = 4095;
            int32_t ib = (int32_t)(mb * 4095.0f); if (ib < 0) ib = 0; if (ib > 4095) ib = 4095;
            r->fb_rgb[o + 0u] = r->srgb_lut[ir];
            r->fb_rgb[o + 1u] = r->srgb_lut[ig];
            r->fb_rgb[o + 2u] = r->srgb_lut[ib];
        }
    }

    /* === PASS 6: CRISP POST-TONEMAP HUD, HEALTH BARS & NAME BADGES === */
    /* 5 City Plot Badges + Golden Selection Frame */
    static const char *k_bld_names[6] = {"LIBRE", "FERME", "SCIERIE", "CARR.", "CASERNE", "FORGE"};
    static const uint8_t k_bld_col[6][3] = {
        {148, 158, 174}, {228, 188, 64}, {112, 204, 108},
        {178, 192, 212}, {88, 178, 248}, {255, 138, 52}
    };
    for (int32_t si = 0; si < ZC_CITY_NUM_SLOTS; si++) {
        int32_t pcx = use_painted ? (int32_t)(w * 6u / 100u) + si * ((wall_sx - (int32_t)(w * 17u / 100u)) / 4)
                                  : zc_city_plot_cx(si, w);
        int32_t k = hud->slot_kind[si];
        if (k < 0 || k > 5) k = 0;
        int32_t lv = hud->slot_lvl[si];
        int32_t bw_p = unit * 3 + 4;
        if (si == hud->selected_slot) {
            int32_t sx0 = pcx - bw_p / 2 - 3;
            int32_t sy0 = base_y - (use_painted ? (int32_t)(h * 15u / 100u) : unit * 4);
            int32_t sx1 = pcx + bw_p / 2 + 3;
            int32_t sy1 = base_y + 4;
            if (use_painted) {
                int32_t cl = 9;
                /* Top-left */
                zc_ldr_fill_rect(r->fb_rgb, w, h, sx0, sy0, sx0 + cl, sy0 + 1, 255u, 224u, 88u);
                zc_ldr_fill_rect(r->fb_rgb, w, h, sx0, sy0, sx0 + 1, sy0 + cl, 255u, 224u, 88u);
                /* Top-right */
                zc_ldr_fill_rect(r->fb_rgb, w, h, sx1 - cl, sy0, sx1, sy0 + 1, 255u, 224u, 88u);
                zc_ldr_fill_rect(r->fb_rgb, w, h, sx1 - 1, sy0, sx1, sy0 + cl, 255u, 224u, 88u);
                /* Bottom-left */
                zc_ldr_fill_rect(r->fb_rgb, w, h, sx0, sy1 - 1, sx0 + cl, sy1, 255u, 224u, 88u);
                zc_ldr_fill_rect(r->fb_rgb, w, h, sx0, sy1 - cl, sx0 + 1, sy1, 255u, 224u, 88u);
                /* Bottom-right */
                zc_ldr_fill_rect(r->fb_rgb, w, h, sx1 - cl, sy1 - 1, sx1, sy1, 255u, 224u, 88u);
                zc_ldr_fill_rect(r->fb_rgb, w, h, sx1 - 1, sy1 - cl, sx1, sy1, 255u, 224u, 88u);
            } else {
                zc_ldr_border(r->fb_rgb, w, h, sx0, sy0, sx1, sy1, 255u, 224u, 88u);
            }
        }
        char plbl[32];
        if (k == ZC_BLD_EMPTY) {
            snprintf(plbl, sizeof(plbl), "LIBRE");
        } else {
            snprintf(plbl, sizeof(plbl), "%s N.%d", k_bld_names[k], lv);
        }
        /* Stagger badge heights cleanly above every roof peak so adjacent badges NEVER collide */
        int32_t by = (k == ZC_BLD_BARRACKS) ? (base_y - unit * 5 - 26) :
                     ((si & 1) ? (base_y - unit * 4 - 20) : (base_y - unit * 4 - 4));
        zc_city_draw_badge(r->fb_rgb, w, h, pcx, by, plbl,
                           240u, 246u, 255u, k_bld_col[k][0], k_bld_col[k][1], k_bld_col[k][2]);
    }

    /* Two-Zone Divider Badges — placed cleanly in open sky above all building labels */
    zc_city_draw_badge(r->fb_rgb, w, h, wall_sx / 2 - 12, horizon_y - 108,
                       "VILLE (RESSOURCES)", 255u, 232u, 148u, 218u, 178u, 64u);
    zc_city_draw_badge(r->fb_rgb, w, h, wall_sx - wall_w / 2, base_y + unit * 3 + 4,
                       "REMPART", 220u, 228u, 240u, 148u, 158u, 176u);

    int32_t badge_y = tw_top - unit * 2 - 4;
    if (hud->wall_max_hp > 0) {
        int32_t bwid = unit * 5;
        int32_t bx = wall_sx - bwid / 2 - 4;
        int32_t by = badge_y - 10;
        int32_t fill = (hud->wall_hp * bwid) / hud->wall_max_hp;
        if (fill < 0) fill = 0;
        if (fill > bwid) fill = bwid;
        zc_ldr_fill_rect(r->fb_rgb, w, h, bx - 1, by - 1, bx + bwid + 1, by + 6, 12u, 14u, 20u);
        zc_ldr_fill_rect(r->fb_rgb, w, h, bx, by, bx + fill, by + 5, 72u, 228u, 132u);
        badge_y = by - 4;
    }
    char tw_lbl[32];
    snprintf(tw_lbl, sizeof(tw_lbl), "MUR N.%d ARCH:%d", hud->wall_lvl, hud->archers_count);
    zc_city_draw_badge(r->fb_rgb, w, h, wall_sx - tw_w / 2, badge_y,
                       tw_lbl, 255u, 232u, 148u, 232u, 184u, 72u);

    zc_city_draw_badge(r->fb_rgb, w, h, (int32_t)(w * 80u / 100u), horizon_y - 34,
                       "<- VAGUES ENNEMIES", 255u, 178u, 168u, 212u, 68u, 68u);

    /* Floating ELITE badges + group SOLDATS/ENNEMIS labels */
    int32_t def_sum_x = 0, def_cnt = 0, ene_sum_x = 0, ene_cnt = 0;
    for (uint32_t i = 0u; i < n; i++) {
        const ZcCityDrawEnt *e = &r->ents[i];
        int32_t sx = zc_city_world_to_sx(e->x_q16, w);
        int32_t sy = zc_city_depth_to_sy(e->z_q16, h);
        if (e->kind == ZC_CITY_ENT_DEFENDER) { def_sum_x += sx; def_cnt++; }
        else if (e->kind == ZC_CITY_ENT_ENEMY) { ene_sum_x += sx; ene_cnt++; }
        else if (e->kind == ZC_CITY_ENT_ELITE) {
            int32_t sc = unit * 3 / 2;
            zc_city_draw_badge(r->fb_rgb, w, h, sx, sy - sc * 3 - 4,
                               "ELITE", 255u, 214u, 112u, 236u, 132u, 44u);
        }
        if (e->kind != ZC_CITY_ENT_PROJECTILE && e->max_hp > 0 && e->hp < e->max_hp) {
            int32_t sc = (e->kind == ZC_CITY_ENT_ELITE) ? (unit * 3 / 2) : unit;
            int32_t bwid = sc + 4;
            int32_t bx = sx - bwid / 2, by = sy - sc * 3;
            int32_t fill = (e->hp * bwid) / e->max_hp;
            if (fill < 0) fill = 0;
            zc_ldr_fill_rect(r->fb_rgb, w, h, bx, by, bx + bwid, by + 3, 20u, 16u, 20u);
            zc_ldr_fill_rect(r->fb_rgb, w, h, bx, by, bx + fill, by + 3,
                             e->kind == ZC_CITY_ENT_DEFENDER ? 72u : 238u,
                             e->kind == ZC_CITY_ENT_DEFENDER ? 204u : 82u,
                             e->kind == ZC_CITY_ENT_DEFENDER ? 255u : 68u);
        }
    }
    if (def_cnt > 0) {
        zc_city_draw_badge(r->fb_rgb, w, h, def_sum_x / def_cnt, (int32_t)(h * 88u / 100u),
                           "SOLDATS", 168u, 224u, 255u, 64u, 168u, 240u);
    }
    if (ene_cnt > 0) {
        zc_city_draw_badge(r->fb_rgb, w, h, ene_sum_x / ene_cnt, (int32_t)(h * 88u / 100u),
                           "ENNEMIS", 255u, 178u, 178u, 224u, 68u, 68u);
    }

    int32_t sc = 1;
    int32_t top_h = 22;
    zc_ldr_fill_rect_alpha(r->fb_rgb, w, h, 0, 0, (int32_t)w - 1, top_h, 8u, 12u, 22u, 228u);
    zc_ldr_fill_rect(r->fb_rgb, w, h, 0, top_h, (int32_t)w - 1, top_h, 64u, 148u, 212u);
    char line1[200];
    snprintf(line1, sizeof(line1),
             "VAGUE:%d REC:%d EQ:%d  |  OR:%d(+%d) BOIS:%d(+%d) PIERRE:%d(+%d)  |  POP:%d/%d MUR:%d/%d ENN:%d",
             hud->wave, hud->best_wave, hud->equilibrium_wave,
             hud->gold, hud->gold_per_sec,
             hud->wood, hud->wood_per_sec,
             hud->stone, hud->stone_per_sec,
             hud->defenders_alive + hud->archers_count, hud->pop_max,
             hud->wall_hp, hud->wall_max_hp, hud->enemies_alive);
    zc_city_draw_text(r->fb_rgb, w, h, 8, 7, sc, line1, 228u, 244u, 255u);

    int32_t bot_h = 22;
    int32_t bot_y = (int32_t)h - bot_h;
    zc_ldr_fill_rect_alpha(r->fb_rgb, w, h, 0, bot_y, (int32_t)w - 1, (int32_t)h - 1, 8u, 12u, 22u, 228u);
    zc_ldr_fill_rect(r->fb_rgb, w, h, 0, bot_y, (int32_t)w - 1, bot_y, 218u, 168u, 64u);
    char line2[200];
    snprintf(line2, sizeof(line2),
             "VILLE:[A/D]PLOT [1]FERME [2]SCIE [3]CARR [4]CAS [5]FORGE  |  MUR:[6]SOLD [7]ARCH [8]MUR [T]AUTO:%s [S]%s [Q]%s",
             hud->auto_recruit ? "ON" : "OFF",
             zc_city_style_name(hud->style), zc_eng_tier_name(tier));
    zc_city_draw_text(r->fb_rgb, w, h, 8, bot_y + 7, sc, line2, 252u, 220u, 112u);

    r->last_fnv1a = zc_eng_fnv1a_update(zc_eng_fnv1a_init(), r->fb_rgb, (size_t)w * (size_t)h * 3u);
    r->last_frame_ns = zc_eng_now_ns() - t0;
}

static inline void zc_city_blit_filmstrip_slot(ZcCityRenderer *r, int32_t slot) {
    if (r == NULL || r->filmstrip_rgb == NULL || slot < 0 || slot >= 8) return;
    uint32_t col = (uint32_t)slot % 4u;
    uint32_t row = (uint32_t)slot / 4u;
    const uint32_t cw = 160u, ch = 90u, fw = 640u;
    for (uint32_t y = 0u; y < ch; y++) {
        uint32_t sy = (y * r->height) / ch;
        uint32_t dy = row * ch + y;
        for (uint32_t x = 0u; x < cw; x++) {
            uint32_t sx = (x * r->width) / cw;
            uint32_t dx = col * cw + x;
            size_t so = ((size_t)sy * (size_t)r->width + (size_t)sx) * 3u;
            size_t doff = ((size_t)dy * (size_t)fw + (size_t)dx) * 3u;
            r->filmstrip_rgb[doff + 0u] = r->fb_rgb[so + 0u];
            r->filmstrip_rgb[doff + 1u] = r->fb_rgb[so + 1u];
            r->filmstrip_rgb[doff + 2u] = r->fb_rgb[so + 2u];
        }
    }
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_CITY_25D_H */
