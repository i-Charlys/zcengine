/*
 * zc_scene_studio.h — ZCEngine Clean-Room Godot + Blender Data Pillars (MIT-Safe)
 *
 * Strictly ISO C11 header-only runtime, ZERO heap allocations, ZERO GPL code:
 *   1. Godot-style `.zcscene` Human & AI Declarative Scene Format (Anti-OOP SoA + Prefabs)
 *      - Clean Git-diffable text parser & serializer + AI JSON export
 *   2. Godot-style Typed Zero-Malloc Signal Bus (`ZcSignalBus`) with AI trace ring
 *   3. Blender F-Curves / Godot AnimationPlayer (`ZcFCurve`) cubic Hermite evaluation
 *   4. Blender Geometry/Shader Node Graph (`ZcNodeGraph`) cycle-checked DAG evaluator
 */

#ifndef ZC_SCENE_STUDIO_H
#define ZC_SCENE_STUDIO_H

#include "zc_eng_arena.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_SCENE_MAX_ENTS   64u
#define ZC_SCENE_MAX_PREFAB 16u
#define ZC_SCENE_MAX_MATS   16u
#define ZC_SCENE_MAX_LIGHTS 8u
#define ZC_SIG_MAX_LISTEN   64u
#define ZC_SIG_TRACE_CAP    128u
#define ZC_FCURVE_MAX_KEYS  16u
#define ZC_NODE_MAX_NODES   32u
#define ZC_NODE_MAX_LINKS   64u

/* =========================================================================
 * 1. Godot-Style `.zcscene` Declarative Scene Format (SoA + Prefabs)
 * ========================================================================= */

typedef struct ZcScenePrefab {
    char name[32];
    char mesh_pipe[128];
    char material[32];
    float scale[3];
} ZcScenePrefab;

typedef struct ZcSceneMatDesc {
    char name[32];
    float base_color[3];
    float metallic;
    float roughness;
    float clearcoat;
    float emission[3];
} ZcSceneMatDesc;

typedef struct ZcSceneEntity {
    char name[32];
    char prefab[32];
    float pos[3];
    float rot_deg[3];
    float scale[3];
    bool visible;
    bool has_physics;
} ZcSceneEntity;

typedef struct ZcSceneLight {
    char name[32];
    float pos[3];
    float color[3];
    float intensity;
} ZcSceneLight;

typedef struct ZcSceneDoc {
    char title[48];
    ZcScenePrefab prefabs[ZC_SCENE_MAX_PREFAB];
    uint32_t prefab_count;
    ZcSceneMatDesc mats[ZC_SCENE_MAX_MATS];
    uint32_t mat_count;
    ZcSceneEntity ents[ZC_SCENE_MAX_ENTS];
    uint32_t ent_count;
    ZcSceneLight lights[ZC_SCENE_MAX_LIGHTS];
    uint32_t light_count;
} ZcSceneDoc;

