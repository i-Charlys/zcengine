/*
 * zc_city_25d.h — ZCEngine 2.5D Side-Perspective City Defense Renderer
 *
 * Strictly ISO C11, ZERO malloc/calloc/realloc/free (all buffers carved from ZcEngArena):
 *   - Procedural textures: stone masonry bricks, mortar, timber & shingled roofs,
 *     animated wheat stalks, textured grass/cobblestone road, cracked battlefield dirt,
 *     twilight sky with moon, stars, and 2-layer snow-capped parallax mountains
 *   - Recognizable 2.5D silhouettes:
 *       * LEFT  (x in [-10, -2]): Citadelle (stone keep + banner), Fermes (barn + animated wheat),
 *                                 Caserne (half-timbered barracks + shield crest)
 *       * CENTER(x in [-2,   0]): Rempart (crenellated stone wall + iron gate + HP bar) &
 *                                 Tour (wooden hoarding + slate roof + ballista + fire flash)
 *       * RIGHT (x in [0,  +12]): Battleground lane with animated Soldats, Ennemis, Elites & Arrows
 *   - Crisp 5x7 bitmap font + semi-transparent floating name badges
 *   - Quality tiers (`ultra` -> `potato`) genuinely scale resolution, shadows, sky/mountains, & texture detail
 */

#ifndef ZC_CITY_25D_H
#define ZC_CITY_25D_H

#include "zc_eng_arena.h"
#include "zc_eng_rendergraph.h"

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_CITY_MAX_W 960U
#define ZC_CITY_MAX_H 540U
#define ZC_CITY_MAX_PIXELS (ZC_CITY_MAX_W * ZC_CITY_MAX_H)
#define ZC_CITY_MAX_DRAW_ENTS 384U

#define ZC_CITY_ENT_ENEMY 0U
#define ZC_CITY_ENT_ELITE 1U
#define ZC_CITY_ENT_DEFENDER 2U
#define ZC_CITY_ENT_PROJECTILE 3U

typedef struct ZcCityDrawEnt {
    int32_t x_q16;   /* World X: -10..+12 in Q16.16 */
    int32_t z_q16;   /* Depth lane Z: -1..+1 in Q16.16 (2.5D parallax) */
    int32_t hp;
    int32_t max_hp;
    uint32_t kind;   /* ENEMY, ELITE, DEFENDER, PROJECTILE */
} ZcCityDrawEnt;

typedef struct ZcCityHudState {
    int32_t wave;
    int32_t best_wave;
    int32_t equilibrium_wave;
    int32_t gold;
    int32_t gold_per_sec;
    int32_t wall_hp;
    int32_t wall_max_hp;
    int32_t farm_lvl;
    int32_t tower_lvl;
    int32_t wall_lvl;
    int32_t army_lvl;
    int32_t enemies_alive;
    int32_t defenders_alive;
    int32_t equilibrium_hold; /* 1 if stabilized/farming equilibrium wave */
    int32_t tick;
    int32_t tier;
    int32_t tower_fire_flash;
} ZcCityHudState;

