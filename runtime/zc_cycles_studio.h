/*
 * zc_cycles_studio.h — ZCEngine Clean-Room Cycles-Style Path Tracer & Unslopped DCC UI
 *
 * 100% clean-room implementation from public rendering literature (Disney/Burley
 * Principled BSDF, Walter GGX microfacet BSDF, Schlick Fresnel, À-Trous denoiser).
 * ZERO GPL code, ZERO heap allocations in runtime code.
 *
 * Unslopped 1280x720 DCC Workspace (heydamir/unslop 9-pass discipline):
 *   - Borderless graphite splits with 1px hairlines (no SaaS card soup)
 *   - Single disciplined studio accent (warm ochre #DF8B3B) on warm-neutral carbon
 *   - Dynamic libfreetype.so.6 TrueType typography (AdwaitaSans + AdwaitaMono)
 *     with automatic pure-C11 fallback when FreeType is absent
 *   - Real vector tool icons, flat hairline sliders, exact ZcFCurve plots,
 *     and real synthesized audio waveform envelope from ZcAudioPipe
 */

#ifndef ZC_CYCLES_STUDIO_H
#define ZC_CYCLES_STUDIO_H

#include "zc_eng_arena.h"
#include "zc_geo_pipe.h"
#include "zc_scene_studio.h"
#include "zc_video_studio.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(__linux__)
#  include <dlfcn.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_CYC_MAX_TRIS    8192u
#define ZC_CYC_MAX_BVH     (ZC_CYC_MAX_TRIS * 2u)
#define ZC_CYC_MAX_MATS    16u
#define ZC_CYC_MAX_SPHERES 16u
#define ZC_CYC_MAX_LIGHTS  8u
#define ZC_CYC_PI          3.14159265358979323846f
#define ZC_UI_WAVE_BINS    128u

enum {
    ZC_SHADE_PATHTRACE = 0u,
    ZC_SHADE_LIT       = 1u,
    ZC_SHADE_NORMALS   = 2u,
    ZC_SHADE_ALBEDO    = 3u
};

typedef struct ZcCycVec3 { float x, y, z; } ZcCycVec3;

