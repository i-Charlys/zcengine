/*
 * zc_eng_rendergraph.h — ZCEngine Declarative Render Graph (Granite-inspired)
 *
 * Strictly ISO C11, ZERO malloc:
 *   - Fixed PSO budget cap (`ZC_RG_MAX_PSOS = 12`) to prevent shader permutation explosion
 *   - Pre-submit barrier / layout / read-before-write validator emitting structured diagnostics
 *   - Physical pass culling per quality tier (Ultra=6, High=5, Medium=4, Low=3, Potato=2)
 *   - Exact nanosecond telemetry per pass
 */

#ifndef ZC_ENG_RENDERGRAPH_H
#define ZC_ENG_RENDERGRAPH_H

#include "zc_eng_pack.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_RG_MAX_PASSES 16U
#define ZC_RG_MAX_RES 16U
#define ZC_RG_MAX_PSOS 12U

/* Resource IDs */
#define ZC_RG_RES_SCENE_LIST 0U
#define ZC_RG_RES_VISBUF 1U
#define ZC_RG_RES_DEPTH 2U
#define ZC_RG_RES_SHADOWMAP 3U
#define ZC_RG_RES_COLOR_HDR 4U
#define ZC_RG_RES_SSAO 5U
#define ZC_RG_RES_FINAL 6U

/* Pass IDs */
#define ZC_RG_PASS_HIZ_CULL 0U
#define ZC_RG_PASS_VISBUF_RASTER 1U
#define ZC_RG_PASS_SHADOW_MAP 2U
#define ZC_RG_PASS_TILE_RESOLVE 3U
#define ZC_RG_PASS_SSAO_VOL 4U
#define ZC_RG_PASS_POSTFX_UI 5U

/* Resource layout states */
#define ZC_RG_LAYOUT_UNDEFINED 0U
#define ZC_RG_LAYOUT_WRITE_ATTACHMENT 1U
#define ZC_RG_LAYOUT_SHADER_READ 2U
#define ZC_RG_LAYOUT_PRESENT 3U

typedef struct ZcRgPass {
    const char *name;
    uint32_t reads_mask;
    uint32_t writes_mask;
    uint32_t required_layout;
    uint32_t output_layout;
    uint32_t pso_id;
    uint32_t max_tier; /* Active when active_tier <= max_tier */
    bool enabled;
    uint64_t last_cpu_ns;
    uint64_t last_gpu_ns;
} ZcRgPass;

typedef struct ZcRgDiag {
    bool ok;
    const char *layer;
    const char *pass_name;
    const char *resource_name;
    const char *expected;
    const char *actual;
    const char *hint;
} ZcRgDiag;

typedef struct ZcRgGraph {
    const char *res_names[ZC_RG_MAX_RES];
    uint32_t res_layout[ZC_RG_MAX_RES];
    uint32_t res_count;
    ZcRgPass passes[ZC_RG_MAX_PASSES];
    uint32_t pass_count;
    uint32_t active_pass_count;
    uint32_t unique_pso_mask;
    uint32_t pso_count;
    uint32_t active_tier;
} ZcRgGraph;

static inline uint32_t zc_eng_popcount32(uint32_t x) {
    uint32_t c = 0u;
    while (x != 0u) {
        c += (x & 1u);
        x >>= 1u;
    }
    return c;
}

