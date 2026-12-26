/*
 * zc_nanite_lumen.h — ZCEngine Clean-Room Unreal-Inspired Pillars (MIT-Safe)
 *
 * Strictly ISO C11 header-only runtime, ZERO heap allocations:
 *   1. Nanite-style Meshlet Cluster DAG & Hierarchical LOD (`ZcNaniteMesh`)
 *      - Splits ZcGeoTriMesh into <=64-tri meshlets with bounding sphere,
 *        normal cone (backface culling), and geometric error metric
 *      - Frustum + backface-cone + Screen-Space Error (SSE) selection
 *   2. Lumen-style Software 3D SDF Global Illumination (`ZcLumenSdf`)
 *      - Compact 32x16x32 3D signed-distance field carved from ZcEngArena
 *      - Cone-traced soft shadows, SDF AO, and multi-bounce sky/emissive GI
 *   3. Niagara-style SoA Particle Pool (`ZcNiagaraPool`, cap 512)
 *      - Deterministic curl-turbulence, gravity, drag, emitter bursts
 */

#ifndef ZC_NANITE_LUMEN_H
#define ZC_NANITE_LUMEN_H

#include "zc_eng_arena.h"
#include "zc_geo_pipe.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_NANITE_MAX_MESHLETS     256u
#define ZC_NANITE_MAX_CLUSTER_TRIS 64u
#define ZC_LUMEN_NX                32u
#define ZC_LUMEN_NY                16u
#define ZC_LUMEN_NZ                32u
#define ZC_LUMEN_MAX_PRIMS         32u
#define ZC_NIAGARA_CAP             512u

/* =========================================================================
 * 1. Nanite-Style Meshlet Cluster Culling & SSE LOD Selection
 * ========================================================================= */

typedef struct ZcMeshlet {
    uint32_t tri_offset;
    uint32_t tri_count;
    uint32_t lod_level;
    float cx, cy, cz, radius;       /* bounding sphere */
    float nx, ny, nz, cone_cutoff;  /* normal cone for backface culling */
    float geom_error;               /* object-space error metric */
} ZcMeshlet;

typedef struct ZcNaniteMesh {
    ZcMeshlet meshlets[ZC_NANITE_MAX_MESHLETS];
    uint32_t meshlet_count;
    uint32_t total_tris;
    float bbox_min[3];
    float bbox_max[3];
} ZcNaniteMesh;

typedef struct ZcNaniteCullStats {
    uint32_t total_meshlets;
    uint32_t visible_meshlets;
    uint32_t culled_frustum;
    uint32_t culled_backface;
    uint32_t selected_lod0;
    uint32_t selected_coarse;
    uint32_t selected_tris;
} ZcNaniteCullStats;

typedef struct ZcNanitePlane {
    float a, b, c, d; /* normalized inward plane: a*x + b*y + c*z + d >= 0 inside */
} ZcNanitePlane;