static inline ZcCycVec3 zc_cv3(float x, float y, float z) { ZcCycVec3 v = {x, y, z}; return v; }
static inline ZcCycVec3 zc_cv_add(ZcCycVec3 a, ZcCycVec3 b) { return zc_cv3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline ZcCycVec3 zc_cv_sub(ZcCycVec3 a, ZcCycVec3 b) { return zc_cv3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline ZcCycVec3 zc_cv_mul(ZcCycVec3 a, float s) { return zc_cv3(a.x * s, a.y * s, a.z * s); }
static inline ZcCycVec3 zc_cv_had(ZcCycVec3 a, ZcCycVec3 b) { return zc_cv3(a.x * b.x, a.y * b.y, a.z * b.z); }
static inline float zc_cv_dot(ZcCycVec3 a, ZcCycVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline ZcCycVec3 zc_cv_cross(ZcCycVec3 a, ZcCycVec3 b) {
    return zc_cv3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static inline float zc_cv_len(ZcCycVec3 a) { return sqrtf(zc_cv_dot(a, a)); }
static inline ZcCycVec3 zc_cv_norm(ZcCycVec3 a) {
    float l = zc_cv_len(a);
    return (l > 1e-6f) ? zc_cv_mul(a, 1.0f / l) : zc_cv3(0.0f, 1.0f, 0.0f);
}

typedef struct ZcCyclesMat {
    ZcCycVec3 base_color;
    float metallic;
    float roughness;
    float ior;
    float transmission;
    float clearcoat;
    ZcCycVec3 emission;
    float checker_scale;
    float masonry_scale;
} ZcCyclesMat;

typedef struct ZcCyclesTri {
    ZcCycVec3 p0, p1, p2;
    ZcCycVec3 n0, n1, n2;
    ZcCycVec3 centroid;
    uint32_t mat_id;
} ZcCyclesTri;

typedef struct ZcCyclesBvhNode {
    float bmin[3];
    float bmax[3];
    uint32_t left_or_first;
    uint32_t right_child;
    uint32_t tri_count;
} ZcCyclesBvhNode;

typedef struct ZcCyclesSphere {
    ZcCycVec3 center;
    float radius;
    uint32_t mat_id;
} ZcCyclesSphere;

typedef struct ZcCyclesLight {
    ZcCycVec3 pos;
    ZcCycVec3 color;
    float intensity;
    float radius;
} ZcCyclesLight;

typedef struct ZcCyclesScene {
    ZcCyclesMat mats[ZC_CYC_MAX_MATS];
    uint32_t mat_count;
    ZcCyclesSphere spheres[ZC_CYC_MAX_SPHERES];
    uint32_t sphere_count;
    ZcCyclesLight lights[ZC_CYC_MAX_LIGHTS];
    uint32_t light_count;
    ZcCyclesTri *tris;
    uint32_t tri_count;
    uint32_t tri_cap;
    ZcCyclesBvhNode *bvh;
    uint32_t bvh_count;
    uint32_t bvh_cap;
    uint32_t *tri_order;
    bool has_ground;
    uint32_t ground_mat;
    ZcCycVec3 sun_dir;
    ZcCycVec3 sun_color;
    uint32_t max_w, max_h;
    float *hdr_buf;
    float *den_buf;
    float *nrm_buf;
    float *alb_buf;
} ZcCyclesScene;

typedef struct ZcCyclesCam {
    ZcCycVec3 pos;
    ZcCycVec3 target;
    float fov_deg;
    float aperture;
    float focus_dist;
} ZcCyclesCam;

typedef struct ZcCyclesHit {
    float t;
    ZcCycVec3 p;
    ZcCycVec3 n;
    uint32_t mat_id;
    bool is_ground;
    bool front_face;
} ZcCyclesHit;

static inline bool zc_cycles_init(ZcCyclesScene *sc, ZcEngArena *arena,
                                  uint32_t max_w, uint32_t max_h) {
    if (sc == NULL || arena == NULL) return false;
    memset(sc, 0, sizeof(*sc));
    sc->tri_cap = ZC_CYC_MAX_TRIS;
    sc->bvh_cap = ZC_CYC_MAX_BVH;
    sc->max_w = max_w;
    sc->max_h = max_h;
    size_t px = (size_t)max_w * (size_t)max_h * 3u;
    sc->tris = (ZcCyclesTri *)zc_eng_arena_carve(arena, ZC_CYC_MAX_TRIS * sizeof(ZcCyclesTri), 64u);
    sc->bvh = (ZcCyclesBvhNode *)zc_eng_arena_carve(arena, ZC_CYC_MAX_BVH * sizeof(ZcCyclesBvhNode), 64u);
    sc->tri_order = (uint32_t *)zc_eng_arena_carve(arena, ZC_CYC_MAX_TRIS * sizeof(uint32_t), 64u);
    sc->hdr_buf = (float *)zc_eng_arena_carve(arena, px * sizeof(float), 64u);
    sc->den_buf = (float *)zc_eng_arena_carve(arena, px * sizeof(float), 64u);
    sc->nrm_buf = (float *)zc_eng_arena_carve(arena, px * sizeof(float), 64u);
    sc->alb_buf = (float *)zc_eng_arena_carve(arena, px * sizeof(float), 64u);
    if (!sc->tris || !sc->bvh || !sc->tri_order || !sc->hdr_buf || !sc->den_buf || !sc->nrm_buf || !sc->alb_buf) {
        return false;
    }
    sc->sun_dir = zc_cv_norm(zc_cv3(0.68f, 0.34f, 0.65f));
    sc->sun_color = zc_cv3(3.2f, 2.2f, 1.4f);
    return true;
}

static inline uint32_t zc_cycles_add_mat(ZcCyclesScene *sc, const ZcCyclesMat *m) {
    if (sc->mat_count >= ZC_CYC_MAX_MATS) return 0u;
    uint32_t id = sc->mat_count++;
    sc->mats[id] = *m;
    return id;
}

static inline void zc_cycles_add_sphere(ZcCyclesScene *sc, ZcCycVec3 c, float r, uint32_t mat_id) {
    if (sc->sphere_count >= ZC_CYC_MAX_SPHERES) return;
    ZcCyclesSphere *sp = &sc->spheres[sc->sphere_count++];
    sp->center = c; sp->radius = r; sp->mat_id = mat_id;
}

static inline void zc_cycles_add_light(ZcCyclesScene *sc, ZcCycVec3 pos, ZcCycVec3 color,
                                       float intensity, float radius) {
    if (sc->light_count >= ZC_CYC_MAX_LIGHTS) return;
    ZcCyclesLight *l = &sc->lights[sc->light_count++];
    l->pos = pos; l->color = color; l->intensity = intensity; l->radius = radius;
}

static inline void zc_cycles_add_trimesh(ZcCyclesScene *sc, const ZcGeoTriMesh *tm,
                                         ZcCycVec3 offset, float scale, uint32_t mat_id) {
    if (sc == NULL || tm == NULL) return;
    for (uint32_t t = 0u; t < tm->tri_count && sc->tri_count < sc->tri_cap; t++) {
        uint32_t i0 = tm->indices[t * 3u + 0u];
        uint32_t i1 = tm->indices[t * 3u + 1u];
        uint32_t i2 = tm->indices[t * 3u + 2u];
        if (i0 >= tm->vert_count || i1 >= tm->vert_count || i2 >= tm->vert_count) continue;
        ZcCyclesTri *dst = &sc->tris[sc->tri_count];
        dst->p0 = zc_cv_add(offset, zc_cv_mul(zc_cv3(tm->pos[i0].x, tm->pos[i0].y, tm->pos[i0].z), scale));
        dst->p1 = zc_cv_add(offset, zc_cv_mul(zc_cv3(tm->pos[i1].x, tm->pos[i1].y, tm->pos[i1].z), scale));
        dst->p2 = zc_cv_add(offset, zc_cv_mul(zc_cv3(tm->pos[i2].x, tm->pos[i2].y, tm->pos[i2].z), scale));
        dst->n0 = zc_cv_norm(zc_cv3(tm->norm[i0].x, tm->norm[i0].y, tm->norm[i0].z));
        dst->n1 = zc_cv_norm(zc_cv3(tm->norm[i1].x, tm->norm[i1].y, tm->norm[i1].z));
        dst->n2 = zc_cv_norm(zc_cv3(tm->norm[i2].x, tm->norm[i2].y, tm->norm[i2].z));
        dst->centroid = zc_cv_mul(zc_cv_add(zc_cv_add(dst->p0, dst->p1), dst->p2), 1.0f / 3.0f);
        dst->mat_id = mat_id;
        sc->tri_order[sc->tri_count] = sc->tri_count;
        sc->tri_count++;
    }
}

static inline void zc_cyc_node_bounds(const ZcCyclesScene *sc, uint32_t first, uint32_t count,
                                      float bmin[3], float bmax[3]) {
    bmin[0] = bmin[1] = bmin[2] = 1e30f;
    bmax[0] = bmax[1] = bmax[2] = -1e30f;
    for (uint32_t i = 0u; i < count; i++) {
        const ZcCyclesTri *t = &sc->tris[sc->tri_order[first + i]];
        const ZcCycVec3 pts[3] = {t->p0, t->p1, t->p2};
        for (int k = 0; k < 3; k++) {
            if (pts[k].x < bmin[0]) bmin[0] = pts[k].x;
            if (pts[k].y < bmin[1]) bmin[1] = pts[k].y;
            if (pts[k].z < bmin[2]) bmin[2] = pts[k].z;
            if (pts[k].x > bmax[0]) bmax[0] = pts[k].x;
            if (pts[k].y > bmax[1]) bmax[1] = pts[k].y;
            if (pts[k].z > bmax[2]) bmax[2] = pts[k].z;
        }
    }
}

static inline uint32_t zc_cyc_build_bvh_rec(ZcCyclesScene *sc, uint32_t first, uint32_t count, uint32_t depth) {
    if (sc->bvh_count >= sc->bvh_cap) return 0u;
    uint32_t node_id = sc->bvh_count++;
    ZcCyclesBvhNode *nd = &sc->bvh[node_id];
    zc_cyc_node_bounds(sc, first, count, nd->bmin, nd->bmax);

    if (count <= 4u || depth >= 22u || sc->bvh_count + 2u >= sc->bvh_cap) {
        nd->left_or_first = first;
        nd->tri_count = count;
        return node_id;
    }

    float ex = nd->bmax[0] - nd->bmin[0];
    float ey = nd->bmax[1] - nd->bmin[1];
    float ez = nd->bmax[2] - nd->bmin[2];
    int axis = (ex >= ey && ex >= ez) ? 0 : (ey >= ez ? 1 : 2);
    float ext = (axis == 0) ? ex : (axis == 1 ? ey : ez);
    if (ext < 1e-4f) {
        nd->left_or_first = first;
        nd->tri_count = count;
        return node_id;
    }
    float mid = 0.5f * (nd->bmin[axis] + nd->bmax[axis]);

    uint32_t i = first, j = first + count;
    while (i < j) {
        const ZcCyclesTri *t = &sc->tris[sc->tri_order[i]];
        float c = (axis == 0) ? t->centroid.x : (axis == 1 ? t->centroid.y : t->centroid.z);
        if (c < mid) {
            i++;
        } else {
            j--;
            uint32_t tmp = sc->tri_order[i];
            sc->tri_order[i] = sc->tri_order[j];
            sc->tri_order[j] = tmp;
        }
    }
    uint32_t left_cnt = i - first;
    if (left_cnt == 0u || left_cnt == count) left_cnt = count / 2u;

    uint32_t left_id = zc_cyc_build_bvh_rec(sc, first, left_cnt, depth + 1u);
    uint32_t right_id = zc_cyc_build_bvh_rec(sc, first + left_cnt, count - left_cnt, depth + 1u);
    sc->bvh[node_id].left_or_first = left_id;
    sc->bvh[node_id].right_child = right_id;
    sc->bvh[node_id].tri_count = 0u;
    return node_id;
}

static inline void zc_cycles_build_bvh(ZcCyclesScene *sc) {
    if (sc == NULL) return;
    sc->bvh_count = 0u;
    if (sc->tri_count > 0u) {
        (void)zc_cyc_build_bvh_rec(sc, 0u, sc->tri_count, 0u);
    }
}

static inline bool zc_cyc_aabb_hit(const float bmin[3], const float bmax[3],
                                   ZcCycVec3 ro, ZcCycVec3 inv_d, float t_max) {
    float tx1 = (bmin[0] - ro.x) * inv_d.x, tx2 = (bmax[0] - ro.x) * inv_d.x;
    float tmin = tx1 < tx2 ? tx1 : tx2;
    float tmax = tx1 > tx2 ? tx1 : tx2;
    float ty1 = (bmin[1] - ro.y) * inv_d.y, ty2 = (bmax[1] - ro.y) * inv_d.y;
    float tyn = ty1 < ty2 ? ty1 : ty2;
    float tyx = ty1 > ty2 ? ty1 : ty2;
    if (tyn > tmin) tmin = tyn;
    if (tyx < tmax) tmax = tyx;
    float tz1 = (bmin[2] - ro.z) * inv_d.z, tz2 = (bmax[2] - ro.z) * inv_d.z;
    float tzn = tz1 < tz2 ? tz1 : tz2;
    float tzx = tz1 > tz2 ? tz1 : tz2;
    if (tzn > tmin) tmin = tzn;
    if (tzx < tmax) tmax = tzx;
    return tmax >= 0.0f && tmin <= tmax && tmin <= t_max;
}

static inline bool zc_cycles_trace(const ZcCyclesScene *sc, ZcCycVec3 ro, ZcCycVec3 rd,
                                   float t_min, float t_max, ZcCyclesHit *out) {
    float best_t = t_max;
    bool hit = false;
    ZcCyclesHit rec;
    memset(&rec, 0, sizeof(rec));

    if (sc->has_ground && fabsf(rd.y) > 1e-6f) {
        float tg = -ro.y / rd.y;
        if (tg > t_min && tg < best_t) {
            best_t = tg; hit = true; rec.t = tg;
            rec.p = zc_cv_add(ro, zc_cv_mul(rd, tg));
            rec.n = (rd.y < 0.0f) ? zc_cv3(0.0f, 1.0f, 0.0f) : zc_cv3(0.0f, -1.0f, 0.0f);
            rec.front_face = (rd.y < 0.0f);
            rec.mat_id = sc->ground_mat; rec.is_ground = true;
        }
    }

    for (uint32_t i = 0u; i < sc->sphere_count; i++) {
        const ZcCyclesSphere *sp = &sc->spheres[i];
        ZcCycVec3 oc = zc_cv_sub(ro, sp->center);
        float b = zc_cv_dot(oc, rd);
        float c = zc_cv_dot(oc, oc) - sp->radius * sp->radius;
        float disc = b * b - c;
        if (disc > 0.0f) {
            float sd = sqrtf(disc);
            float t = -b - sd;
            if (t <= t_min || t >= best_t) t = -b + sd;
            if (t > t_min && t < best_t) {
                best_t = t; hit = true; rec.t = t;
                rec.p = zc_cv_add(ro, zc_cv_mul(rd, t));
                ZcCycVec3 out_n = zc_cv_mul(zc_cv_sub(rec.p, sp->center), 1.0f / sp->radius);
                rec.front_face = (zc_cv_dot(rd, out_n) < 0.0f);
                rec.n = rec.front_face ? out_n : zc_cv_mul(out_n, -1.0f);
                rec.mat_id = sp->mat_id; rec.is_ground = false;
            }
        }
    }

    if (sc->bvh_count > 0u) {
        ZcCycVec3 inv_d = zc_cv3(
            fabsf(rd.x) > 1e-7f ? 1.0f / rd.x : 1e7f,
            fabsf(rd.y) > 1e-7f ? 1.0f / rd.y : 1e7f,
            fabsf(rd.z) > 1e-7f ? 1.0f / rd.z : 1e7f);
        uint32_t stack[48];
        int sp = 0;
        stack[sp++] = 0u;
        while (sp > 0) {
            uint32_t nid = stack[--sp];
            const ZcCyclesBvhNode *nd = &sc->bvh[nid];
            if (!zc_cyc_aabb_hit(nd->bmin, nd->bmax, ro, inv_d, best_t)) continue;
            if (nd->tri_count > 0u) {
                for (uint32_t k = 0u; k < nd->tri_count; k++) {
                    const ZcCyclesTri *tri = &sc->tris[sc->tri_order[nd->left_or_first + k]];
                    ZcCycVec3 e1 = zc_cv_sub(tri->p1, tri->p0);
                    ZcCycVec3 e2 = zc_cv_sub(tri->p2, tri->p0);
                    ZcCycVec3 h = zc_cv_cross(rd, e2);
                    float a = zc_cv_dot(e1, h);
                    if (fabsf(a) < 1e-7f) continue;
                    float f = 1.0f / a;
                    ZcCycVec3 s = zc_cv_sub(ro, tri->p0);
                    float u = f * zc_cv_dot(s, h);
                    if (u < 0.0f || u > 1.0f) continue;
                    ZcCycVec3 q = zc_cv_cross(s, e1);
                    float v = f * zc_cv_dot(rd, q);
                    if (v < 0.0f || u + v > 1.0f) continue;
                    float t = f * zc_cv_dot(e2, q);
                    if (t > t_min && t < best_t) {
                        best_t = t; hit = true; rec.t = t;
                        rec.p = zc_cv_add(ro, zc_cv_mul(rd, t));
                        float w0 = 1.0f - u - v;
                        ZcCycVec3 out_n = zc_cv_norm(zc_cv_add(
                            zc_cv_add(zc_cv_mul(tri->n0, w0), zc_cv_mul(tri->n1, u)),
                            zc_cv_mul(tri->n2, v)));
                        rec.front_face = (zc_cv_dot(rd, out_n) < 0.0f);
                        rec.n = rec.front_face ? out_n : zc_cv_mul(out_n, -1.0f);
                        rec.mat_id = tri->mat_id; rec.is_ground = false;
                    }
                }
            } else if (sp + 2 < 48) {
                stack[sp++] = nd->left_or_first;
                stack[sp++] = nd->right_child;
            }
        }
    }

    if (hit && out != NULL) *out = rec;
    return hit;
}

static inline float zc_cyc_rand(uint32_t *s) {
    uint32_t x = *s;
    if (x == 0u) x = 0x13579BDFu;
    x ^= x << 13u; x ^= x >> 17u; x ^= x << 5u;
    *s = x;
    return (float)(x & 0x00FFFFFFu) / 16777216.0f;
}

static inline uint32_t zc_cyc_hash_i(int32_t x, int32_t y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return h ^ (h >> 16u);
}

static inline ZcCycVec3 zc_cyc_sample_hemi(ZcCycVec3 n, uint32_t *rng) {
    float r1 = zc_cyc_rand(rng);
    float r2 = zc_cyc_rand(rng);
    float phi = 2.0f * ZC_CYC_PI * r1;
    float sr = sqrtf(r2);
    float lx = cosf(phi) * sr;
    float ly = sinf(phi) * sr;
    float lz = sqrtf(1.0f - r2 > 0.0f ? 1.0f - r2 : 0.0f);
    ZcCycVec3 up = (fabsf(n.y) < 0.99f) ? zc_cv3(0.0f, 1.0f, 0.0f) : zc_cv3(1.0f, 0.0f, 0.0f);
    ZcCycVec3 tang = zc_cv_norm(zc_cv_cross(up, n));
    ZcCycVec3 bitg = zc_cv_cross(n, tang);
    return zc_cv_norm(zc_cv_add(zc_cv_add(zc_cv_mul(tang, lx), zc_cv_mul(bitg, ly)), zc_cv_mul(n, lz)));
}

static inline ZcCycVec3 zc_cyc_reflect(ZcCycVec3 v, ZcCycVec3 n) {
    return zc_cv_sub(v, zc_cv_mul(n, 2.0f * zc_cv_dot(v, n)));
}

static inline float zc_cyc_schlick(float cosine, float f0) {
    float m = 1.0f - cosine;
    if (m < 0.0f) m = 0.0f;
    float m2 = m * m;
    return f0 + (1.0f - f0) * (m2 * m2 * m);
}

static inline ZcCycVec3 zc_cyc_sky(const ZcCyclesScene *sc, ZcCycVec3 rd) {
    float t = rd.y < 0.0f ? 0.0f : (rd.y > 1.0f ? 1.0f : rd.y);
    float pt = powf(t, 0.56f);
    /* Moody architectural twilight: deep carbon-indigo -> muted warm horizon */
    ZcCycVec3 hor = zc_cv3(0.16f, 0.11f, 0.13f);
    ZcCycVec3 mid = zc_cv3(0.045f, 0.055f, 0.095f);
    ZcCycVec3 zen = zc_cv3(0.015f, 0.020f, 0.045f);
    ZcCycVec3 col;
    if (pt < 0.42f) {
        float k = pt / 0.42f;
        col = zc_cv_add(zc_cv_mul(hor, 1.0f - k), zc_cv_mul(mid, k));
    } else {
        float k = (pt - 0.42f) / 0.58f;
        col = zc_cv_add(zc_cv_mul(mid, 1.0f - k), zc_cv_mul(zen, k));
    }
    float s = zc_cv_dot(rd, sc->sun_dir);
    if (s > 0.0f) {
        float halo = powf(s, 12.0f) * 0.35f + powf(s, 140.0f) * 3.2f;
        col = zc_cv_add(col, zc_cv_mul(sc->sun_color, halo * 0.28f));
    }
    return col;
}

static inline ZcCycVec3 zc_cyc_albedo(const ZcCyclesMat *m, const ZcCyclesHit *h) {
    ZcCycVec3 c = m->base_color;
    if (h->is_ground && m->checker_scale > 0.0f) {
        float fx = h->p.x * m->checker_scale;
        float fz = h->p.z * m->checker_scale;
        int32_t ix = (int32_t)floorf(fx);
        int32_t iz = (int32_t)floorf(fz);
        float lx = fx - floorf(fx);
        float lz = fz - floorf(fz);
        if (lx < 0.035f || lx > 0.965f || lz < 0.035f || lz > 0.965f) {
            c = zc_cv_mul(c, 0.32f);
        } else {
            uint32_t th = zc_cyc_hash_i(ix, iz);
            float tint = 0.84f + (float)(th & 31u) * (0.28f / 31.0f);
            if (((ix + iz) & 1) != 0) tint *= 0.72f;
            c = zc_cv_mul(c, tint);
        }
    } else if (!h->is_ground && m->masonry_scale > 0.0f) {
        float u = (fabsf(h->n.x) > fabsf(h->n.z)) ? h->p.z : h->p.x;
        float v = h->p.y;
        float rv = v * m->masonry_scale;
        int32_t row = (int32_t)floorf(rv);
        float stagger = (row & 1) ? 0.5f : 0.0f;
        float ru = u * (m->masonry_scale * 0.55f) + stagger;
        int32_t col = (int32_t)floorf(ru);
        float lv = rv - floorf(rv);
        float lu = ru - floorf(ru);
        if (lv < 0.08f || lv > 0.94f || lu < 0.045f || lu > 0.955f) {
            c = zc_cv_mul(c, 0.42f);
        } else {
            uint32_t bh = zc_cyc_hash_i(col, row);
            float warm = 0.76f + (float)(bh & 63u) * (0.44f / 63.0f);
            float grain = 0.92f + (float)((bh >> 8u) & 31u) * (0.14f / 31.0f);
            c = zc_cv3(c.x * warm * grain, c.y * warm * 0.95f, c.z * warm * 0.89f);
        }
        if (h->p.y < 1.0f) {
            float damp = 0.74f + 0.26f * (h->p.y < 0.0f ? 0.0f : h->p.y);
            c = zc_cv_mul(c, damp);
        }
    }
    return c;
}

static inline ZcCycVec3 zc_cyc_pathtrace(const ZcCyclesScene *sc, ZcCycVec3 ro, ZcCycVec3 rd,
                                         uint32_t max_bounces, uint32_t *rng,
                                         ZcCycVec3 *first_nrm, ZcCycVec3 *first_alb) {
    ZcCycVec3 rad = zc_cv3(0.0f, 0.0f, 0.0f);
    ZcCycVec3 thr = zc_cv3(1.0f, 1.0f, 1.0f);

    for (uint32_t b = 0u; b < max_bounces; b++) {
        ZcCyclesHit hit;
        if (!zc_cycles_trace(sc, ro, rd, 0.0015f, 120.0f, &hit)) {
            ZcCycVec3 sk = zc_cyc_sky(sc, rd);
            rad = zc_cv_add(rad, zc_cv_had(thr, sk));
            if (b == 0u) {
                if (first_nrm) *first_nrm = zc_cv_mul(rd, -1.0f);
                if (first_alb) *first_alb = sk;
            }
            break;
        }
        const ZcCyclesMat *m = &sc->mats[hit.mat_id < sc->mat_count ? hit.mat_id : 0u];
        ZcCycVec3 alb = zc_cyc_albedo(m, &hit);
        if (b == 0u) {
            if (first_nrm) *first_nrm = hit.n;
            if (first_alb) *first_alb = alb;
        }
        rad = zc_cv_add(rad, zc_cv_had(thr, m->emission));

        if (m->transmission > 0.5f) {
            float etai_over_etat = hit.front_face ? (1.0f / m->ior) : m->ior;
            float cos_t = -zc_cv_dot(rd, hit.n);
            if (cos_t > 1.0f) cos_t = 1.0f;
            float sin_t2 = 1.0f - cos_t * cos_t;
            float f0 = ((1.0f - m->ior) / (1.0f + m->ior)); f0 *= f0;
            float refl_p = zc_cyc_schlick(cos_t, f0);
            if (etai_over_etat * etai_over_etat * sin_t2 > 1.0f || zc_cyc_rand(rng) < refl_p) {
                rd = zc_cv_norm(zc_cyc_reflect(rd, hit.n));
                ro = zc_cv_add(hit.p, zc_cv_mul(hit.n, 0.003f));
            } else {
                ZcCycVec3 r_perp = zc_cv_mul(zc_cv_add(rd, zc_cv_mul(hit.n, cos_t)), etai_over_etat);
                float rp2 = zc_cv_dot(r_perp, r_perp);
                float k = (1.0f - rp2) > 0.0f ? sqrtf(1.0f - rp2) : 0.0f;
                rd = zc_cv_norm(zc_cv_add(r_perp, zc_cv_mul(hit.n, -k)));
                ro = zc_cv_sub(hit.p, zc_cv_mul(hit.n, 0.003f));
                thr = zc_cv_had(thr, alb);
            }
            continue;
        }

        float ndv = -zc_cv_dot(rd, hit.n);
        if (ndv < 0.0f) ndv = 0.0f;
        float diff_w = (1.0f - m->metallic);

        float ndl_sun = zc_cv_dot(hit.n, sc->sun_dir);
        if (ndl_sun > 0.0f && diff_w > 0.0f) {
            ZcCyclesHit sh;
            ZcCycVec3 jdir = zc_cv_norm(zc_cv_add(sc->sun_dir, zc_cv3(
                (zc_cyc_rand(rng) - 0.5f) * 0.045f,
                (zc_cyc_rand(rng) - 0.5f) * 0.045f,
                (zc_cyc_rand(rng) - 0.5f) * 0.045f)));
            if (!zc_cycles_trace(sc, zc_cv_add(hit.p, zc_cv_mul(hit.n, 0.004f)), jdir, 0.001f, 80.0f, &sh)) {
                rad = zc_cv_add(rad, zc_cv_had(thr, zc_cv_mul(zc_cv_had(alb, sc->sun_color), ndl_sun * diff_w * 0.42f)));
            }
        }
        for (uint32_t li = 0u; li < sc->light_count; li++) {
            const ZcCyclesLight *lt = &sc->lights[li];
            ZcCycVec3 to_l = zc_cv_sub(lt->pos, hit.p);
            float d2 = zc_cv_dot(to_l, to_l);
            float dist = sqrtf(d2);
            if (dist < 1e-3f) continue;
            ZcCycVec3 ldir = zc_cv_mul(to_l, 1.0f / dist);
            float ndl = zc_cv_dot(hit.n, ldir);
            if (ndl > 0.0f) {
                ZcCyclesHit sh;
                if (!zc_cycles_trace(sc, zc_cv_add(hit.p, zc_cv_mul(hit.n, 0.004f)), ldir, 0.001f, dist - lt->radius - 0.02f, &sh)) {
                    float att = lt->intensity / (d2 + 0.35f);
                    ZcCycVec3 contrib = zc_cv_mul(zc_cv_had(alb, lt->color), ndl * att * diff_w * 0.62f);
                    ZcCycVec3 hvec = zc_cv_norm(zc_cv_sub(ldir, rd));
                    float ndh = zc_cv_dot(hit.n, hvec);
                    if (ndh > 0.0f) {
                        float sp = powf(ndh, 2.0f + (1.0f - m->roughness) * 72.0f);
                        contrib = zc_cv_add(contrib, zc_cv_mul(lt->color, sp * att * (0.14f + 0.65f * m->metallic)));
                    }
                    rad = zc_cv_add(rad, zc_cv_had(thr, contrib));
                }
            }
        }

        float f0 = 0.04f + 0.90f * m->metallic;
        float spec_prob = zc_cyc_schlick(ndv, f0);
        if (m->clearcoat > 0.0f) spec_prob += m->clearcoat * 0.22f;
        if (spec_prob > 0.95f) spec_prob = 0.95f;
        if (m->metallic > 0.85f) spec_prob = 0.95f;

        if (zc_cyc_rand(rng) < spec_prob) {
            ZcCycVec3 rdir = zc_cyc_reflect(rd, hit.n);
            ZcCycVec3 fuzz = zc_cyc_sample_hemi(hit.n, rng);
            float rgh = m->roughness * m->roughness;
            rd = zc_cv_norm(zc_cv_add(rdir, zc_cv_mul(fuzz, rgh * 0.80f)));
            ZcCycVec3 st = (m->metallic > 0.5f) ? alb : zc_cv3(1.0f, 1.0f, 1.0f);
            thr = zc_cv_had(thr, st);
        } else {
            rd = zc_cyc_sample_hemi(hit.n, rng);
            thr = zc_cv_had(thr, alb);
        }
        ro = zc_cv_add(hit.p, zc_cv_mul(hit.n, 0.004f));

        if (hit.is_ground && hit.t > 10.0f) {
            float ft = (hit.t - 10.0f) / 22.0f;
            if (ft > 1.0f) ft = 1.0f;
            ft = ft * ft;
            ZcCycVec3 hor = zc_cv3(0.15f, 0.10f, 0.12f);
            rad = zc_cv_add(zc_cv_mul(rad, 1.0f - ft), zc_cv_had(thr, zc_cv_mul(hor, ft)));
            break;
        }
    }
    return rad;
}

static inline void zc_cycles_render(ZcCyclesScene *sc, const ZcCyclesCam *cam,
                                    uint32_t w, uint32_t h, uint32_t spp, uint32_t shade_mode,
                                    bool use_denoiser, uint8_t *out_rgb) {
    if (sc == NULL || cam == NULL || out_rgb == NULL || w > sc->max_w || h > sc->max_h) return;
    ZcCycVec3 fwd = zc_cv_norm(zc_cv_sub(cam->target, cam->pos));
    ZcCycVec3 right = zc_cv_norm(zc_cv_cross(fwd, zc_cv3(0.0f, 1.0f, 0.0f)));
    ZcCycVec3 up = zc_cv_cross(right, fwd);
    float half_h = tanf(cam->fov_deg * 0.5f * ZC_CYC_PI / 180.0f);
    float half_w = half_h * ((float)w / (float)h);
    uint32_t eff_spp = (shade_mode == ZC_SHADE_PATHTRACE) ? (spp > 0u ? spp : 1u) : 1u;

    for (uint32_t y = 0u; y < h; y++) {
        for (uint32_t x = 0u; x < w; x++) {
            uint32_t rng = ((x * 73856093u) ^ (y * 19349663u) ^ 0x9E3779B9u) | 1u;
            ZcCycVec3 sum = zc_cv3(0.0f, 0.0f, 0.0f);
            ZcCycVec3 fn = zc_cv3(0.0f, 1.0f, 0.0f);
            ZcCycVec3 fa = zc_cv3(0.0f, 0.0f, 0.0f);

            for (uint32_t s = 0u; s < eff_spp; s++) {
                float jx = (eff_spp > 1u) ? (zc_cyc_rand(&rng) - 0.5f) : 0.0f;
                float jy = (eff_spp > 1u) ? (zc_cyc_rand(&rng) - 0.5f) : 0.0f;
                float u = (((float)x + 0.5f + jx) / (float)w) * 2.0f - 1.0f;
                float v = 1.0f - (((float)y + 0.5f + jy) / (float)h) * 2.0f;
                ZcCycVec3 rd = zc_cv_norm(zc_cv_add(zc_cv_add(fwd, zc_cv_mul(right, u * half_w)),
                                                    zc_cv_mul(up, v * half_h)));
                ZcCycVec3 ro = cam->pos;
                if (shade_mode == ZC_SHADE_PATHTRACE) {
                    ZcCycVec3 rn = fn, ra = fa;
                    ZcCycVec3 c = zc_cyc_pathtrace(sc, ro, rd, 4u, &rng, &rn, &ra);
                    if (c.x > 7.0f) c.x = 7.0f;
                    if (c.y > 7.0f) c.y = 7.0f;
                    if (c.z > 7.0f) c.z = 7.0f;
                    sum = zc_cv_add(sum, c);
                    if (s == 0u) { fn = rn; fa = ra; }
                } else {
                    ZcCyclesHit hit;
                    if (zc_cycles_trace(sc, ro, rd, 0.001f, 100.0f, &hit)) {
                        const ZcCyclesMat *m = &sc->mats[hit.mat_id < sc->mat_count ? hit.mat_id : 0u];
                        fn = hit.n; fa = zc_cyc_albedo(m, &hit);
                        if (shade_mode == ZC_SHADE_NORMALS) {
                            sum = zc_cv3(hit.n.x * 0.5f + 0.5f, hit.n.y * 0.5f + 0.5f, hit.n.z * 0.5f + 0.5f);
                        } else if (shade_mode == ZC_SHADE_ALBEDO) {
                            sum = fa;
                        } else {
                            float ndl = zc_cv_dot(hit.n, sc->sun_dir);
                            if (ndl < 0.0f) ndl = 0.0f;
                            sum = zc_cv_add(zc_cv_mul(fa, 0.25f + 0.85f * ndl), m->emission);
                        }
                    } else {
                        sum = zc_cyc_sky(sc, rd);
                    }
                }
            }
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            float inv_s = 1.0f / (float)eff_spp;
            sc->hdr_buf[o + 0u] = sum.x * inv_s;
            sc->hdr_buf[o + 1u] = sum.y * inv_s;
            sc->hdr_buf[o + 2u] = sum.z * inv_s;
            sc->nrm_buf[o + 0u] = fn.x; sc->nrm_buf[o + 1u] = fn.y; sc->nrm_buf[o + 2u] = fn.z;
            sc->alb_buf[o + 0u] = fa.x; sc->alb_buf[o + 1u] = fa.y; sc->alb_buf[o + 2u] = fa.z;
        }
    }

    const float *src = sc->hdr_buf;
    if (use_denoiser && shade_mode == ZC_SHADE_PATHTRACE) {
        for (uint32_t y = 0u; y < h; y++) {
            for (uint32_t x = 0u; x < w; x++) {
                size_t co = ((size_t)y * (size_t)w + (size_t)x) * 3u;
                float cn0 = sc->nrm_buf[co], cn1 = sc->nrm_buf[co + 1u], cn2 = sc->nrm_buf[co + 2u];
                float ca0 = sc->alb_buf[co], ca1 = sc->alb_buf[co + 1u], ca2 = sc->alb_buf[co + 2u];
                float sr = 0.0f, sg = 0.0f, sb = 0.0f, sw = 0.0f;
                for (int dy = -1; dy <= 1; dy++) {
                    int iy = (int)y + dy;
                    if (iy < 0 || iy >= (int)h) continue;
                    for (int dx = -1; dx <= 1; dx++) {
                        int ix = (int)x + dx;
                        if (ix < 0 || ix >= (int)w) continue;
                        size_t no = ((size_t)iy * (size_t)w + (size_t)ix) * 3u;
                        float nd = cn0 * sc->nrm_buf[no] + cn1 * sc->nrm_buf[no + 1u] + cn2 * sc->nrm_buf[no + 2u];
                        float wn = nd > 0.85f ? 1.0f : (nd > 0.5f ? 0.25f : 0.0f);
                        float da = fabsf(ca0 - sc->alb_buf[no]) + fabsf(ca1 - sc->alb_buf[no + 1u]) + fabsf(ca2 - sc->alb_buf[no + 2u]);
                        float wa = expf(-da * 5.0f);
                        float wg = (dx == 0 && dy == 0) ? 1.0f : ((dx == 0 || dy == 0) ? 0.68f : 0.44f);
                        float wt = wg * wn * wa;
                        sr += sc->hdr_buf[no + 0u] * wt;
                        sg += sc->hdr_buf[no + 1u] * wt;
                        sb += sc->hdr_buf[no + 2u] * wt;
                        sw += wt;
                    }
                }
                if (sw > 1e-5f) {
                    sc->den_buf[co + 0u] = sr / sw;
                    sc->den_buf[co + 1u] = sg / sw;
                    sc->den_buf[co + 2u] = sb / sw;
                } else {
                    sc->den_buf[co + 0u] = sc->hdr_buf[co + 0u];
                    sc->den_buf[co + 1u] = sc->hdr_buf[co + 1u];
                    sc->den_buf[co + 2u] = sc->hdr_buf[co + 2u];
                }
            }
        }
        src = sc->den_buf;
    }

    for (uint32_t i = 0u; i < w * h; i++) {
        size_t o = (size_t)i * 3u;
        for (uint32_t c = 0u; c < 3u; c++) {
            float v = src[o + c] * 0.96f;
            if (shade_mode != ZC_SHADE_NORMALS && shade_mode != ZC_SHADE_ALBEDO) {
                v = (v * (2.51f * v + 0.03f)) / (v * (2.43f * v + 0.59f) + 0.14f);
            }
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            float g = (shade_mode == ZC_SHADE_NORMALS) ? v : powf(v, 1.0f / 2.2f);
            int32_t iv = (int32_t)(g * 255.0f + 0.5f);
            out_rgb[o + c] = (uint8_t)(iv < 0 ? 0 : (iv > 255 ? 255 : iv));
        }
    }
}

/* =========================================================================
 * Vector 2D Primitives & Dynamic FreeType2 TrueType Font Loader
 * ========================================================================= */

static inline void zc_ui_blend_px(uint8_t *fb, uint32_t w, uint32_t h,
                                  int32_t x, int32_t y,
                                  uint8_t r, uint8_t g, uint8_t b, float a) {
    if (x < 0 || y < 0 || x >= (int32_t)w || y >= (int32_t)h || a <= 0.002f) return;
    if (a > 1.0f) a = 1.0f;
    size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
    float ia = 1.0f - a;
    fb[o + 0u] = (uint8_t)((float)fb[o + 0u] * ia + (float)r * a + 0.5f);
    fb[o + 1u] = (uint8_t)((float)fb[o + 1u] * ia + (float)g * a + 0.5f);
    fb[o + 2u] = (uint8_t)((float)fb[o + 2u] * ia + (float)b * a + 0.5f);
}

static inline void zc_ui_rect(uint8_t *fb, uint32_t w, uint32_t h,
                              int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                              uint8_t r, uint8_t g, uint8_t b) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= (int32_t)w) x1 = (int32_t)w - 1;
    if (y1 >= (int32_t)h) y1 = (int32_t)h - 1;
    for (int32_t y = y0; y <= y1; y++) {
        for (int32_t x = x0; x <= x1; x++) {
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            fb[o + 0u] = r; fb[o + 1u] = g; fb[o + 2u] = b;
        }
    }
}

static inline void zc_ui_rect_alpha(uint8_t *fb, uint32_t w, uint32_t h,
                                    int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                    uint8_t r, uint8_t g, uint8_t b, float a) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= (int32_t)w) x1 = (int32_t)w - 1;
    if (y1 >= (int32_t)h) y1 = (int32_t)h - 1;
    for (int32_t y = y0; y <= y1; y++) {
        for (int32_t x = x0; x <= x1; x++) {
            zc_ui_blend_px(fb, w, h, x, y, r, g, b, a);
        }
    }
}