static inline void zc_sc_copy(char *dst, size_t cap, const char *src) {
    if (cap == 0u) return;
    if (src == NULL) { dst[0] = '\0'; return; }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static inline char *zc_sc_trim(char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t n = strlen(s);
    while (n > 0u && (s[n - 1u] == ' ' || s[n - 1u] == '\t' || s[n - 1u] == '\r' || s[n - 1u] == '\n')) {
        s[--n] = '\0';
    }
    return s;
}

static inline void zc_sc_parse_vec3(const char *s, float out[3]) {
    float a = 0.0f, b = 0.0f, c = 0.0f;
    if (sscanf(s, "%f , %f , %f", &a, &b, &c) == 3 || sscanf(s, "%f %f %f", &a, &b, &c) == 3) {
        out[0] = a; out[1] = b; out[2] = c;
    }
}

static inline void zc_scene_init(ZcSceneDoc *doc, const char *title) {
    memset(doc, 0, sizeof(*doc));
    zc_sc_copy(doc->title, sizeof(doc->title), title ? title : "Untitled");
}

static inline int zc_scene_parse_text(ZcSceneDoc *doc, const char *src) {
    if (doc == NULL || src == NULL) return -1;
    zc_scene_init(doc, "Untitled");
    char line[256];
    int section = 0; /* 1=scene 2=prefab 3=mat 4=entity 5=light */
    const char *p = src;
    while (*p != '\0') {
        size_t len = 0u;
        while (p[len] != '\0' && p[len] != '\n' && len + 1u < sizeof(line)) len++;
        memcpy(line, p, len);
        line[len] = '\0';
        p += len;
        if (*p == '\n') p++;

        char *t = zc_sc_trim(line);
        if (t[0] == '\0' || t[0] == '#') continue;

        if (t[0] == '[') {
            if (strcmp(t, "[scene]") == 0) section = 1;
            else if (strcmp(t, "[prefab]") == 0 && doc->prefab_count < ZC_SCENE_MAX_PREFAB) {
                section = 2;
                ZcScenePrefab *pf = &doc->prefabs[doc->prefab_count++];
                pf->scale[0] = pf->scale[1] = pf->scale[2] = 1.0f;
            } else if (strcmp(t, "[material]") == 0 && doc->mat_count < ZC_SCENE_MAX_MATS) {
                section = 3;
                ZcSceneMatDesc *m = &doc->mats[doc->mat_count++];
                m->base_color[0] = m->base_color[1] = m->base_color[2] = 0.8f;
                m->roughness = 0.5f;
            } else if (strcmp(t, "[entity]") == 0 && doc->ent_count < ZC_SCENE_MAX_ENTS) {
                section = 4;
                ZcSceneEntity *e = &doc->ents[doc->ent_count++];
                e->scale[0] = e->scale[1] = e->scale[2] = 1.0f;
                e->visible = true;
            } else if (strcmp(t, "[light]") == 0 && doc->light_count < ZC_SCENE_MAX_LIGHTS) {
                section = 5;
                ZcSceneLight *l = &doc->lights[doc->light_count++];
                l->color[0] = l->color[1] = l->color[2] = 1.0f;
                l->intensity = 1.0f;
            } else {
                section = 0;
            }
            continue;
        }

        char *eq = strchr(t, '=');
        if (eq == NULL) continue;
        *eq = '\0';
        char *k = zc_sc_trim(t);
        char *v = zc_sc_trim(eq + 1);

        if (section == 1 && strcmp(k, "title") == 0) {
            zc_sc_copy(doc->title, sizeof(doc->title), v);
        } else if (section == 2 && doc->prefab_count > 0u) {
            ZcScenePrefab *pf = &doc->prefabs[doc->prefab_count - 1u];
            if (strcmp(k, "name") == 0) zc_sc_copy(pf->name, sizeof(pf->name), v);
            else if (strcmp(k, "mesh") == 0) zc_sc_copy(pf->mesh_pipe, sizeof(pf->mesh_pipe), v);
            else if (strcmp(k, "material") == 0) zc_sc_copy(pf->material, sizeof(pf->material), v);
            else if (strcmp(k, "scale") == 0) zc_sc_parse_vec3(v, pf->scale);
        } else if (section == 3 && doc->mat_count > 0u) {
            ZcSceneMatDesc *m = &doc->mats[doc->mat_count - 1u];
            if (strcmp(k, "name") == 0) zc_sc_copy(m->name, sizeof(m->name), v);
            else if (strcmp(k, "albedo") == 0) zc_sc_parse_vec3(v, m->base_color);
            else if (strcmp(k, "emission") == 0) zc_sc_parse_vec3(v, m->emission);
            else if (strcmp(k, "metallic") == 0) m->metallic = strtof(v, NULL);
            else if (strcmp(k, "roughness") == 0) m->roughness = strtof(v, NULL);
            else if (strcmp(k, "clearcoat") == 0) m->clearcoat = strtof(v, NULL);
        } else if (section == 4 && doc->ent_count > 0u) {
            ZcSceneEntity *e = &doc->ents[doc->ent_count - 1u];
            if (strcmp(k, "name") == 0) zc_sc_copy(e->name, sizeof(e->name), v);
            else if (strcmp(k, "prefab") == 0) zc_sc_copy(e->prefab, sizeof(e->prefab), v);
            else if (strcmp(k, "pos") == 0) zc_sc_parse_vec3(v, e->pos);
            else if (strcmp(k, "rot") == 0) zc_sc_parse_vec3(v, e->rot_deg);
            else if (strcmp(k, "scale") == 0) zc_sc_parse_vec3(v, e->scale);
            else if (strcmp(k, "physics") == 0) e->has_physics = (strcmp(v, "true") == 0 || strcmp(v, "1") == 0);
            else if (strcmp(k, "visible") == 0) e->visible = !(strcmp(v, "false") == 0 || strcmp(v, "0") == 0);
        } else if (section == 5 && doc->light_count > 0u) {
            ZcSceneLight *l = &doc->lights[doc->light_count - 1u];
            if (strcmp(k, "name") == 0) zc_sc_copy(l->name, sizeof(l->name), v);
            else if (strcmp(k, "pos") == 0) zc_sc_parse_vec3(v, l->pos);
            else if (strcmp(k, "color") == 0) zc_sc_parse_vec3(v, l->color);
            else if (strcmp(k, "intensity") == 0) l->intensity = strtof(v, NULL);
        }
    }
    return 0;
}

static inline size_t zc_scene_write_text(const ZcSceneDoc *doc, char *buf, size_t cap) {
    if (doc == NULL || buf == NULL || cap == 0u) return 0u;
    size_t off = 0u;
    int n = snprintf(buf + off, cap - off, "[scene]\ntitle = %s\n\n", doc->title);
    if (n > 0) off += (size_t)n;
    for (uint32_t i = 0u; i < doc->mat_count && off < cap; i++) {
        const ZcSceneMatDesc *m = &doc->mats[i];
        n = snprintf(buf + off, cap - off,
                     "[material]\nname = %s\nalbedo = %.3f, %.3f, %.3f\nmetallic = %.2f\n"
                     "roughness = %.2f\nclearcoat = %.2f\nemission = %.2f, %.2f, %.2f\n\n",
                     m->name, (double)m->base_color[0], (double)m->base_color[1], (double)m->base_color[2],
                     (double)m->metallic, (double)m->roughness, (double)m->clearcoat,
                     (double)m->emission[0], (double)m->emission[1], (double)m->emission[2]);
        if (n > 0) off += (size_t)n;
    }
    for (uint32_t i = 0u; i < doc->prefab_count && off < cap; i++) {
        const ZcScenePrefab *pf = &doc->prefabs[i];
        n = snprintf(buf + off, cap - off,
                     "[prefab]\nname = %s\nmesh = %s\nmaterial = %s\nscale = %.2f, %.2f, %.2f\n\n",
                     pf->name, pf->mesh_pipe, pf->material,
                     (double)pf->scale[0], (double)pf->scale[1], (double)pf->scale[2]);
        if (n > 0) off += (size_t)n;
    }
    for (uint32_t i = 0u; i < doc->ent_count && off < cap; i++) {
        const ZcSceneEntity *e = &doc->ents[i];
        n = snprintf(buf + off, cap - off,
                     "[entity]\nname = %s\nprefab = %s\npos = %.3f, %.3f, %.3f\n"
                     "rot = %.2f, %.2f, %.2f\nscale = %.2f, %.2f, %.2f\nphysics = %s\n\n",
                     e->name, e->prefab,
                     (double)e->pos[0], (double)e->pos[1], (double)e->pos[2],
                     (double)e->rot_deg[0], (double)e->rot_deg[1], (double)e->rot_deg[2],
                     (double)e->scale[0], (double)e->scale[1], (double)e->scale[2],
                     e->has_physics ? "true" : "false");
        if (n > 0) off += (size_t)n;
    }
    for (uint32_t i = 0u; i < doc->light_count && off < cap; i++) {
        const ZcSceneLight *l = &doc->lights[i];
        n = snprintf(buf + off, cap - off,
                     "[light]\nname = %s\npos = %.3f, %.3f, %.3f\ncolor = %.2f, %.2f, %.2f\nintensity = %.2f\n\n",
                     l->name, (double)l->pos[0], (double)l->pos[1], (double)l->pos[2],
                     (double)l->color[0], (double)l->color[1], (double)l->color[2], (double)l->intensity);
        if (n > 0) off += (size_t)n;
    }
    return off;
}

static inline size_t zc_scene_write_json(const ZcSceneDoc *doc, char *buf, size_t cap) {
    if (doc == NULL || buf == NULL || cap == 0u) return 0u;
    size_t off = 0u;
    int n = snprintf(buf + off, cap - off,
                     "{\"title\":\"%s\",\"prefabs\":%u,\"materials\":%u,\"lights\":%u,\"entities\":[",
                     doc->title, doc->prefab_count, doc->mat_count, doc->light_count);
    if (n > 0) off += (size_t)n;
    for (uint32_t i = 0u; i < doc->ent_count && off < cap; i++) {
        const ZcSceneEntity *e = &doc->ents[i];
        n = snprintf(buf + off, cap - off,
                     "%s{\"name\":\"%s\",\"prefab\":\"%s\",\"pos\":[%.2f,%.2f,%.2f],\"physics\":%s}",
                     i > 0u ? "," : "", e->name, e->prefab,
                     (double)e->pos[0], (double)e->pos[1], (double)e->pos[2],
                     e->has_physics ? "true" : "false");
        if (n > 0) off += (size_t)n;
    }
    if (off + 3u < cap) {
        buf[off++] = ']'; buf[off++] = '}'; buf[off] = '\0';
    }
    return off;
}

/* =========================================================================
 * 2. Godot-Style Zero-Malloc Typed Signal Bus (with AI Trace Ring)
 * ========================================================================= */

typedef void (*ZcSignalSlotFn)(void *ctx, uint32_t sender, int32_t arg0, int32_t arg1);

typedef struct ZcSignalTrace {
    uint32_t tick;
    uint32_t signal_id;
    uint32_t sender;
    int32_t arg0;
    int32_t arg1;
} ZcSignalTrace;

typedef struct ZcSignalBus {
    uint32_t sig_id[ZC_SIG_MAX_LISTEN];
    ZcSignalSlotFn fn[ZC_SIG_MAX_LISTEN];
    void *ctx[ZC_SIG_MAX_LISTEN];
    uint32_t listener_count;
    ZcSignalTrace trace[ZC_SIG_TRACE_CAP];
    uint32_t trace_count;
    uint32_t trace_head;
} ZcSignalBus;

static inline void zc_signal_init(ZcSignalBus *bus) {
    memset(bus, 0, sizeof(*bus));
}

static inline bool zc_signal_connect(ZcSignalBus *bus, uint32_t signal_id,
                                     ZcSignalSlotFn fn, void *ctx) {
    if (bus == NULL || fn == NULL || bus->listener_count >= ZC_SIG_MAX_LISTEN) return false;
    uint32_t i = bus->listener_count++;
    bus->sig_id[i] = signal_id;
    bus->fn[i] = fn;
    bus->ctx[i] = ctx;
    return true;
}

static inline uint32_t zc_signal_emit(ZcSignalBus *bus, uint32_t tick, uint32_t signal_id,
                                      uint32_t sender, int32_t arg0, int32_t arg1) {
    if (bus == NULL) return 0u;
    ZcSignalTrace *tr = &bus->trace[bus->trace_head];
    tr->tick = tick; tr->signal_id = signal_id; tr->sender = sender;
    tr->arg0 = arg0; tr->arg1 = arg1;
    bus->trace_head = (bus->trace_head + 1u) % ZC_SIG_TRACE_CAP;
    if (bus->trace_count < ZC_SIG_TRACE_CAP) bus->trace_count++;

    uint32_t fired = 0u;
    for (uint32_t i = 0u; i < bus->listener_count; i++) {
        if (bus->sig_id[i] == signal_id) {
            bus->fn[i](bus->ctx[i], sender, arg0, arg1);
            fired++;
        }
    }
    return fired;
}

/* =========================================================================
 * 3. Blender F-Curves / Godot AnimationPlayer (Cubic Hermite Splines)
 * ========================================================================= */

enum { ZC_FCURVE_STEP = 0u, ZC_FCURVE_LINEAR = 1u, ZC_FCURVE_HERMITE = 2u };

typedef struct ZcFCurveKey {
    float frame;
    float value;
    float in_tan;
    float out_tan;
    uint8_t interp;
} ZcFCurveKey;

typedef struct ZcFCurve {
    ZcFCurveKey keys[ZC_FCURVE_MAX_KEYS];
    uint32_t key_count;
} ZcFCurve;

static inline void zc_fcurve_add(ZcFCurve *fc, float frame, float value,
                                 float in_tan, float out_tan, uint8_t interp) {
    if (fc == NULL || fc->key_count >= ZC_FCURVE_MAX_KEYS) return;
    ZcFCurveKey k;
    k.frame = frame; k.value = value; k.in_tan = in_tan; k.out_tan = out_tan; k.interp = interp;
    uint32_t pos = fc->key_count++;
    while (pos > 0u && fc->keys[pos - 1u].frame > frame) {
        fc->keys[pos] = fc->keys[pos - 1u];
        pos--;
    }
    fc->keys[pos] = k;
}

static inline float zc_fcurve_eval(const ZcFCurve *fc, float frame) {
    if (fc == NULL || fc->key_count == 0u) return 0.0f;
    if (frame <= fc->keys[0].frame) return fc->keys[0].value;
    if (frame >= fc->keys[fc->key_count - 1u].frame) return fc->keys[fc->key_count - 1u].value;
    for (uint32_t i = 0u; i + 1u < fc->key_count; i++) {
        const ZcFCurveKey *a = &fc->keys[i];
        const ZcFCurveKey *b = &fc->keys[i + 1u];
        if (frame >= a->frame && frame <= b->frame) {
            if (a->interp == ZC_FCURVE_STEP) return a->value;
            float span = b->frame - a->frame;
            if (span <= 1e-6f) return b->value;
            float t = (frame - a->frame) / span;
            if (a->interp == ZC_FCURVE_LINEAR) return a->value + (b->value - a->value) * t;
            /* Cubic Hermite basis */
            float t2 = t * t, t3 = t2 * t;
            float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
            float h10 = t3 - 2.0f * t2 + t;
            float h01 = -2.0f * t3 + 3.0f * t2;
            float h11 = t3 - t2;
            return h00 * a->value + h10 * span * a->out_tan +
                   h01 * b->value + h11 * span * b->in_tan;
        }
    }
    return fc->keys[fc->key_count - 1u].value;
}

/* =========================================================================
 * 4. Blender-Style Procedural Node Graph (Cycle-Checked DAG Evaluator)
 * ========================================================================= */

typedef enum ZcNodeOp {
    ZC_NODE_CONST = 0,
    ZC_NODE_ADD   = 1,
    ZC_NODE_MUL   = 2,
    ZC_NODE_SIN   = 3,
    ZC_NODE_CLAMP = 4,
    ZC_NODE_MIX   = 5,
    ZC_NODE_NOISE = 6
} ZcNodeOp;

typedef struct ZcNodeGraph {
    uint8_t op[ZC_NODE_MAX_NODES];
    float param[ZC_NODE_MAX_NODES];
    float val[ZC_NODE_MAX_NODES];
    uint32_t node_count;
    int8_t in0[ZC_NODE_MAX_NODES];
    int8_t in1[ZC_NODE_MAX_NODES];
    int8_t in2[ZC_NODE_MAX_NODES];
    uint8_t order[ZC_NODE_MAX_NODES];
    bool compiled;
} ZcNodeGraph;

static inline void zc_ng_init(ZcNodeGraph *ng) {
    memset(ng, 0, sizeof(*ng));
    for (uint32_t i = 0u; i < ZC_NODE_MAX_NODES; i++) {
        ng->in0[i] = -1; ng->in1[i] = -1; ng->in2[i] = -1;
    }
}

static inline int32_t zc_ng_add(ZcNodeGraph *ng, uint8_t op, float param) {
    if (ng == NULL || ng->node_count >= ZC_NODE_MAX_NODES) return -1;
    uint32_t id = ng->node_count++;
    ng->op[id] = op;
    ng->param[id] = param;
    ng->compiled = false;
    return (int32_t)id;
}

static inline bool zc_ng_link(ZcNodeGraph *ng, int32_t src, int32_t dst, uint32_t slot) {
    if (ng == NULL || src < 0 || dst < 0 ||
        (uint32_t)src >= ng->node_count || (uint32_t)dst >= ng->node_count) return false;
    if (slot == 0u) ng->in0[dst] = (int8_t)src;
    else if (slot == 1u) ng->in1[dst] = (int8_t)src;
    else if (slot == 2u) ng->in2[dst] = (int8_t)src;
    else return false;
    ng->compiled = false;
    return true;
}

static inline int zc_ng_compile(ZcNodeGraph *ng) {
    if (ng == NULL) return -1;
    uint8_t indeg[ZC_NODE_MAX_NODES];
    uint8_t done[ZC_NODE_MAX_NODES];
    memset(indeg, 0, sizeof(indeg));
    memset(done, 0, sizeof(done));
    for (uint32_t i = 0u; i < ng->node_count; i++) {
        if (ng->in0[i] >= 0) indeg[i]++;
        if (ng->in1[i] >= 0) indeg[i]++;
        if (ng->in2[i] >= 0) indeg[i]++;
    }
    uint32_t out_n = 0u;
    while (out_n < ng->node_count) {
        bool progress = false;
        for (uint32_t i = 0u; i < ng->node_count; i++) {
            if (!done[i] && indeg[i] == 0u) {
                done[i] = 1u;
                ng->order[out_n++] = (uint8_t)i;
                progress = true;
                for (uint32_t j = 0u; j < ng->node_count; j++) {
                    if (ng->in0[j] == (int8_t)i) indeg[j]--;
                    if (ng->in1[j] == (int8_t)i) indeg[j]--;
                    if (ng->in2[j] == (int8_t)i) indeg[j]--;
                }
            }
        }
        if (!progress) return -2; /* cycle detected */
    }
    ng->compiled = true;
    return 0;
}

static inline float zc_ng_eval(ZcNodeGraph *ng, int32_t output_id, float time_s) {
    if (ng == NULL || !ng->compiled || output_id < 0 || (uint32_t)output_id >= ng->node_count) {
        return 0.0f;
    }
    for (uint32_t k = 0u; k < ng->node_count; k++) {
        uint32_t i = ng->order[k];
        float a = (ng->in0[i] >= 0) ? ng->val[ng->in0[i]] : ng->param[i];
        float b = (ng->in1[i] >= 0) ? ng->val[ng->in1[i]] : 0.0f;
        float c = (ng->in2[i] >= 0) ? ng->val[ng->in2[i]] : 0.5f;
        switch (ng->op[i]) {
        case ZC_NODE_CONST: ng->val[i] = ng->param[i]; break;
        case ZC_NODE_ADD:   ng->val[i] = a + b; break;
        case ZC_NODE_MUL:   ng->val[i] = a * b; break;
        case ZC_NODE_SIN:   ng->val[i] = sinf(a + time_s * ng->param[i]); break;
        case ZC_NODE_CLAMP: ng->val[i] = a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a); break;
        case ZC_NODE_MIX:   ng->val[i] = a * (1.0f - c) + b * c; break;
        case ZC_NODE_NOISE: {
            float s = sinf(a * 12.9898f + b * 78.233f + time_s) * 43758.5453f;
            ng->val[i] = s - floorf(s);
            break;
        }
        default: ng->val[i] = 0.0f; break;
        }
    }
    return ng->val[output_id];
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_SCENE_STUDIO_H */
