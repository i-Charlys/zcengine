/*
 * zc_eng_arena.h — ZCEngine Single-Boot OS-Reserved Static Arena & Monotonic Clock
 *
 * Strictly ISO C11 header-only runtime:
 *   - ZERO stdlib heap allocation (never calls malloc/calloc/realloc/free)
 *   - Dynamic OS page size query (sysconf(_SC_PAGESIZE): 16 KiB ARM64 / 4 KiB x86-64)
 *   - 128-byte aligned bump carving (prevents false sharing across ARM64 & x86-64)
 *   - seal() permanently freezes allocation before the hot loop begins
 *   - Portable across Linux (GCC/Clang), macOS ARM64, and Windows (MSVC/MinGW)
 */

#ifndef ZC_ENG_ARENA_H
#define ZC_ENG_ARENA_H

#if !defined(_WIN32)
#  if !defined(_POSIX_C_SOURCE) || _POSIX_C_SOURCE < 200809L
#    undef _POSIX_C_SOURCE
#    define _POSIX_C_SOURCE 200809L
#  endif
#  if !defined(_DEFAULT_SOURCE) && !defined(_GNU_SOURCE)
#    define _DEFAULT_SOURCE
#  endif
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  include <sys/mman.h>
#  include <time.h>
#  include <unistd.h>
#  if defined(MAP_ANONYMOUS)
#    define ZC_ENG_MAP_ANON MAP_ANONYMOUS
#  elif defined(MAP_ANON)
#    define ZC_ENG_MAP_ANON MAP_ANON
#  else
#    error "zc_eng_arena.h: MAP_ANONYMOUS / MAP_ANON unavailable"
#  endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_ENG_ARENA_ALIGN 128u

#define ZC_ENG_OK 0
#define ZC_ENG_ERR_ARG (-1)
#define ZC_ENG_ERR_OVERFLOW (-2)
#define ZC_ENG_ERR_OS (-3)
#define ZC_ENG_ERR_SEALED (-4)
#define ZC_ENG_ERR_OOM (-5)

typedef struct ZcEngArena {
    uint8_t *base;
    size_t reserved_bytes;
    size_t used_bytes;
    size_t page_size;
    uint32_t carve_count;
    uint32_t sealed_reject_count;
    bool sealed;
} ZcEngArena;

static inline bool zc_eng_is_pow2(size_t x) {
    return (x != 0u) && ((x & (x - 1u)) == 0u);
}

static inline bool zc_eng_align_up(size_t val, size_t align, size_t *out) {
    if (out == NULL || !zc_eng_is_pow2(align)) {
        return false;
    }
    size_t mask = align - 1u;
    if (val > SIZE_MAX - mask) {
        return false;
    }
    *out = (val + mask) & ~mask;
    return true;
}

static inline size_t zc_eng_os_page_size(void) {
#if defined(_WIN32)
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    size_t ps = (size_t)si.dwPageSize;
    return zc_eng_is_pow2(ps) && ps >= 4096u ? ps : 4096u;
#else
    long ps = sysconf(_SC_PAGESIZE);
    if (ps >= 4096 && zc_eng_is_pow2((size_t)ps)) {
        return (size_t)ps;
    }
    return 4096u;
#endif
}

