/*
 * zc_geo_pipe.h — ZCEngine AI-Native Semantic 3D Pipe Modeler & Timeline Exporter
 *
 * Strictly ISO C11 header-only runtime:
 *   - ZERO heap allocation (never calls malloc/calloc/realloc/free);
 *     all large buffers live in caller-provided ZcEngArena.
 *   - Declarative pipe mini-language (`zc_geo_eval_pipe` / `zc_geo_eval_pipe_traced`):
 *       Primitives : box(w,h,d) | box(s) | cylinder(r,h[,segs]) | cone(r,h[,segs])
 *       Selectors  : [select] top_face | bottom_face | side_faces | all
 *       Operations : extrude(dist[,scale]) | taper(factor) | bevel(width) |
 *                    crenellate(count[,height]) | translate(x,y,z) | mirror_x[()]
 *   - Watertight / 2-manifold mesh verifier (welded edge pairing, winding check,
 *     degenerate triangle detection, Euler characteristic, signed volume, JSON report).
 *   - Binary glTF 2.0 (`.glb`) exporter with POSITION, NORMAL, TEXCOORD_0, indices,
 *     and PBR metallic-roughness material (verified via `zc_gltf_parse_glb` == ZC_GLTF_OK).
 *   - Rerun-style JSONL timeline exporter logging entities, bboxes, and metrics per tick.
 */

#ifndef ZC_GEO_PIPE_H
#define ZC_GEO_PIPE_H

#include "zc_eng_arena.h"
#include "zc_eng_gltf.h"

#include <math.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_GEO_PI 3.14159265358979323846f

/* Fixed arena-backed capacities */
#define ZC_GEO_MAX_VERTS        4096u
#define ZC_GEO_MAX_FACES        2048u
#define ZC_GEO_MAX_FACE_INDICES 16384u
#define ZC_GEO_MAX_FACE_DEG     128u
#define ZC_GEO_MAX_TRIS         8192u
#define ZC_GEO_MAX_RENDER_VERTS 24576u
#define ZC_GEO_MAX_SEGS         64u

/* Return codes */
#define ZC_GEO_OK           0
#define ZC_GEO_ERR_ARG      (-1)
#define ZC_GEO_ERR_SYNTAX   (-2)
#define ZC_GEO_ERR_CAPACITY (-3)
#define ZC_GEO_ERR_MANIFOLD (-4)
#define ZC_GEO_ERR_IO       (-5)
#define ZC_GEO_ERR_OVERFLOW (-6)

/* Semantic face tags */
enum {
    ZC_GEO_TAG_SIDE   = 0u,
    ZC_GEO_TAG_TOP    = 1u,
    ZC_GEO_TAG_BOTTOM = 2u
};

/* Selectors */
enum {
    ZC_GEO_SEL_ALL    = 0u,
    ZC_GEO_SEL_TOP    = 1u,
    ZC_GEO_SEL_BOTTOM = 2u,
    ZC_GEO_SEL_SIDE   = 3u
};

typedef struct ZcGeoVec3 {
    float x;
    float y;
    float z;
} ZcGeoVec3;

typedef struct ZcGeoVec2 {
    float u;
    float v;
} ZcGeoVec2;

typedef struct ZcGeoBBox {
    ZcGeoVec3 min;
    ZcGeoVec3 max;
} ZcGeoBBox;

typedef struct ZcGeoPbrMaterial {
    char name[32];
    float base_color[4];
    float metallic;
    float roughness;
    float emissive[3];
    bool has_emissive;
} ZcGeoPbrMaterial;

typedef struct ZcGeoFace {
    uint32_t offset;
    uint32_t count;
    uint8_t tag;
    uint8_t selected;
    uint8_t pad[2];
} ZcGeoFace;

typedef struct ZcGeoMesh {
    ZcGeoVec3 verts[ZC_GEO_MAX_VERTS];
    ZcGeoFace faces[ZC_GEO_MAX_FACES];
    uint32_t indices[ZC_GEO_MAX_FACE_INDICES];
    uint32_t vert_count;
    uint32_t face_count;
    uint32_t index_count;
} ZcGeoMesh;

typedef struct ZcGeoTriMesh {
    ZcGeoVec3 pos[ZC_GEO_MAX_RENDER_VERTS];
    ZcGeoVec3 norm[ZC_GEO_MAX_RENDER_VERTS];
    ZcGeoVec2 uv[ZC_GEO_MAX_RENDER_VERTS];
    uint32_t indices[ZC_GEO_MAX_TRIS * 3u];
    uint32_t vert_count;
    uint32_t tri_count;
    ZcGeoBBox bbox;
} ZcGeoTriMesh;

typedef struct ZcGeoVerifyReport {
    uint32_t topo_vert_count;
    uint32_t face_count;
    uint32_t render_vert_count;
    uint32_t tri_count;
    uint32_t welded_vert_count;
    uint32_t unique_edge_count;
    uint32_t open_edges;
    uint32_t non_manifold_edges;
    uint32_t winding_errors;
    uint32_t degenerate_tris;
    uint32_t non_finite_verts;
    int32_t euler_characteristic;
    float surface_area;
    float signed_volume;
    ZcGeoBBox bbox;
    bool is_watertight;
    bool is_manifold;
} ZcGeoVerifyReport;

typedef struct ZcGeoTimelineEvent {
    uint64_t tick;
    double timestamp_s;
    char entity_path[64];
    char op_name[64];
    ZcGeoBBox bbox;
    uint32_t vertex_count;
    uint32_t face_count;
    uint32_t tri_count;
    uint32_t open_edges;
    uint32_t non_manifold_edges;
    uint32_t degenerate_tris;
    float surface_area;
    float signed_volume;
    bool is_watertight;
    bool is_manifold;
} ZcGeoTimelineEvent;

/* Internal scratch edge entry for manifold checking & beveling */
#define ZC_GEO_EDGE_HASH_CAP 32768u
#define ZC_GEO_VERT_HASH_CAP 16384u

typedef struct ZcGeoEdgeEntry {
    uint32_t a;
    uint32_t b;
    uint32_t fwd;
    uint32_t rev;
    uint8_t used;
    uint8_t pad[3];
} ZcGeoEdgeEntry;

typedef struct ZcGeoHalfEdgeEntry {
    uint32_t u;
    uint32_t v;
    uint32_t face_idx;
    uint32_t corner_idx;
    uint8_t used;
    uint8_t pad[3];
} ZcGeoHalfEdgeEntry;

typedef struct ZcGeoVertWeldEntry {
    int32_t qx;
    int32_t qy;
    int32_t qz;
    uint32_t id;
    uint8_t used;
    uint8_t pad[3];
} ZcGeoVertWeldEntry;

/* ---- Vector helpers ---- */