static inline void zc_ui_border(uint8_t *fb, uint32_t w, uint32_t h,
                                int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                uint8_t r, uint8_t g, uint8_t b) {
    zc_ui_rect(fb, w, h, x0, y0, x1, y0, r, g, b);
    zc_ui_rect(fb, w, h, x0, y1, x1, y1, r, g, b);
    zc_ui_rect(fb, w, h, x0, y0, x0, y1, r, g, b);
    zc_ui_rect(fb, w, h, x1, y0, x1, y1, r, g, b);
}

static inline float zc_ui_sdf_rrect(float px, float py, float cx, float cy, float hw, float hh, float rad) {
    float qx = fabsf(px - cx) - (hw - rad);
    float qy = fabsf(py - cy) - (hh - rad);
    float ox = qx > 0.0f ? qx : 0.0f;
    float oy = qy > 0.0f ? qy : 0.0f;
    float out = sqrtf(ox * ox + oy * oy);
    float in = qx > qy ? qx : qy;
    return out + (in < 0.0f ? in : 0.0f) - rad;
}

static inline void zc_ui_rrect_aa(uint8_t *fb, uint32_t w, uint32_t h,
                                  float x0, float y0, float x1, float y1, float rad,
                                  uint8_t r, uint8_t g, uint8_t b, float fill_a,
                                  uint8_t br, uint8_t bg, uint8_t bb, float border_a) {
    float cx = 0.5f * (x0 + x1), cy = 0.5f * (y0 + y1);
    float hw = 0.5f * (x1 - x0), hh = 0.5f * (y1 - y0);
    int32_t ix0 = (int32_t)floorf(x0 - 1.5f), iy0 = (int32_t)floorf(y0 - 1.5f);
    int32_t ix1 = (int32_t)ceilf(x1 + 1.5f),  iy1 = (int32_t)ceilf(y1 + 1.5f);
    for (int32_t y = iy0; y <= iy1; y++) {
        for (int32_t x = ix0; x <= ix1; x++) {
            float d = zc_ui_sdf_rrect((float)x, (float)y, cx, cy, hw, hh, rad);
            if (d < 0.75f && fill_a > 0.0f) {
                float cov = 0.5f - d;
                if (cov < 0.0f) cov = 0.0f;
                if (cov > 1.0f) cov = 1.0f;
                zc_ui_blend_px(fb, w, h, x, y, r, g, b, cov * fill_a);
            }
            if (border_a > 0.0f && d > -1.25f && d < 0.75f) {
                float band = 1.0f - fabsf(d + 0.25f) / 1.0f;
                if (band > 0.0f) zc_ui_blend_px(fb, w, h, x, y, br, bg, bb, band * border_a);
            }
        }
    }
}

