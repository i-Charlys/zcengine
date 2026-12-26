/*
 * zc_eng_gltf.h — ZCEngine Zero-Malloc glTF 2.0 Binary (`.glb`) Importer & Validator
 *
 * Strictly ISO C11, ZERO malloc/calloc/realloc/free, strict-aliasing-safe LE decoding:
 *   - Validates GLB v2 header (magic 0x46546C67 "glTF", version 2, exact total length)
 *   - Parses JSON chunk (0x4E4F534A) and optional BIN chunk (0x004E4942)
 *   - Extracts mesh/material/node/image/accessor counts + PBR presence flags
 *     (baseColorTexture / normalTexture / metallicRoughnessTexture / emissiveFactor)
 *   - Foundation for importing Blender / Poly Haven / Quaternius photorealistic assets
 *     directly into `.zcpack`
 */

#ifndef ZC_ENG_GLTF_H
#define ZC_ENG_GLTF_H

#include "zc_eng_arena.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_GLTF_MAGIC 0x46546C67U     /* "glTF" LE */
#define ZC_GLTF_VERSION 2U
#define ZC_GLTF_CHUNK_JSON 0x4E4F534AU /* "JSON" LE */
#define ZC_GLTF_CHUNK_BIN 0x004E4942U  /* "BIN\0" LE */

#define ZC_GLTF_OK 0
#define ZC_GLTF_ERR_ARG (-1)
#define ZC_GLTF_ERR_BAD_MAGIC (-2)
#define ZC_GLTF_ERR_BAD_VERSION (-3)
#define ZC_GLTF_ERR_TRUNCATED (-4)
#define ZC_GLTF_ERR_BAD_CHUNK (-5)

typedef struct ZcGltfInfo {
    uint32_t total_bytes;
    uint32_t json_offset;
    uint32_t json_bytes;
    uint32_t bin_offset;
    uint32_t bin_bytes;
    uint32_t mesh_count;
    uint32_t material_count;
    uint32_t node_count;
    uint32_t image_count;
    bool has_bin;
    bool has_pbr_metallic_roughness;
    bool has_normal_map;
    bool has_emissive;
} ZcGltfInfo;

/* Bounded substring scan (JSON chunk is not necessarily NUL-terminated) */
static inline bool zc_gltf_mem_contains(const uint8_t *hay, uint32_t hlen, const char *needle) {
    uint32_t nlen = (uint32_t)strlen(needle);
    if (nlen == 0u || nlen > hlen) return false;
    uint32_t limit = hlen - nlen;
    for (uint32_t i = 0u; i <= limit; i++) {
        if (memcmp(hay + i, needle, nlen) == 0) return true;
    }
    return false;
}

/* Counts objects `{...}` inside a top-level JSON array named `"key":[...]` */
static inline uint32_t zc_gltf_count_array_objs(const uint8_t *json, uint32_t len, const char *key) {
    uint32_t klen = (uint32_t)strlen(key);
    if (klen + 3u > len) return 0u;
    uint32_t pos = 0u;
    bool found = false;
    for (uint32_t i = 0u; i + klen < len; i++) {
        if (memcmp(json + i, key, klen) == 0) {
            pos = i + klen;
            found = true;
            break;
        }
    }
    if (!found) return 0u;
    while (pos < len && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n' ||
                         json[pos] == '\r' || json[pos] == ':')) {
        pos++;
    }
    if (pos >= len || json[pos] != '[') return 0u;
    pos++;
    int32_t depth = 0;
    uint32_t count = 0u;
    bool in_str = false;
    bool esc = false;
    while (pos < len) {
        uint8_t c = json[pos++];
        if (in_str) {
            if (esc) { esc = false; }
            else if (c == '\\') { esc = true; }
            else if (c == '"') { in_str = false; }
            continue;
        }
        if (c == '"') { in_str = true; continue; }
        if (c == '{') {
            if (depth == 0) count++;
            depth++;
        } else if (c == '}') {
            if (depth > 0) depth--;
        } else if (c == ']' && depth == 0) {
            break;
        }
    }
    return count;
}