typedef struct ZcCityRenderer {
    uint8_t *fb_rgb;        /* RGB8 framebuffer (up to 960x540) */
    uint8_t *filmstrip_rgb; /* 2x4 contact sheet (640x180) */
    ZcCityDrawEnt ents[ZC_CITY_MAX_DRAW_ENTS];
    uint32_t ent_count;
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

static inline int zc_city_renderer_init(ZcCityRenderer *r, ZcEngArena *arena) {
    if (r == NULL || arena == NULL) return ZC_ENG_ERR_ARG;
    memset(r, 0, sizeof(*r));
    r->fb_rgb = zc_eng_arena_carve(arena, (size_t)ZC_CITY_MAX_PIXELS * 3u, 128u);
    r->filmstrip_rgb = zc_eng_arena_carve(arena, 640u * 180u * 3u, 128u);
    if (r->fb_rgb == NULL || r->filmstrip_rgb == NULL) return ZC_ENG_ERR_OOM;
    return ZC_ENG_OK;
}

/* =========================================================================
 * Deterministic Pixel & Texture Helpers (Zero Float, Zero Malloc)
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

static inline void zc_city_put_px(uint8_t *fb, uint32_t w, uint32_t h,
                                  int32_t x, int32_t y, uint8_t r, uint8_t g, uint8_t b) {
    if (x < 0 || y < 0 || x >= (int32_t)w || y >= (int32_t)h) return;
    size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
    fb[o + 0u] = r; fb[o + 1u] = g; fb[o + 2u] = b;
}

static inline void zc_city_fill_rect(uint8_t *fb, uint32_t w, uint32_t h,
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

static inline void zc_city_fill_rect_alpha(uint8_t *fb, uint32_t w, uint32_t h,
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

static inline void zc_city_draw_rect_border(uint8_t *fb, uint32_t w, uint32_t h,
                                            int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                            uint8_t r, uint8_t g, uint8_t b) {
    zc_city_fill_rect(fb, w, h, x0, y0, x1, y0, r, g, b);
    zc_city_fill_rect(fb, w, h, x0, y1, x1, y1, r, g, b);
    zc_city_fill_rect(fb, w, h, x0, y0, x0, y1, r, g, b);
    zc_city_fill_rect(fb, w, h, x1, y0, x1, y1, r, g, b);
}

static inline void zc_city_fill_circle(uint8_t *fb, uint32_t w, uint32_t h,
                                       int32_t cx, int32_t cy, int32_t rad,
                                       uint8_t r, uint8_t g, uint8_t b) {
    int32_t r2 = rad * rad;
    for (int32_t dy = -rad; dy <= rad; dy++) {
        for (int32_t dx = -rad; dx <= rad; dx++) {
            if (dx * dx + dy * dy <= r2) {
                zc_city_put_px(fb, w, h, cx + dx, cy + dy, r, g, b);
            }
        }
    }
}

/* Stone masonry brick texture with alternating running bond & noise grain */
static inline void zc_city_fill_stone_bricks(uint8_t *fb, uint32_t w, uint32_t h,
                                             int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                             int32_t brick_w, int32_t brick_h,
                                             uint8_t br, uint8_t bg, uint8_t bb) {
    if (brick_w < 4) brick_w = 4;
    if (brick_h < 3) brick_h = 3;
    int32_t sx0 = x0 < 0 ? 0 : x0;
    int32_t sy0 = y0 < 0 ? 0 : y0;
    int32_t sx1 = x1 >= (int32_t)w ? (int32_t)w - 1 : x1;
    int32_t sy1 = y1 >= (int32_t)h ? (int32_t)h - 1 : y1;
    for (int32_t y = sy0; y <= sy1; y++) {
        int32_t ly = y - y0;
        int32_t row = ly / brick_h;
        int32_t ry = ly % brick_h;
        int32_t row_off = (row & 1) ? (brick_w / 2) : 0;
        for (int32_t x = sx0; x <= sx1; x++) {
            int32_t lx = x - x0 + row_off;
            int32_t col = lx / brick_w;
            int32_t rx = lx % brick_w;
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            if (ry == 0 || rx == 0) {
                /* Dark mortar seam */
                fb[o + 0u] = zc_city_clamp_u8((int32_t)br - 46);
                fb[o + 1u] = zc_city_clamp_u8((int32_t)bg - 46);
                fb[o + 2u] = zc_city_clamp_u8((int32_t)bb - 42);
            } else {
                uint32_t bh = zc_city_hash2d(col, row);
                int32_t bvar = (int32_t)(bh & 31u) - 16;
                int32_t grain = (int32_t)(zc_city_hash2d(x, y) & 15u) - 8;
                int32_t bevel = (ry == 1 || rx == 1) ? 14 : ((ry == brick_h - 1) ? -12 : 0);
                int32_t d = bvar + grain + bevel;
                fb[o + 0u] = zc_city_clamp_u8((int32_t)br + d);
                fb[o + 1u] = zc_city_clamp_u8((int32_t)bg + d);
                fb[o + 2u] = zc_city_clamp_u8((int32_t)bb + d);
            }
        }
    }
}

/* Horizontal wood planks / siding with grain */
static inline void zc_city_fill_wood(uint8_t *fb, uint32_t w, uint32_t h,
                                     int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                     int32_t plank_h, uint8_t br, uint8_t bg, uint8_t bb) {
    if (plank_h < 3) plank_h = 3;
    int32_t sx0 = x0 < 0 ? 0 : x0;
    int32_t sy0 = y0 < 0 ? 0 : y0;
    int32_t sx1 = x1 >= (int32_t)w ? (int32_t)w - 1 : x1;
    int32_t sy1 = y1 >= (int32_t)h ? (int32_t)h - 1 : y1;
    for (int32_t y = sy0; y <= sy1; y++) {
        int32_t ly = y - y0;
        int32_t plank = ly / plank_h;
        int32_t ry = ly % plank_h;
        int32_t pvar = (int32_t)(zc_city_hash2d(plank, 91) & 15u) - 8;
        for (int32_t x = sx0; x <= sx1; x++) {
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            if (ry == 0) {
                fb[o + 0u] = zc_city_clamp_u8((int32_t)br - 36);
                fb[o + 1u] = zc_city_clamp_u8((int32_t)bg - 30);
                fb[o + 2u] = zc_city_clamp_u8((int32_t)bb - 24);
            } else {
                int32_t g = (int32_t)(zc_city_hash2d(x / 5, y) & 15u) - 8;
                int32_t d = pvar + g;
                fb[o + 0u] = zc_city_clamp_u8((int32_t)br + d);
                fb[o + 1u] = zc_city_clamp_u8((int32_t)bg + d);
                fb[o + 2u] = zc_city_clamp_u8((int32_t)bb + d);
            }
        }
    }
}

/* Extruded 2.5D pitched shingled roof (triangle gable + right depth slope) */
static inline void zc_city_draw_pitched_roof(uint8_t *fb, uint32_t w, uint32_t h,
                                             int32_t x0, int32_t base_y, int32_t rw, int32_t rh,
                                             int32_t depth, uint8_t rr, uint8_t rg, uint8_t rb) {
    if (rh < 2) rh = 2;
    for (int32_t dy = 0; dy < rh; dy++) {
        int32_t y = base_y - dy;
        int32_t inset = (dy * (rw / 2)) / rh;
        int32_t lx = x0 + inset;
        int32_t rx = x0 + rw - inset;
        int32_t tile_shade = ((dy % 4) == 0) ? -28 : ((((dy / 4) & 1) ? 8 : 0));
        zc_city_fill_rect(fb, w, h, lx, y, rx, y,
                          zc_city_clamp_u8((int32_t)rr + tile_shade),
                          zc_city_clamp_u8((int32_t)rg + tile_shade),
                          zc_city_clamp_u8((int32_t)rb + tile_shade));
        /* Side extruded roof slope */
        for (int32_t d = 1; d <= depth; d++) {
            int32_t sy = y - d / 2;
            zc_city_put_px(fb, w, h, rx + d, sy,
                           zc_city_clamp_u8((int32_t)rr * 170 / 256 + tile_shade / 2),
                           zc_city_clamp_u8((int32_t)rg * 170 / 256 + tile_shade / 2),
                           zc_city_clamp_u8((int32_t)rb * 170 / 256 + tile_shade / 2));
        }
    }
}

/* =========================================================================
 * Crisp 5x7 Bitmap Font (Uppercase ASCII + Digits + Punctuation)
 * Each glyph = 7 rows of 5-bit masks (MSB = leftmost pixel)
 * ========================================================================= */

static inline void zc_city_glyph_5x7(char c, uint8_t rows[7]) {
    static const uint8_t blank[7] = {0, 0, 0, 0, 0, 0, 0};
    static const uint8_t digits[10][7] = {
        {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, /* 0 */
        {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* 1 */
        {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, /* 2 */
        {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}, /* 3 */
        {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, /* 4 */
        {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, /* 5 */
        {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, /* 6 */
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, /* 7 */
        {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, /* 8 */
        {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}, /* 9 */
    };
    static const uint8_t letters[26][7] = {
        {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, /* A */
        {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, /* B */
        {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, /* C */
        {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C}, /* D */
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, /* E */
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, /* F */
        {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, /* G */
        {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, /* H */
        {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* I */
        {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, /* J */
        {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, /* K */
        {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, /* L */
        {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, /* M */
        {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}, /* N */
        {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, /* O */
        {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, /* P */
        {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, /* Q */
        {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, /* R */
        {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, /* S */
        {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, /* T */
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, /* U */
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, /* V */
        {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}, /* W */
        {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}, /* X */
        {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, /* Y */
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}, /* Z */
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
    if (len <= 0) return 0;
    return len * 6 * scale - scale;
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
                    zc_city_fill_rect(fb, w, h,
                                      cx + col * scale, y + row * scale,
                                      cx + (col + 1) * scale - 1, y + (row + 1) * scale - 1,
                                      r, g, b);
                }
            }
        }
        cx += 6 * scale;
    }
}

/* Semi-transparent centered pill label floating cleanly above buildings/units */
static inline void zc_city_draw_badge(uint8_t *fb, uint32_t w, uint32_t h,
                                      int32_t center_x, int32_t bottom_y,
                                      const char *text,
                                      uint8_t tr, uint8_t tg, uint8_t tb,
                                      uint8_t br, uint8_t bg, uint8_t bb) {
    int32_t scale = 1;
    int32_t tw = zc_city_text_width(text, scale);
    int32_t th = 7 * scale;
    int32_t pad_x = 4, pad_y = 2;
    int32_t x0 = center_x - tw / 2 - pad_x;
    int32_t x1 = center_x + tw / 2 + pad_x;
    int32_t y1 = bottom_y;
    int32_t y0 = y1 - th - pad_y * 2;
    if (x0 < 2) { int32_t dx = 2 - x0; x0 += dx; x1 += dx; }
    if (x1 >= (int32_t)w - 2) { int32_t dx = x1 - ((int32_t)w - 3); x0 -= dx; x1 -= dx; }
    if (y0 < 24) { int32_t dy = 24 - y0; y0 += dy; y1 += dy; }
    zc_city_fill_rect_alpha(fb, w, h, x0, y0, x1, y1, 10u, 14u, 22u, 210u);
    zc_city_draw_rect_border(fb, w, h, x0, y0, x1, y1, br, bg, bb);
    zc_city_draw_text(fb, w, h, x0 + pad_x, y0 + pad_y, scale, text, tr, tg, tb);
}

/* =========================================================================
 * World <-> Screen Projection
 * ========================================================================= */

static inline int32_t zc_city_world_to_sx(int32_t x_q16, uint32_t w) {
    int64_t num = ((int64_t)x_q16 + 10LL * 65536LL) * (int64_t)w;
    return (int32_t)(num / (22LL * 65536LL));
}

static inline int32_t zc_city_depth_to_sy(int32_t z_q16, uint32_t h) {
    int32_t lane_top = (int32_t)(h * 64u / 100u);
    int32_t lane_h = (int32_t)(h * 22u / 100u);
    int64_t t = ((int64_t)z_q16 + 65536LL) * (int64_t)lane_h / (2LL * 65536LL);
    return lane_top + (int32_t)t;
}

/* =========================================================================
 * Detailed 2.5D Unit Silhouettes (Soldats, Ennemis, Elites, Flèches)
 * ========================================================================= */

static inline void zc_city_draw_unit(uint8_t *fb, uint32_t w, uint32_t h,
                                     const ZcCityDrawEnt *e, int32_t unit,
                                     int32_t tick, bool shadows) {
    int32_t sx = zc_city_world_to_sx(e->x_q16, w);
    int32_t sy = zc_city_depth_to_sy(e->z_q16, h);

    if (e->kind == ZC_CITY_ENT_PROJECTILE) {
        int32_t py = sy - unit * 2;
        /* Golden trail */
        zc_city_fill_rect_alpha(fb, w, h, sx - 16, py, sx - 4, py, 255u, 224u, 96u, 150u);
        /* Wood shaft */
        zc_city_fill_rect(fb, w, h, sx - 6, py, sx + 5, py + 1, 168u, 118u, 62u);
        /* Steel arrowhead pointing right */
        zc_city_fill_rect(fb, w, h, sx + 5, py - 2, sx + 7, py + 3, 210u, 222u, 238u);
        zc_city_fill_rect(fb, w, h, sx + 8, py - 1, sx + 9, py + 2, 240u, 246u, 255u);
        /* White fletching */
        zc_city_fill_rect(fb, w, h, sx - 8, py - 2, sx - 6, py - 1, 236u, 240u, 248u);
        zc_city_fill_rect(fb, w, h, sx - 8, py + 2, sx - 6, py + 3, 236u, 240u, 248u);
        return;
    }

    int32_t stride = ((tick / 4 + sx) & 1) ? 2 : -2;
    int32_t sc = (e->kind == ZC_CITY_ENT_ELITE) ? (unit * 3 / 2) : unit;
    if (sc < 6) sc = 6;
    if (shadows) {
        zc_city_fill_rect_alpha(fb, w, h, sx - sc * 3 / 4, sy - 2, sx + sc * 3 / 4, sy + 2,
                                8u, 10u, 16u, 140u);
    }

    if (e->kind == ZC_CITY_ENT_DEFENDER) {
        /* Defender Knight (facing RIGHT -> toward enemies) */
        int32_t leg_h = sc * 2 / 3;
        int32_t body_y = sy - leg_h - sc;
        int32_t head_y = body_y - sc * 3 / 4;
        /* Boots / animated legs */
        zc_city_fill_rect(fb, w, h, sx - sc / 3 + stride, sy - leg_h, sx - 1 + stride, sy, 48u, 58u, 76u);
        zc_city_fill_rect(fb, w, h, sx + 1 - stride, sy - leg_h, sx + sc / 3 - stride, sy, 58u, 70u, 92u);
        /* Steel/blue cuirass torso */
        zc_city_fill_rect(fb, w, h, sx - sc / 2, body_y, sx + sc / 2, body_y + sc, 48u, 118u, 198u);
        zc_city_draw_rect_border(fb, w, h, sx - sc / 2, body_y, sx + sc / 2, body_y + sc, 132u, 178u, 232u);
        /* Gold belt */
        zc_city_fill_rect(fb, w, h, sx - sc / 2, body_y + sc - 3, sx + sc / 2, body_y + sc - 1, 212u, 178u, 68u);
        /* Helmet + visor + crest plume */
        zc_city_fill_rect(fb, w, h, sx - sc / 3, head_y, sx + sc / 3, body_y, 172u, 186u, 204u);
        zc_city_fill_rect(fb, w, h, sx, head_y + 3, sx + sc / 3, head_y + 5, 22u, 32u, 48u);
        zc_city_fill_rect(fb, w, h, sx - sc / 3 - 2, head_y - 4, sx + 2, head_y, 56u, 188u, 248u);
        /* Shield on right side with cross emblem */
        zc_city_fill_rect(fb, w, h, sx + sc / 4, body_y + 1, sx + sc * 3 / 4, body_y + sc, 28u, 78u, 152u);
        zc_city_draw_rect_border(fb, w, h, sx + sc / 4, body_y + 1, sx + sc * 3 / 4, body_y + sc, 212u, 224u, 240u);
        zc_city_fill_rect(fb, w, h, sx + sc / 2, body_y + 3, sx + sc / 2 + 1, body_y + sc - 2, 240u, 248u, 255u);
        /* Upright steel sword */
        zc_city_fill_rect(fb, w, h, sx + sc * 3 / 4, body_y - sc, sx + sc * 3 / 4 + 2, body_y + 2, 212u, 226u, 244u);
        zc_city_fill_rect(fb, w, h, sx + sc * 3 / 4 - 2, body_y + 1, sx + sc * 3 / 4 + 4, body_y + 3, 220u, 184u, 72u);
    } else if (e->kind == ZC_CITY_ENT_ELITE) {
        /* Elite Brute (facing LEFT <- toward wall) */
        int32_t leg_h = sc * 2 / 3;
        int32_t body_y = sy - leg_h - sc * 5 / 4;
        int32_t head_y = body_y - sc * 2 / 3;
        /* Heavy greaves */
        zc_city_fill_rect(fb, w, h, sx - sc / 2 - stride, sy - leg_h, sx - 2 - stride, sy, 68u, 44u, 36u);
        zc_city_fill_rect(fb, w, h, sx + 2 + stride, sy - leg_h, sx + sc / 2 + stride, sy, 56u, 36u, 30u);
        /* Massive bronze/ember plate armor */
        zc_city_fill_rect(fb, w, h, sx - sc * 2 / 3, body_y, sx + sc * 2 / 3, body_y + sc * 5 / 4, 188u, 88u, 34u);
        zc_city_draw_rect_border(fb, w, h, sx - sc * 2 / 3, body_y, sx + sc * 2 / 3, body_y + sc * 5 / 4, 248u, 168u, 62u);
        /* Spiked pauldrons */
        zc_city_fill_rect(fb, w, h, sx - sc, body_y - 3, sx - sc / 3, body_y + 8, 96u, 52u, 36u);
        zc_city_fill_rect(fb, w, h, sx + sc / 3, body_y - 3, sx + sc, body_y + 8, 96u, 52u, 36u);
        zc_city_fill_rect(fb, w, h, sx - sc + 1, body_y - 8, sx - sc + 4, body_y - 3, 224u, 224u, 232u);
        zc_city_fill_rect(fb, w, h, sx + sc - 4, body_y - 8, sx + sc - 1, body_y - 3, 224u, 224u, 232u);
        /* Horned iron helm + glowing yellow eyes */
        zc_city_fill_rect(fb, w, h, sx - sc / 2, head_y, sx + sc / 2, body_y, 76u, 48u, 44u);
        zc_city_fill_rect(fb, w, h, sx - sc / 2 + 2, head_y + 4, sx - sc / 2 + 6, head_y + 7, 255u, 224u, 64u);
        zc_city_fill_rect(fb, w, h, sx - sc / 2 - 4, head_y - 6, sx - sc / 2, head_y + 2, 232u, 222u, 198u);
        zc_city_fill_rect(fb, w, h, sx + sc / 2, head_y - 6, sx + sc / 2 + 4, head_y + 2, 232u, 222u, 198u);
        /* Great Siege Hammer facing left */
        zc_city_fill_rect(fb, w, h, sx - sc - 2, body_y - sc / 2, sx - sc + 1, body_y + sc, 132u, 88u, 48u);
        zc_city_fill_rect(fb, w, h, sx - sc - 8, body_y - sc / 2 - 4, sx - sc + 6, body_y - sc / 2 + 6, 138u, 146u, 162u);
        zc_city_draw_badge(fb, w, h, sx, head_y - 10, "ELITE", 255u, 214u, 112u, 236u, 132u, 44u);
    } else {
        /* Standard Enemy Raider (facing LEFT <- toward wall) */
        int32_t leg_h = sc * 2 / 3;
        int32_t body_y = sy - leg_h - sc;
        int32_t head_y = body_y - sc * 3 / 4;
        /* Legs */
        zc_city_fill_rect(fb, w, h, sx - sc / 3 - stride, sy - leg_h, sx - 1 - stride, sy, 58u, 36u, 36u);
        zc_city_fill_rect(fb, w, h, sx + 1 + stride, sy - leg_h, sx + sc / 3 + stride, sy, 48u, 30u, 32u);
        /* Crimson raider tunic & leather strap */
        zc_city_fill_rect(fb, w, h, sx - sc / 2, body_y, sx + sc / 2, body_y + sc, 186u, 44u, 52u);
        zc_city_draw_rect_border(fb, w, h, sx - sc / 2, body_y, sx + sc / 2, body_y + sc, 120u, 24u, 32u);
        zc_city_fill_rect(fb, w, h, sx - sc / 2, body_y + sc / 2, sx + sc / 2, body_y + sc / 2 + 2, 74u, 48u, 34u);
        /* Iron spiked helmet + glowing eye */
        zc_city_fill_rect(fb, w, h, sx - sc / 3, head_y, sx + sc / 3, body_y, 72u, 64u, 72u);
        zc_city_fill_rect(fb, w, h, sx - sc / 3 + 1, head_y + 3, sx - sc / 3 + 4, head_y + 5, 255u, 208u, 64u);
        zc_city_fill_rect(fb, w, h, sx - 1, head_y - 4, sx + 1, head_y, 204u, 204u, 216u);
        /* Raider axe raised toward wall */
        zc_city_fill_rect(fb, w, h, sx - sc * 3 / 4, body_y - sc / 2, sx - sc * 3 / 4 + 2, body_y + sc / 2, 128u, 82u, 44u);
        zc_city_fill_rect(fb, w, h, sx - sc * 3 / 4 - 5, body_y - sc / 2, sx - sc * 3 / 4, body_y - sc / 2 + 7, 192u, 202u, 216u);
    }

    /* Unit HP bar when damaged */
    if (e->max_hp > 0 && e->hp < e->max_hp) {
        int32_t bw = sc + 4;
        int32_t bx = sx - bw / 2;
        int32_t by = sy - sc * 3;
        int32_t fill = (e->hp * bw) / e->max_hp;
        if (fill < 0) fill = 0;
        if (fill > bw) fill = bw;
        zc_city_fill_rect(fb, w, h, bx, by, bx + bw, by + 3, 20u, 16u, 20u);
        uint8_t hr = (e->kind == ZC_CITY_ENT_DEFENDER) ? 72u : 238u;
        uint8_t hg = (e->kind == ZC_CITY_ENT_DEFENDER) ? 204u : 82u;
        uint8_t hb = (e->kind == ZC_CITY_ENT_DEFENDER) ? 255u : 68u;
        zc_city_fill_rect(fb, w, h, bx, by, bx + fill, by + 3, hr, hg, hb);
    }
}

/* =========================================================================
 * Main 2.5D Frame Renderer
 * ========================================================================= */

static inline void zc_city_render_frame(ZcCityRenderer *r, const ZcCityHudState *hud) {
    uint64_t t0 = zc_eng_now_ns();
    uint32_t tier = (hud->tier < 0) ? 0u : (uint32_t)hud->tier;
    uint32_t w = zc_city_tier_w(tier);
    uint32_t h = zc_city_tier_h(tier);
    r->width = w;
    r->height = h;
    bool rich_fx = (tier <= ZC_TIER_MEDIUM);
    bool shadows = (tier <= ZC_TIER_LOW);

    int32_t horizon_y = (int32_t)(h * 56u / 100u);
    int32_t wall_sx = zc_city_world_to_sx(0, w);
    int32_t unit = (int32_t)(h / 30u);
    if (unit < 6) unit = 6;

    /* 1. Twilight sky gradient + stars + moon + 2-layer snow-capped mountains */
    for (uint32_t y = 0u; y < (uint32_t)horizon_y; y++) {
        uint32_t t = (y * 255u) / (uint32_t)horizon_y;
        uint8_t sr = (uint8_t)(12u + (t * 30u) / 255u);
        uint8_t sg = (uint8_t)(20u + (t * 42u) / 255u);
        uint8_t sb = (uint8_t)(46u + (t * 64u) / 255u);
        for (uint32_t x = 0u; x < w; x++) {
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            r->fb_rgb[o + 0u] = sr;
            r->fb_rgb[o + 1u] = sg;
            r->fb_rgb[o + 2u] = sb;
        }
    }

    if (rich_fx) {
        /* Twinkling stars */
        for (int32_t i = 0; i < 42; i++) {
            uint32_t sh = zc_city_hash2d(i, 777);
            int32_t sx = (int32_t)(sh % w);
            int32_t sy = 28 + (int32_t)((sh >> 10u) % (uint32_t)(horizon_y / 2));
            uint8_t br = (uint8_t)(175u + (((sh >> 20u) + (uint32_t)hud->tick / 6u) & 63u));
            zc_city_put_px(r->fb_rgb, w, h, sx, sy, br, br, 255u);
        }
        /* Moon */
        int32_t mx = (int32_t)(w * 78u / 100u);
        int32_t my = (int32_t)(h * 18u / 100u);
        zc_city_fill_circle(r->fb_rgb, w, h, mx, my, unit + 4, 240u, 236u, 208u);
        zc_city_fill_circle(r->fb_rgb, w, h, mx + 5, my - 3, unit + 2, 20u, 32u, 64u);

        /* Distant mountain range with snow caps */
        for (uint32_t x = 0u; x < w; x++) {
            int32_t p1 = (int32_t)((x * 2u + 30u) % 240u);
            if (p1 > 120) p1 = 240 - p1;
            int32_t ridge1 = horizon_y - (int32_t)(h / 11u) - (p1 * (int32_t)h) / 950;
            zc_city_fill_rect(r->fb_rgb, w, h, (int32_t)x, ridge1, (int32_t)x, horizon_y, 32u, 44u, 72u);
            if (ridge1 < horizon_y - (int32_t)(h / 6u)) {
                zc_city_fill_rect(r->fb_rgb, w, h, (int32_t)x, ridge1, (int32_t)x, ridge1 + 8, 178u, 194u, 218u);
            }
            /* Closer hills */
            int32_t p2 = (int32_t)((x * 3u + 110u) % 180u);
            if (p2 > 90) p2 = 180 - p2;
            int32_t ridge2 = horizon_y - (int32_t)(h / 24u) - (p2 * (int32_t)h) / 1300;
            zc_city_fill_rect(r->fb_rgb, w, h, (int32_t)x, ridge2, (int32_t)x, horizon_y, 24u, 38u, 54u);
        }
    }

    /* 2. Ground plane: LEFT = textured grass + cobblestone lane, RIGHT = cracked dirt battlefield */
    int32_t road_y0 = (int32_t)(h * 70u / 100u);
    int32_t road_y1 = (int32_t)(h * 79u / 100u);
    for (uint32_t y = (uint32_t)horizon_y; y < h; y++) {
        bool on_road = ((int32_t)y >= road_y0 && (int32_t)y <= road_y1);
        for (uint32_t x = 0u; x < w; x++) {
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            uint32_t nh = zc_city_hash2d((int32_t)x, (int32_t)y);
            int32_t grain = (int32_t)(nh & 15u) - 8;
            bool is_city = ((int32_t)x < wall_sx);
            if (on_road) {
                if (is_city) {
                    /* Cobblestone road inside the city */
                    int32_t cob = (((int32_t)x % 14 == 0) || ((int32_t)y % 8 == 0)) ? -22 : grain;
                    r->fb_rgb[o + 0u] = zc_city_clamp_u8(116 + cob);
                    r->fb_rgb[o + 1u] = zc_city_clamp_u8(112 + cob);
                    r->fb_rgb[o + 2u] = zc_city_clamp_u8(102 + cob);
                } else {
                    /* Worn dirt march track */
                    int32_t track = ((nh & 63u) == 0u) ? -18 : grain;
                    r->fb_rgb[o + 0u] = zc_city_clamp_u8(94 + track);
                    r->fb_rgb[o + 1u] = zc_city_clamp_u8(74 + track);
                    r->fb_rgb[o + 2u] = zc_city_clamp_u8(58 + track);
                }
            } else if (is_city) {
                /* Lush green pasture with grass blades */
                int32_t blade = ((nh & 31u) < 4u) ? 16 : (((nh & 63u) == 63u) ? -16 : grain / 2);
                r->fb_rgb[o + 0u] = zc_city_clamp_u8(42 + blade);
                r->fb_rgb[o + 1u] = zc_city_clamp_u8(96 + blade);
                r->fb_rgb[o + 2u] = zc_city_clamp_u8(44 + blade / 2);
            } else {
                /* Scorched battlefield dirt with scattered pebbles */
                int32_t rock = ((nh & 127u) == 0u) ? 28 : (((nh & 63u) == 1u) ? -18 : grain);
                r->fb_rgb[o + 0u] = zc_city_clamp_u8(62 + rock);
                r->fb_rgb[o + 1u] = zc_city_clamp_u8(50 + rock);
                r->fb_rgb[o + 2u] = zc_city_clamp_u8(48 + rock);
            }
        }
    }

    int32_t base_y = (int32_t)(h * 66u / 100u);

    /* 3. LEFT SIDE — CITADELLE (stone masonry keep + battlements + arched gate + animated flag) */
    int32_t keep_x = zc_city_world_to_sx(-9 * 65536, w);
    int32_t keep_w = unit * 4 + unit / 2;
    int32_t keep_h = unit * 6;
    int32_t keep_top = base_y - keep_h;
    if (shadows) {
        zc_city_fill_rect_alpha(r->fb_rgb, w, h, keep_x + 4, base_y - 2,
                                keep_x + keep_w + unit + 6, base_y + 6, 8u, 12u, 16u, 130u);
    }
    zc_city_fill_stone_bricks(r->fb_rgb, w, h, keep_x, keep_top, keep_x + keep_w, base_y,
                              unit, unit / 2 + 2, 118u, 128u, 148u);
    /* Right extruded wall of Citadelle */
    zc_city_fill_stone_bricks(r->fb_rgb, w, h, keep_x + keep_w + 1, keep_top + 2,
                              keep_x + keep_w + unit, base_y - 2,
                              unit / 2 + 2, unit / 2 + 2, 82u, 90u, 108u);
    /* Battlements (merlons) */
    for (int32_t c = 0; c < 4; c++) {
        int32_t cx = keep_x + c * (keep_w / 4) + 2;
        zc_city_fill_stone_bricks(r->fb_rgb, w, h, cx, keep_top - unit / 2, cx + unit - 2, keep_top,
                                  unit / 2, 4, 138u, 148u, 168u);
    }
    /* Torch-lit windows */
    zc_city_fill_rect(r->fb_rgb, w, h, keep_x + unit, keep_top + unit, keep_x + unit + 8, keep_top + unit + 12, 255u, 198u, 88u);
    zc_city_fill_rect(r->fb_rgb, w, h, keep_x + keep_w - unit - 8, keep_top + unit, keep_x + keep_w - unit, keep_top + unit + 12, 255u, 198u, 88u);
    /* Iron-bound wooden gate */
    zc_city_fill_wood(r->fb_rgb, w, h, keep_x + keep_w / 2 - unit / 2, base_y - unit * 2,
                      keep_x + keep_w / 2 + unit / 2, base_y, 5, 108u, 68u, 38u);
    zc_city_draw_rect_border(r->fb_rgb, w, h, keep_x + keep_w / 2 - unit / 2, base_y - unit * 2,
                             keep_x + keep_w / 2 + unit / 2, base_y, 52u, 48u, 52u);
    /* Flagpole & waving cyan banner */
    int32_t flag_x = keep_x + keep_w / 2;
    zc_city_fill_rect(r->fb_rgb, w, h, flag_x, keep_top - unit * 2 - 4, flag_x + 2, keep_top - 1, 178u, 152u, 112u);
    int32_t wave = ((hud->tick / 6) & 1) ? 2 : -1;
    zc_city_fill_rect(r->fb_rgb, w, h, flag_x + 3, keep_top - unit * 2 - 3 + wave,
                      flag_x + unit * 2, keep_top - unit - 4 + wave, 48u, 188u, 236u);
    zc_city_fill_rect(r->fb_rgb, w, h, flag_x + 3, keep_top - unit * 2 + 2 + wave,
                      flag_x + unit * 2, keep_top - unit * 2 + 4 + wave, 240u, 248u, 255u);
    zc_city_draw_badge(r->fb_rgb, w, h, keep_x + keep_w / 2, keep_top - unit * 2 - 8,
                       "CITADELLE", 224u, 244u, 255u, 64u, 196u, 236u);

    /* 4. LEFT SIDE — FERMES (wooden barn + shingled roof + animated golden wheat plots) */
    int32_t farm_anchor_x = zc_city_world_to_sx(-6 * 65536, w);
    int32_t barn_w = unit * 3;
    int32_t barn_h = unit * 2;
    int32_t barn_top = base_y - barn_h - unit / 2;
    zc_city_fill_wood(r->fb_rgb, w, h, farm_anchor_x - unit, barn_top,
                      farm_anchor_x - unit + barn_w, barn_top + barn_h, 5, 148u, 68u, 48u);
    zc_city_draw_pitched_roof(r->fb_rgb, w, h, farm_anchor_x - unit - 4, barn_top,
                              barn_w + 8, unit + 4, unit / 2 + 2, 168u, 52u, 42u);
    zc_city_fill_rect(r->fb_rgb, w, h, farm_anchor_x - 2, barn_top + unit,
                      farm_anchor_x + unit - 2, barn_top + barn_h, 76u, 48u, 30u);

    int32_t farm_plots = hud->farm_lvl > 5 ? 5 : (hud->farm_lvl < 1 ? 1 : hud->farm_lvl);
    for (int32_t f = 0; f < farm_plots; f++) {
        int32_t fx = zc_city_world_to_sx((-9 + f) * 65536 + (f * 26000), w);
        int32_t fy = road_y1 + 6 + (f % 2) * (unit + 4);
        int32_t fw = unit * 2 + 6;
        int32_t fh = unit;
        /* Soil bed */
        zc_city_fill_wood(r->fb_rgb, w, h, fx, fy, fx + fw, fy + fh, 4, 88u, 62u, 34u);
        /* Swaying golden wheat stalks */
        int32_t sway = ((hud->tick / 8 + f) & 1) ? 1 : -1;
        for (int32_t sx_w = fx + 2; sx_w < fx + fw - 1; sx_w += 3) {
            uint8_t wr = (uint8_t)(218u + (zc_city_hash2d(sx_w, f) & 31u));
            zc_city_fill_rect(r->fb_rgb, w, h, sx_w + sway, fy - 4, sx_w + sway + 1, fy + fh - 3, wr, 184u, 48u);
        }
        if (((hud->tick / 6 + f) & 3) == 0) {
            zc_city_fill_rect(r->fb_rgb, w, h, fx + fw / 2, fy - 9, fx + fw / 2 + 3, fy - 6, 255u, 236u, 96u);
        }
    }
    char farm_lbl[32];
    snprintf(farm_lbl, sizeof(farm_lbl), "FERMES N.%d", hud->farm_lvl);
    zc_city_draw_badge(r->fb_rgb, w, h, farm_anchor_x + unit, barn_top - unit - 10,
                       farm_lbl, 255u, 236u, 148u, 218u, 178u, 52u);

    /* 5. LEFT SIDE — CASERNE (stone base + half-timbered upper + blue pitched roof + shield crest) */
    int32_t bar_x = zc_city_world_to_sx(-3 * 65536 - 16384, w);
    int32_t bar_w = unit * 3 + 4;
    int32_t bar_h = unit * (3 + (hud->army_lvl > 3 ? 2 : 1));
    int32_t bar_top = base_y - bar_h + unit;
    if (shadows) {
        zc_city_fill_rect_alpha(r->fb_rgb, w, h, bar_x + 4, base_y + unit - 2,
                                bar_x + bar_w + unit + 4, base_y + unit + 4, 8u, 12u, 16u, 120u);
    }
    /* Stone ground floor + timber upper floor */
    zc_city_fill_stone_bricks(r->fb_rgb, w, h, bar_x, base_y - unit, bar_x + bar_w, base_y + unit,
                              unit, 6, 122u, 128u, 138u);
    zc_city_fill_wood(r->fb_rgb, w, h, bar_x, bar_top, bar_x + bar_w, base_y - unit,
                      6, 186u, 172u, 146u);
    /* Timber framing cross-beams */
    zc_city_draw_rect_border(r->fb_rgb, w, h, bar_x, bar_top, bar_x + bar_w, base_y - unit, 84u, 56u, 36u);
    zc_city_fill_rect(r->fb_rgb, w, h, bar_x + bar_w / 2 - 1, bar_top, bar_x + bar_w / 2 + 1, base_y - unit, 84u, 56u, 36u);
    /* Side wall */
    zc_city_fill_stone_bricks(r->fb_rgb, w, h, bar_x + bar_w + 1, bar_top + 4,
                              bar_x + bar_w + unit, base_y + unit - 2, 8, 6, 92u, 98u, 112u);
    /* Blue shingled pitched roof */
    zc_city_draw_pitched_roof(r->fb_rgb, w, h, bar_x - 4, bar_top, bar_w + 8, unit + unit / 2, unit, 48u, 96u, 168u);
    /* Barracks shield emblem + gate */
    zc_city_fill_rect(r->fb_rgb, w, h, bar_x + bar_w / 2 - 5, bar_top + 4,
                      bar_x + bar_w / 2 + 5, bar_top + 14, 48u, 128u, 224u);
    zc_city_draw_rect_border(r->fb_rgb, w, h, bar_x + bar_w / 2 - 5, bar_top + 4,
                             bar_x + bar_w / 2 + 5, bar_top + 14, 220u, 232u, 248u);
    zc_city_fill_wood(r->fb_rgb, w, h, bar_x + bar_w / 2 - 7, base_y - 4,
                      bar_x + bar_w / 2 + 7, base_y + unit, 5, 92u, 58u, 34u);
    char bar_lbl[32];
    snprintf(bar_lbl, sizeof(bar_lbl), "CASERNE N.%d", hud->army_lvl);
    zc_city_draw_badge(r->fb_rgb, w, h, bar_x + bar_w / 2, bar_top - unit - unit / 2 - 4,
                       bar_lbl, 168u, 224u, 255u, 64u, 148u, 228u);

    /* 6. CENTER — REMPART (stone wall + battlements + reinforced gate + HP bar) */
    int32_t wall_w = unit * 2 + 8;
    int32_t wall_h = unit * (4 + (hud->wall_lvl > 4 ? 3 : 2));
    int32_t wall_top = base_y - wall_h + unit * 2;
    int32_t wall_x0 = wall_sx - wall_w;
    if (shadows) {
        zc_city_fill_rect_alpha(r->fb_rgb, w, h, wall_x0 + 4, base_y + unit * 2 - 2,
                                wall_sx + unit + 8, base_y + unit * 2 + 6, 8u, 10u, 16u, 145u);
    }
    zc_city_fill_stone_bricks(r->fb_rgb, w, h, wall_x0, wall_top, wall_sx, base_y + unit * 2,
                              unit, 7, 136u, 144u, 158u);
    zc_city_fill_stone_bricks(r->fb_rgb, w, h, wall_sx + 1, wall_top + 2, wall_sx + unit, base_y + unit * 2 - 2,
                              8, 7, 94u, 102u, 118u);
    /* Wall battlements */
    for (int32_t m = 0; m < 3; m++) {
        int32_t mx = wall_x0 + m * (wall_w / 3) + 1;
        zc_city_fill_stone_bricks(r->fb_rgb, w, h, mx, wall_top - 8, mx + wall_w / 3 - 4, wall_top,
                                  8, 4, 156u, 164u, 178u);
    }
    /* Iron portcullis gate facing right */
    zc_city_fill_rect(r->fb_rgb, w, h, wall_x0 + 8, base_y - unit / 2, wall_sx - 6, base_y + unit * 2, 42u, 38u, 38u);
    for (int32_t gx = wall_x0 + 11; gx < wall_sx - 6; gx += 5) {
        zc_city_fill_rect(r->fb_rgb, w, h, gx, base_y - unit / 2, gx + 1, base_y + unit * 2, 92u, 98u, 108u);
    }
    zc_city_draw_badge(r->fb_rgb, w, h, wall_sx - wall_w / 2, base_y + unit * 3 + 12,
                       "REMPART", 220u, 228u, 240u, 148u, 158u, 176u);

    /* 7. CENTER — TOUR DE DEFENSE (stone shaft + wooden hoarding + slate roof + ballista + flash) */
    int32_t tw_w = unit * 2 + 4;
    int32_t tw_h = unit * (3 + (hud->tower_lvl > 5 ? 4 : hud->tower_lvl / 2 + 1));
    int32_t tw_x0 = wall_sx - tw_w;
    int32_t tw_top = wall_top - tw_h;
    zc_city_fill_stone_bricks(r->fb_rgb, w, h, tw_x0, tw_top, tw_x0 + tw_w, wall_top - 1,
                              unit / 2 + 4, 6, 142u, 148u, 162u);
    /* Timber hoarding balcony */
    zc_city_fill_wood(r->fb_rgb, w, h, tw_x0 - 4, tw_top, tw_x0 + tw_w + 4, tw_top + unit,
                      4, 128u, 88u, 48u);
    /* Arrow slit / glowing muzzle flash when firing */
    if (hud->tower_fire_flash > 0) {
        zc_city_fill_circle(r->fb_rgb, w, h, tw_x0 + tw_w + 6, tw_top + unit / 2, unit, 255u, 212u, 72u);
        zc_city_fill_circle(r->fb_rgb, w, h, tw_x0 + tw_w + 6, tw_top + unit / 2, unit / 2, 255u, 250u, 200u);
    } else {
        zc_city_fill_rect(r->fb_rgb, w, h, tw_x0 + tw_w / 2 - 2, tw_top + unit + 4,
                          tw_x0 + tw_w / 2 + 2, tw_top + unit * 2, 28u, 32u, 44u);
    }
    /* Slate pointed roof */
    zc_city_draw_pitched_roof(r->fb_rgb, w, h, tw_x0 - 6, tw_top, tw_w + 12, unit * 2, unit / 2 + 2, 62u, 82u, 128u);

    /* Wall HP Bar & Tour badge stacked cleanly above tower */
    int32_t badge_y = tw_top - unit * 2 - 4;
    if (hud->wall_max_hp > 0) {
        int32_t bw = unit * 5;
        int32_t bx = wall_sx - bw / 2 - 4;
        int32_t by = badge_y - 10;
        int32_t fill = (hud->wall_hp * bw) / hud->wall_max_hp;
        if (fill < 0) fill = 0;
        if (fill > bw) fill = bw;
        zc_city_fill_rect(r->fb_rgb, w, h, bx - 1, by - 1, bx + bw + 1, by + 6, 12u, 14u, 20u);
        zc_city_fill_rect(r->fb_rgb, w, h, bx, by, bx + fill, by + 5, 72u, 228u, 132u);
        badge_y = by - 4;
    }
    char tw_lbl[32];
    snprintf(tw_lbl, sizeof(tw_lbl), "TOUR N.%d", hud->tower_lvl);
    zc_city_draw_badge(r->fb_rgb, w, h, wall_sx - tw_w / 2, badge_y,
                       tw_lbl, 255u, 232u, 148u, 232u, 184u, 72u);

    /* 8. Zone label cleanly positioned above battleground lane (never overlaps units) */
    zc_city_draw_badge(r->fb_rgb, w, h, (int32_t)(w * 78u / 100u), horizon_y - 6,
                       "<- VAGUES ENNEMIES", 255u, 178u, 168u, 212u, 68u, 68u);

    /* 9. Painter-sort entities by 2.5D depth Z & draw detailed silhouettes */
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

    int32_t def_sum_x = 0, def_cnt = 0;
    int32_t ene_sum_x = 0, ene_cnt = 0;
    for (uint32_t idx = 0u; idx < n; idx++) {
        const ZcCityDrawEnt *e = &r->ents[order[idx]];
        zc_city_draw_unit(r->fb_rgb, w, h, e, unit, hud->tick, shadows);
        if (e->kind == ZC_CITY_ENT_DEFENDER) {
            def_sum_x += zc_city_world_to_sx(e->x_q16, w);
            def_cnt++;
        } else if (e->kind == ZC_CITY_ENT_ENEMY) {
            ene_sum_x += zc_city_world_to_sx(e->x_q16, w);
            ene_cnt++;
        }
    }
    if (def_cnt > 0) {
        zc_city_draw_badge(r->fb_rgb, w, h, def_sum_x / def_cnt, (int32_t)(h * 90u / 100u),
                           "SOLDATS", 168u, 224u, 255u, 64u, 168u, 240u);
    }
    if (ene_cnt > 0) {
        zc_city_draw_badge(r->fb_rgb, w, h, ene_sum_x / ene_cnt, (int32_t)(h * 90u / 100u),
                           "ENNEMIS", 255u, 178u, 178u, 224u, 68u, 68u);
    }

    /* 10. Crisp Top Telemetry HUD + Bottom Controls Bar (5x7 bitmap font) */
    int32_t sc = (w >= 900u) ? 2 : 1;
    int32_t top_h = 7 * sc + 10;
    zc_city_fill_rect_alpha(r->fb_rgb, w, h, 0, 0, (int32_t)w - 1, top_h, 8u, 12u, 22u, 224u);
    zc_city_fill_rect(r->fb_rgb, w, h, 0, top_h, (int32_t)w - 1, top_h, 64u, 148u, 212u);
    char line1[160];
    snprintf(line1, sizeof(line1), "VAGUE:%d  RECORD:%d  EQ:%d  OR:%d (+%d/S)  MUR:%d/%d  ENN:%d",
             hud->wave, hud->best_wave, hud->equilibrium_wave,
             hud->gold, hud->gold_per_sec, hud->wall_hp, hud->wall_max_hp, hud->enemies_alive);
    zc_city_draw_text(r->fb_rgb, w, h, 10, 5, sc, line1, 228u, 244u, 255u);

    int32_t bot_h = 7 * sc + 10;
    int32_t bot_y = (int32_t)h - bot_h;
    zc_city_fill_rect_alpha(r->fb_rgb, w, h, 0, bot_y, (int32_t)w - 1, (int32_t)h - 1, 8u, 12u, 22u, 224u);
    zc_city_fill_rect(r->fb_rgb, w, h, 0, bot_y, (int32_t)w - 1, bot_y, 218u, 168u, 64u);
    char line2[160];
    snprintf(line2, sizeof(line2), "[1]FERME:%d  [2]TOUR:%d  [3]MUR:%d  [4]ARMEE:%d  [Q]%s  [R]REWIND",
             hud->farm_lvl, hud->tower_lvl, hud->wall_lvl, hud->army_lvl,
             zc_eng_tier_name(tier));
    zc_city_draw_text(r->fb_rgb, w, h, 10, bot_y + 5, sc, line2, 252u, 220u, 112u);

    /* Hash final RGB8 */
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
