/*
 * zc_video_studio.h — ZCEngine Zero-Malloc Code-to-Cinema Director & RIFF AVI Muxer
 *
 * Strictly ISO C11 header-only runtime:
 *   - Declarative multi-shot camera timeline (optical zoom, pan, smoothstep easing,
 *     deterministic handheld/impact shake, temporal motion blur, 2.39:1 letterbox,
 *     smooth fade-in/out, crisp post-tonemap title & subtitle banners)
 *   - Zero-dependency interleaved RIFF AVI 1.0 muxer (uncompressed 24-bit BGR bottom-up
 *     + sample-locked 48 kHz 16-bit stereo PCM + idx1 seek index)
 *   - Exact A/V sync guarantee: total_audio_samples * fps == total_video_frames * sr
 *   - Built-in 4x2 Storyboard contact sheet (960x270 PPM) for instant visual review
 *   - ZERO heap allocations: all buffers carved once from ZcEngArena before seal()
 */

#ifndef ZC_VIDEO_STUDIO_H
#define ZC_VIDEO_STUDIO_H

#include "zc_eng_arena.h"
#include "zc_audio_pipe.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_STUDIO_MAX_SHOTS 16u
#define ZC_STUDIO_MAX_IDX   4096u
#define ZC_SB_COLS          4u
#define ZC_SB_ROWS          2u
#define ZC_SB_TW            240u
#define ZC_SB_TH            135u
#define ZC_SB_W             (ZC_SB_COLS * ZC_SB_TW)
#define ZC_SB_H             (ZC_SB_ROWS * ZC_SB_TH)

typedef struct ZcCinemaShot {
    uint32_t start_frame;
    uint32_t end_frame;   /* exclusive */
    float zoom_start;
    float zoom_end;
    float cx_start;       /* normalized [0..1] focus point */
    float cx_end;
    float cy_start;
    float cy_end;
    float shake_amp;      /* pixels */
    uint32_t fade_in;     /* frames */
    uint32_t fade_out;    /* frames */
    uint32_t letterbox_px;
    float motion_blur;    /* 0.0 .. 0.65 temporal trail blend */
    float music_intensity;
    char title[48];
    char subtitle[64];
} ZcCinemaShot;

typedef struct ZcAviIdxEntry {
    uint8_t id[4];
    uint32_t flags;
    uint32_t offset;
    uint32_t size;
} ZcAviIdxEntry;

typedef struct ZcAviWriter {
    FILE *fp;
    uint32_t width;
    uint32_t height;
    uint32_t fps;
    uint32_t audio_sr;
    uint32_t samples_per_frame;
    uint32_t frames_written;
    uint64_t audio_samples_written;
    uint32_t stride_bgr;
    uint32_t frame_bytes;
    uint32_t movi_size_off;
    uint32_t movi_data_start;
    uint32_t avih_frames_off;
    uint32_t vids_len_off;
    uint32_t auds_len_off;
    uint32_t idx_count;
    uint32_t idx_cap;
    ZcAviIdxEntry *idx;
    uint8_t *bgr_buf;
    uint8_t *pcm_buf;
} ZcAviWriter;

typedef struct ZcCinemaStudio {
    uint32_t out_w;
    uint32_t out_h;
    uint32_t fps;
    uint32_t audio_sr;
    uint32_t total_frames;
    uint32_t shot_count;
    ZcCinemaShot shots[ZC_STUDIO_MAX_SHOTS];
    /* Pre-allocated arena buffers */
    uint8_t *out_rgb;
    float *accum_rgb;
    uint8_t *sb_rgb;
    bool accum_valid;
    uint32_t sb_mask;
    uint64_t video_fnv1a;
    /* Embedded audio & muxers */
    ZcAudioPipe audio;
    ZcAviWriter avi;
    ZcWavWriter wav;
    bool has_avi;
    bool has_wav;
    char sb_path[512];
} ZcCinemaStudio;

