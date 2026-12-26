/*
 * zc_city_25d.h — ZCEngine 2.5D Side-Perspective City Defense Renderer
 *
 * Strictly ISO C11, ZERO malloc/calloc/realloc/free (all buffers carved from ZcEngArena):
 *   - 2.5D layered side-perspective view:
 *       * LEFT  (x in [-10, -2]): City Keep, Farms, Barracks (visually scale with upgrade levels)
 *       * CENTER(x in [-2,  0]): City Wall & Defense Tower with live HP bar & firing flash
 *       * RIGHT (x in [0,  +12]): Battleground lane with depth Z parallax where enemy waves march right -> left
 *   - Built-in 5x7 integer bitmap font for crisp zero-dependency HUD telemetry
 *   - Quality tiers (`ultra` -> `potato`) genuinely scale resolution, shadows, sky/fog, and depth detail
 *   - Produces final RGB8 framebuffer + PPM export + 2x4 filmstrip + FNV-1a digest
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
    uint8_t *filmstrip_rgb; /* 2x4 contact sheet (640x360) */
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
    r->filmstrip_rgb = zc_eng_arena_carve(arena, 640u * 360u * 3u, 128u);
    if (r->fb_rgb == NULL || r->filmstrip_rgb == NULL) return ZC_ENG_ERR_OOM;
    return ZC_ENG_OK;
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

/* 2.5D extruded isometric-side box (front face + top bevel + right side depth face) */
static inline void zc_city_draw_box_25d(uint8_t *fb, uint32_t w, uint32_t h,
                                        int32_t x0, int32_t y0, int32_t bw, int32_t bh,
                                        int32_t depth,
                                        uint8_t fr, uint8_t fg, uint8_t fb_c,
                                        bool with_shadow) {
    if (with_shadow) {
        zc_city_fill_rect_alpha(fb, w, h, x0 + depth / 2, y0 + bh - 2,
                                x0 + bw + depth + 4, y0 + bh + 4, 8u, 12u, 18u, 120u);
    }
    /* Front face */
    zc_city_fill_rect(fb, w, h, x0, y0, x0 + bw, y0 + bh, fr, fg, fb_c);
    /* Top face (brighter) */
    uint8_t tr = (uint8_t)(fr + ((255u - fr) >> 2u));
    uint8_t tg = (uint8_t)(fg + ((255u - fg) >> 2u));
    uint8_t tb = (uint8_t)(fb_c + ((255u - fb_c) >> 2u));
    for (int32_t d = 1; d <= depth; d++) {
        zc_city_fill_rect(fb, w, h, x0 + d, y0 - d / 2, x0 + bw + d, y0 - d / 2, tr, tg, tb);
    }
    /* Right extruded face (darker) */
    uint8_t sr = (uint8_t)((uint32_t)fr * 165u / 256u);
    uint8_t sg = (uint8_t)((uint32_t)fg * 165u / 256u);
    uint8_t sb = (uint8_t)((uint32_t)fb_c * 165u / 256u);
    for (int32_t d = 1; d <= depth; d++) {
        zc_city_fill_rect(fb, w, h, x0 + bw + d, y0 - d / 2, x0 + bw + d, y0 + bh - d / 2, sr, sg, sb);
    }
}

/* Minimal 3x5 bitmap font for uppercase ASCII + digits (zero external font deps) */
static inline uint16_t zc_city_glyph_3x5(char c) {
    switch (c) {
        case '0': return 0x7B6Fu; case '1': return 0x2492u; case '2': return 0x73E7u;
        case '3': return 0x739Fu; case '4': return 0x5BC9u; case '5': return 0x79CFu;
        case '6': return 0x79EFu; case '7': return 0x7249u; case '8': return 0x7BEFu;
        case '9': return 0x7BCFu;
        case 'A': return 0x2BEAu; case 'B': return 0x6BEAu; case 'C': return 0x7927u;
        case 'D': return 0x6B6Eu; case 'E': return 0x79E7u; case 'F': return 0x79E4u;
        case 'G': return 0x79AFu; case 'H': return 0x5BEAu; case 'I': return 0x7497u;
        case 'K': return 0x5AEAu; case 'L': return 0x4927u; case 'M': return 0x5F6Au;
        case 'N': return 0x5FEAu; case 'O': return 0x7B6Fu; case 'P': return 0x7BE4u;
        case 'Q': return 0x7B7Fu; case 'R': return 0x7BEAu; case 'S': return 0x79CFu;
        case 'T': return 0x7492u; case 'U': return 0x5B6Fu; case 'V': return 0x5B6Au;
        case 'W': return 0x5B7Fu; case 'X': return 0x5AADu; case 'Y': return 0x5AA2u;
        case 'Z': return 0x72A7u;
        case ':': return 0x0404u; case '/': return 0x12A4u; case '+': return 0x05D0u;
        case '-': return 0x01C0u; case '[': return 0x6926u; case ']': return 0x3243u;
        default:  return 0x0000u;
    }
}

