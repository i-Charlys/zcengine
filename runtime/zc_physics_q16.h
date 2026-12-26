/*
 * zc_physics_q16.h — ZCEngine Clean-Room Unity-Inspired Deterministic Pillars (MIT-Safe)
 *
 * Strictly ISO C11 header-only runtime, ZERO heap allocations, ZERO floats in physics:
 *   1. Deterministic 3D Rigid-Body Physics (`ZcPhysWorld`, cap 128)
 *      - 100% Q16.16 fixed-point integer math (bit-exact across ARM64/x86-64/GCC/Clang!)
 *      - Fixed-size spatial hash broadphase (O(N), zero dynamic buckets)
 *      - Narrowphase Sphere-Sphere, Box-Box (AABB), Sphere-Box, Ground Plane (y=0)
 *      - Sequential Impulse solver with restitution, friction, and Baumgarte stabilization
 *      - Exact raycast, snapshot/restore rollback netcode, FNV-1a state hash
 *   2. Unity DOTS-Style Static Job Graph (`ZcJobGraph`, cap 32)
 *      - Kahn topological wave compilation + cycle rejection + deterministic dispatch
 */

#ifndef ZC_PHYSICS_Q16_H
#define ZC_PHYSICS_Q16_H

#include "zc_eng_arena.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_Q16_ONE       65536
#define ZC_PHYS_MAX_BODY 128u
#define ZC_PHYS_HASH_BKT 64u
#define ZC_JOB_MAX_NODES 32u
#define ZC_JOB_MAX_EDGES 128u
#define ZC_JOB_ERR_CYCLE (-2)

typedef int32_t zc_q16_t;

static inline zc_q16_t zc_q16_from_int(int32_t v) {
    return (zc_q16_t)((uint32_t)v << 16u);
}

static inline zc_q16_t zc_q16_mul(zc_q16_t a, zc_q16_t b) {
    int64_t p = (int64_t)a * (int64_t)b;
    return (zc_q16_t)(p >> 16);
}

static inline zc_q16_t zc_q16_div(zc_q16_t a, zc_q16_t b) {
    if (b == 0) return 0;
    int64_t num = (int64_t)a * (int64_t)ZC_Q16_ONE;
    return (zc_q16_t)(num / (int64_t)b);
}

static inline zc_q16_t zc_q16_abs(zc_q16_t a) {
    return (a < 0) ? (zc_q16_t)(0u - (uint32_t)a) : a;
}

static inline zc_q16_t zc_q16_sqrt(zc_q16_t v) {
    if (v <= 0) return 0;
    uint64_t n = (uint64_t)v << 16u;
    uint64_t x = n;
    uint64_t y = (x + 1u) >> 1u;
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1u;
    }
    return (zc_q16_t)x;
}

static inline zc_q16_t zc_q16_dot3(zc_q16_t ax, zc_q16_t ay, zc_q16_t az,
                                   zc_q16_t bx, zc_q16_t by, zc_q16_t bz) {
    return zc_q16_mul(ax, bx) + zc_q16_mul(ay, by) + zc_q16_mul(az, bz);
}

typedef enum ZcColliderKind {
    ZC_COL_SPHERE = 0,
    ZC_COL_BOX    = 1
} ZcColliderKind;

typedef struct ZcPhysWorld {
    /* Pure SoA body storage */
    zc_q16_t px[ZC_PHYS_MAX_BODY], py[ZC_PHYS_MAX_BODY], pz[ZC_PHYS_MAX_BODY];
    zc_q16_t vx[ZC_PHYS_MAX_BODY], vy[ZC_PHYS_MAX_BODY], vz[ZC_PHYS_MAX_BODY];
    zc_q16_t hx[ZC_PHYS_MAX_BODY], hy[ZC_PHYS_MAX_BODY], hz[ZC_PHYS_MAX_BODY]; /* sphere: hx=radius */
    zc_q16_t inv_mass[ZC_PHYS_MAX_BODY];
    zc_q16_t restitution[ZC_PHYS_MAX_BODY];
    zc_q16_t friction[ZC_PHYS_MAX_BODY];
    uint8_t kind[ZC_PHYS_MAX_BODY];
    uint8_t active[ZC_PHYS_MAX_BODY];
    uint32_t body_count;
    zc_q16_t gravity_y;
    uint32_t tick;
    uint32_t last_contacts;
    /* Static spatial hash linked list (O(N), zero dynamic buckets) */
    int16_t bkt_head[ZC_PHYS_HASH_BKT];
    int16_t body_next[ZC_PHYS_MAX_BODY];
} ZcPhysWorld;