/* Compact built-in 5x7 uppercase bitmap font (standalone for tests + titles) */
static inline void zc_st_glyph5x7(char c, uint8_t rows[7]) {
    static const uint8_t k_blank[7] = {0,0,0,0,0,0,0};
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    const uint8_t *g = k_blank;
    static const uint8_t A[7]={14,17,17,31,17,17,17}, B[7]={30,17,17,30,17,17,30},
        C[7]={14,17,16,16,16,17,14}, D[7]={30,17,17,17,17,17,30}, E[7]={31,16,16,30,16,16,31},
        F[7]={31,16,16,30,16,16,16}, G[7]={14,17,16,23,17,17,15}, H[7]={17,17,17,31,17,17,17},
        I[7]={14,4,4,4,4,4,14}, J[7]={7,2,2,2,18,18,12}, K[7]={17,18,20,24,20,18,17},
        L[7]={16,16,16,16,16,16,31}, M[7]={17,27,21,21,17,17,17}, N[7]={17,25,21,19,17,17,17},
        O[7]={14,17,17,17,17,17,14}, P[7]={30,17,17,30,16,16,16}, Q[7]={14,17,17,17,21,18,13},
        R[7]={30,17,17,30,20,18,17}, S[7]={15,16,16,14,1,1,30}, T[7]={31,4,4,4,4,4,4},
        U[7]={17,17,17,17,17,17,14}, V[7]={17,17,17,17,17,10,4}, W[7]={17,17,17,21,21,27,17},
        X[7]={17,17,10,4,10,17,17}, Y[7]={17,17,10,4,4,4,4}, Z[7]={31,1,2,4,8,16,31},
        D0[7]={14,17,19,21,25,17,14}, D1[7]={4,12,4,4,4,4,14}, D2[7]={14,17,1,6,8,16,31},
        D3[7]={30,1,1,14,1,1,30}, D4[7]={2,6,10,18,31,2,2}, D5[7]={31,16,30,1,1,17,14},
        D6[7]={14,16,30,17,17,17,14}, D7[7]={31,1,2,4,8,8,8}, D8[7]={14,17,17,14,17,17,14},
        D9[7]={14,17,17,15,1,1,14},
        COL[7]={0,4,4,0,4,4,0}, DSH[7]={0,0,0,31,0,0,0},
        DOT[7]={0,0,0,0,0,12,12}, APO[7]={4,4,8,0,0,0,0},
        SLH[7]={1,2,2,4,8,8,16}, EXL[7]={4,4,4,4,4,0,4};
    switch (c) {
    case 'A': g=A; break; case 'B': g=B; break; case 'C': g=C; break; case 'D': g=D; break;
    case 'E': g=E; break; case 'F': g=F; break; case 'G': g=G; break; case 'H': g=H; break;
    case 'I': g=I; break; case 'J': g=J; break; case 'K': g=K; break; case 'L': g=L; break;
    case 'M': g=M; break; case 'N': g=N; break; case 'O': g=O; break; case 'P': g=P; break;
    case 'Q': g=Q; break; case 'R': g=R; break; case 'S': g=S; break; case 'T': g=T; break;
    case 'U': g=U; break; case 'V': g=V; break; case 'W': g=W; break; case 'X': g=X; break;
    case 'Y': g=Y; break; case 'Z': g=Z; break;
    case '0': g=D0; break; case '1': g=D1; break; case '2': g=D2; break; case '3': g=D3; break;
    case '4': g=D4; break; case '5': g=D5; break; case '6': g=D6; break; case '7': g=D7; break;
    case '8': g=D8; break; case '9': g=D9; break;
    case ':': g=COL; break; case '-': g=DSH; break; case '.': g=DOT; break;
    case '\'': g=APO; break; case '/': g=SLH; break; case '!': g=EXL; break;
    default: g=k_blank; break;
    }
    memcpy(rows, g, 7u);
}

static inline void zc_st_draw_text_center(uint8_t *rgb, uint32_t w, uint32_t h,
                                          int32_t cy, int32_t sc, const char *txt,
                                          uint8_t r, uint8_t g, uint8_t b, uint8_t alpha) {
    if (rgb == NULL || txt == NULL || txt[0] == '\0' || sc < 1 || alpha == 0u) return;
    size_t len = strlen(txt);
    int32_t tw = (int32_t)len * 6 * sc - sc;
    int32_t x0 = ((int32_t)w - tw) / 2;
    for (size_t i = 0u; i < len; i++) {
        uint8_t rows[7];
        zc_st_glyph5x7(txt[i], rows);
        int32_t gx = x0 + (int32_t)i * 6 * sc;
        for (int row = 0; row < 7; row++) {
            for (int col = 0; col < 5; col++) {
                if (((rows[row] >> (4 - col)) & 1u) == 0u) continue;
                for (int dy = 0; dy < sc; dy++) {
                    int32_t py = cy + row * sc + dy;
                    if (py < 0 || py >= (int32_t)h) continue;
                    for (int dx = 0; dx < sc; dx++) {
                        int32_t px = gx + col * sc + dx;
                        if (px < 0 || px >= (int32_t)w) continue;
                        size_t o = ((size_t)py * (size_t)w + (size_t)px) * 3u;
                        uint32_t a = (uint32_t)alpha;
                        uint32_t ia = 255u - a;
                        rgb[o + 0u] = (uint8_t)((rgb[o + 0u] * ia + r * a) / 255u);
                        rgb[o + 1u] = (uint8_t)((rgb[o + 1u] * ia + g * a) / 255u);
                        rgb[o + 2u] = (uint8_t)((rgb[o + 2u] * ia + b * a) / 255u);
                    }
                }
            }
        }
    }
}