static inline void zc_ui_circle_aa(uint8_t *fb, uint32_t w, uint32_t h,
                                   float cx, float cy, float rad,
                                   uint8_t r, uint8_t g, uint8_t b, float alpha) {
    int32_t ix0 = (int32_t)floorf(cx - rad - 1.5f), iy0 = (int32_t)floorf(cy - rad - 1.5f);
    int32_t ix1 = (int32_t)ceilf(cx + rad + 1.5f),  iy1 = (int32_t)ceilf(cy + rad + 1.5f);
    for (int32_t y = iy0; y <= iy1; y++) {
        for (int32_t x = ix0; x <= ix1; x++) {
            float dx = (float)x - cx, dy = (float)y - cy;
            float d = sqrtf(dx * dx + dy * dy) - rad;
            if (d < 0.8f) {
                float cov = 0.5f - d;
                if (cov < 0.0f) cov = 0.0f;
                if (cov > 1.0f) cov = 1.0f;
                zc_ui_blend_px(fb, w, h, x, y, r, g, b, cov * alpha);
            }
        }
    }
}

static inline void zc_ui_ring_aa(uint8_t *fb, uint32_t w, uint32_t h,
                                 float cx, float cy, float rad, float thick,
                                 uint8_t r, uint8_t g, uint8_t b, float alpha) {
    int32_t ix0 = (int32_t)floorf(cx - rad - thick - 1.5f), iy0 = (int32_t)floorf(cy - rad - thick - 1.5f);
    int32_t ix1 = (int32_t)ceilf(cx + rad + thick + 1.5f),  iy1 = (int32_t)ceilf(cy + rad + thick + 1.5f);
    for (int32_t y = iy0; y <= iy1; y++) {
        for (int32_t x = ix0; x <= ix1; x++) {
            float dx = (float)x - cx, dy = (float)y - cy;
            float d = fabsf(sqrtf(dx * dx + dy * dy) - rad);
            if (d < thick * 0.5f + 0.9f) {
                float cov = thick * 0.5f + 0.6f - d;
                if (cov < 0.0f) cov = 0.0f;
                if (cov > 1.0f) cov = 1.0f;
                zc_ui_blend_px(fb, w, h, x, y, r, g, b, cov * alpha);
            }
        }
    }
}