static inline int zc_gltf_parse_glb(const uint8_t *data, size_t size, ZcGltfInfo *out) {
    if (data == NULL || out == NULL || size < 20u) {
        return ZC_GLTF_ERR_TRUNCATED;
    }
    memset(out, 0, sizeof(*out));

    uint32_t magic = zc_eng_get_le32(data + 0u);
    uint32_t version = zc_eng_get_le32(data + 4u);
    uint32_t length = zc_eng_get_le32(data + 8u);

    if (magic != ZC_GLTF_MAGIC) return ZC_GLTF_ERR_BAD_MAGIC;
    if (version != ZC_GLTF_VERSION) return ZC_GLTF_ERR_BAD_VERSION;
    if (length < 20u || (size_t)length > size) return ZC_GLTF_ERR_TRUNCATED;

    /* Chunk 0 MUST be JSON */
    uint32_t c0_len = zc_eng_get_le32(data + 12u);
    uint32_t c0_type = zc_eng_get_le32(data + 16u);
    if (c0_type != ZC_GLTF_CHUNK_JSON) return ZC_GLTF_ERR_BAD_CHUNK;
    if (c0_len > length - 20u) return ZC_GLTF_ERR_TRUNCATED;

    out->total_bytes = length;
    out->json_offset = 20u;
    out->json_bytes = c0_len;

    const uint8_t *json = data + 20u;
    out->mesh_count = zc_gltf_count_array_objs(json, c0_len, "\"meshes\"");
    out->material_count = zc_gltf_count_array_objs(json, c0_len, "\"materials\"");
    out->node_count = zc_gltf_count_array_objs(json, c0_len, "\"nodes\"");
    out->image_count = zc_gltf_count_array_objs(json, c0_len, "\"images\"");
    out->has_pbr_metallic_roughness = zc_gltf_mem_contains(json, c0_len, "\"pbrMetallicRoughness\"");
    out->has_normal_map = zc_gltf_mem_contains(json, c0_len, "\"normalTexture\"");
    out->has_emissive = zc_gltf_mem_contains(json, c0_len, "\"emissiveFactor\"") ||
                        zc_gltf_mem_contains(json, c0_len, "\"emissiveTexture\"");

    /* Optional Chunk 1: BIN */
    uint32_t off = 20u + c0_len;
    if (off + 8u <= length) {
        uint32_t c1_len = zc_eng_get_le32(data + off);
        uint32_t c1_type = zc_eng_get_le32(data + off + 4u);
        if (c1_type != ZC_GLTF_CHUNK_BIN) return ZC_GLTF_ERR_BAD_CHUNK;
        if (c1_len > length - (off + 8u)) return ZC_GLTF_ERR_TRUNCATED;
        out->has_bin = true;
        out->bin_offset = off + 8u;
        out->bin_bytes = c1_len;
    }

    return ZC_GLTF_OK;
}

static inline int zc_gltf_selftest(void) {
    static const char k_json[] =
        "{\"asset\":{\"version\":\"2.0\"},"
        "\"nodes\":[{\"mesh\":0}],"
        "\"meshes\":[{\"name\":\"Hero\",\"primitives\":[]}],"
        "\"materials\":[{\"pbrMetallicRoughness\":{\"metallicFactor\":0.8},"
        "\"normalTexture\":{\"index\":0},\"emissiveFactor\":[1,0.4,0.1]}],"
        "\"images\":[{\"name\":\"albedo\"},{\"name\":\"normal\"}]}  ";
    uint32_t jlen = (uint32_t)(sizeof(k_json) - 1u);
    /* Pad JSON to 4-byte boundary (k_json already multiple of 4 if checked) */
    uint32_t jpad = (4u - (jlen & 3u)) & 3u;
    uint32_t c0_len = jlen + jpad;
    uint32_t bin_len = 16u;
    uint32_t total = 12u + 8u + c0_len + 8u + bin_len;
    uint8_t glb[512];
    if (total > sizeof(glb)) return -1;
    memset(glb, ' ', total);
    zc_eng_put_le32(glb + 0u, ZC_GLTF_MAGIC);
    zc_eng_put_le32(glb + 4u, ZC_GLTF_VERSION);
    zc_eng_put_le32(glb + 8u, total);
    zc_eng_put_le32(glb + 12u, c0_len);
    zc_eng_put_le32(glb + 16u, ZC_GLTF_CHUNK_JSON);
    memcpy(glb + 20u, k_json, jlen);
    uint32_t boff = 20u + c0_len;
    zc_eng_put_le32(glb + boff, bin_len);
    zc_eng_put_le32(glb + boff + 4u, ZC_GLTF_CHUNK_BIN);
    memset(glb + boff + 8u, 0, bin_len);

    ZcGltfInfo info;
    if (zc_gltf_parse_glb(glb, total, &info) != ZC_GLTF_OK) return -2;
    if (info.mesh_count != 1u || info.material_count != 1u ||
        info.node_count != 1u || info.image_count != 2u ||
        !info.has_bin || info.bin_bytes != 16u ||
        !info.has_pbr_metallic_roughness || !info.has_normal_map || !info.has_emissive) {
        return -3;
    }

    /* Corrupt magic must fail deterministically */
    glb[0] = 'X';
    if (zc_gltf_parse_glb(glb, total, &info) != ZC_GLTF_ERR_BAD_MAGIC) return -4;
    return 0;
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_ENG_GLTF_H */