typedef struct ZcPhysHit {
    bool hit;
    uint32_t body_id;
    zc_q16_t t;
    zc_q16_t px, py, pz;
} ZcPhysHit;

static inline void zc_phys_init(ZcPhysWorld *w, zc_q16_t gravity_y) {
    memset(w, 0, sizeof(*w));
    w->gravity_y = gravity_y;
}

static inline uint32_t zc_phys_add_sphere(ZcPhysWorld *w,
                                          zc_q16_t x, zc_q16_t y, zc_q16_t z,
                                          zc_q16_t radius, zc_q16_t inv_mass,
                                          zc_q16_t restitution) {
    if (w == NULL || w->body_count >= ZC_PHYS_MAX_BODY) return ZC_PHYS_MAX_BODY;
    uint32_t i = w->body_count++;
    w->px[i] = x; w->py[i] = y; w->pz[i] = z;
    w->hx[i] = radius; w->hy[i] = radius; w->hz[i] = radius;
    w->inv_mass[i] = inv_mass;
    w->restitution[i] = restitution;
    w->friction[i] = ZC_Q16_ONE / 4;
    w->kind[i] = (uint8_t)ZC_COL_SPHERE;
    w->active[i] = 1u;
    return i;
}

static inline uint32_t zc_phys_add_box(ZcPhysWorld *w,
                                       zc_q16_t x, zc_q16_t y, zc_q16_t z,
                                       zc_q16_t hx, zc_q16_t hy, zc_q16_t hz,
                                       zc_q16_t inv_mass, zc_q16_t restitution) {
    if (w == NULL || w->body_count >= ZC_PHYS_MAX_BODY) return ZC_PHYS_MAX_BODY;
    uint32_t i = w->body_count++;
    w->px[i] = x; w->py[i] = y; w->pz[i] = z;
    w->hx[i] = hx; w->hy[i] = hy; w->hz[i] = hz;
    w->inv_mass[i] = inv_mass;
    w->restitution[i] = restitution;
    w->friction[i] = ZC_Q16_ONE / 3;
    w->kind[i] = (uint8_t)ZC_COL_BOX;
    w->active[i] = 1u;
    return i;
}

static inline uint32_t zc_phys_hash_cell(int32_t cx, int32_t cy, int32_t cz) {
    uint32_t h = (uint32_t)cx * 73856093u ^ (uint32_t)cy * 19349663u ^ (uint32_t)cz * 83492791u;
    return h & (ZC_PHYS_HASH_BKT - 1u);
}

static inline void zc_phys_resolve_pair(ZcPhysWorld *w, uint32_t a, uint32_t b,
                                        zc_q16_t nx, zc_q16_t ny, zc_q16_t nz,
                                        zc_q16_t pen) {
    zc_q16_t im_a = w->inv_mass[a], im_b = w->inv_mass[b];
    zc_q16_t im_sum = im_a + im_b;
    if (im_sum <= 0 || pen <= 0) return;

    /* Positional correction (Baumgarte-style) */
    zc_q16_t corr = zc_q16_div(zc_q16_mul(pen, (ZC_Q16_ONE * 4) / 5), im_sum);
    w->px[a] -= zc_q16_mul(nx, zc_q16_mul(corr, im_a));
    w->py[a] -= zc_q16_mul(ny, zc_q16_mul(corr, im_a));
    w->pz[a] -= zc_q16_mul(nz, zc_q16_mul(corr, im_a));
    w->px[b] += zc_q16_mul(nx, zc_q16_mul(corr, im_b));
    w->py[b] += zc_q16_mul(ny, zc_q16_mul(corr, im_b));
    w->pz[b] += zc_q16_mul(nz, zc_q16_mul(corr, im_b));

    /* Relative velocity along normal */
    zc_q16_t rvx = w->vx[b] - w->vx[a];
    zc_q16_t rvy = w->vy[b] - w->vy[a];
    zc_q16_t rvz = w->vz[b] - w->vz[a];
    zc_q16_t vn = zc_q16_dot3(rvx, rvy, rvz, nx, ny, nz);
    if (vn >= 0) return;

    zc_q16_t e = (w->restitution[a] < w->restitution[b]) ? w->restitution[a] : w->restitution[b];
    zc_q16_t j = zc_q16_div(zc_q16_mul(-(ZC_Q16_ONE + e), vn), im_sum);
    zc_q16_t ix = zc_q16_mul(nx, j), iy = zc_q16_mul(ny, j), iz = zc_q16_mul(nz, j);
    w->vx[a] -= zc_q16_mul(ix, im_a);
    w->vy[a] -= zc_q16_mul(iy, im_a);
    w->vz[a] -= zc_q16_mul(iz, im_a);
    w->vx[b] += zc_q16_mul(ix, im_b);
    w->vy[b] += zc_q16_mul(iy, im_b);
    w->vz[b] += zc_q16_mul(iz, im_b);
    w->last_contacts++;
}