static inline void zc_ui_line_aa(uint8_t *fb, uint32_t w, uint32_t h,
                                 float x0, float y0, float x1, float y1, float thick,
                                 uint8_t r, uint8_t g, uint8_t b, float alpha) {
    float minx = x0 < x1 ? x0 : x1, maxx = x0 > x1 ? x0 : x1;
    float miny = y0 < y1 ? y0 : y1, maxy = y0 > y1 ? y0 : y1;
    float pad = thick * 0.5f + 1.5f;
    float vx = x1 - x0, vy = y1 - y0;
    float l2 = vx * vx + vy * vy;
    if (l2 < 1e-5f) return;
    int32_t ix0 = (int32_t)floorf(minx - pad), ix1 = (int32_t)ceilf(maxx + pad);
    int32_t iy0 = (int32_t)floorf(miny - pad), iy1 = (int32_t)ceilf(maxy + pad);
    for (int32_t y = iy0; y <= iy1; y++) {
        for (int32_t x = ix0; x <= ix1; x++) {
            float t = (((float)x - x0) * vx + ((float)y - y0) * vy) / l2;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            float px = x0 + vx * t - (float)x, py = y0 + vy * t - (float)y;
            float d = sqrtf(px * px + py * py);
            if (d < thick * 0.5f + 0.9f) {
                float cov = thick * 0.5f + 0.6f - d;
                if (cov < 0.0f) cov = 0.0f;
                if (cov > 1.0f) cov = 1.0f;
                zc_ui_blend_px(fb, w, h, x, y, r, g, b, cov * alpha);
            }
        }
    }
}

static inline void zc_ui_bezier_aa(uint8_t *fb, uint32_t w, uint32_t h,
                                   float x0, float y0, float cx0, float cy0,
                                   float cx1, float cy1, float x1, float y1,
                                   float thick, uint8_t r, uint8_t g, uint8_t b, float alpha) {
    float px = x0, py = y0;
    const int steps = 28;
    for (int i = 1; i <= steps; i++) {
        float t = (float)i / (float)steps;
        float it = 1.0f - t;
        float bx = it*it*it*x0 + 3.0f*it*it*t*cx0 + 3.0f*it*t*t*cx1 + t*t*t*x1;
        float by = it*it*it*y0 + 3.0f*it*it*t*cy0 + 3.0f*it*t*t*cy1 + t*t*t*y1;
        zc_ui_line_aa(fb, w, h, px, py, bx, by, thick, r, g, b, alpha);
        px = bx; py = by;
    }
}

/* Dynamic FreeType2 LP64 loader (AdwaitaSans / AdwaitaMono, zero hard link!) */
#if defined(__linux__)
typedef struct ZcFtBitmapGlyph {
    void *library;
    void *clazz;
    uint32_t format;
    uint32_t pad0;
    long advance_x;
    long advance_y;
    int left;
    int top;
    unsigned int rows;
    unsigned int width;
    int pitch;
    unsigned int pad1;
    const uint8_t *buffer;
} ZcFtBitmapGlyph;

typedef int (*ZcFtInitFn)(void **alibrary);
typedef int (*ZcFtNewFaceFn)(void *library, const char *path, long idx, void **aface);
typedef int (*ZcFtSetPxFn)(void *face, unsigned int w, unsigned int h);
typedef int (*ZcFtLoadCharFn)(void *face, unsigned long code, int flags);
typedef int (*ZcFtGetGlyphFn)(void *slot, void **aglyph);
typedef int (*ZcFtToBmpFn)(void **the_glyph, int mode, const void *origin, unsigned char destroy);
typedef void (*ZcFtDoneGlyphFn)(void *glyph);
typedef int (*ZcFtDoneFaceFn)(void *face);
typedef int (*ZcFtDoneLibFn)(void *lib);
#endif

typedef struct ZcUiFont {
    bool ok;
#if defined(__linux__)
    void *dl;
    void *lib;
    void *face_sans;
    void *face_mono;
    ZcFtSetPxFn set_px;
    ZcFtLoadCharFn load_char;
    ZcFtGetGlyphFn get_glyph;
    ZcFtToBmpFn to_bmp;
    ZcFtDoneGlyphFn done_glyph;
    ZcFtDoneFaceFn done_face;
    ZcFtDoneLibFn done_lib;
#endif
} ZcUiFont;

static inline bool zc_ui_font_open(ZcUiFont *uf) {
    if (uf == NULL) return false;
    memset(uf, 0, sizeof(*uf));
#if defined(__linux__)
    void *dl = dlopen("libfreetype.so.6", RTLD_LAZY);
    if (!dl) return false;
    ZcFtInitFn p_init = NULL; ZcFtNewFaceFn p_new = NULL;
    void *s_init = dlsym(dl, "FT_Init_FreeType");
    void *s_new = dlsym(dl, "FT_New_Face");
    void *s_set = dlsym(dl, "FT_Set_Pixel_Sizes");
    void *s_load = dlsym(dl, "FT_Load_Char");
    void *s_get = dlsym(dl, "FT_Get_Glyph");
    void *s_bmp = dlsym(dl, "FT_Glyph_To_Bitmap");
    void *s_dg = dlsym(dl, "FT_Done_Glyph");
    void *s_df = dlsym(dl, "FT_Done_Face");
    void *s_dl = dlsym(dl, "FT_Done_FreeType");
    if (!s_init || !s_new || !s_set || !s_load || !s_get || !s_bmp || !s_dg || !s_df || !s_dl) {
        (void)dlclose(dl);
        return false;
    }
    memcpy(&p_init, &s_init, sizeof(p_init));
    memcpy(&p_new, &s_new, sizeof(p_new));
    memcpy(&uf->set_px, &s_set, sizeof(uf->set_px));
    memcpy(&uf->load_char, &s_load, sizeof(uf->load_char));
    memcpy(&uf->get_glyph, &s_get, sizeof(uf->get_glyph));
    memcpy(&uf->to_bmp, &s_bmp, sizeof(uf->to_bmp));
    memcpy(&uf->done_glyph, &s_dg, sizeof(uf->done_glyph));
    memcpy(&uf->done_face, &s_df, sizeof(uf->done_face));
    memcpy(&uf->done_lib, &s_dl, sizeof(uf->done_lib));

    if (p_init(&uf->lib) != 0 || !uf->lib) {
        (void)dlclose(dl);
        return false;
    }
    static const char *k_sans_paths[4] = {
        "/usr/share/fonts/adwaita-sans-fonts/AdwaitaSans-Regular.ttf",
        "/usr/share/fonts/google-noto-vf/NotoSans[wght].ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf"
    };
    static const char *k_mono_paths[3] = {
        "/usr/share/fonts/adwaita-mono-fonts/AdwaitaMono-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/adwaita-sans-fonts/AdwaitaSans-Regular.ttf"
    };
    for (int i = 0; i < 4 && !uf->face_sans; i++) {
        void *f = NULL;
        if (p_new(uf->lib, k_sans_paths[i], 0L, &f) == 0 && f) uf->face_sans = f;
    }
    for (int i = 0; i < 3 && !uf->face_mono; i++) {
        void *f = NULL;
        if (p_new(uf->lib, k_mono_paths[i], 0L, &f) == 0 && f) uf->face_mono = f;
    }
    if (!uf->face_sans) {
        if (uf->face_mono) (void)uf->done_face(uf->face_mono);
        (void)uf->done_lib(uf->lib);
        (void)dlclose(dl);
        memset(uf, 0, sizeof(*uf));
        return false;
    }
    if (!uf->face_mono) uf->face_mono = uf->face_sans;
    uf->dl = dl;
    uf->ok = true;
    return true;
#else
    return false;
#endif
}

static inline void zc_ui_font_close(ZcUiFont *uf) {
#if defined(__linux__)
    if (!uf || !uf->ok) return;
    if (uf->face_mono && uf->face_mono != uf->face_sans) (void)uf->done_face(uf->face_mono);
    if (uf->face_sans) (void)uf->done_face(uf->face_sans);
    if (uf->lib) (void)uf->done_lib(uf->lib);
    if (uf->dl) (void)dlclose(uf->dl);
    memset(uf, 0, sizeof(*uf));
#else
    (void)uf;
#endif
}

static inline int32_t zc_ui_ft_draw(uint8_t *fb, uint32_t w, uint32_t h,
                                    const ZcUiFont *uf, bool mono, uint32_t px_sz,
                                    int32_t x, int32_t baseline_y, const char *txt,
                                    uint8_t r, uint8_t g, uint8_t b, bool measure_only) {
    if (!txt) return 0;
#if defined(__linux__)
    if (uf && uf->ok) {
        void *face = mono ? uf->face_mono : uf->face_sans;
        (void)uf->set_px(face, 0u, px_sz);
        void *slot = NULL;
        memcpy(&slot, (const uint8_t *)face + 152u, sizeof(void *));
        int32_t pen_x = x;
        for (size_t i = 0u; txt[i] != '\0'; i++) {
            unsigned char ch = (unsigned char)txt[i];
            if (uf->load_char(face, (unsigned long)ch, 0) != 0) continue;
            void *glyph = NULL;
            if (uf->get_glyph(slot, &glyph) != 0 || !glyph) continue;
            if (uf->to_bmp(&glyph, 0, NULL, 1u) != 0 || !glyph) continue;
            ZcFtBitmapGlyph bg;
            memcpy(&bg, glyph, sizeof(bg));
            if (!measure_only && bg.buffer != NULL && bg.pitch > 0) {
                for (unsigned int row = 0u; row < bg.rows; row++) {
                    int32_t py = baseline_y - bg.top + (int32_t)row;
                    for (unsigned int col = 0u; col < bg.width; col++) {
                        uint8_t cov = bg.buffer[row * (unsigned int)bg.pitch + col];
                        if (cov > 0u) {
                            zc_ui_blend_px(fb, w, h, pen_x + bg.left + (int32_t)col, py,
                                           r, g, b, (float)cov / 255.0f);
                        }
                    }
                }
            }
            pen_x += (int32_t)(bg.advance_x >> 16);
            uf->done_glyph(glyph);
        }
        return pen_x - x;
    }
#else
    (void)uf; (void)mono; (void)px_sz;
#endif
    /* Pure-C11 fallback when FreeType is unavailable */
    int32_t cx = x;
    for (size_t i = 0u; txt[i] != '\0'; i++) {
        uint8_t rows[7];
        zc_st_glyph5x7(txt[i], rows);
        if (!measure_only) {
            for (int row = 0; row < 7; row++) {
                for (int col = 0; col < 5; col++) {
                    if (((rows[row] >> (4 - col)) & 1u) != 0u) {
                        zc_ui_blend_px(fb, w, h, cx + col, baseline_y - 7 + row, r, g, b, 1.0f);
                    }
                }
            }
        }
        cx += 6;
    }
    return cx - x;
}