static inline ZcGeoVec3 zc_geo_v3(float x, float y, float z) {
    ZcGeoVec3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

static inline ZcGeoVec3 zc_geo_v3_add(ZcGeoVec3 a, ZcGeoVec3 b) {
    return zc_geo_v3(a.x + b.x, a.y + b.y, a.z + b.z);
}

static inline ZcGeoVec3 zc_geo_v3_sub(ZcGeoVec3 a, ZcGeoVec3 b) {
    return zc_geo_v3(a.x - b.x, a.y - b.y, a.z - b.z);
}

static inline ZcGeoVec3 zc_geo_v3_scale(ZcGeoVec3 a, float s) {
    return zc_geo_v3(a.x * s, a.y * s, a.z * s);
}

static inline float zc_geo_v3_dot(ZcGeoVec3 a, ZcGeoVec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline ZcGeoVec3 zc_geo_v3_cross(ZcGeoVec3 a, ZcGeoVec3 b) {
    return zc_geo_v3(a.y * b.z - a.z * b.y,
                     a.z * b.x - a.x * b.z,
                     a.x * b.y - a.y * b.x);
}

static inline float zc_geo_v3_len(ZcGeoVec3 a) {
    return sqrtf(zc_geo_v3_dot(a, a));
}

static inline ZcGeoVec3 zc_geo_v3_norm(ZcGeoVec3 a) {
    float l = zc_geo_v3_len(a);
    if (l <= 1e-8f) {
        return zc_geo_v3(0.0f, 1.0f, 0.0f);
    }
    return zc_geo_v3_scale(a, 1.0f / l);
}

static inline bool zc_geo_v3_finite(ZcGeoVec3 a) {
    return isfinite(a.x) && isfinite(a.y) && isfinite(a.z);
}

static inline ZcGeoPbrMaterial zc_geo_default_material(void) {
    ZcGeoPbrMaterial m;
    memset(&m, 0, sizeof(m));
    memcpy(m.name, "StonePBR", 9u);
    m.base_color[0] = 0.72f;
    m.base_color[1] = 0.68f;
    m.base_color[2] = 0.62f;
    m.base_color[3] = 1.0f;
    m.metallic = 0.12f;
    m.roughness = 0.68f;
    m.emissive[0] = 0.0f;
    m.emissive[1] = 0.0f;
    m.emissive[2] = 0.0f;
    m.has_emissive = false;
    return m;
}

static inline uint32_t zc_geo_hash_u32_pair(uint32_t a, uint32_t b) {
    uint64_t h = 14695981039346656037ULL;
    h ^= (uint64_t)a;
    h *= 1099511628211ULL;
    h ^= (uint64_t)b;
    h *= 1099511628211ULL;
    return (uint32_t)(h ^ (h >> 32u));
}

static inline uint32_t zc_geo_hash_i32_triple(int32_t x, int32_t y, int32_t z) {
    uint64_t h = 14695981039346656037ULL;
    uint32_t ux = (uint32_t)x;
    uint32_t uy = (uint32_t)y;
    uint32_t uz = (uint32_t)z;
    h ^= (uint64_t)ux;
    h *= 1099511628211ULL;
    h ^= (uint64_t)uy;
    h *= 1099511628211ULL;
    h ^= (uint64_t)uz;
    h *= 1099511628211ULL;
    return (uint32_t)(h ^ (h >> 32u));
}

static inline void zc_geo_set_err(char *err_buf, size_t err_cap, const char *msg) {
    if (err_buf == NULL || err_cap == 0u || msg == NULL) {
        return;
    }
    size_t len = strlen(msg);
    if (len >= err_cap) {
        len = err_cap - 1u;
    }
    memcpy(err_buf, msg, len);
    err_buf[len] = '\0';
}

/* ---- Arena helpers ---- */

static inline ZcGeoMesh *zc_geo_mesh_alloc(ZcEngArena *arena) {
    if (arena == NULL) {
        return NULL;
    }
    uint8_t *raw = zc_eng_arena_carve(arena, sizeof(ZcGeoMesh), ZC_ENG_ARENA_ALIGN);
    if (raw == NULL) {
        return NULL;
    }
    ZcGeoMesh *m = (ZcGeoMesh *)raw;
    memset(m, 0, sizeof(*m));
    return m;
}

static inline ZcGeoTriMesh *zc_geo_trimesh_alloc(ZcEngArena *arena) {
    if (arena == NULL) {
        return NULL;
    }
    uint8_t *raw = zc_eng_arena_carve(arena, sizeof(ZcGeoTriMesh), ZC_ENG_ARENA_ALIGN);
    if (raw == NULL) {
        return NULL;
    }
    ZcGeoTriMesh *tm = (ZcGeoTriMesh *)raw;
    memset(tm, 0, sizeof(*tm));
    return tm;
}

static inline void zc_geo_mesh_reset(ZcGeoMesh *m) {
    if (m != NULL) {
        m->vert_count = 0u;
        m->face_count = 0u;
        m->index_count = 0u;
    }
}

static inline int zc_geo_add_vert(ZcGeoMesh *m, ZcGeoVec3 p, uint32_t *out_idx) {
    if (m->vert_count >= ZC_GEO_MAX_VERTS) {
        return ZC_GEO_ERR_CAPACITY;
    }
    uint32_t idx = m->vert_count++;
    m->verts[idx] = p;
    if (out_idx != NULL) {
        *out_idx = idx;
    }
    return ZC_GEO_OK;
}

static inline int zc_geo_add_face(ZcGeoMesh *m, const uint32_t *verts, uint32_t count,
                                  uint8_t tag, uint8_t selected) {
    if (count < 3u || count > ZC_GEO_MAX_FACE_DEG) {
        return ZC_GEO_ERR_ARG;
    }
    if (m->face_count >= ZC_GEO_MAX_FACES) {
        return ZC_GEO_ERR_CAPACITY;
    }
    if (m->index_count + count > ZC_GEO_MAX_FACE_INDICES) {
        return ZC_GEO_ERR_CAPACITY;
    }
    uint32_t off = m->index_count;
    for (uint32_t i = 0u; i < count; i++) {
        if (verts[i] >= m->vert_count) {
            return ZC_GEO_ERR_ARG;
        }
        m->indices[off + i] = verts[i];
    }
    m->index_count += count;
    ZcGeoFace *f = &m->faces[m->face_count++];
    f->offset = off;
    f->count = count;
    f->tag = tag;
    f->selected = selected;
    f->pad[0] = 0u;
    f->pad[1] = 0u;
    return ZC_GEO_OK;
}

static inline ZcGeoVec3 zc_geo_face_centroid(const ZcGeoMesh *m, uint32_t fidx) {
    const ZcGeoFace *f = &m->faces[fidx];
    ZcGeoVec3 c = zc_geo_v3(0.0f, 0.0f, 0.0f);
    for (uint32_t i = 0u; i < f->count; i++) {
        c = zc_geo_v3_add(c, m->verts[m->indices[f->offset + i]]);
    }
    return zc_geo_v3_scale(c, 1.0f / (float)f->count);
}

static inline ZcGeoVec3 zc_geo_face_normal(const ZcGeoMesh *m, uint32_t fidx) {
    const ZcGeoFace *f = &m->faces[fidx];
    /* Newell's method: robust even with collinear boundary vertices */
    ZcGeoVec3 n = zc_geo_v3(0.0f, 0.0f, 0.0f);
    for (uint32_t i = 0u; i < f->count; i++) {
        ZcGeoVec3 a = m->verts[m->indices[f->offset + i]];
        ZcGeoVec3 b = m->verts[m->indices[f->offset + ((i + 1u) % f->count)]];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return zc_geo_v3_norm(n);
}

static inline ZcGeoBBox zc_geo_compute_bbox(const ZcGeoMesh *m) {
    ZcGeoBBox bb;
    if (m == NULL || m->vert_count == 0u) {
        bb.min = zc_geo_v3(0.0f, 0.0f, 0.0f);
        bb.max = zc_geo_v3(0.0f, 0.0f, 0.0f);
        return bb;
    }
    bb.min = m->verts[0];
    bb.max = m->verts[0];
    for (uint32_t i = 1u; i < m->vert_count; i++) {
        ZcGeoVec3 p = m->verts[i];
        if (p.x < bb.min.x) bb.min.x = p.x;
        if (p.y < bb.min.y) bb.min.y = p.y;
        if (p.z < bb.min.z) bb.min.z = p.z;
        if (p.x > bb.max.x) bb.max.x = p.x;
        if (p.y > bb.max.y) bb.max.y = p.y;
        if (p.z > bb.max.z) bb.max.z = p.z;
    }
    return bb;
}

static inline void zc_geo_recompute_face_tags(ZcGeoMesh *m) {
    for (uint32_t i = 0u; i < m->face_count; i++) {
        ZcGeoVec3 n = zc_geo_face_normal(m, i);
        if (n.y > 0.7071f) {
            m->faces[i].tag = ZC_GEO_TAG_TOP;
        } else if (n.y < -0.7071f) {
            m->faces[i].tag = ZC_GEO_TAG_BOTTOM;
        } else {
            m->faces[i].tag = ZC_GEO_TAG_SIDE;
        }
    }
}

/* ---- Primitives ---- */

static inline int zc_geo_prim_box(ZcGeoMesh *m, float w, float h, float d) {
    if (m == NULL || w <= 0.0f || h <= 0.0f || d <= 0.0f ||
        !isfinite(w) || !isfinite(h) || !isfinite(d)) {
        return ZC_GEO_ERR_ARG;
    }
    zc_geo_mesh_reset(m);
    float hx = w * 0.5f;
    float hz = d * 0.5f;
    uint32_t v0, v1, v2, v3, v4, v5, v6, v7;
    int rc = 0;
    rc |= zc_geo_add_vert(m, zc_geo_v3(-hx, 0.0f, -hz), &v0);
    rc |= zc_geo_add_vert(m, zc_geo_v3( hx, 0.0f, -hz), &v1);
    rc |= zc_geo_add_vert(m, zc_geo_v3( hx, 0.0f,  hz), &v2);
    rc |= zc_geo_add_vert(m, zc_geo_v3(-hx, 0.0f,  hz), &v3);
    rc |= zc_geo_add_vert(m, zc_geo_v3(-hx, h,    -hz), &v4);
    rc |= zc_geo_add_vert(m, zc_geo_v3( hx, h,    -hz), &v5);
    rc |= zc_geo_add_vert(m, zc_geo_v3( hx, h,     hz), &v6);
    rc |= zc_geo_add_vert(m, zc_geo_v3(-hx, h,     hz), &v7);
    if (rc != 0) return ZC_GEO_ERR_CAPACITY;

    const uint32_t f_bot[4]   = { v0, v1, v2, v3 }; /* -Y */
    const uint32_t f_top[4]   = { v7, v6, v5, v4 }; /* +Y */
    const uint32_t f_front[4] = { v3, v2, v6, v7 }; /* +Z */
    const uint32_t f_back[4]  = { v1, v0, v4, v5 }; /* -Z */
    const uint32_t f_right[4] = { v2, v1, v5, v6 }; /* +X */
    const uint32_t f_left[4]  = { v0, v3, v7, v4 }; /* -X */

    rc |= zc_geo_add_face(m, f_bot,   4u, ZC_GEO_TAG_BOTTOM, 1u);
    rc |= zc_geo_add_face(m, f_top,   4u, ZC_GEO_TAG_TOP,    1u);
    rc |= zc_geo_add_face(m, f_front, 4u, ZC_GEO_TAG_SIDE,   1u);
    rc |= zc_geo_add_face(m, f_back,  4u, ZC_GEO_TAG_SIDE,   1u);
    rc |= zc_geo_add_face(m, f_right, 4u, ZC_GEO_TAG_SIDE,   1u);
    rc |= zc_geo_add_face(m, f_left,  4u, ZC_GEO_TAG_SIDE,   1u);
    return rc == 0 ? ZC_GEO_OK : ZC_GEO_ERR_CAPACITY;
}

static inline int zc_geo_prim_cylinder(ZcGeoMesh *m, float radius, float height, uint32_t segs) {
    if (m == NULL || radius <= 0.0f || height <= 0.0f ||
        !isfinite(radius) || !isfinite(height)) {
        return ZC_GEO_ERR_ARG;
    }
    if (segs < 3u) segs = 3u;
    if (segs > ZC_GEO_MAX_SEGS) segs = ZC_GEO_MAX_SEGS;

    zc_geo_mesh_reset(m);
    uint32_t bot[ZC_GEO_MAX_SEGS];
    uint32_t top[ZC_GEO_MAX_SEGS];
    uint32_t bot_rev[ZC_GEO_MAX_SEGS];

    for (uint32_t i = 0u; i < segs; i++) {
        float ang = (2.0f * ZC_GEO_PI * (float)i) / (float)segs;
        float x = radius * cosf(ang);
        float z = -radius * sinf(ang);
        if (zc_geo_add_vert(m, zc_geo_v3(x, 0.0f, z), &bot[i]) != ZC_GEO_OK) {
            return ZC_GEO_ERR_CAPACITY;
        }
        if (zc_geo_add_vert(m, zc_geo_v3(x, height, z), &top[i]) != ZC_GEO_OK) {
            return ZC_GEO_ERR_CAPACITY;
        }
    }
    for (uint32_t i = 0u; i < segs; i++) {
        bot_rev[i] = bot[segs - 1u - i];
    }

    int rc = 0;
    rc |= zc_geo_add_face(m, top, segs, ZC_GEO_TAG_TOP, 1u);
    rc |= zc_geo_add_face(m, bot_rev, segs, ZC_GEO_TAG_BOTTOM, 1u);
    for (uint32_t i = 0u; i < segs; i++) {
        uint32_t next = (i + 1u) % segs;
        uint32_t q[4] = { bot[i], bot[next], top[next], top[i] };
        rc |= zc_geo_add_face(m, q, 4u, ZC_GEO_TAG_SIDE, 1u);
    }
    return rc == 0 ? ZC_GEO_OK : ZC_GEO_ERR_CAPACITY;
}

static inline int zc_geo_prim_cone(ZcGeoMesh *m, float radius, float height, uint32_t segs) {
    if (m == NULL || radius <= 0.0f || height <= 0.0f ||
        !isfinite(radius) || !isfinite(height)) {
        return ZC_GEO_ERR_ARG;
    }
    if (segs < 3u) segs = 3u;
    if (segs > ZC_GEO_MAX_SEGS) segs = ZC_GEO_MAX_SEGS;

    zc_geo_mesh_reset(m);
    uint32_t bot[ZC_GEO_MAX_SEGS];
    uint32_t bot_rev[ZC_GEO_MAX_SEGS];
    uint32_t apex = 0u;

    for (uint32_t i = 0u; i < segs; i++) {
        float ang = (2.0f * ZC_GEO_PI * (float)i) / (float)segs;
        float x = radius * cosf(ang);
        float z = -radius * sinf(ang);
        if (zc_geo_add_vert(m, zc_geo_v3(x, 0.0f, z), &bot[i]) != ZC_GEO_OK) {
            return ZC_GEO_ERR_CAPACITY;
        }
    }
    if (zc_geo_add_vert(m, zc_geo_v3(0.0f, height, 0.0f), &apex) != ZC_GEO_OK) {
        return ZC_GEO_ERR_CAPACITY;
    }
    for (uint32_t i = 0u; i < segs; i++) {
        bot_rev[i] = bot[segs - 1u - i];
    }

    int rc = zc_geo_add_face(m, bot_rev, segs, ZC_GEO_TAG_BOTTOM, 1u);
    for (uint32_t i = 0u; i < segs; i++) {
        uint32_t next = (i + 1u) % segs;
        uint32_t t[3] = { bot[i], bot[next], apex };
        rc |= zc_geo_add_face(m, t, 3u, ZC_GEO_TAG_SIDE, 1u);
    }
    return rc == 0 ? ZC_GEO_OK : ZC_GEO_ERR_CAPACITY;
}

/* ---- Semantic selectors ---- */

static inline uint32_t zc_geo_select(ZcGeoMesh *m, uint32_t selector) {
    if (m == NULL) {
        return 0u;
    }
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < m->face_count; i++) {
        uint8_t sel = 0u;
        if (selector == ZC_GEO_SEL_ALL) {
            sel = 1u;
        } else if (selector == ZC_GEO_SEL_TOP) {
            ZcGeoVec3 n = zc_geo_face_normal(m, i);
            sel = (m->faces[i].tag == ZC_GEO_TAG_TOP || n.y > 0.7071f) ? 1u : 0u;
        } else if (selector == ZC_GEO_SEL_BOTTOM) {
            ZcGeoVec3 n = zc_geo_face_normal(m, i);
            sel = (m->faces[i].tag == ZC_GEO_TAG_BOTTOM || n.y < -0.7071f) ? 1u : 0u;
        } else if (selector == ZC_GEO_SEL_SIDE) {
            ZcGeoVec3 n = zc_geo_face_normal(m, i);
            sel = (m->faces[i].tag == ZC_GEO_TAG_SIDE && fabsf(n.y) <= 0.7071f) ? 1u : 0u;
        }
        m->faces[i].selected = sel;
        if (sel != 0u) {
            count++;
        }
    }
    return count;
}

static inline uint32_t zc_geo_selected_face_count(const ZcGeoMesh *m) {
    uint32_t c = 0u;
    for (uint32_t i = 0u; i < m->face_count; i++) {
        if (m->faces[i].selected != 0u) c++;
    }
    return c;
}

/* ---- Internal half-edge hash lookup ---- */

static inline bool zc_geo_he_insert(ZcGeoHalfEdgeEntry *tbl, uint32_t u, uint32_t v,
                                    uint32_t face_idx, uint32_t corner_idx) {
    uint32_t mask = ZC_GEO_EDGE_HASH_CAP - 1u;
    uint32_t slot = zc_geo_hash_u32_pair(u, v) & mask;
    for (uint32_t probe = 0u; probe < ZC_GEO_EDGE_HASH_CAP; probe++) {
        uint32_t idx = (slot + probe) & mask;
        if (tbl[idx].used == 0u) {
            tbl[idx].u = u;
            tbl[idx].v = v;
            tbl[idx].face_idx = face_idx;
            tbl[idx].corner_idx = corner_idx;
            tbl[idx].used = 1u;
            return true;
        }
        if (tbl[idx].u == u && tbl[idx].v == v) {
            return false; /* Duplicate directed half-edge (non-manifold) */
        }
    }
    return false;
}

static inline const ZcGeoHalfEdgeEntry *zc_geo_he_find(const ZcGeoHalfEdgeEntry *tbl,
                                                       uint32_t u, uint32_t v) {
    uint32_t mask = ZC_GEO_EDGE_HASH_CAP - 1u;
    uint32_t slot = zc_geo_hash_u32_pair(u, v) & mask;
    for (uint32_t probe = 0u; probe < ZC_GEO_EDGE_HASH_CAP; probe++) {
        uint32_t idx = (slot + probe) & mask;
        if (tbl[idx].used == 0u) {
            return NULL;
        }
        if (tbl[idx].u == u && tbl[idx].v == v) {
            return &tbl[idx];
        }
    }
    return NULL;
}

static inline bool zc_geo_build_he_table(const ZcGeoMesh *m, ZcGeoHalfEdgeEntry *tbl) {
    memset(tbl, 0, ZC_GEO_EDGE_HASH_CAP * sizeof(ZcGeoHalfEdgeEntry));
    for (uint32_t f = 0u; f < m->face_count; f++) {
        const ZcGeoFace *face = &m->faces[f];
        for (uint32_t j = 0u; j < face->count; j++) {
            uint32_t u = m->indices[face->offset + j];
            uint32_t v = m->indices[face->offset + ((j + 1u) % face->count)];
            if (!zc_geo_he_insert(tbl, u, v, f, j)) {
                return false;
            }
        }
    }
    return true;
}

/* ---- Mesh compaction (remove deleted faces, keep indices valid) ---- */

static inline int zc_geo_compact_faces(ZcGeoMesh *m, const uint8_t *remove_mask,
                                       ZcEngArena *scratch) {
    size_t saved = scratch->used_bytes;
    uint8_t *raw = zc_eng_arena_carve(scratch, sizeof(ZcGeoMesh), ZC_ENG_ARENA_ALIGN);
    if (raw == NULL) {
        return ZC_GEO_ERR_CAPACITY;
    }
    ZcGeoMesh *tmp = (ZcGeoMesh *)raw;
    memcpy(tmp->verts, m->verts, m->vert_count * sizeof(ZcGeoVec3));
    tmp->vert_count = m->vert_count;
    tmp->face_count = 0u;
    tmp->index_count = 0u;
    int rc = ZC_GEO_OK;
    for (uint32_t f = 0u; f < m->face_count; f++) {
        if (remove_mask[f] != 0u) continue;
        const ZcGeoFace *face = &m->faces[f];
        rc = zc_geo_add_face(tmp, &m->indices[face->offset], face->count,
                             face->tag, face->selected);
        if (rc != ZC_GEO_OK) break;
    }
    if (rc == ZC_GEO_OK) {
        memcpy(m, tmp, sizeof(ZcGeoMesh));
    }
    scratch->used_bytes = saved;
    return rc;
}

/* ---- Topological operations ---- */

static inline int zc_geo_op_translate(ZcGeoMesh *m, float dx, float dy, float dz) {
    if (m == NULL || !isfinite(dx) || !isfinite(dy) || !isfinite(dz)) {
        return ZC_GEO_ERR_ARG;
    }
    for (uint32_t i = 0u; i < m->vert_count; i++) {
        m->verts[i].x += dx;
        m->verts[i].y += dy;
        m->verts[i].z += dz;
    }
    return ZC_GEO_OK;
}

static inline int zc_geo_op_taper(ZcGeoMesh *m, float factor, ZcEngArena *scratch) {
    if (m == NULL || scratch == NULL || !isfinite(factor) || factor <= 0.05f) {
        return ZC_GEO_ERR_ARG;
    }
    uint32_t sel_count = zc_geo_selected_face_count(m);
    if (sel_count == 0u) {
        return ZC_GEO_OK;
    }

    size_t saved = scratch->used_bytes;
    uint8_t *vused = zc_eng_arena_carve(scratch, ZC_GEO_MAX_VERTS, 16u);
    if (vused == NULL) {
        return ZC_GEO_ERR_CAPACITY;
    }
    memset(vused, 0, m->vert_count);

    ZcGeoVec3 avg_n = zc_geo_v3(0.0f, 0.0f, 0.0f);
    for (uint32_t f = 0u; f < m->face_count; f++) {
        if (m->faces[f].selected == 0u) continue;
        avg_n = zc_geo_v3_add(avg_n, zc_geo_face_normal(m, f));
        const ZcGeoFace *face = &m->faces[f];
        for (uint32_t j = 0u; j < face->count; j++) {
            vused[m->indices[face->offset + j]] = 1u;
        }
    }
    avg_n = zc_geo_v3_norm(avg_n);

    ZcGeoVec3 centroid = zc_geo_v3(0.0f, 0.0f, 0.0f);
    uint32_t vcnt = 0u;
    for (uint32_t i = 0u; i < m->vert_count; i++) {
        if (vused[i] != 0u) {
            centroid = zc_geo_v3_add(centroid, m->verts[i]);
            vcnt++;
        }
    }
    if (vcnt == 0u) {
        scratch->used_bytes = saved;
        return ZC_GEO_OK;
    }
    centroid = zc_geo_v3_scale(centroid, 1.0f / (float)vcnt);

    for (uint32_t i = 0u; i < m->vert_count; i++) {
        if (vused[i] == 0u) continue;
        ZcGeoVec3 d = zc_geo_v3_sub(m->verts[i], centroid);
        float axial = zc_geo_v3_dot(d, avg_n);
        ZcGeoVec3 d_ax = zc_geo_v3_scale(avg_n, axial);
        ZcGeoVec3 d_tan = zc_geo_v3_sub(d, d_ax);
        m->verts[i] = zc_geo_v3_add(centroid, zc_geo_v3_add(d_ax, zc_geo_v3_scale(d_tan, factor)));
    }
    scratch->used_bytes = saved;
    return ZC_GEO_OK;
}

static inline int zc_geo_op_extrude(ZcGeoMesh *m, float dist, float scale, ZcEngArena *scratch) {
    if (m == NULL || scratch == NULL || !isfinite(dist) || !isfinite(scale) ||
        dist < 0.0f || scale <= 0.05f) {
        return ZC_GEO_ERR_ARG;
    }
    if (dist == 0.0f && fabsf(scale - 1.0f) < 1e-6f) {
        return ZC_GEO_OK;
    }
    uint32_t sel_count = zc_geo_selected_face_count(m);
    if (sel_count == 0u) {
        return ZC_GEO_OK;
    }
    if (sel_count == m->face_count) {
        /* Extruding every face of a closed shell has no boundary: no-op or uniform lift */
        return ZC_GEO_OK;
    }

    size_t saved = scratch->used_bytes;
    ZcGeoHalfEdgeEntry *he = (ZcGeoHalfEdgeEntry *)zc_eng_arena_carve(
        scratch, ZC_GEO_EDGE_HASH_CAP * sizeof(ZcGeoHalfEdgeEntry), ZC_ENG_ARENA_ALIGN);
    uint32_t *remap = (uint32_t *)zc_eng_arena_carve(
        scratch, ZC_GEO_MAX_VERTS * sizeof(uint32_t), ZC_ENG_ARENA_ALIGN);
    ZcGeoVec3 *vnorm = (ZcGeoVec3 *)zc_eng_arena_carve(
        scratch, ZC_GEO_MAX_VERTS * sizeof(ZcGeoVec3), ZC_ENG_ARENA_ALIGN);
    uint32_t *bnd_u = (uint32_t *)zc_eng_arena_carve(
        scratch, ZC_GEO_MAX_FACE_INDICES * sizeof(uint32_t), ZC_ENG_ARENA_ALIGN);
    uint32_t *bnd_v = (uint32_t *)zc_eng_arena_carve(
        scratch, ZC_GEO_MAX_FACE_INDICES * sizeof(uint32_t), ZC_ENG_ARENA_ALIGN);
    if (he == NULL || remap == NULL || vnorm == NULL || bnd_u == NULL || bnd_v == NULL) {
        scratch->used_bytes = saved;
        return ZC_GEO_ERR_CAPACITY;
    }

    if (!zc_geo_build_he_table(m, he)) {
        scratch->used_bytes = saved;
        return ZC_GEO_ERR_MANIFOLD;
    }

    for (uint32_t i = 0u; i < m->vert_count; i++) {
        remap[i] = UINT32_MAX;
        vnorm[i] = zc_geo_v3(0.0f, 0.0f, 0.0f);
    }

    /* Accumulate vertex normals & boundary directed edges of selected set */
    uint32_t bnd_count = 0u;
    ZcGeoVec3 sel_centroid = zc_geo_v3(0.0f, 0.0f, 0.0f);
    uint32_t sel_vcount = 0u;
    uint32_t orig_face_count = m->face_count;

    for (uint32_t f = 0u; f < orig_face_count; f++) {
        if (m->faces[f].selected == 0u) continue;
        ZcGeoVec3 fn = zc_geo_face_normal(m, f);
        const ZcGeoFace *face = &m->faces[f];
        for (uint32_t j = 0u; j < face->count; j++) {
            uint32_t u = m->indices[face->offset + j];
            uint32_t v = m->indices[face->offset + ((j + 1u) % face->count)];
            vnorm[u] = zc_geo_v3_add(vnorm[u], fn);
            if (remap[u] == UINT32_MAX) {
                remap[u] = UINT32_MAX - 1u; /* mark used */
                sel_centroid = zc_geo_v3_add(sel_centroid, m->verts[u]);
                sel_vcount++;
            }
            const ZcGeoHalfEdgeEntry *twin = zc_geo_he_find(he, v, u);
            if (twin == NULL || m->faces[twin->face_idx].selected == 0u) {
                if (bnd_count >= ZC_GEO_MAX_FACE_INDICES) {
                    scratch->used_bytes = saved;
                    return ZC_GEO_ERR_CAPACITY;
                }
                bnd_u[bnd_count] = u;
                bnd_v[bnd_count] = v;
                bnd_count++;
            }
        }
    }

    if (sel_vcount == 0u || bnd_count == 0u) {
        scratch->used_bytes = saved;
        return ZC_GEO_OK;
    }
    sel_centroid = zc_geo_v3_scale(sel_centroid, 1.0f / (float)sel_vcount);

    /* Create extruded vertices */
    uint32_t orig_vert_count = m->vert_count;
    for (uint32_t i = 0u; i < orig_vert_count; i++) {
        if (remap[i] != UINT32_MAX - 1u) continue;
        ZcGeoVec3 n = zc_geo_v3_norm(vnorm[i]);
        ZcGeoVec3 rel = zc_geo_v3_sub(m->verts[i], sel_centroid);
        float axial = zc_geo_v3_dot(rel, n);
        ZcGeoVec3 d_ax = zc_geo_v3_scale(n, axial);
        ZcGeoVec3 d_tan = zc_geo_v3_sub(rel, d_ax);
        ZcGeoVec3 p = zc_geo_v3_add(sel_centroid,
                        zc_geo_v3_add(d_ax, zc_geo_v3_scale(d_tan, scale)));
        p = zc_geo_v3_add(p, zc_geo_v3_scale(n, dist));
        uint32_t new_id = 0u;
        int rc = zc_geo_add_vert(m, p, &new_id);
        if (rc != ZC_GEO_OK) {
            scratch->used_bytes = saved;
            return rc;
        }
        remap[i] = new_id;
    }

    /* Remap selected faces onto the lifted vertices (keeps outward winding & tag) */
    for (uint32_t f = 0u; f < orig_face_count; f++) {
        if (m->faces[f].selected == 0u) continue;
        const ZcGeoFace *face = &m->faces[f];
        for (uint32_t j = 0u; j < face->count; j++) {
            uint32_t old_v = m->indices[face->offset + j];
            m->indices[face->offset + j] = remap[old_v];
        }
    }

    /* Bridge every boundary edge u -> v with side quad [u, v, v', u'] */
    for (uint32_t e = 0u; e < bnd_count; e++) {
        uint32_t u = bnd_u[e];
        uint32_t v = bnd_v[e];
        uint32_t up = remap[u];
        uint32_t vp = remap[v];
        uint32_t q[4] = { u, v, vp, up };
        int rc = zc_geo_add_face(m, q, 4u, ZC_GEO_TAG_SIDE, 0u);
        if (rc != ZC_GEO_OK) {
            scratch->used_bytes = saved;
            return rc;
        }
    }

    scratch->used_bytes = saved;
    return ZC_GEO_OK;
}

static inline int zc_geo_op_bevel(ZcGeoMesh *m, float width, ZcEngArena *scratch) {
    if (m == NULL || scratch == NULL || !isfinite(width) || width <= 0.0f) {
        return ZC_GEO_ERR_ARG;
    }
    uint32_t sel_count = zc_geo_selected_face_count(m);
    if (sel_count == 0u) {
        return ZC_GEO_OK;
    }

    /* Proper subset selected -> chamfered extrude (100% watertight & manifold) */
    if (sel_count < m->face_count) {
        ZcGeoVec3 centroid = zc_geo_v3(0.0f, 0.0f, 0.0f);
        uint32_t cnt = 0u;
        for (uint32_t f = 0u; f < m->face_count; f++) {
            if (m->faces[f].selected == 0u) continue;
            const ZcGeoFace *face = &m->faces[f];
            for (uint32_t j = 0u; j < face->count; j++) {
                centroid = zc_geo_v3_add(centroid, m->verts[m->indices[face->offset + j]]);
                cnt++;
            }
        }
        if (cnt == 0u) return ZC_GEO_OK;
        centroid = zc_geo_v3_scale(centroid, 1.0f / (float)cnt);
        float avg_r = 0.0f;
        for (uint32_t f = 0u; f < m->face_count; f++) {
            if (m->faces[f].selected == 0u) continue;
            const ZcGeoFace *face = &m->faces[f];
            for (uint32_t j = 0u; j < face->count; j++) {
                avg_r += zc_geo_v3_len(zc_geo_v3_sub(m->verts[m->indices[face->offset + j]], centroid));
            }
        }
        avg_r /= (float)cnt;
        if (avg_r <= 1e-5f) return ZC_GEO_OK;
        float scale = 1.0f - (width / avg_r);
        if (scale < 0.25f) scale = 0.25f;
        if (scale > 0.96f) scale = 0.96f;
        return zc_geo_op_extrude(m, width, scale, scratch);
    }

    /* Full mesh selected -> exact Conway cantellation bevel (shrunk faces + edge quads + corner polygons) */
    size_t saved = scratch->used_bytes;
    ZcGeoHalfEdgeEntry *he = (ZcGeoHalfEdgeEntry *)zc_eng_arena_carve(
        scratch, ZC_GEO_EDGE_HASH_CAP * sizeof(ZcGeoHalfEdgeEntry), ZC_ENG_ARENA_ALIGN);
    uint32_t *corner_nv = (uint32_t *)zc_eng_arena_carve(
        scratch, ZC_GEO_MAX_FACE_INDICES * sizeof(uint32_t), ZC_ENG_ARENA_ALIGN);
    uint8_t *vert_done = (uint8_t *)zc_eng_arena_carve(
        scratch, ZC_GEO_MAX_VERTS, 16u);
    ZcGeoMesh *dst = (ZcGeoMesh *)zc_eng_arena_carve(
        scratch, sizeof(ZcGeoMesh), ZC_ENG_ARENA_ALIGN);
    if (he == NULL || corner_nv == NULL || vert_done == NULL || dst == NULL) {
        scratch->used_bytes = saved;
        return ZC_GEO_ERR_CAPACITY;
    }

    if (!zc_geo_build_he_table(m, he)) {
        scratch->used_bytes = saved;
        return ZC_GEO_ERR_MANIFOLD;
    }

    float min_edge = 1e30f;
    for (uint32_t f = 0u; f < m->face_count; f++) {
        const ZcGeoFace *face = &m->faces[f];
        for (uint32_t j = 0u; j < face->count; j++) {
            ZcGeoVec3 a = m->verts[m->indices[face->offset + j]];
            ZcGeoVec3 b = m->verts[m->indices[face->offset + ((j + 1u) % face->count)]];
            float el = zc_geo_v3_len(zc_geo_v3_sub(b, a));
            if (el > 1e-6f && el < min_edge) min_edge = el;
        }
    }
    float t = (min_edge < 1e29f) ? (width / min_edge) : 0.15f;
    if (t < 0.04f) t = 0.04f;
    if (t > 0.35f) t = 0.35f;

    zc_geo_mesh_reset(dst);
    memset(vert_done, 0, m->vert_count);

    /* 1. Inset vertices + shrunk faces */
    for (uint32_t f = 0u; f < m->face_count; f++) {
        const ZcGeoFace *face = &m->faces[f];
        ZcGeoVec3 c = zc_geo_face_centroid(m, f);
        uint32_t fverts[ZC_GEO_MAX_FACE_DEG];
        for (uint32_t j = 0u; j < face->count; j++) {
            ZcGeoVec3 p = m->verts[m->indices[face->offset + j]];
            ZcGeoVec3 np = zc_geo_v3_add(p, zc_geo_v3_scale(zc_geo_v3_sub(c, p), t));
            uint32_t id = 0u;
            int rc = zc_geo_add_vert(dst, np, &id);
            if (rc != ZC_GEO_OK) {
                scratch->used_bytes = saved;
                return rc;
            }
            corner_nv[face->offset + j] = id;
            fverts[j] = id;
        }
        int rc = zc_geo_add_face(dst, fverts, face->count, face->tag, 1u);
        if (rc != ZC_GEO_OK) {
            scratch->used_bytes = saved;
            return rc;
        }
    }

    /* 2. Edge bevel quads */
    for (uint32_t f = 0u; f < m->face_count; f++) {
        const ZcGeoFace *face = &m->faces[f];
        for (uint32_t j = 0u; j < face->count; j++) {
            uint32_t u = m->indices[face->offset + j];
            uint32_t next_j = (j + 1u) % face->count;
            uint32_t v = m->indices[face->offset + next_j];
            const ZcGeoHalfEdgeEntry *twin = zc_geo_he_find(he, v, u);
            if (twin == NULL) {
                scratch->used_bytes = saved;
                return ZC_GEO_ERR_MANIFOLD;
            }
            if (f < twin->face_idx || (f == twin->face_idx && j < twin->corner_idx)) {
                const ZcGeoFace *f2 = &m->faces[twin->face_idx];
                uint32_t next_j2 = (twin->corner_idx + 1u) % f2->count;
                uint32_t q[4] = {
                    corner_nv[face->offset + next_j],
                    corner_nv[face->offset + j],
                    corner_nv[f2->offset + next_j2],
                    corner_nv[f2->offset + twin->corner_idx]
                };
                int rc = zc_geo_add_face(dst, q, 4u, ZC_GEO_TAG_SIDE, 0u);
                if (rc != ZC_GEO_OK) {
                    scratch->used_bytes = saved;
                    return rc;
                }
            }
        }
    }

    /* 3. Corner polygons via incoming-edge twin walk around each original vertex */
    for (uint32_t f = 0u; f < m->face_count; f++) {
        const ZcGeoFace *face = &m->faces[f];
        for (uint32_t j = 0u; j < face->count; j++) {
            uint32_t v = m->indices[face->offset + j];
            if (vert_done[v] != 0u) continue;
            vert_done[v] = 1u;

            uint32_t ring[ZC_GEO_MAX_FACE_DEG];
            uint32_t rlen = 0u;
            uint32_t cur_f = f;
            uint32_t cur_j = j;
            bool ok = true;
            for (uint32_t step = 0u; step < ZC_GEO_MAX_FACE_DEG; step++) {
                const ZcGeoFace *cf = &m->faces[cur_f];
                ring[rlen++] = corner_nv[cf->offset + cur_j];
                uint32_t prev_j = (cur_j + cf->count - 1u) % cf->count;
                uint32_t p = m->indices[cf->offset + prev_j];
                const ZcGeoHalfEdgeEntry *twin = zc_geo_he_find(he, v, p);
                if (twin == NULL) {
                    ok = false;
                    break;
                }
                cur_f = twin->face_idx;
                cur_j = twin->corner_idx;
                if (cur_f == f && cur_j == j) {
                    break;
                }
            }
            if (!ok || rlen < 3u) {
                scratch->used_bytes = saved;
                return ZC_GEO_ERR_MANIFOLD;
            }
            int rc = zc_geo_add_face(dst, ring, rlen, ZC_GEO_TAG_SIDE, 0u);
            if (rc != ZC_GEO_OK) {
                scratch->used_bytes = saved;
                return rc;
            }
        }
    }

    memcpy(m, dst, sizeof(ZcGeoMesh));
    zc_geo_recompute_face_tags(m);
    scratch->used_bytes = saved;
    return ZC_GEO_OK;
}

/* Helper: splice vertices [mid_0..mid_{n-1}] into the face owning directed edge v_end -> v_start */
static inline int zc_geo_splice_edge(ZcGeoMesh *m, uint32_t edge_u, uint32_t edge_v,
                                     const uint32_t *mid_verts, uint32_t mid_count,
                                     ZcEngArena *scratch) {
    if (mid_count == 0u) return ZC_GEO_OK;
    int32_t target_f = -1;
    uint32_t target_j = 0u;
    for (uint32_t f = 0u; f < m->face_count; f++) {
        const ZcGeoFace *face = &m->faces[f];
        for (uint32_t j = 0u; j < face->count; j++) {
            uint32_t a = m->indices[face->offset + j];
            uint32_t b = m->indices[face->offset + ((j + 1u) % face->count)];
            if (a == edge_u && b == edge_v) {
                target_f = (int32_t)f;
                target_j = j;
                break;
            }
        }
        if (target_f >= 0) break;
    }
    if (target_f < 0) {
        return ZC_GEO_ERR_MANIFOLD;
    }

    const ZcGeoFace *tf = &m->faces[(uint32_t)target_f];
    if (tf->count + mid_count > ZC_GEO_MAX_FACE_DEG) {
        return ZC_GEO_ERR_CAPACITY;
    }

    size_t saved = scratch->used_bytes;
    ZcGeoMesh *tmp = (ZcGeoMesh *)zc_eng_arena_carve(scratch, sizeof(ZcGeoMesh), ZC_ENG_ARENA_ALIGN);
    if (tmp == NULL) {
        scratch->used_bytes = saved;
        return ZC_GEO_ERR_CAPACITY;
    }
    memcpy(tmp->verts, m->verts, m->vert_count * sizeof(ZcGeoVec3));
    tmp->vert_count = m->vert_count;
    tmp->face_count = 0u;
    tmp->index_count = 0u;

    int rc = ZC_GEO_OK;
    for (uint32_t f = 0u; f < m->face_count; f++) {
        const ZcGeoFace *face = &m->faces[f];
        if ((int32_t)f != target_f) {
            rc = zc_geo_add_face(tmp, &m->indices[face->offset], face->count,
                                 face->tag, face->selected);
        } else {
            uint32_t nbuf[ZC_GEO_MAX_FACE_DEG];
            uint32_t nlen = 0u;
            for (uint32_t j = 0u; j < face->count; j++) {
                nbuf[nlen++] = m->indices[face->offset + j];
                if (j == target_j) {
                    /* Insert mid_verts in reverse order so twin edge matches */
                    for (uint32_t k = 0u; k < mid_count; k++) {
                        nbuf[nlen++] = mid_verts[mid_count - 1u - k];
                    }
                }
            }
            rc = zc_geo_add_face(tmp, nbuf, nlen, face->tag, face->selected);
        }
        if (rc != ZC_GEO_OK) break;
    }
    if (rc == ZC_GEO_OK) {
        memcpy(m, tmp, sizeof(ZcGeoMesh));
    }
    scratch->used_bytes = saved;
    return rc;
}

/* Crenellate selected face(s):
 *   - For a quad (box/tower top): subdivides into (2m-1)x(2m-1) grid, splices adjacent
 *     edges (zero T-junctions!), and extrudes disjoint perimeter merlons up by `height`.
 *   - For an N-gon (cylinder top): insets a parapet ring and extrudes alternating
 *     disjoint parapet quads up by `height`.
 */
static inline int zc_geo_op_crenellate(ZcGeoMesh *m, uint32_t count, float height,
                                       ZcEngArena *scratch) {
    if (m == NULL || scratch == NULL || !isfinite(height) || height <= 0.0f) {
        return ZC_GEO_ERR_ARG;
    }
    uint32_t target_f = UINT32_MAX;
    uint32_t sel_cnt = 0u;
    for (uint32_t f = 0u; f < m->face_count; f++) {
        if (m->faces[f].selected != 0u) {
            target_f = f;
            sel_cnt++;
        }
    }
    if (sel_cnt == 0u) {
        return ZC_GEO_OK;
    }

    const ZcGeoFace *face = &m->faces[target_f];
    uint32_t deg = face->count;

    if (sel_cnt == 1u && deg == 4u) {
        /* Quad crenellation: (2m-1)x(2m-1) grid -> strictly disjoint merlons */
        uint32_t m_per_side = count;
        if (m_per_side < 2u) m_per_side = 2u;
        if (m_per_side > 5u) m_per_side = 5u;
        uint32_t N = 2u * m_per_side - 1u; /* odd: 3, 5, 7, 9 */

        uint32_t c0 = m->indices[face->offset + 0u];
        uint32_t c1 = m->indices[face->offset + 1u];
        uint32_t c2 = m->indices[face->offset + 2u];
        uint32_t c3 = m->indices[face->offset + 3u];
        uint8_t orig_tag = face->tag;

        ZcGeoVec3 p0 = m->verts[c0];
        ZcGeoVec3 p1 = m->verts[c1];
        ZcGeoVec3 p2 = m->verts[c2];
        ZcGeoVec3 p3 = m->verts[c3];

        uint32_t grid[12][12];
        for (uint32_t j = 0u; j <= N; j++) {
            float v = (float)j / (float)N;
            for (uint32_t i = 0u; i <= N; i++) {
                if (i == 0u && j == 0u) { grid[j][i] = c0; continue; }
                if (i == N && j == 0u)  { grid[j][i] = c1; continue; }
                if (i == N && j == N)   { grid[j][i] = c2; continue; }
                if (i == 0u && j == N)  { grid[j][i] = c3; continue; }
                float u = (float)i / (float)N;
                ZcGeoVec3 a = zc_geo_v3_add(zc_geo_v3_scale(p0, 1.0f - u), zc_geo_v3_scale(p1, u));
                ZcGeoVec3 b = zc_geo_v3_add(zc_geo_v3_scale(p3, 1.0f - u), zc_geo_v3_scale(p2, u));
                ZcGeoVec3 p = zc_geo_v3_add(zc_geo_v3_scale(a, 1.0f - v), zc_geo_v3_scale(b, v));
                int rc = zc_geo_add_vert(m, p, &grid[j][i]);
                if (rc != ZC_GEO_OK) return rc;
            }
        }

        /* Splice adjacent side walls to eliminate T-junctions */
        uint32_t mid[10];
        uint32_t mid_n = N - 1u;
        int rc = ZC_GEO_OK;
        for (uint32_t i = 0u; i < mid_n; i++) mid[i] = grid[0][i + 1u];
        rc = zc_geo_splice_edge(m, c1, c0, mid, mid_n, scratch);
        if (rc != ZC_GEO_OK) return rc;

        for (uint32_t j = 0u; j < mid_n; j++) mid[j] = grid[j + 1u][N];
        rc = zc_geo_splice_edge(m, c2, c1, mid, mid_n, scratch);
        if (rc != ZC_GEO_OK) return rc;

        for (uint32_t i = 0u; i < mid_n; i++) mid[i] = grid[N][N - 1u - i];
        rc = zc_geo_splice_edge(m, c3, c2, mid, mid_n, scratch);
        if (rc != ZC_GEO_OK) return rc;

        for (uint32_t j = 0u; j < mid_n; j++) mid[j] = grid[N - 1u - j][0];
        rc = zc_geo_splice_edge(m, c0, c3, mid, mid_n, scratch);
        if (rc != ZC_GEO_OK) return rc;

        /* Remove original quad face */
        size_t saved = scratch->used_bytes;
        uint8_t *rm = zc_eng_arena_carve(scratch, ZC_GEO_MAX_FACES, 16u);
        if (rm == NULL) return ZC_GEO_ERR_CAPACITY;
        memset(rm, 0, m->face_count);
        rm[target_f] = 1u;
        rc = zc_geo_compact_faces(m, rm, scratch);
        scratch->used_bytes = saved;
        if (rc != ZC_GEO_OK) return rc;

        /* Deselect existing faces */
        for (uint32_t f = 0u; f < m->face_count; f++) m->faces[f].selected = 0u;

        /* Emit NxN grid quads, selecting disjoint perimeter merlons */
        for (uint32_t j = 0u; j < N; j++) {
            for (uint32_t i = 0u; i < N; i++) {
                bool on_perim = (i == 0u || i == N - 1u || j == 0u || j == N - 1u);
                bool is_merlon = on_perim && ((i & 1u) == 0u) && ((j & 1u) == 0u);
                uint32_t q[4] = { grid[j][i], grid[j][i + 1u], grid[j + 1u][i + 1u], grid[j + 1u][i] };
                rc = zc_geo_add_face(m, q, 4u, orig_tag, is_merlon ? 1u : 0u);
                if (rc != ZC_GEO_OK) return rc;
            }
        }
        return zc_geo_op_extrude(m, height, 1.0f, scratch);
    }

    if (sel_cnt == 1u && deg >= 3u) {
        /* N-gon crenellation (e.g. cylinder top cap): inset parapet ring + disjoint merlons */
        uint32_t outer[ZC_GEO_MAX_FACE_DEG];
        uint32_t inner[ZC_GEO_MAX_FACE_DEG];
        uint8_t orig_tag = face->tag;
        for (uint32_t i = 0u; i < deg; i++) {
            outer[i] = m->indices[face->offset + i];
        }
        ZcGeoVec3 centroid = zc_geo_face_centroid(m, target_f);
        for (uint32_t i = 0u; i < deg; i++) {
            ZcGeoVec3 p = m->verts[outer[i]];
            ZcGeoVec3 np = zc_geo_v3_add(centroid, zc_geo_v3_scale(zc_geo_v3_sub(p, centroid), 0.72f));
            int rc = zc_geo_add_vert(m, np, &inner[i]);
            if (rc != ZC_GEO_OK) return rc;
        }

        size_t saved = scratch->used_bytes;
        uint8_t *rm = zc_eng_arena_carve(scratch, ZC_GEO_MAX_FACES, 16u);
        if (rm == NULL) return ZC_GEO_ERR_CAPACITY;
        memset(rm, 0, m->face_count);
        rm[target_f] = 1u;
        int rc = zc_geo_compact_faces(m, rm, scratch);
        scratch->used_bytes = saved;
        if (rc != ZC_GEO_OK) return rc;

        for (uint32_t f = 0u; f < m->face_count; f++) m->faces[f].selected = 0u;

        /* Inner cap */
        rc = zc_geo_add_face(m, inner, deg, orig_tag, 0u);
        if (rc != ZC_GEO_OK) return rc;

        /* Choose disjoint stride so adjacent merlons never share vertices */
        uint32_t max_merlons = deg / 2u;
        if (max_merlons < 1u) max_merlons = 1u;
        uint32_t want = count;
        if (want < 1u) want = max_merlons;
        if (want > max_merlons) want = max_merlons;
        uint32_t stride = deg / want;
        if (stride < 2u) stride = 2u;

        uint32_t emitted = 0u;
        for (uint32_t i = 0u; i < deg; i++) {
            uint32_t next = (i + 1u) % deg;
            uint8_t is_merlon = 0u;
            if (emitted < want && (i % stride == 0u) && (i + 1u < deg || (deg % stride == 0u))) {
                is_merlon = 1u;
                emitted++;
            }
            uint32_t q[4] = { outer[i], outer[next], inner[next], inner[i] };
            rc = zc_geo_add_face(m, q, 4u, orig_tag, is_merlon);
            if (rc != ZC_GEO_OK) return rc;
        }
        return zc_geo_op_extrude(m, height, 1.0f, scratch);
    }

    /* Fallback for multiple selected faces: extrude them cleanly */
    return zc_geo_op_extrude(m, height, 1.0f, scratch);
}

static inline int zc_geo_op_mirror_x(ZcGeoMesh *m, ZcEngArena *scratch) {
    if (m == NULL || scratch == NULL || m->vert_count == 0u) {
        return ZC_GEO_ERR_ARG;
    }
    ZcGeoBBox bb = zc_geo_compute_bbox(m);
    const float eps = 1e-4f;

    /* If mesh straddles X=0, reflect cleanly across X=0 without overlapping duplicates */
    if (bb.min.x < -eps && bb.max.x > eps) {
        for (uint32_t i = 0u; i < m->vert_count; i++) {
            m->verts[i].x = -m->verts[i].x;
        }
        for (uint32_t f = 0u; f < m->face_count; f++) {
            ZcGeoFace *face = &m->faces[f];
            for (uint32_t j = 0u; j < face->count / 2u; j++) {
                uint32_t tmp = m->indices[face->offset + j];
                m->indices[face->offset + j] = m->indices[face->offset + (face->count - 1u - j)];
                m->indices[face->offset + (face->count - 1u - j)] = tmp;
            }
        }
        return ZC_GEO_OK;
    }

    /* Mesh lies on one side of X=0: duplicate mirrored half, weld seam, drop seam faces */
    size_t saved = scratch->used_bytes;
    uint32_t *mvert = (uint32_t *)zc_eng_arena_carve(
        scratch, ZC_GEO_MAX_VERTS * sizeof(uint32_t), ZC_ENG_ARENA_ALIGN);
    uint8_t *rm = zc_eng_arena_carve(scratch, ZC_GEO_MAX_FACES, 16u);
    if (mvert == NULL || rm == NULL) {
        scratch->used_bytes = saved;
        return ZC_GEO_ERR_CAPACITY;
    }

    uint32_t orig_vcount = m->vert_count;
    uint32_t orig_fcount = m->face_count;
    memset(rm, 0, orig_fcount);

    for (uint32_t i = 0u; i < orig_vcount; i++) {
        if (fabsf(m->verts[i].x) <= eps) {
            m->verts[i].x = 0.0f;
            mvert[i] = i;
        } else {
            uint32_t id = 0u;
            int rc = zc_geo_add_vert(m, zc_geo_v3(-m->verts[i].x, m->verts[i].y, m->verts[i].z), &id);
            if (rc != ZC_GEO_OK) {
                scratch->used_bytes = saved;
                return rc;
            }
            mvert[i] = id;
        }
    }

    for (uint32_t f = 0u; f < orig_fcount; f++) {
        const ZcGeoFace *face = &m->faces[f];
        bool all_seam = true;
        for (uint32_t j = 0u; j < face->count; j++) {
            if (mvert[m->indices[face->offset + j]] != m->indices[face->offset + j]) {
                all_seam = false;
                break;
            }
        }
        if (all_seam) {
            rm[f] = 1u;
            continue;
        }
        uint32_t rev[ZC_GEO_MAX_FACE_DEG];
        for (uint32_t j = 0u; j < face->count; j++) {
            rev[j] = mvert[m->indices[face->offset + (face->count - 1u - j)]];
        }
        int rc = zc_geo_add_face(m, rev, face->count, face->tag, face->selected);
        if (rc != ZC_GEO_OK) {
            scratch->used_bytes = saved;
            return rc;
        }
    }

    /* Drop any original seam faces */
    bool any_rm = false;
    for (uint32_t f = 0u; f < orig_fcount; f++) {
        if (rm[f] != 0u) { any_rm = true; break; }
    }
    int rc = ZC_GEO_OK;
    if (any_rm) {
        uint8_t *full_rm = zc_eng_arena_carve(scratch, m->face_count, 16u);
        if (full_rm == NULL) {
            scratch->used_bytes = saved;
            return ZC_GEO_ERR_CAPACITY;
        }
        memset(full_rm, 0, m->face_count);
        memcpy(full_rm, rm, orig_fcount);
        rc = zc_geo_compact_faces(m, full_rm, scratch);
    }
    scratch->used_bytes = saved;
    return rc;
}

/* ---- Triangulation (box-projected UVs, crisp per-face flat normals) ---- */

static inline int zc_geo_triangulate(const ZcGeoMesh *m, ZcGeoTriMesh *out) {
    if (m == NULL || out == NULL) {
        return ZC_GEO_ERR_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->bbox = zc_geo_compute_bbox(m);

    for (uint32_t f = 0u; f < m->face_count; f++) {
        const ZcGeoFace *face = &m->faces[f];
        ZcGeoVec3 n = zc_geo_face_normal(m, f);
        float ax = fabsf(n.x), ay = fabsf(n.y), az = fabsf(n.z);

        /* Helper projection per dominant axis */
        if (face->count <= 4u) {
            uint32_t base = out->vert_count;
            if (base + face->count > ZC_GEO_MAX_RENDER_VERTS) {
                return ZC_GEO_ERR_CAPACITY;
            }
            for (uint32_t j = 0u; j < face->count; j++) {
                ZcGeoVec3 p = m->verts[m->indices[face->offset + j]];
                out->pos[base + j] = p;
                out->norm[base + j] = n;
                ZcGeoVec2 uv;
                if (ay >= ax && ay >= az) {
                    uv.u = p.x; uv.v = p.z;
                } else if (ax >= ay && ax >= az) {
                    uv.u = p.z; uv.v = p.y;
                } else {
                    uv.u = p.x; uv.v = p.y;
                }
                out->uv[base + j] = uv;
            }
            out->vert_count += face->count;

            if (face->count == 3u) {
                if (out->tri_count >= ZC_GEO_MAX_TRIS) return ZC_GEO_ERR_CAPACITY;
                uint32_t t = out->tri_count++;
                out->indices[t * 3u + 0u] = base + 0u;
                out->indices[t * 3u + 1u] = base + 1u;
                out->indices[t * 3u + 2u] = base + 2u;
            } else {
                if (out->tri_count + 2u > ZC_GEO_MAX_TRIS) return ZC_GEO_ERR_CAPACITY;
                uint32_t t0 = out->tri_count++;
                out->indices[t0 * 3u + 0u] = base + 0u;
                out->indices[t0 * 3u + 1u] = base + 1u;
                out->indices[t0 * 3u + 2u] = base + 2u;
                uint32_t t1 = out->tri_count++;
                out->indices[t1 * 3u + 0u] = base + 0u;
                out->indices[t1 * 3u + 1u] = base + 2u;
                out->indices[t1 * 3u + 2u] = base + 3u;
            }
        } else {
            /* Centroid fan: guarantees zero degenerate tris even with collinear split edges */
            uint32_t base = out->vert_count;
            uint32_t need_v = face->count + 1u;
            if (base + need_v > ZC_GEO_MAX_RENDER_VERTS ||
                out->tri_count + face->count > ZC_GEO_MAX_TRIS) {
                return ZC_GEO_ERR_CAPACITY;
            }
            ZcGeoVec3 c = zc_geo_face_centroid(m, f);
            out->pos[base] = c;
            out->norm[base] = n;
            if (ay >= ax && ay >= az) { out->uv[base].u = c.x; out->uv[base].v = c.z; }
            else if (ax >= ay && ax >= az) { out->uv[base].u = c.z; out->uv[base].v = c.y; }
            else { out->uv[base].u = c.x; out->uv[base].v = c.y; }

            for (uint32_t j = 0u; j < face->count; j++) {
                ZcGeoVec3 p = m->verts[m->indices[face->offset + j]];
                out->pos[base + 1u + j] = p;
                out->norm[base + 1u + j] = n;
                if (ay >= ax && ay >= az) {
                    out->uv[base + 1u + j].u = p.x; out->uv[base + 1u + j].v = p.z;
                } else if (ax >= ay && ax >= az) {
                    out->uv[base + 1u + j].u = p.z; out->uv[base + 1u + j].v = p.y;
                } else {
                    out->uv[base + 1u + j].u = p.x; out->uv[base + 1u + j].v = p.y;
                }
            }
            out->vert_count += need_v;

            for (uint32_t j = 0u; j < face->count; j++) {
                uint32_t next = (j + 1u) % face->count;
                uint32_t t = out->tri_count++;
                out->indices[t * 3u + 0u] = base;
                out->indices[t * 3u + 1u] = base + 1u + j;
                out->indices[t * 3u + 2u] = base + 1u + next;
            }
        }
    }
    return ZC_GEO_OK;
}

/* ---- Watertight / 2-Manifold Verifier ---- */

static inline uint32_t zc_geo_weld_vert(ZcGeoVertWeldEntry *tbl, uint32_t *next_id,
                                        ZcGeoVec3 p) {
    /* Quantize to 1e-4 units for robust welding of flat-shaded split vertices */
    double sx = (double)p.x * 10000.0;
    double sy = (double)p.y * 10000.0;
    double sz = (double)p.z * 10000.0;
    int32_t qx = (int32_t)(sx >= 0.0 ? sx + 0.5 : sx - 0.5);
    int32_t qy = (int32_t)(sy >= 0.0 ? sy + 0.5 : sy - 0.5);
    int32_t qz = (int32_t)(sz >= 0.0 ? sz + 0.5 : sz - 0.5);

    uint32_t mask = ZC_GEO_VERT_HASH_CAP - 1u;
    uint32_t slot = zc_geo_hash_i32_triple(qx, qy, qz) & mask;
    for (uint32_t probe = 0u; probe < ZC_GEO_VERT_HASH_CAP; probe++) {
        uint32_t idx = (slot + probe) & mask;
        if (tbl[idx].used == 0u) {
            uint32_t id = (*next_id)++;
            tbl[idx].qx = qx;
            tbl[idx].qy = qy;
            tbl[idx].qz = qz;
            tbl[idx].id = id;
            tbl[idx].used = 1u;
            return id;
        }
        if (tbl[idx].qx == qx && tbl[idx].qy == qy && tbl[idx].qz == qz) {
            return tbl[idx].id;
        }
    }
    return UINT32_MAX;
}

static inline void zc_geo_edge_count_add(ZcGeoEdgeEntry *tbl, uint32_t u, uint32_t v) {
    uint32_t a = u < v ? u : v;
    uint32_t b = u < v ? v : u;
    bool is_fwd = (u < v);
    uint32_t mask = ZC_GEO_EDGE_HASH_CAP - 1u;
    uint32_t slot = zc_geo_hash_u32_pair(a, b) & mask;
    for (uint32_t probe = 0u; probe < ZC_GEO_EDGE_HASH_CAP; probe++) {
        uint32_t idx = (slot + probe) & mask;
        if (tbl[idx].used == 0u) {
            tbl[idx].a = a;
            tbl[idx].b = b;
            tbl[idx].fwd = is_fwd ? 1u : 0u;
            tbl[idx].rev = is_fwd ? 0u : 1u;
            tbl[idx].used = 1u;
            return;
        }
        if (tbl[idx].a == a && tbl[idx].b == b) {
            if (is_fwd) tbl[idx].fwd++;
            else tbl[idx].rev++;
            return;
        }
    }
}

static inline int zc_geo_verify_trimesh(const ZcGeoTriMesh *tm, uint32_t topo_verts,
                                        uint32_t face_count, ZcEngArena *scratch,
                                        ZcGeoVerifyReport *out) {
    if (tm == NULL || scratch == NULL || out == NULL) {
        return ZC_GEO_ERR_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->topo_vert_count = topo_verts;
    out->face_count = face_count;
    out->render_vert_count = tm->vert_count;
    out->tri_count = tm->tri_count;
    out->bbox = tm->bbox;

    size_t saved = scratch->used_bytes;
    ZcGeoVertWeldEntry *vtbl = (ZcGeoVertWeldEntry *)zc_eng_arena_carve(
        scratch, ZC_GEO_VERT_HASH_CAP * sizeof(ZcGeoVertWeldEntry), ZC_ENG_ARENA_ALIGN);
    ZcGeoEdgeEntry *etbl = (ZcGeoEdgeEntry *)zc_eng_arena_carve(
        scratch, ZC_GEO_EDGE_HASH_CAP * sizeof(ZcGeoEdgeEntry), ZC_ENG_ARENA_ALIGN);
    uint32_t *wids = (uint32_t *)zc_eng_arena_carve(
        scratch, ZC_GEO_MAX_RENDER_VERTS * sizeof(uint32_t), ZC_ENG_ARENA_ALIGN);
    if (vtbl == NULL || etbl == NULL || wids == NULL) {
        scratch->used_bytes = saved;
        return ZC_GEO_ERR_CAPACITY;
    }
    memset(vtbl, 0, ZC_GEO_VERT_HASH_CAP * sizeof(ZcGeoVertWeldEntry));
    memset(etbl, 0, ZC_GEO_EDGE_HASH_CAP * sizeof(ZcGeoEdgeEntry));

    uint32_t next_wid = 0u;
    for (uint32_t i = 0u; i < tm->vert_count; i++) {
        if (!zc_geo_v3_finite(tm->pos[i]) || !zc_geo_v3_finite(tm->norm[i])) {
            out->non_finite_verts++;
            wids[i] = UINT32_MAX;
        } else {
            wids[i] = zc_geo_weld_vert(vtbl, &next_wid, tm->pos[i]);
        }
    }
    out->welded_vert_count = next_wid;

    double vol_acc = 0.0;
    double area_acc = 0.0;
    for (uint32_t t = 0u; t < tm->tri_count; t++) {
        uint32_t i0 = tm->indices[t * 3u + 0u];
        uint32_t i1 = tm->indices[t * 3u + 1u];
        uint32_t i2 = tm->indices[t * 3u + 2u];
        ZcGeoVec3 p0 = tm->pos[i0];
        ZcGeoVec3 p1 = tm->pos[i1];
        ZcGeoVec3 p2 = tm->pos[i2];
        ZcGeoVec3 e1 = zc_geo_v3_sub(p1, p0);
        ZcGeoVec3 e2 = zc_geo_v3_sub(p2, p0);
        ZcGeoVec3 cr = zc_geo_v3_cross(e1, e2);
        float len = zc_geo_v3_len(cr);
        if (len <= 1e-7f || !isfinite(len)) {
            out->degenerate_tris++;
        } else {
            area_acc += 0.5 * (double)len;
        }
        ZcGeoVec3 p1xp2 = zc_geo_v3_cross(p1, p2);
        vol_acc += (double)zc_geo_v3_dot(p0, p1xp2) / 6.0;

        uint32_t w0 = wids[i0], w1 = wids[i1], w2 = wids[i2];
        if (w0 != UINT32_MAX && w1 != UINT32_MAX && w2 != UINT32_MAX) {
            if (w0 == w1 || w1 == w2 || w2 == w0) {
                out->degenerate_tris++;
            } else {
                zc_geo_edge_count_add(etbl, w0, w1);
                zc_geo_edge_count_add(etbl, w1, w2);
                zc_geo_edge_count_add(etbl, w2, w0);
            }
        }
    }

    for (uint32_t i = 0u; i < ZC_GEO_EDGE_HASH_CAP; i++) {
        if (etbl[i].used == 0u) continue;
        out->unique_edge_count++;
        uint32_t total = etbl[i].fwd + etbl[i].rev;
        if (total == 1u) {
            out->open_edges++;
        } else if (total > 2u) {
            out->non_manifold_edges++;
        } else if (etbl[i].fwd != 1u || etbl[i].rev != 1u) {
            out->winding_errors++;
        }
    }

    out->surface_area = (float)area_acc;
    out->signed_volume = (float)vol_acc;
    out->euler_characteristic = (int32_t)out->welded_vert_count
                              - (int32_t)out->unique_edge_count
                              + (int32_t)out->tri_count;
    out->is_watertight = (out->tri_count > 0u &&
                          out->non_finite_verts == 0u &&
                          out->open_edges == 0u &&
                          out->non_manifold_edges == 0u);
    out->is_manifold = (out->is_watertight &&
                        out->winding_errors == 0u &&
                        out->degenerate_tris == 0u);

    scratch->used_bytes = saved;
    return ZC_GEO_OK;
}

static inline int zc_geo_verify_mesh(const ZcGeoMesh *m, ZcEngArena *scratch,
                                     ZcGeoVerifyReport *out) {
    if (m == NULL || scratch == NULL || out == NULL) {
        return ZC_GEO_ERR_ARG;
    }
    size_t saved = scratch->used_bytes;
    ZcGeoTriMesh *tm = zc_geo_trimesh_alloc(scratch);
    if (tm == NULL) {
        return ZC_GEO_ERR_CAPACITY;
    }
    int rc = zc_geo_triangulate(m, tm);
    if (rc == ZC_GEO_OK) {
        rc = zc_geo_verify_trimesh(tm, m->vert_count, m->face_count, scratch, out);
    }
    scratch->used_bytes = saved;
    return rc;
}

static inline int zc_geo_report_to_json(const ZcGeoVerifyReport *r, char *buf, size_t cap) {
    if (r == NULL || buf == NULL || cap == 0u) {
        return ZC_GEO_ERR_ARG;
    }
    int n = snprintf(buf, cap,
                     "{\"watertight\":%s,\"manifold\":%s,"
                     "\"topo_vertices\":%u,\"faces\":%u,"
                     "\"render_vertices\":%u,\"tris\":%u,"
                     "\"welded_vertices\":%u,\"unique_edges\":%u,"
                     "\"open_edges\":%u,\"non_manifold_edges\":%u,"
                     "\"winding_errors\":%u,\"degenerate_tris\":%u,"
                     "\"non_finite_verts\":%u,\"euler\":%d,"
                     "\"surface_area\":%.4f,\"signed_volume\":%.4f,"
                     "\"bbox\":{\"min\":[%.4f,%.4f,%.4f],\"max\":[%.4f,%.4f,%.4f]}}",
                     r->is_watertight ? "true" : "false",
                     r->is_manifold ? "true" : "false",
                     r->topo_vert_count, r->face_count,
                     r->render_vert_count, r->tri_count,
                     r->welded_vert_count, r->unique_edge_count,
                     r->open_edges, r->non_manifold_edges,
                     r->winding_errors, r->degenerate_tris,
                     r->non_finite_verts, r->euler_characteristic,
                     (double)r->surface_area, (double)r->signed_volume,
                     (double)r->bbox.min.x, (double)r->bbox.min.y, (double)r->bbox.min.z,
                     (double)r->bbox.max.x, (double)r->bbox.max.y, (double)r->bbox.max.z);
    if (n < 0 || (size_t)n >= cap) {
        return ZC_GEO_ERR_OVERFLOW;
    }
    return ZC_GEO_OK;
}

/* ---- JSON string escaper ---- */

static inline size_t zc_geo_json_escape(const char *src, char *dst, size_t cap) {
    size_t j = 0u;
    if (cap == 0u) return 0u;
    for (size_t i = 0u; src[i] != '\0'; i++) {
        char c = src[i];
        if (c == '"' || c == '\\') {
            if (j + 2u >= cap) break;
            dst[j++] = '\\';
            dst[j++] = c;
        } else if (c == '\n') {
            if (j + 2u >= cap) break;
            dst[j++] = '\\';
            dst[j++] = 'n';
        } else if (c == '\r') {
            if (j + 2u >= cap) break;
            dst[j++] = '\\';
            dst[j++] = 'r';
        } else if (c == '\t') {
            if (j + 2u >= cap) break;
            dst[j++] = '\\';
            dst[j++] = 't';
        } else if ((unsigned char)c >= 0x20u) {
            if (j + 1u >= cap) break;
            dst[j++] = c;
        }
    }
    dst[j] = '\0';
    return j;
}

/* ---- Rerun-style Timeline JSONL Exporter ---- */

static inline int zc_geo_timeline_append_jsonl(FILE *fp, const ZcGeoTimelineEvent *ev) {
    if (fp == NULL || ev == NULL) {
        return ZC_GEO_ERR_ARG;
    }
    char ent_esc[140];
    char op_esc[140];
    zc_geo_json_escape(ev->entity_path, ent_esc, sizeof(ent_esc));
    zc_geo_json_escape(ev->op_name, op_esc, sizeof(op_esc));
    int n = fprintf(fp,
                    "{\"tick\":%llu,\"time_s\":%.6f,"
                    "\"entity\":\"%s\",\"op\":\"%s\","
                    "\"bbox\":{\"min\":[%.4f,%.4f,%.4f],\"max\":[%.4f,%.4f,%.4f]},"
                    "\"metrics\":{\"vertices\":%u,\"faces\":%u,\"tris\":%u,"
                    "\"open_edges\":%u,\"non_manifold_edges\":%u,\"degenerate_tris\":%u,"
                    "\"surface_area\":%.4f,\"signed_volume\":%.4f,"
                    "\"watertight\":%s,\"manifold\":%s}}\n",
                    (unsigned long long)ev->tick, ev->timestamp_s,
                    ent_esc, op_esc,
                    (double)ev->bbox.min.x, (double)ev->bbox.min.y, (double)ev->bbox.min.z,
                    (double)ev->bbox.max.x, (double)ev->bbox.max.y, (double)ev->bbox.max.z,
                    ev->vertex_count, ev->face_count, ev->tri_count,
                    ev->open_edges, ev->non_manifold_edges, ev->degenerate_tris,
                    (double)ev->surface_area, (double)ev->signed_volume,
                    ev->is_watertight ? "true" : "false",
                    ev->is_manifold ? "true" : "false");
    return n > 0 ? ZC_GEO_OK : ZC_GEO_ERR_IO;
}

static inline int zc_geo_export_timeline_jsonl(const char *path,
                                               const ZcGeoTimelineEvent *events,
                                               size_t count) {
    if (path == NULL || (events == NULL && count > 0u)) {
        return ZC_GEO_ERR_ARG;
    }
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        return ZC_GEO_ERR_IO;
    }
    int rc = ZC_GEO_OK;
    for (size_t i = 0u; i < count; i++) {
        rc = zc_geo_timeline_append_jsonl(fp, &events[i]);
        if (rc != ZC_GEO_OK) break;
    }
    if (fclose(fp) != 0 && rc == ZC_GEO_OK) {
        rc = ZC_GEO_ERR_IO;
    }
    return rc;
}

/* ---- Binary glTF 2.0 (`.glb`) Exporter ---- */

static inline void zc_geo_put_f32_le(uint8_t *dst, float val) {
    uint32_t bits = 0u;
    memcpy(&bits, &val, sizeof(bits));
    zc_eng_put_le32(dst, bits);
}

static inline int zc_geo_export_glb_bytes(const ZcGeoMesh *m,
                                          const char *mesh_name,
                                          const ZcGeoPbrMaterial *mat_in,
                                          ZcEngArena *scratch,
                                          uint8_t *out_buf,
                                          size_t out_cap,
                                          size_t *out_size) {
    if (m == NULL || scratch == NULL || out_buf == NULL || out_size == NULL) {
        return ZC_GEO_ERR_ARG;
    }
    size_t saved = scratch->used_bytes;
    ZcGeoTriMesh *tm = zc_geo_trimesh_alloc(scratch);
    if (tm == NULL) {
        return ZC_GEO_ERR_CAPACITY;
    }
    int rc = zc_geo_triangulate(m, tm);
    if (rc != ZC_GEO_OK || tm->vert_count == 0u || tm->tri_count == 0u) {
        scratch->used_bytes = saved;
        return rc != ZC_GEO_OK ? rc : ZC_GEO_ERR_ARG;
    }

    ZcGeoPbrMaterial mat = (mat_in != NULL) ? *mat_in : zc_geo_default_material();
    const char *mname = (mesh_name != NULL && mesh_name[0] != '\0') ? mesh_name : "ZcGeoMesh";
    char mname_esc[96];
    char matname_esc[96];
    zc_geo_json_escape(mname, mname_esc, sizeof(mname_esc));
    zc_geo_json_escape(mat.name, matname_esc, sizeof(matname_esc));

    uint32_t pos_bytes  = tm->vert_count * 12u;
    uint32_t norm_bytes = tm->vert_count * 12u;
    uint32_t uv_bytes   = tm->vert_count * 8u;
    uint32_t idx_bytes  = tm->tri_count * 3u * 4u;

    uint32_t pos_off  = 0u;
    uint32_t norm_off = pos_off + pos_bytes;
    uint32_t uv_off   = norm_off + norm_bytes;
    uint32_t idx_off  = uv_off + uv_bytes;
    uint32_t bin_raw  = idx_off + idx_bytes;
    uint32_t bin_pad  = (4u - (bin_raw & 3u)) & 3u;
    uint32_t bin_len  = bin_raw + bin_pad;

    char json[2048];
    int jn = 0;
    if (mat.has_emissive) {
        jn = snprintf(json, sizeof(json),
            "{\"asset\":{\"version\":\"2.0\",\"generator\":\"zc_geo_pipe\"},"
            "\"nodes\":[{\"name\":\"%s\",\"mesh\":0}],"
            "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
            "\"materials\":[{\"name\":\"%s\","
            "\"pbrMetallicRoughness\":{\"baseColorFactor\":[%.4f,%.4f,%.4f,%.4f],"
            "\"metallicFactor\":%.4f,\"roughnessFactor\":%.4f},"
            "\"emissiveFactor\":[%.4f,%.4f,%.4f]}],"
            "\"meshes\":[{\"name\":\"%s\",\"primitives\":[{\"attributes\":"
            "{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":0,\"mode\":4}]}],"
            "\"buffers\":[{\"byteLength\":%u}],"
            "\"bufferViews\":["
            "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u,\"target\":34962},"
            "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u,\"target\":34962},"
            "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u,\"target\":34962},"
            "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u,\"target\":34963}],"
            "\"accessors\":["
            "{\"bufferView\":0,\"componentType\":5126,\"count\":%u,\"type\":\"VEC3\","
            "\"min\":[%.5f,%.5f,%.5f],\"max\":[%.5f,%.5f,%.5f]},"
            "{\"bufferView\":1,\"componentType\":5126,\"count\":%u,\"type\":\"VEC3\"},"
            "{\"bufferView\":2,\"componentType\":5126,\"count\":%u,\"type\":\"VEC2\"},"
            "{\"bufferView\":3,\"componentType\":5125,\"count\":%u,\"type\":\"SCALAR\"}]}",
            mname_esc, matname_esc,
            (double)mat.base_color[0], (double)mat.base_color[1],
            (double)mat.base_color[2], (double)mat.base_color[3],
            (double)mat.metallic, (double)mat.roughness,
            (double)mat.emissive[0], (double)mat.emissive[1], (double)mat.emissive[2],
            mname_esc, bin_len,
            pos_off, pos_bytes,
            norm_off, norm_bytes,
            uv_off, uv_bytes,
            idx_off, idx_bytes,
            tm->vert_count,
            (double)tm->bbox.min.x, (double)tm->bbox.min.y, (double)tm->bbox.min.z,
            (double)tm->bbox.max.x, (double)tm->bbox.max.y, (double)tm->bbox.max.z,
            tm->vert_count, tm->vert_count, tm->tri_count * 3u);
    } else {
        jn = snprintf(json, sizeof(json),
            "{\"asset\":{\"version\":\"2.0\",\"generator\":\"zc_geo_pipe\"},"
            "\"nodes\":[{\"name\":\"%s\",\"mesh\":0}],"
            "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
            "\"materials\":[{\"name\":\"%s\","
            "\"pbrMetallicRoughness\":{\"baseColorFactor\":[%.4f,%.4f,%.4f,%.4f],"
            "\"metallicFactor\":%.4f,\"roughnessFactor\":%.4f}}],"
            "\"meshes\":[{\"name\":\"%s\",\"primitives\":[{\"attributes\":"
            "{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":0,\"mode\":4}]}],"
            "\"buffers\":[{\"byteLength\":%u}],"
            "\"bufferViews\":["
            "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u,\"target\":34962},"
            "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u,\"target\":34962},"
            "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u,\"target\":34962},"
            "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u,\"target\":34963}],"
            "\"accessors\":["
            "{\"bufferView\":0,\"componentType\":5126,\"count\":%u,\"type\":\"VEC3\","
            "\"min\":[%.5f,%.5f,%.5f],\"max\":[%.5f,%.5f,%.5f]},"
            "{\"bufferView\":1,\"componentType\":5126,\"count\":%u,\"type\":\"VEC3\"},"
            "{\"bufferView\":2,\"componentType\":5126,\"count\":%u,\"type\":\"VEC2\"},"
            "{\"bufferView\":3,\"componentType\":5125,\"count\":%u,\"type\":\"SCALAR\"}]}",
            mname_esc, matname_esc,
            (double)mat.base_color[0], (double)mat.base_color[1],
            (double)mat.base_color[2], (double)mat.base_color[3],
            (double)mat.metallic, (double)mat.roughness,
            mname_esc, bin_len,
            pos_off, pos_bytes,
            norm_off, norm_bytes,
            uv_off, uv_bytes,
            idx_off, idx_bytes,
            tm->vert_count,
            (double)tm->bbox.min.x, (double)tm->bbox.min.y, (double)tm->bbox.min.z,
            (double)tm->bbox.max.x, (double)tm->bbox.max.y, (double)tm->bbox.max.z,
            tm->vert_count, tm->vert_count, tm->tri_count * 3u);
    }

    if (jn <= 0 || (size_t)jn >= sizeof(json)) {
        scratch->used_bytes = saved;
        return ZC_GEO_ERR_OVERFLOW;
    }

    uint32_t jraw = (uint32_t)jn;
    uint32_t jpad = (4u - (jraw & 3u)) & 3u;
    uint32_t jlen = jraw + jpad;
    size_t total = 12u + 8u + (size_t)jlen + 8u + (size_t)bin_len;
    if (total > out_cap || total > (size_t)UINT32_MAX) {
        scratch->used_bytes = saved;
        return ZC_GEO_ERR_OVERFLOW;
    }

    /* GLB header */
    zc_eng_put_le32(out_buf + 0u, ZC_GLTF_MAGIC);
    zc_eng_put_le32(out_buf + 4u, ZC_GLTF_VERSION);
    zc_eng_put_le32(out_buf + 8u, (uint32_t)total);

    /* JSON chunk (space-padded to 4-byte boundary) */
    zc_eng_put_le32(out_buf + 12u, jlen);
    zc_eng_put_le32(out_buf + 16u, ZC_GLTF_CHUNK_JSON);
    memcpy(out_buf + 20u, json, jraw);
    for (uint32_t i = 0u; i < jpad; i++) {
        out_buf[20u + jraw + i] = ' ';
    }

    /* BIN chunk (zero-padded to 4-byte boundary) */
    size_t boff = 20u + (size_t)jlen;
    zc_eng_put_le32(out_buf + boff, bin_len);
    zc_eng_put_le32(out_buf + boff + 4u, ZC_GLTF_CHUNK_BIN);
    uint8_t *bin = out_buf + boff + 8u;

    for (uint32_t i = 0u; i < tm->vert_count; i++) {
        zc_geo_put_f32_le(bin + pos_off + i * 12u + 0u, tm->pos[i].x);
        zc_geo_put_f32_le(bin + pos_off + i * 12u + 4u, tm->pos[i].y);
        zc_geo_put_f32_le(bin + pos_off + i * 12u + 8u, tm->pos[i].z);

        zc_geo_put_f32_le(bin + norm_off + i * 12u + 0u, tm->norm[i].x);
        zc_geo_put_f32_le(bin + norm_off + i * 12u + 4u, tm->norm[i].y);
        zc_geo_put_f32_le(bin + norm_off + i * 12u + 8u, tm->norm[i].z);

        zc_geo_put_f32_le(bin + uv_off + i * 8u + 0u, tm->uv[i].u);
        zc_geo_put_f32_le(bin + uv_off + i * 8u + 4u, tm->uv[i].v);
    }
    for (uint32_t i = 0u; i < tm->tri_count * 3u; i++) {
        zc_eng_put_le32(bin + idx_off + i * 4u, tm->indices[i]);
    }
    for (uint32_t i = 0u; i < bin_pad; i++) {
        bin[bin_raw + i] = 0u;
    }

    *out_size = total;
    scratch->used_bytes = saved;
    return ZC_GEO_OK;
}

static inline int zc_geo_export_glb_file(const ZcGeoMesh *m,
                                         const char *path,
                                         const char *mesh_name,
                                         const ZcGeoPbrMaterial *mat,
                                         ZcEngArena *scratch,
                                         size_t *out_size) {
    if (m == NULL || path == NULL || scratch == NULL) {
        return ZC_GEO_ERR_ARG;
    }
    size_t saved = scratch->used_bytes;
    const size_t cap = 2u * 1024u * 1024u;
    uint8_t *buf = zc_eng_arena_carve(scratch, cap, ZC_ENG_ARENA_ALIGN);
    if (buf == NULL) {
        return ZC_GEO_ERR_CAPACITY;
    }
    size_t sz = 0u;
    int rc = zc_geo_export_glb_bytes(m, mesh_name, mat, scratch, buf, cap, &sz);
    if (rc == ZC_GEO_OK) {
        FILE *fp = fopen(path, "wb");
        if (fp == NULL) {
            rc = ZC_GEO_ERR_IO;
        } else {
            if (fwrite(buf, 1u, sz, fp) != sz) {
                rc = ZC_GEO_ERR_IO;
            }
            if (fclose(fp) != 0 && rc == ZC_GEO_OK) {
                rc = ZC_GEO_ERR_IO;
            }
        }
    }
    if (out_size != NULL) {
        *out_size = (rc == ZC_GEO_OK) ? sz : 0u;
    }
    scratch->used_bytes = saved;
    return rc;
}

/* ---- Declarative Pipe Mini-Language Parser & Evaluator ---- */

static inline bool zc_geo_is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static inline bool zc_geo_is_ident_char(char c) {
    return (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') ||
           c == '_';
}

static inline bool zc_geo_str_eq_ci(const char *a, const char *b) {
    while (*a != '\0' && *b != '\0') {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (ca != cb) return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static inline const char *zc_geo_skip_ws(const char *p, const char *end) {
    while (p < end && zc_geo_is_ws(*p)) p++;
    return p;
}

static inline bool zc_geo_parse_f32(const char **pp, const char *end, float *out) {
    const char *p = zc_geo_skip_ws(*pp, end);
    if (p >= end) return false;
    bool neg = false;
    if (*p == '-') { neg = true; p++; }
    else if (*p == '+') { p++; }

    double val = 0.0;
    bool has_digit = false;
    while (p < end && *p >= '0' && *p <= '9') {
        val = val * 10.0 + (double)(*p - '0');
        has_digit = true;
        p++;
    }
    if (p < end && *p == '.') {
        p++;
        double frac = 0.1;
        while (p < end && *p >= '0' && *p <= '9') {
            val += (double)(*p - '0') * frac;
            frac *= 0.1;
            has_digit = true;
            p++;
        }
    }
    if (!has_digit) return false;
    if (neg) val = -val;
    *out = (float)val;
    *pp = p;
    return isfinite(*out);
}

static inline bool zc_geo_parse_args(const char *arg_start, const char *arg_end,
                                     float *args, uint32_t max_args, uint32_t *out_count) {
    const char *p = zc_geo_skip_ws(arg_start, arg_end);
    uint32_t count = 0u;
    if (p >= arg_end) {
        *out_count = 0u;
        return true;
    }
    while (p < arg_end) {
        if (count >= max_args) return false;
        if (!zc_geo_parse_f32(&p, arg_end, &args[count])) return false;
        count++;
        p = zc_geo_skip_ws(p, arg_end);
        if (p >= arg_end) break;
        if (*p != ',') return false;
        p++;
    }
    *out_count = count;
    return true;
}

static inline int zc_geo_parse_selector_name(const char *name, uint32_t *out_sel) {
    if (zc_geo_str_eq_ci(name, "all"))         { *out_sel = ZC_GEO_SEL_ALL;    return ZC_GEO_OK; }
    if (zc_geo_str_eq_ci(name, "top_face"))    { *out_sel = ZC_GEO_SEL_TOP;    return ZC_GEO_OK; }
    if (zc_geo_str_eq_ci(name, "bottom_face")) { *out_sel = ZC_GEO_SEL_BOTTOM; return ZC_GEO_OK; }
    if (zc_geo_str_eq_ci(name, "side_faces"))  { *out_sel = ZC_GEO_SEL_SIDE;   return ZC_GEO_OK; }
    return ZC_GEO_ERR_SYNTAX;
}

static inline int zc_geo_eval_pipe_traced(const char *pipe_src,
                                          ZcGeoMesh *mesh,
                                          ZcEngArena *scratch,
                                          const char *entity_path,
                                          ZcGeoTimelineEvent *events,
                                          size_t events_cap,
                                          size_t *out_event_count,
                                          char *err_buf,
                                          size_t err_cap) {
    if (pipe_src == NULL || mesh == NULL || scratch == NULL) {
        zc_geo_set_err(err_buf, err_cap, "null argument");
        return ZC_GEO_ERR_ARG;
    }
    if (err_buf != NULL && err_cap > 0u) err_buf[0] = '\0';
    if (out_event_count != NULL) *out_event_count = 0u;

    zc_geo_mesh_reset(mesh);
    const char *p = pipe_src;
    const char *end = pipe_src + strlen(pipe_src);
    bool has_prim = false;
    uint64_t tick = 0u;
    size_t ev_n = 0u;
    const char *ent = (entity_path != NULL && entity_path[0] != '\0') ? entity_path : "scene/asset";

    while (p < end) {
        p = zc_geo_skip_ws(p, end);
        if (p >= end) break;
        if (*p == '|') { p++; continue; }

        /* Find end of stage (next '|') */
        const char *stage_start = p;
        const char *stage_end = p;
        while (stage_end < end && *stage_end != '|' && *stage_end != ';') {
            stage_end++;
        }
        const char *trimmed_end = stage_end;
        while (trimmed_end > stage_start && zc_geo_is_ws(trimmed_end[-1])) {
            trimmed_end--;
        }

        /* Extract stage label for timeline */
        char op_label[64];
        size_t slen = (size_t)(trimmed_end - stage_start);
        if (slen >= sizeof(op_label)) slen = sizeof(op_label) - 1u;
        memcpy(op_label, stage_start, slen);
        op_label[slen] = '\0';

        /* Parse command identifier */
        const char *q = zc_geo_skip_ws(stage_start, trimmed_end);
        char cmd[48];
        size_t clen = 0u;
        while (q < trimmed_end && zc_geo_is_ident_char(*q)) {
            if (clen + 1u < sizeof(cmd)) cmd[clen++] = *q;
            q++;
        }
        cmd[clen] = '\0';
        if (clen == 0u) {
            zc_geo_set_err(err_buf, err_cap, "empty pipe stage");
            return ZC_GEO_ERR_SYNTAX;
        }
        q = zc_geo_skip_ws(q, trimmed_end);

        /* Optional parenthesized arguments */
        float args[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        uint32_t nargs = 0u;
        bool has_parens = false;
        if (q < trimmed_end && *q == '(') {
            has_parens = true;
            const char *lp = q + 1;
            const char *rp = lp;
            while (rp < trimmed_end && *rp != ')') rp++;
            if (rp >= trimmed_end || *rp != ')') {
                zc_geo_set_err(err_buf, err_cap, "missing ')'");
                return ZC_GEO_ERR_SYNTAX;
            }
            if (!zc_geo_parse_args(lp, rp, args, 4u, &nargs)) {
                zc_geo_set_err(err_buf, err_cap, "invalid numeric argument");
                return ZC_GEO_ERR_SYNTAX;
            }
            q = zc_geo_skip_ws(rp + 1, trimmed_end);
            if (q != trimmed_end) {
                zc_geo_set_err(err_buf, err_cap, "trailing characters after ')'");
                return ZC_GEO_ERR_SYNTAX;
            }
        }

        int rc = ZC_GEO_OK;
        uint32_t sel_id = 0u;

        if (zc_geo_str_eq_ci(cmd, "box")) {
            if (nargs == 1u) {
                rc = zc_geo_prim_box(mesh, args[0], args[0], args[0]);
            } else if (nargs == 3u) {
                rc = zc_geo_prim_box(mesh, args[0], args[1], args[2]);
            } else {
                zc_geo_set_err(err_buf, err_cap, "box expects 1 or 3 args");
                return ZC_GEO_ERR_SYNTAX;
            }
            has_prim = (rc == ZC_GEO_OK);
        } else if (zc_geo_str_eq_ci(cmd, "cylinder")) {
            if (nargs == 2u) {
                rc = zc_geo_prim_cylinder(mesh, args[0], args[1], 12u);
            } else if (nargs == 3u && args[2] >= 3.0f) {
                rc = zc_geo_prim_cylinder(mesh, args[0], args[1], (uint32_t)(args[2] + 0.5f));
            } else {
                zc_geo_set_err(err_buf, err_cap, "cylinder expects (r, h[, segs])");
                return ZC_GEO_ERR_SYNTAX;
            }
            has_prim = (rc == ZC_GEO_OK);
        } else if (zc_geo_str_eq_ci(cmd, "cone")) {
            if (nargs == 2u) {
                rc = zc_geo_prim_cone(mesh, args[0], args[1], 12u);
            } else if (nargs == 3u && args[2] >= 3.0f) {
                rc = zc_geo_prim_cone(mesh, args[0], args[1], (uint32_t)(args[2] + 0.5f));
            } else {
                zc_geo_set_err(err_buf, err_cap, "cone expects (r, h[, segs])");
                return ZC_GEO_ERR_SYNTAX;
            }
            has_prim = (rc == ZC_GEO_OK);
        } else if (zc_geo_str_eq_ci(cmd, "select")) {
            if (!has_prim || has_parens) {
                zc_geo_set_err(err_buf, err_cap, "select requires primitive and selector name");
                return ZC_GEO_ERR_SYNTAX;
            }
            char sname[48];
            size_t sn = 0u;
            while (q < trimmed_end && zc_geo_is_ident_char(*q)) {
                if (sn + 1u < sizeof(sname)) sname[sn++] = *q;
                q++;
            }
            sname[sn] = '\0';
            q = zc_geo_skip_ws(q, trimmed_end);
            if (sn == 0u || q != trimmed_end || zc_geo_parse_selector_name(sname, &sel_id) != ZC_GEO_OK) {
                zc_geo_set_err(err_buf, err_cap, "unknown selector");
                return ZC_GEO_ERR_SYNTAX;
            }
            (void)zc_geo_select(mesh, sel_id);
        } else if (zc_geo_parse_selector_name(cmd, &sel_id) == ZC_GEO_OK && !has_parens && q == trimmed_end) {
            if (!has_prim) {
                zc_geo_set_err(err_buf, err_cap, "selector before primitive");
                return ZC_GEO_ERR_SYNTAX;
            }
            (void)zc_geo_select(mesh, sel_id);
        } else if (zc_geo_str_eq_ci(cmd, "extrude")) {
            if (!has_prim || (nargs != 1u && nargs != 2u)) {
                zc_geo_set_err(err_buf, err_cap, "extrude expects (dist[, scale])");
                return ZC_GEO_ERR_SYNTAX;
            }
            float sc = (nargs == 2u) ? args[1] : 1.0f;
            rc = zc_geo_op_extrude(mesh, args[0], sc, scratch);
        } else if (zc_geo_str_eq_ci(cmd, "taper")) {
            if (!has_prim || nargs != 1u) {
                zc_geo_set_err(err_buf, err_cap, "taper expects (factor)");
                return ZC_GEO_ERR_SYNTAX;
            }
            rc = zc_geo_op_taper(mesh, args[0], scratch);
        } else if (zc_geo_str_eq_ci(cmd, "bevel")) {
            if (!has_prim || nargs != 1u) {
                zc_geo_set_err(err_buf, err_cap, "bevel expects (width)");
                return ZC_GEO_ERR_SYNTAX;
            }
            rc = zc_geo_op_bevel(mesh, args[0], scratch);
        } else if (zc_geo_str_eq_ci(cmd, "crenellate")) {
            if (!has_prim || (nargs != 1u && nargs != 2u)) {
                zc_geo_set_err(err_buf, err_cap, "crenellate expects (count[, height])");
                return ZC_GEO_ERR_SYNTAX;
            }
            uint32_t cnt = args[0] >= 1.0f ? (uint32_t)(args[0] + 0.5f) : 1u;
            float ht = (nargs == 2u) ? args[1] : 0.5f;
            rc = zc_geo_op_crenellate(mesh, cnt, ht, scratch);
        } else if (zc_geo_str_eq_ci(cmd, "translate")) {
            if (!has_prim || nargs != 3u) {
                zc_geo_set_err(err_buf, err_cap, "translate expects (x, y, z)");
                return ZC_GEO_ERR_SYNTAX;
            }
            rc = zc_geo_op_translate(mesh, args[0], args[1], args[2]);
        } else if (zc_geo_str_eq_ci(cmd, "mirror_x")) {
            if (!has_prim || nargs != 0u) {
                zc_geo_set_err(err_buf, err_cap, "mirror_x takes no args");
                return ZC_GEO_ERR_SYNTAX;
            }
            rc = zc_geo_op_mirror_x(mesh, scratch);
        } else {
            zc_geo_set_err(err_buf, err_cap, "unknown pipe command");
            return ZC_GEO_ERR_SYNTAX;
        }

        if (rc != ZC_GEO_OK) {
            zc_geo_set_err(err_buf, err_cap, "pipe operation failed");
            return rc;
        }

        /* Optional per-tick timeline verification snapshot */
        if (events != NULL && ev_n < events_cap) {
            ZcGeoVerifyReport rep;
            if (zc_geo_verify_mesh(mesh, scratch, &rep) == ZC_GEO_OK) {
                ZcGeoTimelineEvent *ev = &events[ev_n++];
                memset(ev, 0, sizeof(*ev));
                ev->tick = tick;
                ev->timestamp_s = (double)tick * 0.0166667;
                size_t el = strlen(ent);
                if (el >= sizeof(ev->entity_path)) el = sizeof(ev->entity_path) - 1u;
                memcpy(ev->entity_path, ent, el);
                ev->entity_path[el] = '\0';
                size_t ol = strlen(op_label);
                if (ol >= sizeof(ev->op_name)) ol = sizeof(ev->op_name) - 1u;
                memcpy(ev->op_name, op_label, ol);
                ev->op_name[ol] = '\0';
                ev->bbox = rep.bbox;
                ev->vertex_count = rep.topo_vert_count;
                ev->face_count = rep.face_count;
                ev->tri_count = rep.tri_count;
                ev->open_edges = rep.open_edges;
                ev->non_manifold_edges = rep.non_manifold_edges;
                ev->degenerate_tris = rep.degenerate_tris;
                ev->surface_area = rep.surface_area;
                ev->signed_volume = rep.signed_volume;
                ev->is_watertight = rep.is_watertight;
                ev->is_manifold = rep.is_manifold;
            }
        }
        tick++;

        p = stage_end;
        if (p < end && (*p == '|' || *p == ';')) p++;
    }

    if (!has_prim) {
        zc_geo_set_err(err_buf, err_cap, "pipe contains no primitive");
        return ZC_GEO_ERR_SYNTAX;
    }
    if (out_event_count != NULL) {
        *out_event_count = ev_n;
    }
    return ZC_GEO_OK;
}

static inline int zc_geo_eval_pipe(const char *pipe_src,
                                   ZcGeoMesh *mesh,
                                   ZcEngArena *scratch,
                                   char *err_buf,
                                   size_t err_cap) {
    return zc_geo_eval_pipe_traced(pipe_src, mesh, scratch, NULL, NULL, 0u, NULL,
                                   err_buf, err_cap);
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_GEO_PIPE_H */
