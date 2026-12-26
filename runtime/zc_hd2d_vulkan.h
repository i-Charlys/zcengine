/*
 * zc_hd2d_vulkan.h — HD-2D Vulkan 1.3 Shader Pipeline Manifest & Optional SPIR-V Check
 *
 * Strictly ISO C11, ZERO malloc:
 *   - Tracks the 3 fixed GPU PSOs (<= ZC_RG_MAX_PSOS = 12) matching `shaders/hd2d_*.{vert,frag,comp}`
 *   - Detects `glslc` / `glslangValidator` availability for real SPIR-V compilation on
 *     desktop GPU hosts (e.g. CachyOS + TITAN RTX)
 */

#ifndef ZC_HD2D_VULKAN_H
#define ZC_HD2D_VULKAN_H

#include "zc_eng_rendergraph.h"

#include <stdlib.h> /* getenv only — zero heap calls */

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_HD2D_PSO_COUNT 3U

typedef struct ZcHd2dShaderStatus {
    uint32_t fixed_pso_count;
    uint32_t pso_cap;
    bool glslc_found;
    bool glslang_found;
    bool shaders_present;
} ZcHd2dShaderStatus;

static inline bool zc_hd2d_file_exists(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) return false;
    fclose(fp);
    return true;
}

static inline bool zc_hd2d_tool_in_path(const char *tool) {
    const char *path_env = getenv("PATH");
    if (path_env == NULL || tool == NULL) return false;
    char candidate[512];
    const char *p = path_env;
    while (*p != '\0') {
        const char *sep = strchr(p, ':');
        size_t len = (sep != NULL) ? (size_t)(sep - p) : strlen(p);
        if (len > 0u && len + strlen(tool) + 2u < sizeof(candidate)) {
            memcpy(candidate, p, len);
            candidate[len] = '/';
            memcpy(candidate + len + 1u, tool, strlen(tool) + 1u);
            if (zc_hd2d_file_exists(candidate)) return true;
        }
        if (sep == NULL) break;
        p = sep + 1;
    }
    return false;
}

static inline void zc_hd2d_probe_shaders(ZcHd2dShaderStatus *out) {
    memset(out, 0, sizeof(*out));
    out->fixed_pso_count = ZC_HD2D_PSO_COUNT;
    out->pso_cap = ZC_RG_MAX_PSOS;
    out->shaders_present =
        zc_hd2d_file_exists("shaders/hd2d_gbuffer.vert") &&
        zc_hd2d_file_exists("shaders/hd2d_gbuffer.frag") &&
        zc_hd2d_file_exists("shaders/hd2d_lighting_water.comp") &&
        zc_hd2d_file_exists("shaders/hd2d_bloom_aces.comp");
    out->glslc_found = zc_hd2d_tool_in_path("glslc");
    out->glslang_found = zc_hd2d_tool_in_path("glslangValidator");
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_HD2D_VULKAN_H */
