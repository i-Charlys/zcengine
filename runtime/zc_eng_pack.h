/*
 * zc_eng_pack.h — ZCEngine Zero-Copy FlatTape `.zcpack` Asset Container
 *
 * Design (Defold App-Manifest + FlatTape Boot-Slice + Morton Tiled Textures):
 *   - Single page-aligned binary file (`magic = 0x5A43504B` "ZCPK", version 1)
 *   - Resident Boot-Slice (< 4 MiB): 3 procedural 3D meshes, 10 fixed PSO descriptors,
 *     and low-res mip 2 (16x16) for all 4 Morton-tiled materials
 *   - Streaming HD Mips: mip 1 (64x64) and mip 0 (256x256) mapped directly via mmap
 *     and selectively counted/sampled per quality tier (`low`/`potato` never page in mip 0/1)
 *   - ZERO malloc/calloc/realloc/free, strict-aliasing-safe memcpy decoding
 */

#ifndef ZC_ENG_PACK_H
#define ZC_ENG_PACK_H

#include "zc_eng_arena.h"

#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_PACK_MAGIC 0x5A43504BU /* "ZCPK" little-endian */
#define ZC_PACK_VERSION 1U
#define ZC_PACK_HDR_BYTES 64U
#define ZC_PACK_MESH_COUNT 3U
#define ZC_PACK_MAT_COUNT 4U
#define ZC_PACK_MIP_COUNT 3U
#define ZC_PACK_PSO_COUNT 10U
#define ZC_PACK_MAX_BOOT_SLICE (4U * 1024U * 1024U)

/* Fixed texture mip dimensions (Morton Z-order tiled RGB8 = 3 bytes/texel) */
#define ZC_PACK_MIP0_DIM 256U /* HD: 256*256*3 = 196608 B per material */
#define ZC_PACK_MIP1_DIM 64U  /* MD:  64*64*3  =  12288 B per material */
#define ZC_PACK_MIP2_DIM 16U  /* Boot: 16*16*3 =    768 B per material */

/* Quality tiers */
#define ZC_TIER_ULTRA 0U
#define ZC_TIER_HIGH 1U
#define ZC_TIER_MEDIUM 2U
#define ZC_TIER_LOW 3U
#define ZC_TIER_POTATO 4U
#define ZC_TIER_COUNT 5U

/* Procedural 3D mesh identifiers */
#define ZC_MESH_CUBE 0U
#define ZC_MESH_PYRAMID 1U
#define ZC_MESH_GROUND 2U

typedef struct ZcEngVertexQ16 {
    int32_t x;
    int32_t y;
    int32_t z;
    uint16_t u; /* 0..65535 */
    uint16_t v; /* 0..65535 */
} ZcEngVertexQ16;

typedef struct ZcEngMeshDesc {
    uint32_t vert_offset;
    uint32_t vert_count;
    uint32_t idx_offset;
    uint32_t idx_count;
    uint32_t lod_coarse_idx_count; /* subset of triangles for low/potato */
    uint32_t pad;
} ZcEngMeshDesc;

typedef struct ZcEngPsoDesc {
    uint32_t pso_id;
    uint32_t stage_flags;
    uint32_t spirv_hash;
    uint32_t pad;
} ZcEngPsoDesc;

typedef struct ZcEngPackHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t page_size;
    uint32_t mesh_count;
    uint32_t mat_count;
    uint32_t pso_count;
    uint32_t boot_slice_bytes;
    uint32_t total_bytes;
    uint32_t mesh_table_off;
    uint32_t pso_table_off;
    uint32_t mip2_off; /* Boot-Slice resident 16x16 Morton textures */
    uint32_t mip1_off; /* Streamed 64x64 Morton textures */
    uint32_t mip0_off; /* Streamed 256x256 Morton textures */
    uint32_t pad;
    uint64_t payload_fnv1a;
} ZcEngPackHeader;

typedef struct ZcEngPack {
    const uint8_t *mapped;
    size_t mapped_bytes;
    ZcEngPackHeader hdr;
    uint32_t active_tier;
    uint32_t min_mip_loaded;      /* 0=Ultra/High, 1=Medium, 2=Low/Potato */
    size_t resident_mip_bytes;    /* bytes actually committed/sampled for tier */
    uint64_t mount_time_ns;
    bool valid;
} ZcEngPack;