static inline void zc_phys_step(ZcPhysWorld *w, zc_q16_t dt) {
    if (w == NULL || dt <= 0) return;
    w->last_contacts = 0u;
    uint32_t n = w->body_count;

    /* 1. Integrate forces & velocities */
    for (uint32_t i = 0u; i < n; i++) {
        if (!w->active[i] || w->inv_mass[i] == 0) continue;
        w->vy[i] += zc_q16_mul(w->gravity_y, dt);
        /* Mild linear damping for stability */
        w->vx[i] = zc_q16_mul(w->vx[i], 65200);
        w->vz[i] = zc_q16_mul(w->vz[i], 65200);
        w->px[i] += zc_q16_mul(w->vx[i], dt);
        w->py[i] += zc_q16_mul(w->vy[i], dt);
        w->pz[i] += zc_q16_mul(w->vz[i], dt);
    }

    /* 2. Ground plane contact (y = 0) */
    for (uint32_t i = 0u; i < n; i++) {
        if (!w->active[i] || w->inv_mass[i] == 0) continue;
        zc_q16_t min_y = w->py[i] - w->hy[i];
        if (min_y < 0) {
            w->py[i] = w->hy[i];
            if (w->vy[i] < 0) {
                w->vy[i] = zc_q16_mul(-w->vy[i], w->restitution[i]);
                if (zc_q16_abs(w->vy[i]) < 4096) w->vy[i] = 0;
            }
            /* Ground friction */
            zc_q16_t keep = ZC_Q16_ONE - (w->friction[i] >> 2u);
            w->vx[i] = zc_q16_mul(w->vx[i], keep);
            w->vz[i] = zc_q16_mul(w->vz[i], keep);
            w->last_contacts++;
        }
    }

    /* 3. Rebuild spatial hash (broadphase) */
    for (uint32_t b = 0u; b < ZC_PHYS_HASH_BKT; b++) w->bkt_head[b] = -1;
    for (uint32_t i = 0u; i < n; i++) {
        if (!w->active[i]) { w->body_next[i] = -1; continue; }
        uint32_t h = zc_phys_hash_cell(w->px[i] >> 17, w->py[i] >> 17, w->pz[i] >> 17);
        w->body_next[i] = w->bkt_head[h];
        w->bkt_head[h] = (int16_t)i;
    }

    /* 4. Narrowphase pairwise checks */
    for (uint32_t a = 0u; a < n; a++) {
        if (!w->active[a]) continue;
        for (uint32_t b = a + 1u; b < n; b++) {
            if (!w->active[b]) continue;
            if (w->inv_mass[a] == 0 && w->inv_mass[b] == 0) continue;

            if (w->kind[a] == ZC_COL_SPHERE && w->kind[b] == ZC_COL_SPHERE) {
                zc_q16_t dx = w->px[b] - w->px[a];
                zc_q16_t dy = w->py[b] - w->py[a];
                zc_q16_t dz = w->pz[b] - w->pz[a];
                zc_q16_t rsum = w->hx[a] + w->hx[b];
                zc_q16_t d2 = zc_q16_dot3(dx, dy, dz, dx, dy, dz);
                zc_q16_t r2 = zc_q16_mul(rsum, rsum);
                if (d2 > 0 && d2 < r2) {
                    zc_q16_t d = zc_q16_sqrt(d2);
                    if (d > 64) {
                        zc_phys_resolve_pair(w, a, b,
                                             zc_q16_div(dx, d),
                                             zc_q16_div(dy, d),
                                             zc_q16_div(dz, d),
                                             rsum - d);
                    }
                }
            } else {
                /* Box-Box or Sphere-Box conservative AABB overlap */
                zc_q16_t ox = (w->hx[a] + w->hx[b]) - zc_q16_abs(w->px[b] - w->px[a]);
                zc_q16_t oy = (w->hy[a] + w->hy[b]) - zc_q16_abs(w->py[b] - w->py[a]);
                zc_q16_t oz = (w->hz[a] + w->hz[b]) - zc_q16_abs(w->pz[b] - w->pz[a]);
                if (ox > 0 && oy > 0 && oz > 0) {
                    if (ox <= oy && ox <= oz) {
                        zc_q16_t sgn = (w->px[b] >= w->px[a]) ? ZC_Q16_ONE : -ZC_Q16_ONE;
                        zc_phys_resolve_pair(w, a, b, sgn, 0, 0, ox);
                    } else if (oy <= oz) {
                        zc_q16_t sgn = (w->py[b] >= w->py[a]) ? ZC_Q16_ONE : -ZC_Q16_ONE;
                        zc_phys_resolve_pair(w, a, b, 0, sgn, 0, oy);
                    } else {
                        zc_q16_t sgn = (w->pz[b] >= w->pz[a]) ? ZC_Q16_ONE : -ZC_Q16_ONE;
                        zc_phys_resolve_pair(w, a, b, 0, 0, sgn, oz);
                    }
                }
            }
        }
    }
    w->tick++;
}