static inline void zc_rg_build_default(ZcRgGraph *g, uint32_t tier) {
    memset(g, 0, sizeof(*g));
    g->active_tier = tier < ZC_TIER_COUNT ? tier : ZC_TIER_ULTRA;

    g->res_names[ZC_RG_RES_SCENE_LIST] = "scene_list";
    g->res_names[ZC_RG_RES_VISBUF] = "visbuffer";
    g->res_names[ZC_RG_RES_DEPTH] = "depth_z32";
    g->res_names[ZC_RG_RES_SHADOWMAP] = "shadow_map";
    g->res_names[ZC_RG_RES_COLOR_HDR] = "color_hdr";
    g->res_names[ZC_RG_RES_SSAO] = "ssao_ao";
    g->res_names[ZC_RG_RES_FINAL] = "swapchain_final";
    g->res_count = 7u;

    uint32_t i = 0u;
    /* 0: Hi-Z & Frustum Cull (Active Ultra..Medium) */
    g->passes[i].name = "HiZCull";
    g->passes[i].reads_mask = 0u;
    g->passes[i].writes_mask = (1u << ZC_RG_RES_SCENE_LIST);
    g->passes[i].required_layout = ZC_RG_LAYOUT_UNDEFINED;
    g->passes[i].output_layout = ZC_RG_LAYOUT_SHADER_READ;
    g->passes[i].pso_id = 0u;
    g->passes[i].max_tier = ZC_TIER_MEDIUM;
    i++;

    /* 1: Visibility Buffer Raster (Always active) */
    g->passes[i].name = "VisBufferRaster";
    g->passes[i].reads_mask = 0u; /* Uses scene_list when HiZ active, direct SoA otherwise */
    g->passes[i].writes_mask = (1u << ZC_RG_RES_VISBUF) | (1u << ZC_RG_RES_DEPTH);
    g->passes[i].required_layout = ZC_RG_LAYOUT_UNDEFINED;
    g->passes[i].output_layout = ZC_RG_LAYOUT_SHADER_READ;
    g->passes[i].pso_id = 1u;
    g->passes[i].max_tier = ZC_TIER_POTATO;
    i++;

    /* 2: Directional Shadow Map (Active Ultra..Medium — culled on Low & Potato!) */
    g->passes[i].name = "ShadowMap";
    g->passes[i].reads_mask = 0u;
    g->passes[i].writes_mask = (1u << ZC_RG_RES_SHADOWMAP);
    g->passes[i].required_layout = ZC_RG_LAYOUT_UNDEFINED;
    g->passes[i].output_layout = ZC_RG_LAYOUT_SHADER_READ;
    g->passes[i].pso_id = 2u;
    g->passes[i].max_tier = ZC_TIER_MEDIUM;
    i++;

    /* 3: Tile 8x8 Material Resolve / Compute Shading (Always active) */
    g->passes[i].name = "TileMaterialResolve";
    g->passes[i].reads_mask = (1u << ZC_RG_RES_VISBUF) | (1u << ZC_RG_RES_DEPTH);
    g->passes[i].writes_mask = (1u << ZC_RG_RES_COLOR_HDR);
    g->passes[i].required_layout = ZC_RG_LAYOUT_SHADER_READ;
    g->passes[i].output_layout = ZC_RG_LAYOUT_SHADER_READ;
    g->passes[i].pso_id = 3u;
    g->passes[i].max_tier = ZC_TIER_POTATO;
    i++;

    /* 4: SSAO + Atmospheric Fog (Active Ultra..High — culled on Medium/Low/Potato!) */
    g->passes[i].name = "SsaoVolumetric";
    g->passes[i].reads_mask = (1u << ZC_RG_RES_DEPTH) | (1u << ZC_RG_RES_COLOR_HDR);
    g->passes[i].writes_mask = (1u << ZC_RG_RES_SSAO);
    g->passes[i].required_layout = ZC_RG_LAYOUT_SHADER_READ;
    g->passes[i].output_layout = ZC_RG_LAYOUT_SHADER_READ;
    g->passes[i].pso_id = 4u;
    g->passes[i].max_tier = ZC_TIER_HIGH;
    i++;

    /* 5: Post-FX ToneMap + Runara 2D HUD (Active Ultra..Low — bypassed on Potato direct-out!) */
    g->passes[i].name = "PostFxUi";
    g->passes[i].reads_mask = (1u << ZC_RG_RES_COLOR_HDR);
    g->passes[i].writes_mask = (1u << ZC_RG_RES_FINAL);
    g->passes[i].required_layout = ZC_RG_LAYOUT_SHADER_READ;
    g->passes[i].output_layout = ZC_RG_LAYOUT_PRESENT;
    g->passes[i].pso_id = 5u;
    g->passes[i].max_tier = ZC_TIER_LOW;
    i++;

    g->pass_count = i;
    g->active_pass_count = 0u;
    g->unique_pso_mask = 0u;
    for (uint32_t p = 0u; p < g->pass_count; p++) {
        g->passes[p].enabled = (g->active_tier <= g->passes[p].max_tier);
        if (g->passes[p].enabled) {
            g->active_pass_count++;
            if (g->passes[p].pso_id < 32u) {
                g->unique_pso_mask |= (1u << g->passes[p].pso_id);
            }
        }
    }
    g->pso_count = zc_eng_popcount32(g->unique_pso_mask);
}