static inline int zc_eng_arena_init(ZcEngArena *a, size_t min_bytes) {
    if (a == NULL || min_bytes == 0u) {
        return ZC_ENG_ERR_ARG;
    }
    memset(a, 0, sizeof(*a));
    size_t ps = zc_eng_os_page_size();
    size_t rounded = 0u;
    if (!zc_eng_align_up(min_bytes, ps, &rounded)) {
        return ZC_ENG_ERR_OVERFLOW;
    }
#if defined(_WIN32)
    void *ptr = VirtualAlloc(NULL, rounded, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (ptr == NULL) {
        return ZC_ENG_ERR_OS;
    }
#else
    void *ptr = mmap(NULL, rounded, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | ZC_ENG_MAP_ANON, -1, 0);
    if (ptr == MAP_FAILED) {
        return ZC_ENG_ERR_OS;
    }
#endif
    a->base = (uint8_t *)ptr;
    a->reserved_bytes = rounded;
    a->used_bytes = 0u;
    a->page_size = ps;
    a->carve_count = 0u;
    a->sealed_reject_count = 0u;
    a->sealed = false;
    return ZC_ENG_OK;
}

static inline uint8_t *zc_eng_arena_carve(ZcEngArena *a, size_t bytes, size_t align) {
    if (a == NULL || a->base == NULL || bytes == 0u) {
        return NULL;
    }
    if (a->sealed) {
        a->sealed_reject_count++;
        return NULL;
    }
    size_t eff_align = align < ZC_ENG_ARENA_ALIGN ? ZC_ENG_ARENA_ALIGN : align;
    size_t start = 0u;
    if (!zc_eng_align_up(a->used_bytes, eff_align, &start)) {
        return NULL;
    }
    if (bytes > a->reserved_bytes - start) {
        return NULL;
    }
    uint8_t *ptr = a->base + start;
    a->used_bytes = start + bytes;
    a->carve_count++;
    return ptr;
}

static inline void zc_eng_arena_seal(ZcEngArena *a) {
    if (a != NULL) {
        a->sealed = true;
    }
}

static inline void zc_eng_arena_release(ZcEngArena *a) {
    if (a == NULL) {
        return;
    }
    if (a->base != NULL && a->reserved_bytes != 0u) {
#if defined(_WIN32)
        (void)VirtualFree(a->base, 0u, MEM_RELEASE);
#else
        (void)munmap(a->base, a->reserved_bytes);
#endif
    }
    memset(a, 0, sizeof(*a));
}

static inline uint64_t zc_eng_now_ns(void) {
#if defined(_WIN32)
    static LARGE_INTEGER freq;
    LARGE_INTEGER counter;
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    QueryPerformanceCounter(&counter);
    return (uint64_t)((counter.QuadPart / freq.QuadPart) * 1000000000LL +
                      ((counter.QuadPart % freq.QuadPart) * 1000000000LL) / freq.QuadPart);
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0u;
    }
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
#endif
}

/* FNV-1a 64-bit deterministic hash */
static inline uint64_t zc_eng_fnv1a_init(void) {
    return 14695981039346656037ULL;
}

static inline uint64_t zc_eng_fnv1a_update(uint64_t h, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0u; i < len; i++) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static inline uint64_t zc_eng_fnv1a_u32(uint64_t h, uint32_t v) {
    uint8_t b[4];
    b[0] = (uint8_t)(v & 0xFFu);
    b[1] = (uint8_t)((v >> 8u) & 0xFFu);
    b[2] = (uint8_t)((v >> 16u) & 0xFFu);
    b[3] = (uint8_t)((v >> 24u) & 0xFFu);
    return zc_eng_fnv1a_update(h, b, 4u);
}

/* Strict-aliasing-safe little-endian helpers */
static inline void zc_eng_put_le16(uint8_t *dst, uint16_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8u) & 0xFFu);
}

static inline void zc_eng_put_le32(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8u) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16u) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24u) & 0xFFu);
}

static inline void zc_eng_put_le64(uint8_t *dst, uint64_t v) {
    for (unsigned i = 0u; i < 8u; i++) {
        dst[i] = (uint8_t)((v >> (i * 8u)) & 0xFFu);
    }
}

static inline uint16_t zc_eng_get_le16(const uint8_t *src) {
    return (uint16_t)((uint16_t)src[0] | ((uint16_t)src[1] << 8u));
}

static inline uint32_t zc_eng_get_le32(const uint8_t *src) {
    return (uint32_t)src[0] |
           ((uint32_t)src[1] << 8u) |
           ((uint32_t)src[2] << 16u) |
           ((uint32_t)src[3] << 24u);
}

static inline uint64_t zc_eng_get_le64(const uint8_t *src) {
    uint64_t v = 0u;
    for (unsigned i = 0u; i < 8u; i++) {
        v |= ((uint64_t)src[i]) << (i * 8u);
    }
    return v;
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_ENG_ARENA_H */