/* 2D Morton Z-order interleave for 8-bit coordinates (up to 256x256) */
static inline uint32_t zc_eng_part1by1(uint32_t x) {
    x &= 0x000000FFu;
    x = (x | (x << 4u)) & 0x00000F0Fu;
    x = (x | (x << 2u)) & 0x00003333u;
    x = (x | (x << 1u)) & 0x00005555u;
    return x;
}

static inline uint32_t zc_eng_morton2d(uint32_t x, uint32_t y) {
    return zc_eng_part1by1(x) | (zc_eng_part1by1(y) << 1u);
}

static inline uint32_t zc_eng_mip_dim(uint32_t mip_level) {
    if (mip_level == 0u) return ZC_PACK_MIP0_DIM;
    if (mip_level == 1u) return ZC_PACK_MIP1_DIM;
    return ZC_PACK_MIP2_DIM;
}

static inline uint32_t zc_eng_min_mip_for_tier(uint32_t tier) {
    if (tier <= ZC_TIER_HIGH) return 0u;
    if (tier == ZC_TIER_MEDIUM) return 1u;
    return 2u;
}

static inline uint32_t zc_eng_mip_level_bytes(uint32_t mip_level) {
    uint32_t d = zc_eng_mip_dim(mip_level);
    return d * d * 3u * ZC_PACK_MAT_COUNT;
}

/* Deterministic procedural material generator (zero floats) */
static inline void zc_eng_eval_material_texel(uint32_t mat_id, uint32_t x, uint32_t y,
                                              uint32_t dim, uint8_t out_rgb[3]) {
    uint32_t u = (x * 256u) / dim;
    uint32_t v = (y * 256u) / dim;
    uint32_t chk = ((u >> 5u) ^ (v >> 5u)) & 1u;
    uint32_t fine = ((u >> 3u) ^ (v >> 3u)) & 1u;
    uint32_t edge = (u < 12u || u > 243u || v < 12u || v > 243u) ? 1u : 0u;

    if (mat_id == 0u) {
        /* Ground: slate carbon grid */
        if (edge != 0u) {
            out_rgb[0] = 52u; out_rgb[1] = 82u; out_rgb[2] = 112u;
        } else if (chk != 0u) {
            out_rgb[0] = 38u; out_rgb[1] = 44u; out_rgb[2] = 54u;
        } else {
            out_rgb[0] = 28u; out_rgb[1] = 32u; out_rgb[2] = 40u;
        }
    } else if (mat_id == 1u) {
        /* Hero cube: cyan-emerald anodized alloy */
        uint32_t accent = fine != 0u ? 18u : 0u;
        out_rgb[0] = (uint8_t)(edge != 0u ? 180u : (36u + accent));
        out_rgb[1] = (uint8_t)(edge != 0u ? 235u : (175u + accent));
        out_rgb[2] = (uint8_t)(edge != 0u ? 245u : (198u + (chk * 20u)));
    } else if (mat_id == 2u) {
        /* Beacon pyramid: amber-copper industrial */
        uint32_t stripe = ((u + v) >> 5u) & 1u;
        out_rgb[0] = (uint8_t)(edge != 0u ? 255u : (stripe != 0u ? 232u : 196u));
        out_rgb[1] = (uint8_t)(edge != 0u ? 210u : (stripe != 0u ? 132u : 94u));
        out_rgb[2] = (uint8_t)(edge != 0u ? 96u : (42u + fine * 14u));
    } else {
        /* Accent prism: cobalt-violet sovereign */
        out_rgb[0] = (uint8_t)(edge != 0u ? 220u : (112u + chk * 28u));
        out_rgb[1] = (uint8_t)(edge != 0u ? 180u : (86u + fine * 20u));
        out_rgb[2] = (uint8_t)(edge != 0u ? 255u : (224u - chk * 24u));
    }
}

static inline size_t zc_eng_pack_write_bytes(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t written = 0u;
    while (written < len) {
        ssize_t n = write(fd, p + written, len - written);
        if (n <= 0) {
            return written;
        }
        written += (size_t)n;
    }
    return written;
}