static inline bool zc_rg_validate(ZcRgGraph *g, ZcRgDiag *out_diag) {
    out_diag->ok = true;
    out_diag->layer = "render_graph";
    out_diag->pass_name = "";
    out_diag->resource_name = "";
    out_diag->expected = "";
    out_diag->actual = "";
    out_diag->hint = "";

    if (g->pso_count > ZC_RG_MAX_PSOS) {
        out_diag->ok = false;
        out_diag->pass_name = "pso_registry";
        out_diag->resource_name = "pipeline_cache";
        out_diag->expected = "<= 12 fixed PSOs";
        out_diag->actual = "PSO budget exceeded";
        out_diag->hint = "Fold material variants into the bindless Visibility Buffer uber-shader.";
        return false;
    }

    uint32_t written_mask = 0u;
    uint32_t sim_layout[ZC_RG_MAX_RES];
    memset(sim_layout, 0, sizeof(sim_layout));

    for (uint32_t p = 0u; p < g->pass_count; p++) {
        const ZcRgPass *pass = &g->passes[p];
        if (!pass->enabled) continue;
        if (pass->pso_id >= ZC_RG_MAX_PSOS) {
            out_diag->ok = false;
            out_diag->pass_name = pass->name;
            out_diag->resource_name = "pso_id";
            out_diag->expected = "pso_id in 0..11";
            out_diag->actual = "pso_id >= ZC_RG_MAX_PSOS";
            out_diag->hint = "Keep all engine pipelines inside the fixed 12-PSO cap.";
            return false;
        }
        for (uint32_t r = 0u; r < g->res_count; r++) {
            if ((pass->reads_mask & (1u << r)) != 0u) {
                if ((written_mask & (1u << r)) == 0u) {
                    out_diag->ok = false;
                    out_diag->pass_name = pass->name;
                    out_diag->resource_name = g->res_names[r];
                    out_diag->expected = "written by an earlier active pass";
                    out_diag->actual = "LAYOUT_UNDEFINED (never written)";
                    out_diag->hint = "Ensure the producer pass is enabled or remove the stale read edge.";
                    return false;
                }
                if (pass->required_layout != ZC_RG_LAYOUT_UNDEFINED &&
                    sim_layout[r] != pass->required_layout) {
                    out_diag->ok = false;
                    out_diag->pass_name = pass->name;
                    out_diag->resource_name = g->res_names[r];
                    out_diag->expected = "LAYOUT_SHADER_READ";
                    out_diag->actual = "mismatched barrier layout";
                    out_diag->hint = "Insert an automatic Render Graph transition barrier before submit.";
                    return false;
                }
            }
        }
        for (uint32_t r = 0u; r < g->res_count; r++) {
            if ((pass->writes_mask & (1u << r)) != 0u) {
                written_mask |= (1u << r);
                sim_layout[r] = pass->output_layout;
            }
        }
    }
    memcpy(g->res_layout, sim_layout, sizeof(sim_layout));
    return true;
}

static inline const char *zc_eng_tier_name(uint32_t tier) {
    switch (tier) {
        case ZC_TIER_ULTRA: return "ultra";
        case ZC_TIER_HIGH: return "high";
        case ZC_TIER_MEDIUM: return "medium";
        case ZC_TIER_LOW: return "low";
        case ZC_TIER_POTATO: return "potato";
        default: return "unknown";
    }
}

static inline uint32_t zc_eng_parse_tier(const char *s) {
    if (s == NULL) return ZC_TIER_ULTRA;
    if (strcmp(s, "ultra") == 0) return ZC_TIER_ULTRA;
    if (strcmp(s, "high") == 0) return ZC_TIER_HIGH;
    if (strcmp(s, "medium") == 0) return ZC_TIER_MEDIUM;
    if (strcmp(s, "low") == 0) return ZC_TIER_LOW;
    if (strcmp(s, "potato") == 0 || strcmp(s, "esport") == 0) return ZC_TIER_POTATO;
    return ZC_TIER_ULTRA;
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_ENG_RENDERGRAPH_H */