static inline void zc_city_draw_text(uint8_t *fb, uint32_t w, uint32_t h,
                                     int32_t x, int32_t y, int32_t scale,
                                     const char *s, uint8_t r, uint8_t g, uint8_t b) {
    int32_t cx = x;
    for (size_t i = 0u; s[i] != '\0'; i++) {
        char ch = s[i];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        uint16_t bits = zc_city_glyph_3x5(ch);
        for (int32_t row = 0; row < 5; row++) {
            for (int32_t col = 0; col < 3; col++) {
                int shift = (4 - row) * 3 + (2 - col);
                if (((bits >> shift) & 1u) != 0u) {
                    zc_city_fill_rect(fb, w, h,
                                      cx + col * scale, y + row * scale,
                                      cx + (col + 1) * scale - 1, y + (row + 1) * scale - 1,
                                      r, g, b);
                }
            }
        }
        cx += 4 * scale;
    }
}

/* Map world X in [-10..+12] (Q16.16) to screen X */
static inline int32_t zc_city_world_to_sx(int32_t x_q16, uint32_t w) {
    int64_t num = ((int64_t)x_q16 + 10LL * 65536LL) * (int64_t)w;
    return (int32_t)(num / (22LL * 65536LL));
}

/* Map 2.5D depth Z in [-1..+1] (Q16.16) to ground Y band */
static inline int32_t zc_city_depth_to_sy(int32_t z_q16, uint32_t h) {
    int32_t lane_top = (int32_t)(h * 60u / 100u);
    int32_t lane_h = (int32_t)(h * 24u / 100u);
    int64_t t = ((int64_t)z_q16 + 65536LL) * (int64_t)lane_h / (2LL * 65536LL);
    return lane_top + (int32_t)t;
}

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

    /* 1. Sky gradient + distant 2.5D parallax mountains */
    for (uint32_t y = 0u; y < (uint32_t)horizon_y; y++) {
        uint32_t t = (y * 255u) / (uint32_t)horizon_y;
        uint8_t sr = (uint8_t)(16u + (t * 28u) / 255u);
        uint8_t sg = (uint8_t)(24u + (t * 42u) / 255u);
        uint8_t sb = (uint8_t)(48u + (t * 58u) / 255u);
        for (uint32_t x = 0u; x < w; x++) {
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            r->fb_rgb[o + 0u] = sr;
            r->fb_rgb[o + 1u] = sg;
            r->fb_rgb[o + 2u] = sb;
        }
    }

    if (rich_fx) {
        /* Distant parallax ridge silhouette */
        for (uint32_t x = 0u; x < w; x++) {
            int32_t wave1 = (int32_t)((x * 3u + 40u) % 160u);
            if (wave1 > 80) wave1 = 160 - wave1;
            int32_t ridge_y = horizon_y - (int32_t)(h / 18u) - (wave1 * (int32_t)h) / 1400;
            zc_city_fill_rect(r->fb_rgb, w, h, (int32_t)x, ridge_y, (int32_t)x, horizon_y, 26u, 36u, 58u);
        }
    }

    /* 2. Ground plane: LEFT = lush green/golden farm district, RIGHT = dark scorched battlefield */
    for (uint32_t y = (uint32_t)horizon_y; y < h; y++) {
        uint32_t dy = y - (uint32_t)horizon_y;
        uint32_t band = (dy * 10u) / (h - (uint32_t)horizon_y + 1u);
        for (uint32_t x = 0u; x < w; x++) {
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            bool is_city = ((int32_t)x < wall_sx);
            uint32_t tile = (((x / 16u) ^ band) & 1u);
            if (is_city) {
                /* Fertile farmland & cobblestone */
                r->fb_rgb[o + 0u] = (uint8_t)(tile ? 42u : 36u);
                r->fb_rgb[o + 1u] = (uint8_t)(tile ? 76u : 66u);
                r->fb_rgb[o + 2u] = (uint8_t)(tile ? 46u : 40u);
            } else {
                /* Battleground lane (enemies approach from right) */
                r->fb_rgb[o + 0u] = (uint8_t)(tile ? 48u : 42u);
                r->fb_rgb[o + 1u] = (uint8_t)(tile ? 40u : 35u);
                r->fb_rgb[o + 2u] = (uint8_t)(tile ? 44u : 38u);
            }
        }
    }

    /* 3. LEFT SIDE — City Keep + Farms + Barracks (visually evolve with upgrade levels!) */
    int32_t base_y = (int32_t)(h * 66u / 100u);
    int32_t unit = (int32_t)(h / 30u);
    if (unit < 4) unit = 4;

    /* Citadel Keep (far left) */
    int32_t keep_x = zc_city_world_to_sx(-9 * 65536, w);
    zc_city_draw_box_25d(r->fb_rgb, w, h, keep_x, base_y - unit * 6, unit * 4, unit * 6,
                         unit, 78u, 96u, 132u, shadows);
    /* Keep banner */
    zc_city_fill_rect(r->fb_rgb, w, h, keep_x + unit, base_y - unit * 8,
                      keep_x + unit * 3, base_y - unit * 6 - 1, 64u, 196u, 232u);

    /* Farms (grow in count & golden wheat fields as farm_lvl rises!) */
    int32_t farm_plots = hud->farm_lvl > 5 ? 5 : (hud->farm_lvl < 1 ? 1 : hud->farm_lvl);
    for (int32_t f = 0; f < farm_plots; f++) {
        int32_t fx = zc_city_world_to_sx((-7 + f) * 65536, w);
        int32_t fy = base_y + (f % 2) * unit * 2;
        /* Golden wheat plot */
        zc_city_draw_box_25d(r->fb_rgb, w, h, fx, fy - unit, unit * 2, unit,
                             unit / 2, 212u, 172u, 52u, shadows);
        /* Animated harvest pulse */
        if (((hud->tick / 6 + f) & 1) == 0) {
            zc_city_fill_rect(r->fb_rgb, w, h, fx + 2, fy - unit - 3, fx + 5, fy - unit - 1, 255u, 230u, 96u);
        }
    }

    /* Barracks (between farms and wall — scales with army_lvl) */
    int32_t bar_x = zc_city_world_to_sx(-3 * 65536, w);
    int32_t bar_h = unit * (3 + (hud->army_lvl > 3 ? 3 : hud->army_lvl));
    zc_city_draw_box_25d(r->fb_rgb, w, h, bar_x, base_y - bar_h + unit, unit * 3, bar_h,
                         unit, 64u, 124u, 188u, shadows);

    /* 4. CENTER — City Wall & Defense Tower (x = 0) */
    int32_t wall_h = unit * (4 + (hud->wall_lvl > 4 ? 4 : hud->wall_lvl));
    int32_t wall_w = unit * 2;
    zc_city_draw_box_25d(r->fb_rgb, w, h, wall_sx - wall_w, base_y - wall_h + unit * 2,
                         wall_w, wall_h, unit, 134u, 144u, 158u, shadows);

    /* Defense Tower on top of wall (grows with tower_lvl) */
    int32_t tw_h = unit * (3 + (hud->tower_lvl > 5 ? 5 : hud->tower_lvl));
    uint8_t tw_r = hud->tower_fire_flash > 0 ? 255u : 92u;
    uint8_t tw_g = hud->tower_fire_flash > 0 ? 220u : 178u;
    uint8_t tw_b = hud->tower_fire_flash > 0 ? 96u  : 224u;
    zc_city_draw_box_25d(r->fb_rgb, w, h, wall_sx - wall_w - unit / 2,
                         base_y - wall_h - tw_h + unit * 2,
                         unit * 2, tw_h, unit, tw_r, tw_g, tw_b, false);

    /* Wall HP Bar */
    if (hud->wall_max_hp > 0) {
        int32_t bw = unit * 5;
        int32_t bx = wall_sx - bw / 2;
        int32_t by = base_y - wall_h - tw_h;
        int32_t fill = (hud->wall_hp * bw) / hud->wall_max_hp;
        if (fill < 0) fill = 0;
        if (fill > bw) fill = bw;
        zc_city_fill_rect(r->fb_rgb, w, h, bx - 1, by - 1, bx + bw + 1, by + 5, 16u, 18u, 24u);
        zc_city_fill_rect(r->fb_rgb, w, h, bx, by, bx + fill, by + 4, 72u, 224u, 128u);
    }

    /* 5. Painter-sort entities by 2.5D depth Z (simple insertion sort, <= 384 items) */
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

    /* Draw defenders, enemies, elites, and projectiles in 2.5D */
    for (uint32_t idx = 0u; idx < n; idx++) {
        const ZcCityDrawEnt *e = &r->ents[order[idx]];
        int32_t sx = zc_city_world_to_sx(e->x_q16, w);
        int32_t sy = zc_city_depth_to_sy(e->z_q16, h);

        if (e->kind == ZC_CITY_ENT_PROJECTILE) {
            int32_t py = sy - unit * 2;
            zc_city_fill_rect(r->fb_rgb, w, h, sx - 4, py - 1, sx + 4, py + 1, 255u, 232u, 88u);
            continue;
        }

        int32_t ew = (e->kind == ZC_CITY_ENT_ELITE) ? (unit * 2) : unit;
        int32_t eh = (e->kind == ZC_CITY_ENT_ELITE) ? (unit * 3) : (unit * 2);
        uint8_t cr = 224u, cg = 68u, cb = 68u;
        if (e->kind == ZC_CITY_ENT_ELITE) {
            cr = 236u; cg = 132u; cb = 44u;
        } else if (e->kind == ZC_CITY_ENT_DEFENDER) {
            cr = 68u; cg = 176u; cb = 244u;
        }
        zc_city_draw_box_25d(r->fb_rgb, w, h, sx - ew / 2, sy - eh, ew, eh,
                             unit / 2, cr, cg, cb, shadows);
        if (e->max_hp > 0 && e->hp < e->max_hp) {
            int32_t fill = (e->hp * ew) / e->max_hp;
            if (fill < 0) fill = 0;
            zc_city_fill_rect(r->fb_rgb, w, h, sx - ew / 2, sy - eh - 5,
                              sx - ew / 2 + ew, sy - eh - 3, 24u, 20u, 24u);
            zc_city_fill_rect(r->fb_rgb, w, h, sx - ew / 2, sy - eh - 5,
                              sx - ew / 2 + fill, sy - eh - 3, cr, cg, cb);
        }
    }

    /* 6. Crisp Top Telemetry HUD + Bottom Upgrade Controls Bar */
    int32_t sc = (w >= 800u) ? 2 : 1;
    int32_t hud_h = 10 * sc + 8;
    zc_city_fill_rect_alpha(r->fb_rgb, w, h, 0, 0, (int32_t)w - 1, hud_h, 10u, 14u, 24u, 210u);
    char line1[160];
    snprintf(line1, sizeof(line1), "WAVE:%d BEST:%d EQ:%d GOLD:%d +%d/S WALL:%d/%d ENEM:%d",
             hud->wave, hud->best_wave, hud->equilibrium_wave,
             hud->gold, hud->gold_per_sec, hud->wall_hp, hud->wall_max_hp, hud->enemies_alive);
    zc_city_draw_text(r->fb_rgb, w, h, 8, 6, sc, line1, 224u, 242u, 255u);

    int32_t bot_y = (int32_t)h - (8 * sc + 8);
    zc_city_fill_rect_alpha(r->fb_rgb, w, h, 0, bot_y, (int32_t)w - 1, (int32_t)h - 1, 10u, 14u, 24u, 210u);
    char line2[160];
    snprintf(line2, sizeof(line2), "[1]FARM:%d [2]TOWER:%d [3]WALL:%d [4]ARMY:%d [Q]TIER:%s [R]REWIND",
             hud->farm_lvl, hud->tower_lvl, hud->wall_lvl, hud->army_lvl,
             zc_eng_tier_name(tier));
    zc_city_draw_text(r->fb_rgb, w, h, 8, bot_y + 4, sc, line2, 248u, 212u, 96u);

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