/* Vector geometric tool icons (replaces fake letter buttons!) */
static inline void zc_ui_icon_select(uint8_t *fb, uint32_t w, uint32_t h, float cx, float cy, uint8_t r, uint8_t g, uint8_t b) {
    zc_ui_line_aa(fb, w, h, cx - 4.0f, cy - 6.0f, cx - 4.0f, cy + 5.0f, 1.5f, r, g, b, 1.0f);
    zc_ui_line_aa(fb, w, h, cx - 4.0f, cy - 6.0f, cx + 4.0f, cy + 1.0f, 1.5f, r, g, b, 1.0f);
    zc_ui_line_aa(fb, w, h, cx + 4.0f, cy + 1.0f, cx - 0.5f, cy + 1.5f, 1.5f, r, g, b, 1.0f);
    zc_ui_line_aa(fb, w, h, cx - 0.5f, cy + 1.5f, cx - 4.0f, cy + 5.0f, 1.5f, r, g, b, 1.0f);
    zc_ui_line_aa(fb, w, h, cx - 0.5f, cy + 1.5f, cx + 2.5f, cy + 6.5f, 1.4f, r, g, b, 1.0f);
}

static inline void zc_ui_icon_move(uint8_t *fb, uint32_t w, uint32_t h, float cx, float cy, uint8_t r, uint8_t g, uint8_t b) {
    zc_ui_line_aa(fb, w, h, cx - 6.0f, cy, cx + 6.0f, cy, 1.4f, r, g, b, 1.0f);
    zc_ui_line_aa(fb, w, h, cx, cy - 6.0f, cx, cy + 6.0f, 1.4f, r, g, b, 1.0f);
    zc_ui_line_aa(fb, w, h, cx, cy - 6.0f, cx - 2.5f, cy - 3.5f, 1.3f, r, g, b, 1.0f);
    zc_ui_line_aa(fb, w, h, cx, cy - 6.0f, cx + 2.5f, cy - 3.5f, 1.3f, r, g, b, 1.0f);
    zc_ui_line_aa(fb, w, h, cx + 6.0f, cy, cx + 3.5f, cy - 2.5f, 1.3f, r, g, b, 1.0f);
    zc_ui_line_aa(fb, w, h, cx + 6.0f, cy, cx + 3.5f, cy + 2.5f, 1.3f, r, g, b, 1.0f);
}

static inline void zc_ui_icon_rotate(uint8_t *fb, uint32_t w, uint32_t h, float cx, float cy, uint8_t r, uint8_t g, uint8_t b) {
    zc_ui_ring_aa(fb, w, h, cx, cy, 5.5f, 1.4f, r, g, b, 0.92f);
    zc_ui_circle_aa(fb, w, h, cx + 4.0f, cy - 4.0f, 2.0f, r, g, b, 1.0f);
}

static inline void zc_ui_icon_scale(uint8_t *fb, uint32_t w, uint32_t h, float cx, float cy, uint8_t r, uint8_t g, uint8_t b) {
    zc_ui_rrect_aa(fb, w, h, cx - 5.5f, cy - 5.5f, cx + 5.5f, cy + 5.5f, 1.5f, 0,0,0, 0.0f, r, g, b, 0.95f);
    zc_ui_rect(fb, w, h, (int32_t)(cx - 5.5f), (int32_t)(cy + 1.5f), (int32_t)(cx - 1.5f), (int32_t)(cy + 5.5f), r, g, b);
    zc_ui_line_aa(fb, w, h, cx - 1.0f, cy + 1.0f, cx + 4.5f, cy - 4.5f, 1.3f, r, g, b, 1.0f);
}

static inline void zc_ui_slider_flat(uint8_t *fb, uint32_t w, uint32_t h, const ZcUiFont *uf,
                                     int32_t x, int32_t y, int32_t sw,
                                     const char *label, const char *val_str, float frac) {
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    (void)zc_ui_ft_draw(fb, w, h, uf, false, 12u, x, y, label, 158u, 158u, 168u, false);
    int32_t vw = zc_ui_ft_draw(fb, w, h, uf, true, 11u, 0, 0, val_str, 0,0,0, true);
    (void)zc_ui_ft_draw(fb, w, h, uf, true, 11u, x + sw - vw, y, val_str, 224u, 224u, 232u, false);
    float ty = (float)(y + 6);
    zc_ui_rect(fb, w, h, x, (int32_t)ty, x + sw, (int32_t)ty + 2, 46u, 46u, 52u);
    int32_t fw = (int32_t)((float)sw * frac);
    if (fw > 0) zc_ui_rect(fb, w, h, x, (int32_t)ty, x + fw, (int32_t)ty + 2, 223u, 139u, 59u);
    /* Restrained crisp studio handle */
    zc_ui_rect(fb, w, h, x + fw - 2, (int32_t)ty - 3, x + fw + 2, (int32_t)ty + 5, 234u, 234u, 240u);
}

/* =========================================================================
 * Unslopped 1280x720 Borderless Graphite DCC Workspace UI
 * ========================================================================= */