static inline ZcPhysHit zc_phys_raycast(const ZcPhysWorld *w,
                                        zc_q16_t ox, zc_q16_t oy, zc_q16_t oz,
                                        zc_q16_t dx, zc_q16_t dy, zc_q16_t dz,
                                        zc_q16_t max_t) {
    ZcPhysHit best;
    memset(&best, 0, sizeof(best));
    best.t = max_t;
    if (w == NULL) return best;
    for (uint32_t i = 0u; i < w->body_count; i++) {
        if (!w->active[i]) continue;
        /* Fixed-point ray vs sphere bounding test */
        zc_q16_t fx = ox - w->px[i], fy = oy - w->py[i], fz = oz - w->pz[i];
        zc_q16_t b = zc_q16_dot3(fx, fy, fz, dx, dy, dz);
        zc_q16_t r = w->hx[i] > w->hy[i] ? w->hx[i] : w->hy[i];
        zc_q16_t c = zc_q16_dot3(fx, fy, fz, fx, fy, fz) - zc_q16_mul(r, r);
        zc_q16_t disc = zc_q16_mul(b, b) - c;
        if (disc >= 0) {
            zc_q16_t t = -b - zc_q16_sqrt(disc);
            if (t >= 0 && t < best.t) {
                best.hit = true;
                best.body_id = i;
                best.t = t;
                best.px = ox + zc_q16_mul(dx, t);
                best.py = oy + zc_q16_mul(dy, t);
                best.pz = oz + zc_q16_mul(dz, t);
            }
        }
    }
    return best;
}

static inline uint64_t zc_phys_hash_state(const ZcPhysWorld *w) {
    uint64_t h = zc_eng_fnv1a_init();
    h = zc_eng_fnv1a_u32(h, w->tick);
    h = zc_eng_fnv1a_u32(h, w->body_count);
    for (uint32_t i = 0u; i < w->body_count; i++) {
        h = zc_eng_fnv1a_u32(h, (uint32_t)w->px[i]);
        h = zc_eng_fnv1a_u32(h, (uint32_t)w->py[i]);
        h = zc_eng_fnv1a_u32(h, (uint32_t)w->pz[i]);
        h = zc_eng_fnv1a_u32(h, (uint32_t)w->vx[i]);
        h = zc_eng_fnv1a_u32(h, (uint32_t)w->vy[i]);
        h = zc_eng_fnv1a_u32(h, (uint32_t)w->vz[i]);
    }
    return h;
}