/* =========================================================================
 * RIFF AVI 1.0 Interleaved Muxer (uncompressed BGR24 + stereo PCM16 + idx1)
 * ========================================================================= */

static inline bool zc_avi_write_fourcc(FILE *fp, const char id[4]) {
    return fwrite(id, 1u, 4u, fp) == 4u;
}

static inline bool zc_avi_write_u32(FILE *fp, uint32_t v) {
    uint8_t b[4];
    zc_eng_put_le32(b, v);
    return fwrite(b, 1u, 4u, fp) == 4u;
}

static inline bool zc_avi_write_u16(FILE *fp, uint16_t v) {
    uint8_t b[2];
    zc_eng_put_le16(b, v);
    return fwrite(b, 1u, 2u, fp) == 2u;
}

static inline bool zc_avi_open(ZcAviWriter *aw, ZcEngArena *arena, const char *path,
                               uint32_t width, uint32_t height, uint32_t fps, uint32_t audio_sr) {
    if (aw == NULL || arena == NULL || path == NULL || width == 0u || height == 0u || fps == 0u) {
        return false;
    }
    if ((audio_sr % fps) != 0u) return false;
    memset(aw, 0, sizeof(*aw));

    uint32_t stride_bgr = (width * 3u + 3u) & ~3u;
    uint32_t frame_bytes = stride_bgr * height;
    uint32_t spf = audio_sr / fps;
    uint32_t pcm_bytes = spf * 4u; /* 2ch * 16-bit */

    aw->idx = (ZcAviIdxEntry *)zc_eng_arena_carve(arena, ZC_STUDIO_MAX_IDX * sizeof(ZcAviIdxEntry), 64u);
    aw->bgr_buf = zc_eng_arena_carve(arena, frame_bytes, 64u);
    aw->pcm_buf = zc_eng_arena_carve(arena, pcm_bytes, 64u);
    if (aw->idx == NULL || aw->bgr_buf == NULL || aw->pcm_buf == NULL) return false;

    FILE *fp = fopen(path, "wb");
    if (fp == NULL) return false;

    aw->fp = fp;
    aw->width = width;
    aw->height = height;
    aw->fps = fps;
    aw->audio_sr = audio_sr;
    aw->samples_per_frame = spf;
    aw->stride_bgr = stride_bgr;
    aw->frame_bytes = frame_bytes;
    aw->idx_cap = ZC_STUDIO_MAX_IDX;

    /* RIFF AVI header */
    (void)zc_avi_write_fourcc(fp, "RIFF");
    (void)zc_avi_write_u32(fp, 0u); /* patched on close */
    (void)zc_avi_write_fourcc(fp, "AVI ");

    /* LIST hdrl */
    (void)zc_avi_write_fourcc(fp, "LIST");
    long hdrl_size_pos = ftell(fp);
    (void)zc_avi_write_u32(fp, 0u);
    long hdrl_start = ftell(fp);
    (void)zc_avi_write_fourcc(fp, "hdrl");

    /* avih (56 bytes) */
    uint32_t us_per_frame = 1000000u / fps;
    uint32_t avg_bps = frame_bytes * fps + pcm_bytes * fps;
    (void)zc_avi_write_fourcc(fp, "avih");
    (void)zc_avi_write_u32(fp, 56u);
    (void)zc_avi_write_u32(fp, us_per_frame);
    (void)zc_avi_write_u32(fp, avg_bps);
    (void)zc_avi_write_u32(fp, 0u);
    (void)zc_avi_write_u32(fp, 0x10u); /* AVIF_HASINDEX */
    aw->avih_frames_off = (uint32_t)ftell(fp);
    (void)zc_avi_write_u32(fp, 0u); /* dwTotalFrames patched on close */
    (void)zc_avi_write_u32(fp, 0u);
    (void)zc_avi_write_u32(fp, 2u); /* 2 streams: video + audio */
    (void)zc_avi_write_u32(fp, frame_bytes);
    (void)zc_avi_write_u32(fp, width);
    (void)zc_avi_write_u32(fp, height);
    for (int i = 0; i < 4; i++) (void)zc_avi_write_u32(fp, 0u);

    /* LIST strl #0 — Video (vids / DIB BGR24) */
    (void)zc_avi_write_fourcc(fp, "LIST");
    long strl0_size_pos = ftell(fp);
    (void)zc_avi_write_u32(fp, 0u);
    long strl0_start = ftell(fp);
    (void)zc_avi_write_fourcc(fp, "strl");

    (void)zc_avi_write_fourcc(fp, "strh");
    (void)zc_avi_write_u32(fp, 56u);
    (void)zc_avi_write_fourcc(fp, "vids");
    (void)zc_avi_write_fourcc(fp, "DIB ");
    (void)zc_avi_write_u32(fp, 0u); /* flags */
    (void)zc_avi_write_u16(fp, 0u); /* priority */
    (void)zc_avi_write_u16(fp, 0u); /* language */
    (void)zc_avi_write_u32(fp, 0u); /* initial frames */
    (void)zc_avi_write_u32(fp, 1u); /* scale */
    (void)zc_avi_write_u32(fp, fps); /* rate */
    (void)zc_avi_write_u32(fp, 0u); /* start */
    aw->vids_len_off = (uint32_t)ftell(fp);
    (void)zc_avi_write_u32(fp, 0u); /* length patched on close */
    (void)zc_avi_write_u32(fp, frame_bytes);
    (void)zc_avi_write_u32(fp, 10000u);
    (void)zc_avi_write_u32(fp, 0u);
    (void)zc_avi_write_u16(fp, 0u); (void)zc_avi_write_u16(fp, 0u);
    (void)zc_avi_write_u16(fp, (uint16_t)width); (void)zc_avi_write_u16(fp, (uint16_t)height);

    (void)zc_avi_write_fourcc(fp, "strf");
    (void)zc_avi_write_u32(fp, 40u); /* BITMAPINFOHEADER */
    (void)zc_avi_write_u32(fp, 40u);
    (void)zc_avi_write_u32(fp, width);
    (void)zc_avi_write_u32(fp, height); /* positive = bottom-up BGR */
    (void)zc_avi_write_u16(fp, 1u);     /* planes */
    (void)zc_avi_write_u16(fp, 24u);    /* bpp */
    (void)zc_avi_write_u32(fp, 0u);     /* BI_RGB */
    (void)zc_avi_write_u32(fp, frame_bytes);
    for (int i = 0; i < 4; i++) (void)zc_avi_write_u32(fp, 0u);

    long strl0_end = ftell(fp);
    (void)fseek(fp, strl0_size_pos, SEEK_SET);
    (void)zc_avi_write_u32(fp, (uint32_t)(strl0_end - strl0_start));
    (void)fseek(fp, strl0_end, SEEK_SET);

    /* LIST strl #1 — Audio (auds / PCM 48kHz 16-bit stereo) */
    (void)zc_avi_write_fourcc(fp, "LIST");
    long strl1_size_pos = ftell(fp);
    (void)zc_avi_write_u32(fp, 0u);
    long strl1_start = ftell(fp);
    (void)zc_avi_write_fourcc(fp, "strl");

    (void)zc_avi_write_fourcc(fp, "strh");
    (void)zc_avi_write_u32(fp, 56u);
    (void)zc_avi_write_fourcc(fp, "auds");
    (void)zc_avi_write_u32(fp, 0u); /* fccHandler = 0 for PCM */
    (void)zc_avi_write_u32(fp, 0u);
    (void)zc_avi_write_u16(fp, 0u);
    (void)zc_avi_write_u16(fp, 0u);
    (void)zc_avi_write_u32(fp, 0u);
    (void)zc_avi_write_u32(fp, 1u);       /* scale */
    (void)zc_avi_write_u32(fp, audio_sr); /* rate */
    (void)zc_avi_write_u32(fp, 0u);
    aw->auds_len_off = (uint32_t)ftell(fp);
    (void)zc_avi_write_u32(fp, 0u);       /* length in samples, patched */
    (void)zc_avi_write_u32(fp, pcm_bytes);
    (void)zc_avi_write_u32(fp, 0xFFFFFFFFu);
    (void)zc_avi_write_u32(fp, 4u);       /* dwSampleSize = blockAlign */
    (void)zc_avi_write_u16(fp, 0u); (void)zc_avi_write_u16(fp, 0u);
    (void)zc_avi_write_u16(fp, 0u); (void)zc_avi_write_u16(fp, 0u);

    (void)zc_avi_write_fourcc(fp, "strf");
    (void)zc_avi_write_u32(fp, 18u); /* WAVEFORMATEX */
    (void)zc_avi_write_u16(fp, 1u);  /* WAVE_FORMAT_PCM */
    (void)zc_avi_write_u16(fp, 2u);  /* channels */
    (void)zc_avi_write_u32(fp, audio_sr);
    (void)zc_avi_write_u32(fp, audio_sr * 4u);
    (void)zc_avi_write_u16(fp, 4u);  /* blockAlign */
    (void)zc_avi_write_u16(fp, 16u); /* bitsPerSample */
    (void)zc_avi_write_u16(fp, 0u);  /* cbSize */

    long strl1_end = ftell(fp);
    (void)fseek(fp, strl1_size_pos, SEEK_SET);
    (void)zc_avi_write_u32(fp, (uint32_t)(strl1_end - strl1_start));
    (void)fseek(fp, strl1_end, SEEK_SET);

    /* Close hdrl LIST */
    long hdrl_end = ftell(fp);
    (void)fseek(fp, hdrl_size_pos, SEEK_SET);
    (void)zc_avi_write_u32(fp, (uint32_t)(hdrl_end - hdrl_start));
    (void)fseek(fp, hdrl_end, SEEK_SET);

    /* Open LIST movi */
    (void)zc_avi_write_fourcc(fp, "LIST");
    aw->movi_size_off = (uint32_t)ftell(fp);
    (void)zc_avi_write_u32(fp, 0u); /* patched on close */
    aw->movi_data_start = (uint32_t)ftell(fp);
    (void)zc_avi_write_fourcc(fp, "movi");
    return true;
}