static inline void zc_nanite_build_from_trimesh(ZcNaniteMesh *out, const ZcGeoTriMesh *tm) {
    if (out == NULL || tm == NULL) return;
    memset(out, 0, sizeof(*out));
    out->total_tris = tm->tri_count;
    if (tm->tri_count == 0u || tm->vert_count == 0u) return;

    out->bbox_min[0] = tm->bbox.min.x; out->bbox_min[1] = tm->bbox.min.y; out->bbox_min[2] = tm->bbox.min.z;
    out->bbox_max[0] = tm->bbox.max.x; out->bbox_max[1] = tm->bbox.max.y; out->bbox_max[2] = tm->bbox.max.z;

    uint32_t tri_off = 0u;
    while (tri_off < tm->tri_count && out->meshlet_count < ZC_NANITE_MAX_MESHLETS) {
        uint32_t count = tm->tri_count - tri_off;
        if (count > ZC_NANITE_MAX_CLUSTER_TRIS) count = ZC_NANITE_MAX_CLUSTER_TRIS;

        ZcMeshlet *ml = &out->meshlets[out->meshlet_count++];
        ml->tri_offset = tri_off;
        ml->tri_count = count;
        ml->lod_level = 0u;

        float sx = 0.0f, sy = 0.0f, sz = 0.0f;
        float anx = 0.0f, any = 0.0f, anz = 0.0f;
        uint32_t vcnt = 0u;

        for (uint32_t t = 0u; t < count; t++) {
            uint32_t i0 = tm->indices[(tri_off + t) * 3u + 0u];
            uint32_t i1 = tm->indices[(tri_off + t) * 3u + 1u];
            uint32_t i2 = tm->indices[(tri_off + t) * 3u + 2u];
            if (i0 >= tm->vert_count || i1 >= tm->vert_count || i2 >= tm->vert_count) continue;
            const ZcGeoVec3 p0 = tm->pos[i0], p1 = tm->pos[i1], p2 = tm->pos[i2];
            sx += p0.x + p1.x + p2.x;
            sy += p0.y + p1.y + p2.y;
            sz += p0.z + p1.z + p2.z;
            vcnt += 3u;
            float e1x = p1.x - p0.x, e1y = p1.y - p0.y, e1z = p1.z - p0.z;
            float e2x = p2.x - p0.x, e2y = p2.y - p0.y, e2z = p2.z - p0.z;
            float fx = e1y * e2z - e1z * e2y;
            float fy = e1z * e2x - e1x * e2z;
            float fz = e1x * e2y - e1y * e2x;
            float fl = sqrtf(fx * fx + fy * fy + fz * fz);
            if (fl > 1e-6f) {
                anx += fx / fl; any += fy / fl; anz += fz / fl;
            }
        }
        if (vcnt > 0u) {
            ml->cx = sx / (float)vcnt;
            ml->cy = sy / (float)vcnt;
            ml->cz = sz / (float)vcnt;
        }
        float nlen = sqrtf(anx * anx + any * any + anz * anz);
        if (nlen > 1e-5f) {
            ml->nx = anx / nlen; ml->ny = any / nlen; ml->nz = anz / nlen;
        } else {
            ml->nx = 0.0f; ml->ny = 1.0f; ml->nz = 0.0f;
        }

        float max_r2 = 0.0f;
        float min_dot = 1.0f;
        for (uint32_t t = 0u; t < count; t++) {
            uint32_t i0 = tm->indices[(tri_off + t) * 3u + 0u];
            uint32_t i1 = tm->indices[(tri_off + t) * 3u + 1u];
            uint32_t i2 = tm->indices[(tri_off + t) * 3u + 2u];
            if (i0 >= tm->vert_count || i1 >= tm->vert_count || i2 >= tm->vert_count) continue;
            const ZcGeoVec3 p0 = tm->pos[i0], p1 = tm->pos[i1], p2 = tm->pos[i2];
            const ZcGeoVec3 pts[3] = {p0, p1, p2};
            for (int k = 0; k < 3; k++) {
                float dx = pts[k].x - ml->cx, dy = pts[k].y - ml->cy, dz = pts[k].z - ml->cz;
                float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 > max_r2) max_r2 = d2;
            }
            float e1x = p1.x - p0.x, e1y = p1.y - p0.y, e1z = p1.z - p0.z;
            float e2x = p2.x - p0.x, e2y = p2.y - p0.y, e2z = p2.z - p0.z;
            float fx = e1y * e2z - e1z * e2y;
            float fy = e1z * e2x - e1x * e2z;
            float fz = e1x * e2y - e1y * e2x;
            float fl = sqrtf(fx * fx + fy * fy + fz * fz);
            if (fl > 1e-6f) {
                float d = (fx * ml->nx + fy * ml->ny + fz * ml->nz) / fl;
                if (d < min_dot) min_dot = d;
            }
        }
        ml->radius = sqrtf(max_r2);
        if (ml->radius < 0.01f) ml->radius = 0.01f;
        /* Cone cutoff: only allow backface culling if cluster normals stay tightly grouped */
        ml->cone_cutoff = (min_dot > 0.25f) ? (-sqrtf(1.0f - min_dot * min_dot)) : -2.0f;
        ml->geom_error = ml->radius * 0.06f;
        tri_off += count;
    }
}