static inline int zc_eng_pack_cook(const char *path, ZcEngArena *scratch) {
    if (path == NULL || scratch == NULL || scratch->sealed) {
        return ZC_ENG_ERR_ARG;
    }
    size_t ps = zc_eng_os_page_size();
    const int32_t Q1 = 65536;
    const int32_t HALF = 32768;

    /* Procedural geometry: cube (8v, 12t), pyramid (5v, 6t), ground quad (4v, 2t) */
    const ZcEngVertexQ16 cube_v[8] = {
        {-HALF, -HALF, -HALF,     0u,     0u},
        { HALF, -HALF, -HALF, 65535u,     0u},
        { HALF,  HALF, -HALF, 65535u, 65535u},
        {-HALF,  HALF, -HALF,     0u, 65535u},
        {-HALF, -HALF,  HALF,     0u,     0u},
        { HALF, -HALF,  HALF, 65535u,     0u},
        { HALF,  HALF,  HALF, 65535u, 65535u},
        {-HALF,  HALF,  HALF,     0u, 65535u},
    };
    const uint16_t cube_i[36] = {
        0u, 2u, 1u, 0u, 3u, 2u, /* -Z front */
        4u, 5u, 6u, 4u, 6u, 7u, /* +Z back */
        0u, 1u, 5u, 0u, 5u, 4u, /* -Y bottom */
        3u, 6u, 2u, 3u, 7u, 6u, /* +Y top */
        0u, 4u, 7u, 0u, 7u, 3u, /* -X left */
        1u, 2u, 6u, 1u, 6u, 5u  /* +X right */
    };

    const ZcEngVertexQ16 pyr_v[5] = {
        {-HALF, -HALF, -HALF,     0u,     0u},
        { HALF, -HALF, -HALF, 65535u,     0u},
        { HALF, -HALF,  HALF, 65535u, 65535u},
        {-HALF, -HALF,  HALF,     0u, 65535u},
        {    0,  HALF,     0, 32768u, 32768u},
    };
    const uint16_t pyr_i[18] = {
        0u, 1u, 4u,
        1u, 2u, 4u,
        2u, 3u, 4u,
        3u, 0u, 4u,
        0u, 2u, 1u,
        0u, 3u, 2u
    };

    const int32_t GW = 10 * Q1;
    const int32_t GD = 7 * Q1;
    const ZcEngVertexQ16 gnd_v[4] = {
        {-GW, 0, -GD,     0u,     0u},
        { GW, 0, -GD, 65535u,     0u},
        { GW, 0,  GD, 65535u, 65535u},
        {-GW, 0,  GD,     0u, 65535u},
    };
    const uint16_t gnd_i[6] = {
        0u, 1u, 2u, 0u, 2u, 3u
    };

    /* Compute section layout (page-aligned Boot-Slice vs HD mips) */
    size_t mesh_table_off = ZC_PACK_HDR_BYTES;
    size_t pso_table_off = mesh_table_off + ZC_PACK_MESH_COUNT * sizeof(ZcEngMeshDesc);
    size_t geom_off = pso_table_off + ZC_PACK_PSO_COUNT * sizeof(ZcEngPsoDesc);
    geom_off = (geom_off + 15u) & ~((size_t)15u);

    size_t cube_v_off = geom_off;
    size_t cube_i_off = cube_v_off + sizeof(cube_v);
    size_t pyr_v_off = (cube_i_off + sizeof(cube_i) + 15u) & ~((size_t)15u);
    size_t pyr_i_off = pyr_v_off + sizeof(pyr_v);
    size_t gnd_v_off = (pyr_i_off + sizeof(pyr_i) + 15u) & ~((size_t)15u);
    size_t gnd_i_off = gnd_v_off + sizeof(gnd_v);

    size_t mip2_off = (gnd_i_off + sizeof(gnd_i) + 63u) & ~((size_t)63u);
    size_t mip2_bytes = zc_eng_mip_level_bytes(2u);

    size_t boot_slice_bytes = 0u;
    if (!zc_eng_align_up(mip2_off + mip2_bytes, ps, &boot_slice_bytes)) {
        return ZC_ENG_ERR_OVERFLOW;
    }
    if (boot_slice_bytes > ZC_PACK_MAX_BOOT_SLICE) {
        return ZC_ENG_ERR_OVERFLOW;
    }

    size_t mip1_off = boot_slice_bytes;
    size_t mip1_bytes = zc_eng_mip_level_bytes(1u);
    size_t mip0_off = 0u;
    if (!zc_eng_align_up(mip1_off + mip1_bytes, ps, &mip0_off)) {
        return ZC_ENG_ERR_OVERFLOW;
    }
    size_t mip0_bytes = zc_eng_mip_level_bytes(0u);
    size_t total_bytes = 0u;
    if (!zc_eng_align_up(mip0_off + mip0_bytes, ps, &total_bytes)) {
        return ZC_ENG_ERR_OVERFLOW;
    }

    /* Stage pack in scratch arena (zero heap malloc!) */
    size_t saved_used = scratch->used_bytes;
    uint8_t *buf = zc_eng_arena_carve(scratch, total_bytes, ps);
    if (buf == NULL) {
        return ZC_ENG_ERR_OOM;
    }
    memset(buf, 0, total_bytes);

    /* Write mesh descriptors */
    ZcEngMeshDesc mdesc[ZC_PACK_MESH_COUNT];
    mdesc[ZC_MESH_CUBE].vert_offset = (uint32_t)cube_v_off;
    mdesc[ZC_MESH_CUBE].vert_count = 8u;
    mdesc[ZC_MESH_CUBE].idx_offset = (uint32_t)cube_i_off;
    mdesc[ZC_MESH_CUBE].idx_count = 36u;
    mdesc[ZC_MESH_CUBE].lod_coarse_idx_count = 18u; /* 6 tris for potato */
    mdesc[ZC_MESH_CUBE].pad = 0u;

    mdesc[ZC_MESH_PYRAMID].vert_offset = (uint32_t)pyr_v_off;
    mdesc[ZC_MESH_PYRAMID].vert_count = 5u;
    mdesc[ZC_MESH_PYRAMID].idx_offset = (uint32_t)pyr_i_off;
    mdesc[ZC_MESH_PYRAMID].idx_count = 18u;
    mdesc[ZC_MESH_PYRAMID].lod_coarse_idx_count = 12u;
    mdesc[ZC_MESH_PYRAMID].pad = 0u;

    mdesc[ZC_MESH_GROUND].vert_offset = (uint32_t)gnd_v_off;
    mdesc[ZC_MESH_GROUND].vert_count = 4u;
    mdesc[ZC_MESH_GROUND].idx_offset = (uint32_t)gnd_i_off;
    mdesc[ZC_MESH_GROUND].idx_count = 6u;
    mdesc[ZC_MESH_GROUND].lod_coarse_idx_count = 6u;
    mdesc[ZC_MESH_GROUND].pad = 0u;

    for (uint32_t i = 0u; i < ZC_PACK_MESH_COUNT; i++) {
        uint8_t *d = buf + mesh_table_off + i * sizeof(ZcEngMeshDesc);
        zc_eng_put_le32(d + 0u, mdesc[i].vert_offset);
        zc_eng_put_le32(d + 4u, mdesc[i].vert_count);
        zc_eng_put_le32(d + 8u, mdesc[i].idx_offset);
        zc_eng_put_le32(d + 12u, mdesc[i].idx_count);
        zc_eng_put_le32(d + 16u, mdesc[i].lod_coarse_idx_count);
        zc_eng_put_le32(d + 20u, 0u);
    }

    /* Fixed 10-PSO manifest (zero permutation explosion) */
    for (uint32_t i = 0u; i < ZC_PACK_PSO_COUNT; i++) {
        uint8_t *d = buf + pso_table_off + i * sizeof(ZcEngPsoDesc);
        uint32_t sh = 0x5A430100u ^ (i * 0x9E3779B9u);
        zc_eng_put_le32(d + 0u, i);
        zc_eng_put_le32(d + 4u, (i < 4u) ? 1u : 2u);
        zc_eng_put_le32(d + 8u, sh);
        zc_eng_put_le32(d + 12u, 0u);
    }

    /* Write vertices & indices (explicit LE) */
    for (size_t i = 0u; i < 8u; i++) {
        uint8_t *d = buf + cube_v_off + i * 16u;
        zc_eng_put_le32(d + 0u, (uint32_t)cube_v[i].x);
        zc_eng_put_le32(d + 4u, (uint32_t)cube_v[i].y);
        zc_eng_put_le32(d + 8u, (uint32_t)cube_v[i].z);
        zc_eng_put_le16(d + 12u, cube_v[i].u);
        zc_eng_put_le16(d + 14u, cube_v[i].v);
    }
    for (size_t i = 0u; i < 36u; i++) zc_eng_put_le16(buf + cube_i_off + i * 2u, cube_i[i]);

    for (size_t i = 0u; i < 5u; i++) {
        uint8_t *d = buf + pyr_v_off + i * 16u;
        zc_eng_put_le32(d + 0u, (uint32_t)pyr_v[i].x);
        zc_eng_put_le32(d + 4u, (uint32_t)pyr_v[i].y);
        zc_eng_put_le32(d + 8u, (uint32_t)pyr_v[i].z);
        zc_eng_put_le16(d + 12u, pyr_v[i].u);
        zc_eng_put_le16(d + 14u, pyr_v[i].v);
    }
    for (size_t i = 0u; i < 18u; i++) zc_eng_put_le16(buf + pyr_i_off + i * 2u, pyr_i[i]);

    for (size_t i = 0u; i < 4u; i++) {
        uint8_t *d = buf + gnd_v_off + i * 16u;
        zc_eng_put_le32(d + 0u, (uint32_t)gnd_v[i].x);
        zc_eng_put_le32(d + 4u, (uint32_t)gnd_v[i].y);
        zc_eng_put_le32(d + 8u, (uint32_t)gnd_v[i].z);
        zc_eng_put_le16(d + 12u, gnd_v[i].u);
        zc_eng_put_le16(d + 14u, gnd_v[i].v);
    }
    for (size_t i = 0u; i < 6u; i++) zc_eng_put_le16(buf + gnd_i_off + i * 2u, gnd_i[i]);

    /* Write Morton-tiled textures for mip 2 (boot), mip 1 (mid), mip 0 (HD) */
    const size_t mip_offs[3] = {mip0_off, mip1_off, mip2_off};
    for (uint32_t mip = 0u; mip < ZC_PACK_MIP_COUNT; mip++) {
        uint32_t dim = zc_eng_mip_dim(mip);
        size_t mat_stride = (size_t)dim * (size_t)dim * 3u;
        for (uint32_t m = 0u; m < ZC_PACK_MAT_COUNT; m++) {
            uint8_t *dst = buf + mip_offs[mip] + m * mat_stride;
            for (uint32_t y = 0u; y < dim; y++) {
                for (uint32_t x = 0u; x < dim; x++) {
                    uint32_t z = zc_eng_morton2d(x, y);
                    uint8_t rgb[3];
                    zc_eng_eval_material_texel(m, x, y, dim, rgb);
                    dst[z * 3u + 0u] = rgb[0];
                    dst[z * 3u + 1u] = rgb[1];
                    dst[z * 3u + 2u] = rgb[2];
                }
            }
        }
    }

    /* Payload checksum covers everything after the 64-byte header */
    uint64_t hash = zc_eng_fnv1a_init();
    hash = zc_eng_fnv1a_update(hash, buf + ZC_PACK_HDR_BYTES, total_bytes - ZC_PACK_HDR_BYTES);

    /* Write 64-byte LE header */
    zc_eng_put_le32(buf + 0u, ZC_PACK_MAGIC);
    zc_eng_put_le32(buf + 4u, ZC_PACK_VERSION);
    zc_eng_put_le32(buf + 8u, (uint32_t)ps);
    zc_eng_put_le32(buf + 12u, ZC_PACK_MESH_COUNT);
    zc_eng_put_le32(buf + 16u, ZC_PACK_MAT_COUNT);
    zc_eng_put_le32(buf + 20u, ZC_PACK_PSO_COUNT);
    zc_eng_put_le32(buf + 24u, (uint32_t)boot_slice_bytes);
    zc_eng_put_le32(buf + 28u, (uint32_t)total_bytes);
    zc_eng_put_le32(buf + 32u, (uint32_t)mesh_table_off);
    zc_eng_put_le32(buf + 36u, (uint32_t)pso_table_off);
    zc_eng_put_le32(buf + 40u, (uint32_t)mip2_off);
    zc_eng_put_le32(buf + 44u, (uint32_t)mip1_off);
    zc_eng_put_le32(buf + 48u, (uint32_t)mip0_off);
    zc_eng_put_le32(buf + 52u, 0u);
    zc_eng_put_le64(buf + 56u, hash);

    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        scratch->used_bytes = saved_used;
        return ZC_ENG_ERR_OS;
    }
    size_t wr = zc_eng_pack_write_bytes(fd, buf, total_bytes);
    int rc_close = close(fd);
    scratch->used_bytes = saved_used;
    if (wr != total_bytes || rc_close != 0) {
        return ZC_ENG_ERR_OS;
    }
    return ZC_ENG_OK;
}