static inline bool zc_avi_write_frame(ZcAviWriter *aw, const uint8_t *rgb24, const int16_t *pcm_stereo) {
    if (aw == NULL || aw->fp == NULL || rgb24 == NULL || pcm_stereo == NULL) return false;
    uint32_t w = aw->width, h = aw->height;

    /* Convert top-down RGB24 -> bottom-up BGR24 */
    for (uint32_t y = 0u; y < h; y++) {
        const uint8_t *src = rgb24 + (size_t)(h - 1u - y) * (size_t)w * 3u;
        uint8_t *dst = aw->bgr_buf + (size_t)y * (size_t)aw->stride_bgr;
        for (uint32_t x = 0u; x < w; x++) {
            dst[x * 3u + 0u] = src[x * 3u + 2u];
            dst[x * 3u + 1u] = src[x * 3u + 1u];
            dst[x * 3u + 2u] = src[x * 3u + 0u];
        }
    }

    uint32_t v_off = (uint32_t)ftell(aw->fp) - aw->movi_data_start;
    (void)zc_avi_write_fourcc(aw->fp, "00dc");
    (void)zc_avi_write_u32(aw->fp, aw->frame_bytes);
    if (fwrite(aw->bgr_buf, 1u, aw->frame_bytes, aw->fp) != aw->frame_bytes) return false;
    if (aw->idx_count < aw->idx_cap) {
        ZcAviIdxEntry *e = &aw->idx[aw->idx_count++];
        memcpy(e->id, "00dc", 4u);
        e->flags = 0x10u; /* AVIIF_KEYFRAME */
        e->offset = v_off;
        e->size = aw->frame_bytes;
    }

    /* Pack stereo int16 PCM little-endian */
    uint32_t spf = aw->samples_per_frame;
    uint32_t pcm_bytes = spf * 4u;
    for (uint32_t i = 0u; i < spf * 2u; i++) {
        zc_eng_put_le16(&aw->pcm_buf[i * 2u], (uint16_t)pcm_stereo[i]);
    }
    uint32_t a_off = (uint32_t)ftell(aw->fp) - aw->movi_data_start;
    (void)zc_avi_write_fourcc(aw->fp, "01wb");
    (void)zc_avi_write_u32(aw->fp, pcm_bytes);
    if (fwrite(aw->pcm_buf, 1u, pcm_bytes, aw->fp) != pcm_bytes) return false;
    if (aw->idx_count < aw->idx_cap) {
        ZcAviIdxEntry *e = &aw->idx[aw->idx_count++];
        memcpy(e->id, "01wb", 4u);
        e->flags = 0x10u;
        e->offset = a_off;
        e->size = pcm_bytes;
    }

    aw->frames_written++;
    aw->audio_samples_written += (uint64_t)spf;
    return true;
}