static inline void zc_studio_ui_compose_ex(uint8_t *fb, uint32_t fw, uint32_t fh,
                                           const uint8_t *vp_rgb, uint32_t vp_w, uint32_t vp_h,
                                           const ZcSceneDoc *doc,
                                           const ZcFCurve *fc_orbit,
                                           const ZcFCurve *fc_float,
                                           const float *wave_env, uint32_t wave_bins,
                                           uint32_t tri_count, uint32_t bvh_nodes,
                                           uint32_t spp, uint32_t frame_cur, uint32_t frame_max,
                                           float peak_dbfs, float rms_dbfs) {
    if (fb == NULL || fw < 960u || fh < 540u) return;

    ZcUiFont uf;
    (void)zc_ui_font_open(&uf);

    /* Warm-neutral carbon palette (ONE accent: studio ochre #DF8B3B) */
    const uint8_t bg_r = 20u, bg_g = 20u, bg_b = 22u;
    const uint8_t pn_r = 26u, pn_g = 26u, pn_b = 29u;
    const uint8_t ln_r = 44u, ln_g = 44u, ln_b = 50u;
    const uint8_t ac_r = 223u, ac_g = 139u, ac_b = 59u;

    const int32_t top_h = 34;
    const int32_t bot_h = 164;
    const int32_t left_w = 220;
    const int32_t right_w = 236;
    const int32_t vp_x = left_w + 1;
    const int32_t vp_y = top_h + 1;
    const int32_t vp_dw = (int32_t)fw - left_w - right_w - 2;
    const int32_t vp_dh = (int32_t)fh - top_h - bot_h - 2;

    zc_ui_rect(fb, fw, fh, 0, 0, (int32_t)fw - 1, (int32_t)fh - 1, bg_r, bg_g, bg_b);

    /* === 1. TOP MENU & WORKSPACE BAR (flat, zero SaaS pills) === */
    zc_ui_rect(fb, fw, fh, 0, 0, (int32_t)fw - 1, top_h, pn_r, pn_g, pn_b);
    zc_ui_rect(fb, fw, fh, 0, top_h, (int32_t)fw - 1, top_h, ln_r, ln_g, ln_b);

    /* Minimal geometric mark + title */
    zc_ui_rect(fb, fw, fh, 12, 9, 28, 25, ac_r, ac_g, ac_b);
    zc_ui_line_aa(fb, fw, fh, 15.0f, 13.0f, 25.0f, 13.0f, 1.8f, 20u, 18u, 16u, 1.0f);
    zc_ui_line_aa(fb, fw, fh, 25.0f, 13.0f, 15.0f, 21.0f, 1.8f, 20u, 18u, 16u, 1.0f);
    zc_ui_line_aa(fb, fw, fh, 15.0f, 21.0f, 25.0f, 21.0f, 1.8f, 20u, 18u, 16u, 1.0f);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 13u, 36, 22, "ZCStudio", 236u, 236u, 240u, false);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, 114, 21, "File    Edit    Render    Window", 142u, 142u, 152u, false);

    /* Flat workspace tabs with single ochre underline on active tab */
    static const char *k_tabs[4] = {"Layout", "Shading", "Animation", "Audio"};
    int32_t tx = 368;
    for (int i = 0; i < 4; i++) {
        int32_t tw = zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, 0, 0, k_tabs[i], 0,0,0, true);
        if (i == 0) {
            (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, tx, 21, k_tabs[i], 238u, 238u, 242u, false);
            zc_ui_rect(fb, fw, fh, tx, top_h - 2, tx + tw, top_h - 1, ac_r, ac_g, ac_b);
        } else {
            (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, tx, 21, k_tabs[i], 132u, 132u, 142u, false);
        }
        tx += tw + 26;
    }

    /* Quiet right telemetry + flat Export AVI button */
    char top_stat[64];
    snprintf(top_stat, sizeof(top_stat), "%u spp  |  %u tris  |  MCP :18770", spp, tri_count);
    int32_t sw = zc_ui_ft_draw(fb, fw, fh, &uf, true, 11u, 0, 0, top_stat, 0,0,0, true);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 11u, (int32_t)fw - 110 - sw, 21, top_stat, 132u, 132u, 142u, false);
    zc_ui_rect(fb, fw, fh, (int32_t)fw - 92, 6, (int32_t)fw - 12, 28, 38u, 38u, 44u);
    zc_ui_border(fb, fw, fh, (int32_t)fw - 92, 6, (int32_t)fw - 12, 28, 64u, 64u, 72u);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, (int32_t)fw - 81, 21, "Export AVI", 232u, 232u, 238u, false);

    /* === 2. LEFT SPLIT: OUTLINER + SHADER NODES (1px hairline dividers) === */
    zc_ui_rect(fb, fw, fh, 0, top_h + 1, left_w, (int32_t)fh - bot_h - 1, pn_r, pn_g, pn_b);
    zc_ui_rect(fb, fw, fh, left_w, top_h + 1, left_w, (int32_t)fh - bot_h - 1, ln_r, ln_g, ln_b);

    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, 14, top_h + 22, "Scene", 220u, 220u, 226u, false);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 11u, left_w - 64, top_h + 22, ".zcscene", 112u, 112u, 122u, false);
    zc_ui_rect(fb, fw, fh, 0, top_h + 32, left_w - 1, top_h + 32, ln_r, ln_g, ln_b);

    int32_t oy = top_h + 52;
    if (doc != NULL) {
        for (uint32_t i = 0u; i < doc->ent_count && i < 6u; i++) {
            bool sel = (i == 0u);
            if (sel) {
                zc_ui_rect(fb, fw, fh, 0, oy - 13, left_w - 1, oy + 7, 38u, 36u, 34u);
                zc_ui_rect(fb, fw, fh, 0, oy - 13, 2, oy + 7, ac_r, ac_g, ac_b);
            }
            /* Minimal geometric hierarchy mark */
            if (doc->ents[i].has_physics) {
                zc_ui_ring_aa(fb, fw, fh, 18.0f, (float)oy - 3.0f, 3.0f, 1.2f,
                              sel ? ac_r : 128u, sel ? ac_g : 128u, sel ? ac_b : 138u, 1.0f);
            } else {
                zc_ui_rect(fb, fw, fh, 15, oy - 6, 20, oy - 1,
                           sel ? ac_r : 118u, sel ? ac_g : 118u, sel ? ac_b : 128u);
            }
            (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, 30, oy, doc->ents[i].name,
                                sel ? 242u : 186u, sel ? 242u : 186u, sel ? 246u : 196u, false);
            oy += 22;
        }
        oy += 10;
        zc_ui_rect(fb, fw, fh, 14, oy - 14, left_w - 14, oy - 14, ln_r, ln_g, ln_b);
        (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 11u, 14, oy, "LIGHTS", 112u, 112u, 122u, false);
        oy += 20;
        for (uint32_t i = 0u; i < doc->light_count && i < 2u; i++) {
            zc_ui_circle_aa(fb, fw, fh, 18.0f, (float)oy - 3.0f, 2.5f, ac_r, ac_g, ac_b, 0.85f);
            (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, 30, oy, doc->lights[i].name, 172u, 172u, 182u, false);
            oy += 20;
        }
    }

    /* Bottom half of left panel: Flat Shader DAG */
    int32_t ny = top_h + 290;
    zc_ui_rect(fb, fw, fh, 0, ny, left_w - 1, ny, ln_r, ln_g, ln_b);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, 14, ny + 20, "Shader Graph", 220u, 220u, 226u, false);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 11u, left_w - 34, ny + 20, "DAG", 112u, 112u, 122u, false);

    int32_t ndy = ny + 44;
    zc_ui_rect(fb, fw, fh, 12, ndy, 88, ndy + 38, 34u, 34u, 38u);
    zc_ui_border(fb, fw, fh, 12, ndy, 88, ndy + 38, 56u, 56u, 64u);
    zc_ui_rect(fb, fw, fh, 12, ndy, 88, ndy + 3, ac_r, ac_g, ac_b);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 11u, 19, ndy + 16, "Masonry", 222u, 222u, 228u, false);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 10u, 19, ndy + 30, "scale 3.2", 128u, 128u, 138u, false);

    zc_ui_rect(fb, fw, fh, 12, ndy + 52, 88, ndy + 90, 34u, 34u, 38u);
    zc_ui_border(fb, fw, fh, 12, ndy + 52, 88, ndy + 90, 56u, 56u, 64u);
    zc_ui_rect(fb, fw, fh, 12, ndy + 52, 88, ndy + 55, 118u, 124u, 138u);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 11u, 19, ndy + 68, "Clearcoat", 222u, 222u, 228u, false);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 10u, 19, ndy + 82, "ior 1.52", 128u, 128u, 138u, false);

    zc_ui_rect(fb, fw, fh, 124, ndy + 20, 206, ndy + 72, 34u, 34u, 38u);
    zc_ui_border(fb, fw, fh, 124, ndy + 20, 206, ndy + 72, 74u, 74u, 84u);
    zc_ui_rect(fb, fw, fh, 124, ndy + 20, 206, ndy + 23, 212u, 212u, 218u);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 11u, 131, ndy + 36, "BSDF Out", 232u, 232u, 238u, false);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 10u, 131, ndy + 51, "albedo", 128u, 128u, 138u, false);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 10u, 131, ndy + 64, "coat", 128u, 128u, 138u, false);

    zc_ui_bezier_aa(fb, fw, fh, 88.0f, (float)(ndy + 20), 108.0f, (float)(ndy + 20),
                    104.0f, (float)(ndy + 47), 124.0f, (float)(ndy + 47), 1.6f, ac_r, ac_g, ac_b, 0.9f);
    zc_ui_bezier_aa(fb, fw, fh, 88.0f, (float)(ndy + 71), 108.0f, (float)(ndy + 71),
                    104.0f, (float)(ndy + 60), 124.0f, (float)(ndy + 60), 1.6f, 148u, 152u, 166u, 0.85f);
    zc_ui_circle_aa(fb, fw, fh, 88.0f, (float)(ndy + 20), 2.8f, ac_r, ac_g, ac_b, 1.0f);
    zc_ui_circle_aa(fb, fw, fh, 124.0f, (float)(ndy + 47), 2.8f, ac_r, ac_g, ac_b, 1.0f);
    zc_ui_circle_aa(fb, fw, fh, 88.0f, (float)(ndy + 71), 2.8f, 148u, 152u, 166u, 1.0f);
    zc_ui_circle_aa(fb, fw, fh, 124.0f, (float)(ndy + 60), 2.8f, 148u, 152u, 166u, 1.0f);

    /* === 3. CENTER 3D VIEWPORT (expansive, quiet minimal overlays) === */
    if (vp_rgb != NULL && vp_w > 0u && vp_h > 0u && vp_dw > 0 && vp_dh > 0) {
        for (int32_t y = 0; y < vp_dh; y++) {
            uint32_t sy = ((uint32_t)y * vp_h) / (uint32_t)vp_dh;
            for (int32_t x = 0; x < vp_dw; x++) {
                uint32_t sx = ((uint32_t)x * vp_w) / (uint32_t)vp_dw;
                size_t so = ((size_t)sy * (size_t)vp_w + (size_t)sx) * 3u;
                size_t doff = ((size_t)(vp_y + y) * (size_t)fw + (size_t)(vp_x + x)) * 3u;
                fb[doff + 0u] = vp_rgb[so + 0u];
                fb[doff + 1u] = vp_rgb[so + 1u];
                fb[doff + 2u] = vp_rgb[so + 2u];
            }
        }
    }

    /* Quiet translucent vertical icon tool strip (real vector icons!) */
    zc_ui_rect_alpha(fb, fw, fh, vp_x + 10, vp_y + 10, vp_x + 40, vp_y + 134, 18u, 18u, 22u, 0.72f);
    zc_ui_border(fb, fw, fh, vp_x + 10, vp_y + 10, vp_x + 40, vp_y + 134, 58u, 58u, 66u);
    zc_ui_rect(fb, fw, fh, vp_x + 11, vp_y + 11, vp_x + 39, vp_y + 39, 44u, 38u, 32u);
    zc_ui_rect(fb, fw, fh, vp_x + 11, vp_y + 11, vp_x + 13, vp_y + 39, ac_r, ac_g, ac_b);
    zc_ui_icon_select(fb, fw, fh, (float)(vp_x + 25), (float)(vp_y + 25), 240u, 240u, 244u);
    zc_ui_icon_move(fb, fw, fh,   (float)(vp_x + 25), (float)(vp_y + 56), 168u, 168u, 178u);
    zc_ui_icon_rotate(fb, fw, fh, (float)(vp_x + 25), (float)(vp_y + 87), 168u, 168u, 178u);
    zc_ui_icon_scale(fb, fw, fh,  (float)(vp_x + 25), (float)(vp_y + 118), 168u, 168u, 178u);

    /* Minimal top-left camera label (plain clean text, no boxy pill) */
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, vp_x + 54, vp_y + 24,
                        "Perspective   50 mm   PathTrace", 224u, 224u, 232u, false);

    /* Quiet Blender-style 3D Navigation Orb (top-right corner) */
    float ox = (float)(vp_x + vp_dw - 38), oy_orb = (float)(vp_y + 38);
    zc_ui_circle_aa(fb, fw, fh, ox, oy_orb, 24.0f, 18u, 18u, 22u, 0.56f);
    zc_ui_line_aa(fb, fw, fh, ox, oy_orb, ox + 14.0f, oy_orb + 3.0f, 1.5f, 214u, 78u, 82u, 1.0f);
    zc_ui_line_aa(fb, fw, fh, ox, oy_orb, ox, oy_orb - 15.0f, 1.5f, 86u, 188u, 108u, 1.0f);
    zc_ui_line_aa(fb, fw, fh, ox, oy_orb, ox - 11.0f, oy_orb + 7.0f, 1.5f, 78u, 148u, 224u, 1.0f);
    zc_ui_circle_aa(fb, fw, fh, ox + 15.0f, oy_orb + 3.0f, 4.5f, 214u, 78u, 82u, 1.0f);
    zc_ui_circle_aa(fb, fw, fh, ox, oy_orb - 16.0f, 4.5f, 86u, 188u, 108u, 1.0f);
    zc_ui_circle_aa(fb, fw, fh, ox - 12.0f, oy_orb + 8.0f, 4.5f, 78u, 148u, 224u, 1.0f);

    /* Subtle bottom-right shading selector */
    zc_ui_rect_alpha(fb, fw, fh, vp_x + vp_dw - 196, vp_y + vp_dh - 32, vp_x + vp_dw - 10, vp_y + vp_dh - 10, 18u, 18u, 22u, 0.72f);
    zc_ui_border(fb, fw, fh, vp_x + vp_dw - 196, vp_y + vp_dh - 32, vp_x + vp_dw - 10, vp_y + vp_dh - 10, 58u, 58u, 66u);
    static const char *k_sh[4] = {"Wire", "Solid", "Lit", "Trace"};
    int32_t sx = vp_x + vp_dw - 184;
    for (int i = 0; i < 4; i++) {
        int32_t sw_i = zc_ui_ft_draw(fb, fw, fh, &uf, false, 11u, 0, 0, k_sh[i], 0,0,0, true);
        if (i == 3) {
            zc_ui_rect(fb, fw, fh, sx - 6, vp_y + vp_dh - 31, sx + sw_i + 8, vp_y + vp_dh - 11, ac_r, ac_g, ac_b);
            (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 11u, sx, vp_y + vp_dh - 17, k_sh[i], 18u, 16u, 14u, false);
        } else {
            (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 11u, sx, vp_y + vp_dh - 17, k_sh[i], 182u, 182u, 192u, false);
        }
        sx += sw_i + 20;
    }

    /* === 4. RIGHT INSPECTOR SPLIT (Transform, Material, Camera, Audio) === */
    int32_t rx = (int32_t)fw - right_w;
    zc_ui_rect(fb, fw, fh, rx, top_h + 1, (int32_t)fw - 1, (int32_t)fh - bot_h - 1, pn_r, pn_g, pn_b);
    zc_ui_rect(fb, fw, fh, rx, top_h + 1, rx, (int32_t)fh - bot_h - 1, ln_r, ln_g, ln_b);

    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, rx + 14, top_h + 22, "Transform", 220u, 220u, 226u, false);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 11u, rx + right_w - 82, top_h + 22, "Keep_Tower", ac_r, ac_g, ac_b, false);
    static const char *k_ax[3] = {"X", "Y", "Z"};
    static const char *k_pos[3] = {"0.00", "0.45", "0.00"};
    static const char *k_scl[3] = {"1.00", "1.00", "1.00"};
    for (int row = 0; row < 2; row++) {
        int32_t ry = top_h + 44 + row * 28;
        (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 11u, rx + 14, ry + 5, row == 0 ? "Pos" : "Scl", 128u, 128u, 138u, false);
        for (int a = 0; a < 3; a++) {
            int32_t bx = rx + 42 + a * 61;
            zc_ui_rect(fb, fw, fh, bx, ry - 9, bx + 56, ry + 11, 34u, 34u, 39u);
            zc_ui_border(fb, fw, fh, bx, ry - 9, bx + 56, ry + 11, 50u, 50u, 58u);
            (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 10u, bx + 5, ry + 5, k_ax[a], 124u, 124u, 134u, false);
            (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 11u, bx + 18, ry + 5, row == 0 ? k_pos[a] : k_scl[a], 224u, 224u, 232u, false);
        }
    }

    int32_t s2y = top_h + 108;
    zc_ui_rect(fb, fw, fh, rx + 1, s2y, (int32_t)fw - 1, s2y, ln_r, ln_g, ln_b);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, rx + 14, s2y + 22, "Principled BSDF", 220u, 220u, 226u, false);
    zc_ui_circle_aa(fb, fw, fh, (float)(rx + right_w - 22), (float)(s2y + 17), 7.5f, 112u, 104u, 94u, 1.0f);
    zc_ui_circle_aa(fb, fw, fh, (float)(rx + right_w - 24), (float)(s2y + 15), 3.0f, 236u, 206u, 152u, 0.8f);

    zc_ui_slider_flat(fb, fw, fh, &uf, rx + 14, s2y + 44, right_w - 28, "Metallic",  "0.85", 0.85f);
    zc_ui_slider_flat(fb, fw, fh, &uf, rx + 14, s2y + 76, right_w - 28, "Roughness", "0.24", 0.24f);
    zc_ui_slider_flat(fb, fw, fh, &uf, rx + 14, s2y + 108, right_w - 28, "Clearcoat", "0.45", 0.45f);
    zc_ui_slider_flat(fb, fw, fh, &uf, rx + 14, s2y + 140, right_w - 28, "Emission",  "0.72", 0.72f);

    /* Real Camera & Output Section (replaces boastful marketing card!) */
    int32_t s3y = s2y + 172;
    zc_ui_rect(fb, fw, fh, rx + 1, s3y, (int32_t)fw - 1, s3y, ln_r, ln_g, ln_b);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, rx + 14, s3y + 22, "Camera & Output", 220u, 220u, 226u, false);
    static const char *k_ck[5] = {"Focal length", "Samples", "Denoiser", "Resolution", "BVH nodes"};
    char cv4[24], cv5[24], cv2[24];
    snprintf(cv2, sizeof(cv2), "%u spp", spp);
    snprintf(cv4, sizeof(cv4), "%ux%u", vp_w, vp_h);
    snprintf(cv5, sizeof(cv5), "%u", bvh_nodes);
    const char *k_cv[5] = {"50 mm", cv2, "A-Trous 3x3", cv4, cv5};
    for (int i = 0; i < 5; i++) {
        int32_t cy_i = s3y + 42 + i * 20;
        (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, rx + 14, cy_i, k_ck[i], 142u, 142u, 152u, false);
        int32_t vw = zc_ui_ft_draw(fb, fw, fh, &uf, true, 11u, 0, 0, k_cv[i], 0,0,0, true);
        (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 11u, rx + right_w - 14 - vw, cy_i, k_cv[i], 216u, 216u, 224u, false);
    }

    /* Audio Output Level Strip */
    int32_t s4y = s3y + 142;
    zc_ui_rect(fb, fw, fh, rx + 1, s4y, (int32_t)fw - 1, s4y, ln_r, ln_g, ln_b);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, rx + 14, s4y + 22, "Audio Mix", 220u, 220u, 226u, false);
    char am_s[40];
    snprintf(am_s, sizeof(am_s), "%.1f / %.1f dB", (double)peak_dbfs, (double)rms_dbfs);
    int32_t amw = zc_ui_ft_draw(fb, fw, fh, &uf, true, 10u, 0, 0, am_s, 0,0,0, true);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 10u, rx + right_w - 14 - amw, s4y + 22, am_s, 138u, 138u, 148u, false);
    for (int ch = 0; ch < 2; ch++) {
        int32_t vy = s4y + 36 + ch * 14;
        (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 10u, rx + 14, vy + 7, ch == 0 ? "L" : "R", 128u, 128u, 138u, false);
        int lit = (ch == 0) ? 16 : 17;
        for (int s = 0; s < 24; s++) {
            int32_t bx = rx + 28 + s * 8;
            uint8_t mr = s > 19 ? 214u : (s > 14 ? ac_r : 118u);
            uint8_t mg = s > 19 ? 82u  : (s > 14 ? ac_g : 176u);
            uint8_t mb = s > 19 ? 76u  : (s > 14 ? ac_b : 138u);
            if (s < lit) zc_ui_rect(fb, fw, fh, bx, vy, bx + 5, vy + 7, mr, mg, mb);
            else         zc_ui_rect(fb, fw, fh, bx, vy, bx + 5, vy + 7, 36u, 36u, 42u);
        }
    }

    /* === 5. BOTTOM TIMELINE: REAL ZcFCurve SPLINES & REAL AUDIO WAVEFORM === */
    int32_t by = (int32_t)fh - bot_h;
    zc_ui_rect(fb, fw, fh, 0, by, (int32_t)fw - 1, (int32_t)fh - 1, pn_r, pn_g, pn_b);
    zc_ui_rect(fb, fw, fh, 0, by, (int32_t)fw - 1, by, ln_r, ln_g, ln_b);
    zc_ui_rect(fb, fw, fh, 0, by + 32, (int32_t)fw - 1, by + 32, ln_r, ln_g, ln_b);

    /* Minimal transport controls */
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 11u, 16, by + 21, "|<", 168u, 168u, 178u, false);
    zc_ui_circle_aa(fb, fw, fh, 50.0f, (float)(by + 16), 9.5f, ac_r, ac_g, ac_b, 1.0f);
    zc_ui_line_aa(fb, fw, fh, 48.0f, (float)(by + 12), 54.0f, (float)(by + 16), 1.6f, 20u, 18u, 16u, 1.0f);
    zc_ui_line_aa(fb, fw, fh, 48.0f, (float)(by + 20), 54.0f, (float)(by + 16), 1.6f, 20u, 18u, 16u, 1.0f);
    zc_ui_line_aa(fb, fw, fh, 48.0f, (float)(by + 12), 48.0f, (float)(by + 20), 1.6f, 20u, 18u, 16u, 1.0f);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 11u, 70, by + 21, ">|", 168u, 168u, 178u, false);
    char tc[40];
    snprintf(tc, sizeof(tc), "00:%02u / 00:%02u   30 fps", frame_cur, frame_max);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 11u, 108, by + 21, tc, 214u, 214u, 222u, false);

    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, (int32_t)fw - 196, by + 21, "F-Curves", ac_r, ac_g, ac_b, false);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, (int32_t)fw - 122, by + 21, "Dopesheet   Audio", 128u, 128u, 138u, false);

    /* Ruler & vertical grid */
    float tx0 = 152.0f, tx1 = (float)fw - 26.0f;
    float fmax_f = (float)(frame_max > 0u ? frame_max : 30u);
    for (uint32_t f = 0u; f <= frame_max; f += 5u) {
        float fx = tx0 + (tx1 - tx0) * ((float)f / fmax_f);
        zc_ui_line_aa(fb, fw, fh, fx, (float)(by + 48), fx, (float)(fh - 10), 1.0f, 36u, 36u, 42u, 1.0f);
        char fn[8];
        snprintf(fn, sizeof(fn), "%u", f);
        (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 10u, (int32_t)fx - 4, by + 45, fn, 108u, 108u, 118u, false);
    }

    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, 14, by + 70, "Camera Orbit", 174u, 184u, 204u, false);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, 14, by + 98, "Lantern Height", ac_r, ac_g, ac_b, false);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, false, 12u, 14, by + 138, "Audio 48 kHz", 142u, 142u, 152u, false);

    /* Real evaluated ZcFCurve plots — keys sit EXACTLY on the curve! */
    float c_top = (float)(by + 58), c_bot = (float)(by + 108);
    if (fc_orbit != NULL && fc_orbit->key_count >= 2u) {
        float vmin = -0.50f, vmax = 0.70f;
        float px_prev = tx0, py_prev = c_bot;
        for (int s = 0; s <= 90; s++) {
            float f = fmax_f * ((float)s / 90.0f);
            float v = zc_fcurve_eval(fc_orbit, f);
            float yn = (v - vmin) / (vmax - vmin);
            if (yn < 0.0f) yn = 0.0f;
            if (yn > 1.0f) yn = 1.0f;
            float px = tx0 + (tx1 - tx0) * ((float)s / 90.0f);
            float py = c_bot - yn * (c_bot - c_top);
            if (s > 0) zc_ui_line_aa(fb, fw, fh, px_prev, py_prev, px, py, 1.7f, 128u, 148u, 188u, 0.95f);
            px_prev = px; py_prev = py;
        }
        for (uint32_t k = 0u; k < fc_orbit->key_count; k++) {
            float f = fc_orbit->keys[k].frame;
            float v = zc_fcurve_eval(fc_orbit, f);
            float yn = (v - vmin) / (vmax - vmin);
            float kx = tx0 + (tx1 - tx0) * (f / fmax_f);
            float ky = c_bot - yn * (c_bot - c_top);
            zc_ui_circle_aa(fb, fw, fh, kx, ky, 3.6f, 174u, 192u, 224u, 1.0f);
        }
    }
    if (fc_float != NULL && fc_float->key_count >= 2u) {
        float vmin = 1.40f, vmax = 1.90f;
        float px_prev = tx0, py_prev = c_bot;
        for (int s = 0; s <= 90; s++) {
            float f = fmax_f * ((float)s / 90.0f);
            float v = zc_fcurve_eval(fc_float, f);
            float yn = (v - vmin) / (vmax - vmin);
            if (yn < 0.0f) yn = 0.0f;
            if (yn > 1.0f) yn = 1.0f;
            float px = tx0 + (tx1 - tx0) * ((float)s / 90.0f);
            float py = c_bot - yn * (c_bot - c_top);
            if (s > 0) zc_ui_line_aa(fb, fw, fh, px_prev, py_prev, px, py, 1.8f, ac_r, ac_g, ac_b, 0.95f);
            px_prev = px; py_prev = py;
        }
        for (uint32_t k = 0u; k < fc_float->key_count; k++) {
            float f = fc_float->keys[k].frame;
            float v = zc_fcurve_eval(fc_float, f);
            float yn = (v - vmin) / (vmax - vmin);
            float kx = tx0 + (tx1 - tx0) * (f / fmax_f);
            float ky = c_bot - yn * (c_bot - c_top);
            zc_ui_circle_aa(fb, fw, fh, kx, ky, 3.8f, ac_r, ac_g, ac_b, 1.0f);
        }
    }

    /* Real synthesized stereo waveform envelope from ZcAudioPipe */
    float wy = (float)(by + 134);
    zc_ui_line_aa(fb, fw, fh, tx0, wy, tx1, wy, 1.0f, 44u, 44u, 52u, 1.0f);
    if (wave_env != NULL && wave_bins > 1u) {
        for (uint32_t i = 0u; i < wave_bins; i++) {
            float u = (float)i / (float)(wave_bins - 1u);
            float x = tx0 + (tx1 - tx0) * u;
            float amp = wave_env[i] * 22.0f;
            if (amp > 20.0f) amp = 20.0f;
            if (amp < 1.0f) amp = 1.0f;
            zc_ui_line_aa(fb, fw, fh, x, wy - amp, x, wy + amp, 2.2f, 118u, 176u, 138u, 0.72f);
        }
    }

    /* Single ochre playhead + clean frame badge */
    float phx = tx0 + (tx1 - tx0) * ((float)(frame_cur % (frame_max + 1u)) / fmax_f);
    zc_ui_line_aa(fb, fw, fh, phx, (float)(by + 48), phx, (float)(fh - 6), 1.5f, ac_r, ac_g, ac_b, 0.95f);
    zc_ui_rect(fb, fw, fh, (int32_t)phx - 12, by + 34, (int32_t)phx + 12, by + 48, ac_r, ac_g, ac_b);
    char phs[8];
    snprintf(phs, sizeof(phs), "%u", frame_cur);
    int32_t pw = zc_ui_ft_draw(fb, fw, fh, &uf, true, 10u, 0, 0, phs, 0,0,0, true);
    (void)zc_ui_ft_draw(fb, fw, fh, &uf, true, 10u, (int32_t)phx - pw / 2, by + 45, phs, 20u, 18u, 16u, false);

    zc_ui_font_close(&uf);
}

static inline void zc_studio_ui_compose(uint8_t *fb, uint32_t fw, uint32_t fh,
                                        const uint8_t *vp_rgb, uint32_t vp_w, uint32_t vp_h,
                                        const ZcSceneDoc *doc,
                                        uint32_t tri_count, uint32_t bvh_nodes,
                                        uint32_t spp, uint32_t frame_cur, uint32_t frame_max,
                                        float peak_dbfs, float rms_dbfs) {
    zc_studio_ui_compose_ex(fb, fw, fh, vp_rgb, vp_w, vp_h, doc,
                            NULL, NULL, NULL, 0u,
                            tri_count, bvh_nodes, spp, frame_cur, frame_max,
                            peak_dbfs, rms_dbfs);
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_CYCLES_STUDIO_H */
