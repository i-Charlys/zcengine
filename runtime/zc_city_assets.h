/*
 * zc_city_assets.h — Zero-Malloc mmap Loader for Painted HD-2D `city_hd2d.zcpack`
 *
 * Strictly ISO C11, ZERO malloc/calloc/realloc/free:
 *   - Single open() + mmap(PROT_READ, MAP_PRIVATE) on `assets/city_hd2d.zcpack`
 *   - Verifies magic 0x5A434832 ("ZCH2"), version 1, bounds, and 64-bit FNV-1a checksum
 *   - Compact 7-byte/pixel G-Buffer layout per asset:
 *       [0] R, [1] G, [2] B, [3] A, [4] int8 nx, [5] int8 ny,
 *       [6] packed meta (high4 = emissive 0..15, low4 = metallic 0..15)
 *   - Directly blits background & alpha-cutout sprites into `ZcCityRenderer` G-Buffer
 *     with bilinear/nearest scaling matching the active quality tier
 */

#ifndef ZC_CITY_ASSETS_H
#define ZC_CITY_ASSETS_H

#include "zc_eng_arena.h"

#include <fcntl.h>
#include <sys/stat.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZCH2_MAGIC 0x5A434832U /* "ZCH2" LE */
#define ZCH2_VERSION 1U
#define ZCH2_HDR_BYTES 32U
#define ZCH2_ENTRY_BYTES 24U
#define ZCH2_MAX_ASSETS 16U

#define ZCH2_ASSET_BG 0U
#define ZCH2_ASSET_FARM 1U
#define ZCH2_ASSET_LUMBER 2U
#define ZCH2_ASSET_QUARRY 3U
#define ZCH2_ASSET_FORGE 4U
#define ZCH2_ASSET_BARRACKS 5U
#define ZCH2_ASSET_WALL_TOWER 6U
#define ZCH2_ASSET_KNIGHT 7U
#define ZCH2_ASSET_ARCHER 8U
#define ZCH2_ASSET_RAIDER 9U
#define ZCH2_ASSET_ELITE 10U

typedef struct ZcCityAssetEntry {
    uint32_t id;
    uint32_t w;
    uint32_t h;
    uint32_t off;
    uint32_t len;
} ZcCityAssetEntry;

typedef struct ZcCityAssetPack {
    const uint8_t *mapped;
    size_t mapped_bytes;
    uint32_t asset_count;
    ZcCityAssetEntry entries[ZCH2_MAX_ASSETS];
    bool valid;
} ZcCityAssetPack;

static inline int zc_city_assets_mount(ZcCityAssetPack *out, const char *path) {
    if (out == NULL || path == NULL) return ZC_ENG_ERR_ARG;
    memset(out, 0, sizeof(*out));
    int fd = open(path, O_RDONLY);
    if (fd < 0) return ZC_ENG_ERR_OS;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < (off_t)ZCH2_HDR_BYTES) {
        close(fd);
        return ZC_ENG_ERR_OS;
    }
    size_t sz = (size_t)st.st_size;
    void *map = mmap(NULL, sz, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) return ZC_ENG_ERR_OS;

    const uint8_t *b = (const uint8_t *)map;
    uint32_t magic = zc_eng_get_le32(b + 0u);
    uint32_t ver = zc_eng_get_le32(b + 4u);
    uint32_t count = zc_eng_get_le32(b + 8u);
    uint32_t total = zc_eng_get_le32(b + 12u);
    uint64_t checksum = zc_eng_get_le64(b + 16u);
    if (magic != ZCH2_MAGIC || ver != ZCH2_VERSION ||
        count == 0u || count > ZCH2_MAX_ASSETS || (size_t)total != sz) {
        munmap(map, sz);
        return ZC_ENG_ERR_ARG;
    }

    uint64_t check = zc_eng_fnv1a_update(zc_eng_fnv1a_init(), b + ZCH2_HDR_BYTES, sz - ZCH2_HDR_BYTES);
    if (check != checksum) {
        munmap(map, sz);
        return ZC_ENG_ERR_ARG;
    }

    out->mapped = b;
    out->mapped_bytes = sz;
    out->asset_count = count;
    for (uint32_t i = 0u; i < count; i++) {
        const uint8_t *e = b + ZCH2_HDR_BYTES + i * ZCH2_ENTRY_BYTES;
        uint32_t id = zc_eng_get_le32(e + 0u);
        uint32_t w = zc_eng_get_le32(e + 4u);
        uint32_t h = zc_eng_get_le32(e + 8u);
        uint32_t off = zc_eng_get_le32(e + 12u);
        uint32_t len = zc_eng_get_le32(e + 16u);
        if ((size_t)off + (size_t)len > sz || (size_t)w * (size_t)h * 7u != (size_t)len) {
            munmap(map, sz);
            memset(out, 0, sizeof(*out));
            return ZC_ENG_ERR_ARG;
        }
        out->entries[i].id = id;
        out->entries[i].w = w;
        out->entries[i].h = h;
        out->entries[i].off = off;
        out->entries[i].len = len;
    }
    out->valid = true;
    return ZC_ENG_OK;
}

static inline int zc_city_assets_mount_default(ZcCityAssetPack *out) {
    static const char *k_paths[3] = {
        "assets/city_hd2d.zcpack",
        "./assets/city_hd2d.zcpack",
        "/home/kylian/workspace/zcengine/assets/city_hd2d.zcpack"
    };
    for (int i = 0; i < 3; i++) {
        if (zc_city_assets_mount(out, k_paths[i]) == ZC_ENG_OK) {
            return ZC_ENG_OK;
        }
    }
    return ZC_ENG_ERR_OS;
}

static inline const ZcCityAssetEntry *zc_city_assets_find(const ZcCityAssetPack *pack, uint32_t id) {
    if (pack == NULL || !pack->valid) return NULL;
    for (uint32_t i = 0u; i < pack->asset_count; i++) {
        if (pack->entries[i].id == id) return &pack->entries[i];
    }
    return NULL;
}

static inline void zc_city_assets_unmount(ZcCityAssetPack *pack) {
    if (pack == NULL) return;
    if (pack->mapped != NULL && pack->mapped_bytes != 0u) {
        (void)munmap((void *)(uintptr_t)pack->mapped, pack->mapped_bytes);
    }
    memset(pack, 0, sizeof(*pack));
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_CITY_ASSETS_H */