static inline uint32_t zc_avi_close(ZcAviWriter *aw) {
    if (aw == NULL || aw->fp == NULL) return 0u;
    long movi_end = ftell(aw->fp);

    /* Append AVI 1.0 idx1 seek index */
    (void)zc_avi_write_fourcc(aw->fp, "idx1");
    (void)zc_avi_write_u32(aw->fp, aw->idx_count * 16u);
    for (uint32_t i = 0u; i < aw->idx_count; i++) {
        ZcAviIdxEntry *e = &aw->idx[i];
        (void)fwrite(e->id, 1u, 4u, aw->fp);
        (void)zc_avi_write_u32(aw->fp, e->flags);
        (void)zc_avi_write_u32(aw->fp, e->offset);
        (void)zc_avi_write_u32(aw->fp, e->size);
    }

    long file_end = ftell(aw->fp);
    /* Patch RIFF, movi, avih, vids, auds sizes */
    (void)fseek(aw->fp, 4L, SEEK_SET);
    (void)zc_avi_write_u32(aw->fp, (uint32_t)(file_end - 8L));
    (void)fseek(aw->fp, (long)aw->movi_size_off, SEEK_SET);
    (void)zc_avi_write_u32(aw->fp, (uint32_t)(movi_end - (long)aw->movi_data_start));
    (void)fseek(aw->fp, (long)aw->avih_frames_off, SEEK_SET);
    (void)zc_avi_write_u32(aw->fp, aw->frames_written);
    (void)fseek(aw->fp, (long)aw->vids_len_off, SEEK_SET);
    (void)zc_avi_write_u32(aw->fp, aw->frames_written);
    (void)fseek(aw->fp, (long)aw->auds_len_off, SEEK_SET);
    (void)zc_avi_write_u32(aw->fp, (uint32_t)aw->audio_samples_written);

    (void)fclose(aw->fp);
    aw->fp = NULL;
    return (uint32_t)file_end;
}