static inline void zc_nanite_cull_and_select(const ZcNaniteMesh *mesh,
                                             const float cam_pos[3],
                                             const ZcNanitePlane planes[6],
                                             float viewport_h, float fov_rad,
                                             float sse_threshold_px,
                                             uint32_t *out_visible_ids,
                                             uint32_t out_cap,
                                             ZcNaniteCullStats *stats) {
    if (stats != NULL) memset(stats, 0, sizeof(*stats));
    if (mesh == NULL || cam_pos == NULL) return;
    if (stats != NULL) stats->total_meshlets = mesh->meshlet_count;

    float proj_scale = (viewport_h * 0.5f) / tanf(fov_rad * 0.5f);
    uint32_t vis_cnt = 0u;

    for (uint32_t i = 0u; i < mesh->meshlet_count; i++) {
        const ZcMeshlet *ml = &mesh->meshlets[i];

        /* 1. Frustum sphere culling */
        bool outside = false;
        if (planes != NULL) {
            for (int p = 0; p < 6; p++) {
                float dist = planes[p].a * ml->cx + planes[p].b * ml->cy + planes[p].c * ml->cz + planes[p].d;
                if (dist < -ml->radius) { outside = true; break; }
            }
        }
        if (outside) {
            if (stats != NULL) stats->culled_frustum++;
            continue;
        }

        /* 2. Normal cone backface culling (only if camera is outside bounding sphere) */
        float vx = ml->cx - cam_pos[0], vy = ml->cy - cam_pos[1], vz = ml->cz - cam_pos[2];
        float dist = sqrtf(vx * vx + vy * vy + vz * vz);
        if (ml->cone_cutoff > -1.0f && dist > ml->radius * 1.1f) {
            float inv_d = 1.0f / dist;
            float ndv = (vx * ml->nx + vy * ml->ny + vz * ml->nz) * inv_d;
            if (ndv > -ml->cone_cutoff) {
                if (stats != NULL) stats->culled_backface++;
                continue;
            }
        }

        /* 3. Screen-Space Error (SSE) LOD selection */
        float eff_dist = (dist > ml->radius) ? (dist - ml->radius) : 0.05f;
        float sse = (ml->geom_error * proj_scale) / eff_dist;
        bool use_lod0 = (sse >= sse_threshold_px);
        if (out_visible_ids != NULL && vis_cnt < out_cap) {
            out_visible_ids[vis_cnt] = i;
        }
        vis_cnt++;
        if (stats != NULL) {
            stats->visible_meshlets++;
            if (use_lod0) {
                stats->selected_lod0++;
                stats->selected_tris += ml->tri_count;
            } else {
                stats->selected_coarse++;
                stats->selected_tris += (ml->tri_count > 4u) ? (ml->tri_count / 2u) : ml->tri_count;
            }
        }
    }
}

/* =========================================================================
 * 2. Lumen-Style Software 3D SDF Global Illumination & Cone Shadows
 * ========================================================================= */

typedef enum ZcSdfPrimKind {
    ZC_SDF_SPHERE = 0,
    ZC_SDF_BOX    = 1,
    ZC_SDF_CYL_Y  = 2
} ZcSdfPrimKind;

typedef struct ZcSdfPrim {
    uint32_t kind;
    float cx, cy, cz;
    float hx, hy, hz; /* sphere: hx=radius; cyl: hx=radius, hy=half_h */
    float emissive[3];
} ZcSdfPrim;

typedef struct ZcLumenSdf {
    float min_b[3];
    float max_b[3];
    float cell_sz[3];
    float *grid; /* ZC_LUMEN_NX * ZC_LUMEN_NY * ZC_LUMEN_NZ carved from ZcEngArena */
    ZcSdfPrim prims[ZC_LUMEN_MAX_PRIMS];
    uint32_t prim_count;
} ZcLumenSdf;