static inline size_t zc_eng_pack_resident_bytes_for_tier(uint32_t tier) {
    uint32_t min_mip = zc_eng_min_mip_for_tier(tier);
    size_t sum = 0u;
    for (uint32_t m = min_mip; m < ZC_PACK_MIP_COUNT; m++) {
        sum += (size_t)zc_eng_mip_level_bytes(m);
    }
    return sum;
}

static inline int zc_eng_pack_mount(ZcEngPack *out, const char *path, uint32_t quality_tier) {
    if (out == NULL || path == NULL) {
        return ZC_ENG_ERR_ARG;
    }
    memset(out, 0, sizeof(*out));
    uint64_t t0 = zc_eng_now_ns();

    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return ZC_ENG_ERR_OS;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < (off_t)ZC_PACK_HDR_BYTES) {
        close(fd);
        return ZC_ENG_ERR_OS;
    }
    size_t sz = (size_t)st.st_size;
    void *map = mmap(NULL, sz, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) {
        return ZC_ENG_ERR_OS;
    }
    const uint8_t *b = (const uint8_t *)map;
    ZcEngPackHeader h;
    h.magic = zc_eng_get_le32(b + 0u);
    h.version = zc_eng_get_le32(b + 4u);
    h.page_size = zc_eng_get_le32(b + 8u);
    h.mesh_count = zc_eng_get_le32(b + 12u);
    h.mat_count = zc_eng_get_le32(b + 16u);
    h.pso_count = zc_eng_get_le32(b + 20u);
    h.boot_slice_bytes = zc_eng_get_le32(b + 24u);
    h.total_bytes = zc_eng_get_le32(b + 28u);
    h.mesh_table_off = zc_eng_get_le32(b + 32u);
    h.pso_table_off = zc_eng_get_le32(b + 36u);
    h.mip2_off = zc_eng_get_le32(b + 40u);
    h.mip1_off = zc_eng_get_le32(b + 44u);
    h.mip0_off = zc_eng_get_le32(b + 48u);
    h.pad = zc_eng_get_le32(b + 52u);
    h.payload_fnv1a = zc_eng_get_le64(b + 56u);

    if (h.magic != ZC_PACK_MAGIC || h.version != ZC_PACK_VERSION ||
        h.total_bytes != sz || h.mesh_count != ZC_PACK_MESH_COUNT ||
        h.mat_count != ZC_PACK_MAT_COUNT || h.boot_slice_bytes > sz ||
        h.boot_slice_bytes > ZC_PACK_MAX_BOOT_SLICE) {
        munmap(map, sz);
        return ZC_ENG_ERR_ARG;
    }

    uint64_t check = zc_eng_fnv1a_init();
    check = zc_eng_fnv1a_update(check, b + ZC_PACK_HDR_BYTES, sz - ZC_PACK_HDR_BYTES);
    if (check != h.payload_fnv1a) {
        munmap(map, sz);
        return ZC_ENG_ERR_ARG;
    }

    out->mapped = b;
    out->mapped_bytes = sz;
    out->hdr = h;
    out->active_tier = quality_tier < ZC_TIER_COUNT ? quality_tier : ZC_TIER_ULTRA;
    out->min_mip_loaded = zc_eng_min_mip_for_tier(out->active_tier);
    out->resident_mip_bytes = zc_eng_pack_resident_bytes_for_tier(out->active_tier);
    out->mount_time_ns = zc_eng_now_ns() - t0;
    out->valid = true;
    return ZC_ENG_OK;
}