/* =========================================================================
 * Declarative Multi-Shot Cinema Director & Storyboard Contact Sheet
 * ========================================================================= */

static inline float zc_st_smoothstep(float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

static inline void zc_st_copy_str(char *dst, size_t cap, const char *src) {
    if (cap == 0u) return;
    if (src == NULL) { dst[0] = '\0'; return; }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static inline bool zc_studio_init(ZcCinemaStudio *st, ZcEngArena *arena,
                                  uint32_t out_w, uint32_t out_h,
                                  uint32_t fps, uint32_t total_frames,
                                  const char *avi_path, const char *wav_path,
                                  const char *sb_path) {
    if (st == NULL || arena == NULL || out_w == 0u || out_h == 0u || fps == 0u) return false;
    memset(st, 0, sizeof(*st));
    st->out_w = out_w;
    st->out_h = out_h;
    st->fps = fps;
    st->audio_sr = ZC_AUDIO_SR;
    st->total_frames = total_frames > 0u ? total_frames : 1u;
    st->video_fnv1a = zc_eng_fnv1a_init();

    st->out_rgb = zc_eng_arena_carve(arena, (size_t)out_w * (size_t)out_h * 3u, 64u);
    st->accum_rgb = (float *)zc_eng_arena_carve(arena, (size_t)out_w * (size_t)out_h * 3u * sizeof(float), 64u);
    st->sb_rgb = zc_eng_arena_carve(arena, (size_t)ZC_SB_W * (size_t)ZC_SB_H * 3u, 64u);
    if (st->out_rgb == NULL || st->accum_rgb == NULL || st->sb_rgb == NULL) return false;
    memset(st->sb_rgb, 12, (size_t)ZC_SB_W * (size_t)ZC_SB_H * 3u);

    zc_audio_init(&st->audio, 0xC1AE4A01u);

    if (avi_path != NULL && avi_path[0] != '\0') {
        st->has_avi = zc_avi_open(&st->avi, arena, avi_path, out_w, out_h, fps, ZC_AUDIO_SR);
        if (!st->has_avi) return false;
    }
    if (wav_path != NULL && wav_path[0] != '\0') {
        st->has_wav = zc_wav_open(&st->wav, wav_path, ZC_AUDIO_SR, 2u);
        if (!st->has_wav) return false;
    }
    zc_st_copy_str(st->sb_path, sizeof(st->sb_path), sb_path);
    return true;
}

static inline void zc_studio_add_shot(ZcCinemaStudio *st, const ZcCinemaShot *shot) {
    if (st == NULL || shot == NULL || st->shot_count >= ZC_STUDIO_MAX_SHOTS) return;
    st->shots[st->shot_count++] = *shot;
}

static inline const ZcCinemaShot *zc_studio_active_shot(const ZcCinemaStudio *st, uint32_t frame_idx) {
    for (uint32_t i = 0u; i < st->shot_count; i++) {
        if (frame_idx >= st->shots[i].start_frame && frame_idx < st->shots[i].end_frame) {
            return &st->shots[i];
        }
    }
    return (st->shot_count > 0u) ? &st->shots[st->shot_count - 1u] : NULL;
}

static inline void zc_studio_blit_sb_slot(ZcCinemaStudio *st, uint32_t slot) {
    if (slot >= 8u) return;
    uint32_t col = slot % ZC_SB_COLS;
    uint32_t row = slot / ZC_SB_COLS;
    for (uint32_t y = 0u; y < ZC_SB_TH; y++) {
        uint32_t sy = (y * st->out_h) / ZC_SB_TH;
        uint32_t dy = row * ZC_SB_TH + y;
        for (uint32_t x = 0u; x < ZC_SB_TW; x++) {
            uint32_t sx = (x * st->out_w) / ZC_SB_TW;
            uint32_t dx = col * ZC_SB_TW + x;
            size_t so = ((size_t)sy * (size_t)st->out_w + (size_t)sx) * 3u;
            size_t doff = ((size_t)dy * (size_t)ZC_SB_W + (size_t)dx) * 3u;
            st->sb_rgb[doff + 0u] = st->out_rgb[so + 0u];
            st->sb_rgb[doff + 1u] = st->out_rgb[so + 1u];
            st->sb_rgb[doff + 2u] = st->out_rgb[so + 2u];
        }
    }
    st->sb_mask |= (1u << slot);
}

static inline bool zc_studio_step_frame(ZcCinemaStudio *st, uint32_t frame_idx,
                                        const uint8_t *src_rgb, uint32_t src_w, uint32_t src_h,
                                        bool elite_present) {
    if (st == NULL || src_rgb == NULL || src_w == 0u || src_h == 0u) return false;
    const ZcCinemaShot *sh = zc_studio_active_shot(st, frame_idx);
    uint32_t ow = st->out_w, oh = st->out_h;

    float zoom = 1.0f, cx = 0.5f, cy = 0.5f, shake = 0.0f;
    float fade = 1.0f, mb = 0.0f, m_int = 0.5f;
    uint32_t lb = 24u;
    const char *title = "";
    const char *subtitle = "";
    float local_t = 0.0f;

    if (sh != NULL) {
        uint32_t span = (sh->end_frame > sh->start_frame) ? (sh->end_frame - sh->start_frame) : 1u;
        uint32_t local_f = (frame_idx >= sh->start_frame) ? (frame_idx - sh->start_frame) : 0u;
        local_t = (float)local_f / (float)span;
        float e = zc_st_smoothstep(local_t);
        zoom = sh->zoom_start + (sh->zoom_end - sh->zoom_start) * e;
        cx = sh->cx_start + (sh->cx_end - sh->cx_start) * e;
        cy = sh->cy_start + (sh->cy_end - sh->cy_start) * e;
        shake = sh->shake_amp;
        mb = sh->motion_blur;
        lb = sh->letterbox_px;
        m_int = sh->music_intensity;
        title = sh->title;
        subtitle = sh->subtitle;
        if (sh->fade_in > 0u && local_f < sh->fade_in) {
            fade = (float)(local_f + 1u) / (float)sh->fade_in;
        }
        if (sh->fade_out > 0u && local_f + sh->fade_out >= span) {
            uint32_t rem = (span > local_f) ? (span - local_f) : 0u;
            float fo = (float)rem / (float)sh->fade_out;
            if (fo < fade) fade = fo;
        }
        if (local_f == 0u) st->accum_valid = false;
    }

    if (zoom < 1.0f) zoom = 1.0f;
    float shx = shake * sinf((float)frame_idx * 2.13f);
    float shy = shake * cosf((float)frame_idx * 2.89f);

    /* Visible source crop window */
    float win_w = (float)src_w / zoom;
    float win_h = (float)src_h / zoom;
    float sx0 = cx * (float)src_w - win_w * 0.5f + shx;
    float sy0 = cy * (float)src_h - win_h * 0.5f + shy;
    if (sx0 < 0.0f) sx0 = 0.0f;
    if (sy0 < 0.0f) sy0 = 0.0f;
    if (sx0 + win_w > (float)(src_w - 1u)) sx0 = (float)(src_w - 1u) - win_w;
    if (sy0 + win_h > (float)(src_h - 1u)) sy0 = (float)(src_h - 1u) - win_h;

    float inv_ow = 1.0f / (float)ow;
    float inv_oh = 1.0f / (float)oh;
    float mb_keep = st->accum_valid ? (mb > 0.65f ? 0.65f : (mb < 0.0f ? 0.0f : mb)) : 0.0f;
    float mb_new = 1.0f - mb_keep;

    for (uint32_t y = 0u; y < oh; y++) {
        bool in_bar = (y < lb || y >= oh - lb);
        if (in_bar) {
            for (uint32_t x = 0u; x < ow; x++) {
                size_t o = ((size_t)y * (size_t)ow + (size_t)x) * 3u;
                st->out_rgb[o + 0u] = 0u;
                st->out_rgb[o + 1u] = 0u;
                st->out_rgb[o + 2u] = 0u;
            }
            continue;
        }
        float fy = sy0 + ((float)y + 0.5f) * inv_oh * win_h;
        if (fy < 0.0f) fy = 0.0f;
        if (fy > (float)(src_h - 2u)) fy = (float)(src_h - 2u);
        uint32_t y0 = (uint32_t)fy;
        float ty = fy - (float)y0;
        float ity = 1.0f - ty;

        for (uint32_t x = 0u; x < ow; x++) {
            float fx = sx0 + ((float)x + 0.5f) * inv_ow * win_w;
            if (fx < 0.0f) fx = 0.0f;
            if (fx > (float)(src_w - 2u)) fx = (float)(src_w - 2u);
            uint32_t x0 = (uint32_t)fx;
            float tx = fx - (float)x0;
            float itx = 1.0f - tx;

            size_t o00 = ((size_t)y0 * (size_t)src_w + (size_t)x0) * 3u;
            size_t o10 = o00 + 3u;
            size_t o01 = o00 + (size_t)src_w * 3u;
            size_t o11 = o01 + 3u;

            size_t doff = ((size_t)y * (size_t)ow + (size_t)x) * 3u;
            for (uint32_t c = 0u; c < 3u; c++) {
                float top = (float)src_rgb[o00 + c] * itx + (float)src_rgb[o10 + c] * tx;
                float bot = (float)src_rgb[o01 + c] * itx + (float)src_rgb[o11 + c] * tx;
                float sample = top * ity + bot * ty;
                float acc = st->accum_rgb[doff + c] * mb_keep + sample * mb_new;
                st->accum_rgb[doff + c] = acc;
                float v = acc * fade;
                if (v < 0.0f) v = 0.0f;
                if (v > 255.0f) v = 255.0f;
                st->out_rgb[doff + c] = (uint8_t)v;
            }
        }
    }
    st->accum_valid = true;

    /* Crisp cinemascope title & subtitle overlays inside bottom letterbox bar */
    uint8_t ta = (uint8_t)(240.0f * fade);
    if (local_t < 0.12f) ta = (uint8_t)((float)ta * (local_t / 0.12f));
    if (title[0] != '\0') {
        zc_st_draw_text_center(st->out_rgb, ow, oh, (int32_t)(oh - lb - 24u), 2,
                               title, 255u, 224u, 132u, ta);
    }
    if (subtitle[0] != '\0') {
        int32_t sy = (lb >= 16u) ? (int32_t)(oh - lb / 2u - 4u) : (int32_t)(oh - 12u);
        zc_st_draw_text_center(st->out_rgb, ow, oh, sy, 1, subtitle, 212u, 228u, 248u, ta);
    }

    /* Update streaming video hash */
    st->video_fnv1a = zc_eng_fnv1a_update(st->video_fnv1a, st->out_rgb, (size_t)ow * (size_t)oh * 3u);

    /* Sample-locked audio synthesis: exact audio_sr / fps samples per video frame */
    uint32_t spf = st->audio_sr / st->fps;
    int16_t pcm[ZC_AUDIO_MAX_BLOCK * 2u];
    if (spf > ZC_AUDIO_MAX_BLOCK) return false;
    zc_audio_set_scene(&st->audio, m_int, elite_present);
    zc_audio_render_i16(&st->audio, pcm, spf);

    if (st->has_avi && !zc_avi_write_frame(&st->avi, st->out_rgb, pcm)) return false;
    if (st->has_wav && !zc_wav_write_i16(&st->wav, pcm, spf)) return false;

    /* Populate 8-slot Storyboard evenly across total_frames */
    uint32_t tf = st->total_frames;
    for (uint32_t slot = 0u; slot < 8u; slot++) {
        uint32_t target = (tf <= 8u) ? slot : ((slot * (tf - 1u)) / 7u);
        if (frame_idx == target && ((st->sb_mask & (1u << slot)) == 0u)) {
            zc_studio_blit_sb_slot(st, slot);
        }
    }
    return true;
}

static inline bool zc_studio_save_storyboard_ppm(const ZcCinemaStudio *st, const char *path) {
    if (st == NULL || path == NULL || path[0] == '\0') return false;
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) return false;
    fprintf(fp, "P6\n%u %u\n255\n", ZC_SB_W, ZC_SB_H);
    size_t n = (size_t)ZC_SB_W * (size_t)ZC_SB_H * 3u;
    size_t wr = fwrite(st->sb_rgb, 1u, n, fp);
    int rc = fclose(fp);
    return (wr == n && rc == 0);
}

static inline void zc_studio_finish(ZcCinemaStudio *st, uint32_t *out_avi_bytes, uint32_t *out_wav_bytes) {
    if (st == NULL) return;
    uint32_t ab = 0u, wb = 0u;
    if (st->has_avi) ab = zc_avi_close(&st->avi);
    if (st->has_wav) wb = zc_wav_close(&st->wav);
    if (st->sb_path[0] != '\0') (void)zc_studio_save_storyboard_ppm(st, st->sb_path);
    zc_audio_audit_finalize(&st->audio.audit, st->audio_sr);
    if (out_avi_bytes != NULL) *out_avi_bytes = ab;
    if (out_wav_bytes != NULL) *out_wav_bytes = wb;
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_VIDEO_STUDIO_H */