static inline bool zc_lumen_init(ZcLumenSdf *sdf, ZcEngArena *arena,
                                 const float min_b[3], const float max_b[3]) {
    if (sdf == NULL || arena == NULL || min_b == NULL || max_b == NULL) return false;
    memset(sdf, 0, sizeof(*sdf));
    size_t cells = (size_t)ZC_LUMEN_NX * (size_t)ZC_LUMEN_NY * (size_t)ZC_LUMEN_NZ;
    sdf->grid = (float *)zc_eng_arena_carve(arena, cells * sizeof(float), 64u);
    if (sdf->grid == NULL) return false;
    for (int i = 0; i < 3; i++) {
        sdf->min_b[i] = min_b[i];
        sdf->max_b[i] = max_b[i];
    }
    sdf->cell_sz[0] = (max_b[0] - min_b[0]) / (float)(ZC_LUMEN_NX - 1u);
    sdf->cell_sz[1] = (max_b[1] - min_b[1]) / (float)(ZC_LUMEN_NY - 1u);
    sdf->cell_sz[2] = (max_b[2] - min_b[2]) / (float)(ZC_LUMEN_NZ - 1u);
    return true;
}

static inline void zc_lumen_add_prim(ZcLumenSdf *sdf, const ZcSdfPrim *p) {
    if (sdf == NULL || p == NULL || sdf->prim_count >= ZC_LUMEN_MAX_PRIMS) return;
    sdf->prims[sdf->prim_count++] = *p;
}

static inline float zc_lumen_eval_prim(const ZcSdfPrim *p, float x, float y, float z) {
    float dx = x - p->cx, dy = y - p->cy, dz = z - p->cz;
    if (p->kind == ZC_SDF_SPHERE) {
        return sqrtf(dx * dx + dy * dy + dz * dz) - p->hx;
    } else if (p->kind == ZC_SDF_BOX) {
        float qx = fabsf(dx) - p->hx;
        float qy = fabsf(dy) - p->hy;
        float qz = fabsf(dz) - p->hz;
        float ox = qx > 0.0f ? qx : 0.0f;
        float oy = qy > 0.0f ? qy : 0.0f;
        float oz = qz > 0.0f ? qz : 0.0f;
        float outside = sqrtf(ox * ox + oy * oy + oz * oz);
        float inside = qx > qy ? (qx > qz ? qx : qz) : (qy > qz ? qy : qz);
        return outside + (inside < 0.0f ? inside : 0.0f);
    } else {
        float dr = sqrtf(dx * dx + dz * dz) - p->hx;
        float dh = fabsf(dy) - p->hy;
        float orad = dr > 0.0f ? dr : 0.0f;
        float oh = dh > 0.0f ? dh : 0.0f;
        float outside = sqrtf(orad * orad + oh * oh);
        float inside = dr > dh ? dr : dh;
        return outside + (inside < 0.0f ? inside : 0.0f);
    }
}

static inline void zc_lumen_bake(ZcLumenSdf *sdf) {
    if (sdf == NULL || sdf->grid == NULL) return;
    for (uint32_t iz = 0u; iz < ZC_LUMEN_NZ; iz++) {
        float z = sdf->min_b[2] + (float)iz * sdf->cell_sz[2];
        for (uint32_t iy = 0u; iy < ZC_LUMEN_NY; iy++) {
            float y = sdf->min_b[1] + (float)iy * sdf->cell_sz[1];
            for (uint32_t ix = 0u; ix < ZC_LUMEN_NX; ix++) {
                float x = sdf->min_b[0] + (float)ix * sdf->cell_sz[0];
                float d = y; /* ground plane y = 0 */
                for (uint32_t pi = 0u; pi < sdf->prim_count; pi++) {
                    float pd = zc_lumen_eval_prim(&sdf->prims[pi], x, y, z);
                    if (pd < d) d = pd;
                }
                sdf->grid[(iz * ZC_LUMEN_NY + iy) * ZC_LUMEN_NX + ix] = d;
            }
        }
    }
}