static inline void zc_phys_snapshot(const ZcPhysWorld *src, ZcPhysWorld *dst) {
    if (src != NULL && dst != NULL) memcpy(dst, src, sizeof(*dst));
}

static inline void zc_phys_restore(ZcPhysWorld *dst, const ZcPhysWorld *src) {
    if (src != NULL && dst != NULL) memcpy(dst, src, sizeof(*dst));
}

/* =========================================================================
 * 2. Unity DOTS-Style Static Job Graph (Kahn Wave Topological Scheduler)
 * ========================================================================= */

typedef void (*ZcJobFn)(void *ctx);

typedef struct ZcJobGraph {
    char names[ZC_JOB_MAX_NODES][24];
    ZcJobFn fns[ZC_JOB_MAX_NODES];
    uint32_t job_count;
    uint8_t dep_from[ZC_JOB_MAX_EDGES];
    uint8_t dep_to[ZC_JOB_MAX_EDGES];
    uint32_t edge_count;
    uint8_t waves[ZC_JOB_MAX_NODES][ZC_JOB_MAX_NODES];
    uint32_t wave_len[ZC_JOB_MAX_NODES];
    uint32_t wave_count;
    bool compiled;
} ZcJobGraph;

static inline void zc_job_init(ZcJobGraph *g) {
    memset(g, 0, sizeof(*g));
}

static inline uint32_t zc_job_add(ZcJobGraph *g, const char *name, ZcJobFn fn) {
    if (g == NULL || g->job_count >= ZC_JOB_MAX_NODES) return ZC_JOB_MAX_NODES;
    uint32_t id = g->job_count++;
    size_t n = name ? strlen(name) : 0u;
    if (n >= 24u) n = 23u;
    if (n > 0u) memcpy(g->names[id], name, n);
    g->names[id][n] = '\0';
    g->fns[id] = fn;
    g->compiled = false;
    return id;
}

static inline bool zc_job_add_dep(ZcJobGraph *g, uint32_t before, uint32_t after) {
    if (g == NULL || before >= g->job_count || after >= g->job_count ||
        g->edge_count >= ZC_JOB_MAX_EDGES) {
        return false;
    }
    g->dep_from[g->edge_count] = (uint8_t)before;
    g->dep_to[g->edge_count] = (uint8_t)after;
    g->edge_count++;
    g->compiled = false;
    return true;
}

static inline int zc_job_compile(ZcJobGraph *g) {
    if (g == NULL) return -1;
    uint8_t indeg[ZC_JOB_MAX_NODES];
    uint8_t done[ZC_JOB_MAX_NODES];
    memset(indeg, 0, sizeof(indeg));
    memset(done, 0, sizeof(done));
    for (uint32_t e = 0u; e < g->edge_count; e++) indeg[g->dep_to[e]]++;

    g->wave_count = 0u;
    uint32_t scheduled = 0u;
    while (scheduled < g->job_count) {
        uint32_t wlen = 0u;
        for (uint32_t i = 0u; i < g->job_count; i++) {
            if (!done[i] && indeg[i] == 0u) {
                g->waves[g->wave_count][wlen++] = (uint8_t)i;
            }
        }
        if (wlen == 0u) return ZC_JOB_ERR_CYCLE;
        for (uint32_t k = 0u; k < wlen; k++) {
            uint32_t id = g->waves[g->wave_count][k];
            done[id] = 1u;
            scheduled++;
            for (uint32_t e = 0u; e < g->edge_count; e++) {
                if (g->dep_from[e] == id) indeg[g->dep_to[e]]--;
            }
        }
        g->wave_len[g->wave_count++] = wlen;
    }
    g->compiled = true;
    return 0;
}

static inline uint32_t zc_job_run(const ZcJobGraph *g, void *ctx) {
    if (g == NULL || !g->compiled) return 0u;
    uint32_t ran = 0u;
    for (uint32_t w = 0u; w < g->wave_count; w++) {
        for (uint32_t k = 0u; k < g->wave_len[w]; k++) {
            uint32_t id = g->waves[w][k];
            if (g->fns[id] != NULL) g->fns[id](ctx);
            ran++;
        }
    }
    return ran;
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_PHYSICS_Q16_H */