static inline void zc_eng_pack_set_tier(ZcEngPack *pack, uint32_t tier) {
    if (pack == NULL || !pack->valid) return;
    pack->active_tier = tier < ZC_TIER_COUNT ? tier : ZC_TIER_ULTRA;
    pack->min_mip_loaded = zc_eng_min_mip_for_tier(pack->active_tier);
    pack->resident_mip_bytes = zc_eng_pack_resident_bytes_for_tier(pack->active_tier);
}

static inline void zc_eng_pack_unmount(ZcEngPack *pack) {
    if (pack == NULL) return;
    if (pack->mapped != NULL && pack->mapped_bytes != 0u) {
        (void)munmap((void *)(uintptr_t)pack->mapped, pack->mapped_bytes);
    }
    memset(pack, 0, sizeof(*pack));
}

static inline bool zc_eng_pack_sample_morton(const ZcEngPack *pack, uint32_t mat_id,
                                             uint16_t u16, uint16_t v16,
                                             uint8_t out_rgb[3]) {
    if (pack == NULL || !pack->valid || mat_id >= ZC_PACK_MAT_COUNT) {
        out_rgb[0] = 255u; out_rgb[1] = 0u; out_rgb[2] = 255u;
        return false;
    }
    uint32_t mip = pack->min_mip_loaded;
    uint32_t dim = zc_eng_mip_dim(mip);
    size_t base_off = (mip == 0u) ? (size_t)pack->hdr.mip0_off :
                      (mip == 1u) ? (size_t)pack->hdr.mip1_off :
                                    (size_t)pack->hdr.mip2_off;
    size_t mat_stride = (size_t)dim * (size_t)dim * 3u;
    uint32_t tx = ((uint32_t)u16 * (dim - 1u)) / 65535u;
    uint32_t ty = ((uint32_t)v16 * (dim - 1u)) / 65535u;
    uint32_t z = zc_eng_morton2d(tx, ty);
    size_t off = base_off + (size_t)mat_id * mat_stride + (size_t)z * 3u;
    if (off + 3u > pack->mapped_bytes) {
        out_rgb[0] = 255u; out_rgb[1] = 0u; out_rgb[2] = 255u;
        return false;
    }
    out_rgb[0] = pack->mapped[off + 0u];
    out_rgb[1] = pack->mapped[off + 1u];
    out_rgb[2] = pack->mapped[off + 2u];
    return true;
}