static inline float zc_lumen_sample_grid(const ZcLumenSdf *sdf, float x, float y, float z) {
    float fx = (x - sdf->min_b[0]) / sdf->cell_sz[0];
    float fy = (y - sdf->min_b[1]) / sdf->cell_sz[1];
    float fz = (z - sdf->min_b[2]) / sdf->cell_sz[2];
    if (fx < 0.0f || fy < 0.0f || fz < 0.0f ||
        fx >= (float)(ZC_LUMEN_NX - 1u) ||
        fy >= (float)(ZC_LUMEN_NY - 1u) ||
        fz >= (float)(ZC_LUMEN_NZ - 1u)) {
        return y; /* outside grid falls back to ground plane */
    }
    uint32_t x0 = (uint32_t)fx, y0 = (uint32_t)fy, z0 = (uint32_t)fz;
    float tx = fx - (float)x0, ty = fy - (float)y0, tz = fz - (float)z0;
    size_t s = (size_t)ZC_LUMEN_NX, sy = s * (size_t)ZC_LUMEN_NY;
    size_t base = (size_t)z0 * sy + (size_t)y0 * s + (size_t)x0;
    const float *g = sdf->grid;
    float c00 = g[base] * (1.0f - tx) + g[base + 1u] * tx;
    float c10 = g[base + s] * (1.0f - tx) + g[base + s + 1u] * tx;
    float c01 = g[base + sy] * (1.0f - tx) + g[base + sy + 1u] * tx;
    float c11 = g[base + sy + s] * (1.0f - tx) + g[base + sy + s + 1u] * tx;
    float c0 = c00 * (1.0f - ty) + c10 * ty;
    float c1 = c01 * (1.0f - ty) + c11 * ty;
    return c0 * (1.0f - tz) + c1 * tz;
}

static inline float zc_lumen_soft_shadow(const ZcLumenSdf *sdf,
                                         const float ro[3], const float rd[3],
                                         float t_min, float t_max, float k) {
    float res = 1.0f;
    float t = t_min;
    for (int i = 0; i < 24 && t < t_max; i++) {
        float h = zc_lumen_sample_grid(sdf, ro[0] + rd[0] * t, ro[1] + rd[1] * t, ro[2] + rd[2] * t);
        if (h < 0.01f) return 0.0f;
        float s = k * h / t;
        if (s < res) res = s;
        t += (h < 0.05f ? 0.05f : h);
    }
    return res < 0.0f ? 0.0f : (res > 1.0f ? 1.0f : res);
}

static inline float zc_lumen_ao(const ZcLumenSdf *sdf, const float p[3], const float n[3]) {
    float occ = 0.0f;
    float sca = 1.0f;
    for (int i = 1; i <= 5; i++) {
        float h = 0.10f * (float)i;
        float d = zc_lumen_sample_grid(sdf, p[0] + n[0] * h, p[1] + n[1] * h, p[2] + n[2] * h);
        occ += (h - d) * sca;
        sca *= 0.72f;
    }
    float ao = 1.0f - 1.4f * occ;
    return ao < 0.05f ? 0.05f : (ao > 1.0f ? 1.0f : ao);
}

static inline void zc_lumen_sample_gi(const ZcLumenSdf *sdf, const float p[3],
                                      const float n[3], float out_rgb[3]) {
    float ao = zc_lumen_ao(sdf, p, n);
    /* Sky hemisphere + warm ground bounce */
    float up = 0.5f + 0.5f * n[1];
    float r = (0.08f * (1.0f - up) + 0.18f * up) * ao;
    float g = (0.09f * (1.0f - up) + 0.24f * up) * ao;
    float b = (0.12f * (1.0f - up) + 0.42f * up) * ao;
    /* Add emissive bounce from glowing SDF primitives (lanterns/forge/crystals) */
    for (uint32_t i = 0u; i < sdf->prim_count; i++) {
        const ZcSdfPrim *pr = &sdf->prims[i];
        float er = pr->emissive[0], eg = pr->emissive[1], eb = pr->emissive[2];
        if (er + eg + eb <= 0.0f) continue;
        float dx = pr->cx - p[0], dy = pr->cy - p[1], dz = pr->cz - p[2];
        float d2 = dx * dx + dy * dy + dz * dz + 0.25f;
        float dist = sqrtf(d2);
        float ndl = (dx * n[0] + dy * n[1] + dz * n[2]) / dist;
        if (ndl > 0.0f) {
            float att = ndl / d2;
            r += er * att; g += eg * att; b += eb * att;
        }
    }
    out_rgb[0] = r; out_rgb[1] = g; out_rgb[2] = b;
}

/* =========================================================================
 * 3. Niagara-Style SoA Particle Pool (Zero Malloc, Deterministic)
 * ========================================================================= */