static inline ZcEngMeshDesc zc_eng_pack_get_mesh(const ZcEngPack *pack, uint32_t mesh_id) {
    ZcEngMeshDesc m;
    memset(&m, 0, sizeof(m));
    if (pack == NULL || !pack->valid || mesh_id >= ZC_PACK_MESH_COUNT) {
        return m;
    }
    const uint8_t *d = pack->mapped + pack->hdr.mesh_table_off + mesh_id * sizeof(ZcEngMeshDesc);
    m.vert_offset = zc_eng_get_le32(d + 0u);
    m.vert_count = zc_eng_get_le32(d + 4u);
    m.idx_offset = zc_eng_get_le32(d + 8u);
    m.idx_count = zc_eng_get_le32(d + 12u);
    m.lod_coarse_idx_count = zc_eng_get_le32(d + 16u);
    m.pad = 0u;
    return m;
}

static inline ZcEngVertexQ16 zc_eng_pack_get_vertex(const ZcEngPack *pack, const ZcEngMeshDesc *m, uint32_t idx) {
    ZcEngVertexQ16 v;
    memset(&v, 0, sizeof(v));
    size_t off = (size_t)m->vert_offset + (size_t)idx * 16u;
    if (pack == NULL || !pack->valid || off + 16u > pack->mapped_bytes) {
        return v;
    }
    const uint8_t *d = pack->mapped + off;
    v.x = (int32_t)zc_eng_get_le32(d + 0u);
    v.y = (int32_t)zc_eng_get_le32(d + 4u);
    v.z = (int32_t)zc_eng_get_le32(d + 8u);
    v.u = zc_eng_get_le16(d + 12u);
    v.v = zc_eng_get_le16(d + 14u);
    return v;
}

static inline uint16_t zc_eng_pack_get_index(const ZcEngPack *pack, const ZcEngMeshDesc *m, uint32_t idx) {
    size_t off = (size_t)m->idx_offset + (size_t)idx * 2u;
    if (pack == NULL || !pack->valid || off + 2u > pack->mapped_bytes) {
        return 0u;
    }
    return zc_eng_get_le16(pack->mapped + off);
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_ENG_PACK_H */