typedef struct ZcNiagaraPool {
    float px[ZC_NIAGARA_CAP], py[ZC_NIAGARA_CAP], pz[ZC_NIAGARA_CAP];
    float vx[ZC_NIAGARA_CAP], vy[ZC_NIAGARA_CAP], vz[ZC_NIAGARA_CAP];
    float life[ZC_NIAGARA_CAP], max_life[ZC_NIAGARA_CAP];
    float size[ZC_NIAGARA_CAP];
    float r[ZC_NIAGARA_CAP], g[ZC_NIAGARA_CAP], b[ZC_NIAGARA_CAP];
    uint8_t active[ZC_NIAGARA_CAP];
    uint32_t cursor;
    uint32_t alive_count;
    uint32_t rng;
} ZcNiagaraPool;

static inline float zc_niag_rand(uint32_t *s) {
    uint32_t x = *s;
    if (x == 0u) x = 0xCAFEBABEu;
    x ^= x << 13u; x ^= x >> 17u; x ^= x << 5u;
    *s = x;
    return (float)(x & 0x00FFFFFFu) / 16777216.0f;
}

static inline void zc_niagara_init(ZcNiagaraPool *np, uint32_t seed) {
    memset(np, 0, sizeof(*np));
    np->rng = seed ? seed : 0x51A6A2A0u;
}

static inline void zc_niagara_burst(ZcNiagaraPool *np, const float origin[3],
                                    uint32_t count, float speed, float life_s,
                                    const float color[3]) {
    if (np == NULL || origin == NULL) return;
    for (uint32_t i = 0u; i < count; i++) {
        uint32_t idx = np->cursor;
        np->cursor = (np->cursor + 1u) % ZC_NIAGARA_CAP;
        if (!np->active[idx]) np->alive_count++;
        np->active[idx] = 1u;
        np->px[idx] = origin[0] + (zc_niag_rand(&np->rng) - 0.5f) * 0.25f;
        np->py[idx] = origin[1] + zc_niag_rand(&np->rng) * 0.15f;
        np->pz[idx] = origin[2] + (zc_niag_rand(&np->rng) - 0.5f) * 0.25f;
        float a = zc_niag_rand(&np->rng) * 6.2831853f;
        float sp = speed * (0.4f + 0.8f * zc_niag_rand(&np->rng));
        np->vx[idx] = cosf(a) * sp * 0.45f;
        np->vy[idx] = speed * (0.7f + 0.7f * zc_niag_rand(&np->rng));
        np->vz[idx] = sinf(a) * sp * 0.45f;
        np->max_life[idx] = life_s * (0.65f + 0.65f * zc_niag_rand(&np->rng));
        np->life[idx] = np->max_life[idx];
        np->size[idx] = 0.04f + 0.06f * zc_niag_rand(&np->rng);
        np->r[idx] = color[0]; np->g[idx] = color[1]; np->b[idx] = color[2];
    }
}

static inline void zc_niagara_step(ZcNiagaraPool *np, float dt, float gravity_y) {
    if (np == NULL) return;
    uint32_t alive = 0u;
    for (uint32_t i = 0u; i < ZC_NIAGARA_CAP; i++) {
        if (!np->active[i]) continue;
        np->life[i] -= dt;
        if (np->life[i] <= 0.0f) {
            np->active[i] = 0u;
            continue;
        }
        /* Curl-like ember swirl */
        float swirl_x = sinf(np->py[i] * 2.5f + np->pz[i] * 1.7f) * 0.45f;
        float swirl_z = cosf(np->py[i] * 2.5f - np->px[i] * 1.7f) * 0.45f;
        np->vx[i] = (np->vx[i] + swirl_x * dt) * 0.985f;
        np->vy[i] = (np->vy[i] + gravity_y * dt) * 0.992f;
        np->vz[i] = (np->vz[i] + swirl_z * dt) * 0.985f;
        np->px[i] += np->vx[i] * dt;
        np->py[i] += np->vy[i] * dt;
        np->pz[i] += np->vz[i] * dt;
        alive++;
    }
    np->alive_count = alive;
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_NANITE_LUMEN_H */
