/*
 * zc_audio_pipe.h — ZCEngine Zero-Malloc Code-to-Sound Physical DSP & Sequencer
 *
 * Strictly ISO C11 header-only runtime:
 *   - ZERO heap allocations (fixed voices, delay lines, and event ring buffer)
 *   - Semantic physical synthesis primitives inspired by FAUST / FunDSP / Strudel:
 *       * BOW_TWANG    : Karplus-Strong plucked bowstring + air release
 *       * SWORD_CLASH  : 5-mode inharmonic steel modal resonator bank
 *       * FORGE_ANVIL  : Harmonic iron anvil ring + spark transient
 *       * WAR_HORN     : Detuned 3-saw medieval brass horn + formant filter
 *       * ELITE_STOMP  : Sub-bass pitch-drop impact + earth rumble
 *       * BUILD_HAMMER : Warm wood/stone resonant construction knock
 *   - Continuous procedural twilight ambience (wind, river, forge crackle)
 *   - Strudel-style deterministic adaptive Dorian sequencer (112 BPM)
 *   - 2.5D equal-power stereo panning, wall occlusion LPF, 4-line FDN reverb,
 *     and smooth tanhf limiter (guarantees zero hard clipping)
 *   - Deterministic acoustic verifier (peak dBFS, RMS dBFS, clicks, ZCR, FNV-1a)
 *   - Streaming RIFF WAV (48 kHz, 16-bit stereo PCM) writer
 *   - Optional dynamic ALSA output via dlopen("libasound.so.2") on Linux
 */

#ifndef ZC_AUDIO_PIPE_H
#define ZC_AUDIO_PIPE_H

#include "zc_eng_arena.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if !defined(_WIN32)
#  include <dlfcn.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_AUDIO_SR          48000u
#define ZC_AUDIO_CHANNELS    2u
#define ZC_AUDIO_MAX_VOICES  32u
#define ZC_AUDIO_MAX_EVENTS  64u
#define ZC_AUDIO_REVERB_TAPS 4u
#define ZC_AUDIO_MAX_BLOCK   2048u
#define ZC_AUDIO_KS_MAXLEN   320u
#define ZC_AUDIO_PI          3.14159265358979323846f
#define ZC_AUDIO_TWO_PI      6.28318530717958647692f

/* Prime delay line lengths for smooth, metallic-free Schroeder/FDN reverb */
#define ZC_AUDIO_RV_LEN0 1117u
#define ZC_AUDIO_RV_LEN1 1361u
#define ZC_AUDIO_RV_LEN2 1627u
#define ZC_AUDIO_RV_LEN3 1879u

typedef enum ZcSfxKind {
    ZC_SFX_NONE         = 0,
    ZC_SFX_BOW_TWANG    = 1,
    ZC_SFX_SWORD_CLASH  = 2,
    ZC_SFX_FORGE_ANVIL  = 3,
    ZC_SFX_WAR_HORN     = 4,
    ZC_SFX_ELITE_STOMP  = 5,
    ZC_SFX_BUILD_HAMMER = 6,
    ZC_SFX_LUTE_NOTE    = 7,
    ZC_SFX_WAR_DRUM     = 8
} ZcSfxKind;

typedef struct ZcAudioModalMode {
    float r;      /* cos(2*pi*f/sr) * decay */
    float s;      /* sin(2*pi*f/sr) * decay */
    float c;      /* cos state */
    float n;      /* sin state */
    float amp;
} ZcAudioModalMode;

typedef struct ZcAudioVoice {
    bool active;
    uint32_t kind;
    uint32_t age;
    uint32_t max_age;
    uint32_t seed;
    float gain;
    float pan_l;
    float pan_r;
    float occl_k;     /* 1.0 = unoccluded, 0.28..0.6 = behind wall */
    float occl_lp;
    /* General oscillators / envelopes */
    float phase0;
    float phase1;
    float phase2;
    float freq;
    float env;
    float env2;
    /* Filter state */
    float lp;
    float bp;
    float bp_prev;
    /* Modal bank (5 modes) */
    ZcAudioModalMode modes[5];
    /* Karplus-Strong delay line */
    float ks_buf[ZC_AUDIO_KS_MAXLEN];
    uint32_t ks_len;
    uint32_t ks_pos;
    float ks_prev;
} ZcAudioVoice;

typedef struct ZcAudioEvent {
    uint32_t kind;
    float pan;
    float gain;
    float freq_hz;
    float occlusion;
} ZcAudioEvent;

typedef struct ZcAudioAudit {
    uint64_t total_frames;
    float peak_abs;
    double sum_sq_l;
    double sum_sq_r;
    double sum_dc;
    uint64_t clip_count;
    uint64_t click_count;
    uint64_t zero_crossings;
    float prev_l;
    float prev_r;
    uint64_t fnv1a;
    /* Finalized metrics */
    float peak_dbfs;
    float rms_dbfs;
    float rms_l_dbfs;
    float rms_r_dbfs;
    float stereo_balance; /* -1 = full left, 0 = centered, +1 = full right */
    float zcr_hz;
} ZcAudioAudit;

typedef struct ZcAudioPipe {
    uint32_t sample_rate;
    uint64_t sample_index;
    uint32_t rng_state;
    /* Adaptive musical state (Strudel-style Dorian bar @ 112 BPM) */
    float music_intensity; /* 0.0 (calm village) .. 1.0 (battle/elite) */
    float master_gain;
    bool elite_present;
    bool ambience_enabled;
    int32_t last_step;
    /* Voices */
    ZcAudioVoice voices[ZC_AUDIO_MAX_VOICES];
    uint32_t voice_cursor;
    /* Ambience state */
    float wind_lp0;
    float wind_lp1;
    float river_lp;
    float river_hp;
    float river_prev;
    float crackle_env;
    /* 4-line Schroeder/FDN reverb (prime lengths, static arrays) */
    float rv0[ZC_AUDIO_RV_LEN0];
    float rv1[ZC_AUDIO_RV_LEN1];
    float rv2[ZC_AUDIO_RV_LEN2];
    float rv3[ZC_AUDIO_RV_LEN3];
    uint32_t rv_pos[ZC_AUDIO_REVERB_TAPS];
    float rv_lp[ZC_AUDIO_REVERB_TAPS];
    /* Acoustic verifier */
    ZcAudioAudit audit;
} ZcAudioPipe;

/* Deterministic fast xorshift32 noise in [-1.0f, +1.0f] */
static inline float zc_audio_noise(uint32_t *state) {
    uint32_t x = *state;
    if (x == 0u) x = 0x9E3779B9u;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    *state = x;
    return ((float)(x & 0x00FFFFFFu) / 8388608.0f) - 1.0f;
}

static inline float zc_audio_clamp(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline void zc_audio_modal_init(ZcAudioModalMode *m, float sr,
                                       float freq_hz, float decay_sec, float amp) {
    float omega = ZC_AUDIO_TWO_PI * freq_hz / sr;
    float dec = expf(-1.0f / (decay_sec * sr));
    m->r = cosf(omega) * dec;
    m->s = sinf(omega) * dec;
    m->c = 1.0f;
    m->n = 0.0f;
    m->amp = amp;
}

static inline float zc_audio_modal_step(ZcAudioModalMode *m) {
    float c = m->c;
    float n = m->n;
    m->c = m->r * c - m->s * n;
    m->n = m->s * c + m->r * n;
    return n * m->amp;
}

static inline void zc_audio_audit_reset(ZcAudioAudit *a) {
    memset(a, 0, sizeof(*a));
    a->fnv1a = zc_eng_fnv1a_init();
}

static inline void zc_audio_init(ZcAudioPipe *p, uint32_t seed) {
    memset(p, 0, sizeof(*p));
    p->sample_rate = ZC_AUDIO_SR;
    p->rng_state = (seed == 0u) ? 0x20261226u : seed;
    p->music_intensity = 0.25f;
    p->master_gain = 0.85f;
    p->elite_present = false;
    p->ambience_enabled = true;
    p->last_step = -1;
    zc_audio_audit_reset(&p->audit);
}

static inline void zc_audio_set_scene(ZcAudioPipe *p, float intensity, bool elite_present) {
    if (p == NULL) return;
    p->music_intensity = zc_audio_clamp(intensity, 0.0f, 1.0f);
    p->elite_present = elite_present;
}

static inline void zc_audio_trigger_ex(ZcAudioPipe *p, uint32_t kind,
                                       float pan, float gain,
                                       float freq_override, float occlusion) {
    if (p == NULL || kind == ZC_SFX_NONE) return;
    /* Pick inactive slot, else steal oldest cursor slot */
    ZcAudioVoice *v = NULL;
    for (uint32_t i = 0u; i < ZC_AUDIO_MAX_VOICES; i++) {
        uint32_t idx = (p->voice_cursor + i) % ZC_AUDIO_MAX_VOICES;
        if (!p->voices[idx].active) {
            v = &p->voices[idx];
            p->voice_cursor = (idx + 1u) % ZC_AUDIO_MAX_VOICES;
            break;
        }
    }
    if (v == NULL) {
        v = &p->voices[p->voice_cursor];
        p->voice_cursor = (p->voice_cursor + 1u) % ZC_AUDIO_MAX_VOICES;
    }

    memset(v, 0, sizeof(*v));
    v->active = true;
    v->kind = kind;
    v->age = 0u;
    v->seed = p->rng_state ^ (uint32_t)(p->sample_index + 17u);
    (void)zc_audio_noise(&p->rng_state);
    float jitter = 0.94f + 0.12f * (0.5f + 0.5f * zc_audio_noise(&v->seed));

    float pc = zc_audio_clamp(pan, -1.0f, 1.0f);
    float ang = (pc + 1.0f) * 0.25f * ZC_AUDIO_PI; /* 0 .. pi/2 */
    v->pan_l = cosf(ang);
    v->pan_r = sinf(ang);
    v->gain = zc_audio_clamp(gain, 0.0f, 1.5f);
    float occ = zc_audio_clamp(occlusion, 0.0f, 1.0f);
    v->occl_k = 1.0f - occ * 0.65f;

    float sr = (float)p->sample_rate;
    switch (kind) {
    case ZC_SFX_BOW_TWANG: {
        float f = (freq_override > 60.0f) ? freq_override : (205.0f * jitter);
        uint32_t len = (uint32_t)(sr / f);
        if (len < 32u) len = 32u;
        if (len >= ZC_AUDIO_KS_MAXLEN) len = ZC_AUDIO_KS_MAXLEN - 1u;
        v->ks_len = len;
        v->ks_pos = 0u;
        for (uint32_t i = 0u; i < len; i++) {
            float shape = sinf(ZC_AUDIO_PI * (float)i / (float)len);
            v->ks_buf[i] = (0.65f * zc_audio_noise(&v->seed) + 0.35f * shape) * 0.85f;
        }
        v->env = 1.0f; /* arrow air whoosh */
        v->max_age = (uint32_t)(sr * 0.42f);
        break;
    }
    case ZC_SFX_SWORD_CLASH: {
        float base = (freq_override > 100.0f) ? freq_override : (640.0f * jitter);
        zc_audio_modal_init(&v->modes[0], sr, base * 1.00f, 0.14f, 0.34f);
        zc_audio_modal_init(&v->modes[1], sr, base * 2.31f, 0.11f, 0.28f);
        zc_audio_modal_init(&v->modes[2], sr, base * 4.08f, 0.08f, 0.22f);
        zc_audio_modal_init(&v->modes[3], sr, base * 6.07f, 0.055f, 0.16f);
        zc_audio_modal_init(&v->modes[4], sr, base * 8.42f, 0.04f, 0.12f);
        v->env = 1.0f;
        v->max_age = (uint32_t)(sr * 0.36f);
        break;
    }
    case ZC_SFX_FORGE_ANVIL: {
        float base = (freq_override > 100.0f) ? freq_override : (510.0f * jitter);
        zc_audio_modal_init(&v->modes[0], sr, base * 1.00f, 0.55f, 0.30f);
        zc_audio_modal_init(&v->modes[1], sr, base * 2.31f, 0.42f, 0.26f);
        zc_audio_modal_init(&v->modes[2], sr, base * 4.19f, 0.28f, 0.20f);
        zc_audio_modal_init(&v->modes[3], sr, base * 6.62f, 0.16f, 0.14f);
        zc_audio_modal_init(&v->modes[4], sr, base * 1.49f, 0.34f, 0.18f);
        v->env = 1.0f;
        v->max_age = (uint32_t)(sr * 1.15f);
        break;
    }
    case ZC_SFX_WAR_HORN: {
        v->freq = (freq_override > 40.0f) ? freq_override : 73.42f; /* D2 */
        v->phase0 = 0.0f;
        v->phase1 = 0.33f;
        v->phase2 = 0.67f;
        v->max_age = (uint32_t)(sr * 1.65f);
        break;
    }
    case ZC_SFX_ELITE_STOMP: {
        v->freq = 98.0f * jitter;
        v->phase0 = 0.0f;
        v->env = 1.0f;
        v->env2 = 1.0f;
        v->max_age = (uint32_t)(sr * 0.55f);
        break;
    }
    case ZC_SFX_BUILD_HAMMER: {
        zc_audio_modal_init(&v->modes[0], sr, 185.0f * jitter, 0.09f, 0.45f);
        zc_audio_modal_init(&v->modes[1], sr, 392.0f * jitter, 0.06f, 0.28f);
        zc_audio_modal_init(&v->modes[2], sr, 710.0f * jitter, 0.04f, 0.14f);
        v->env = 1.0f;
        v->max_age = (uint32_t)(sr * 0.24f);
        break;
    }
    case ZC_SFX_LUTE_NOTE: {
        float f = (freq_override > 60.0f) ? freq_override : 293.66f; /* D4 */
        uint32_t len = (uint32_t)(sr / f);
        if (len < 32u) len = 32u;
        if (len >= ZC_AUDIO_KS_MAXLEN) len = ZC_AUDIO_KS_MAXLEN - 1u;
        v->ks_len = len;
        v->ks_pos = 0u;
        for (uint32_t i = 0u; i < len; i++) {
            float t = (float)i / (float)len;
            v->ks_buf[i] = (0.55f * sinf(ZC_AUDIO_TWO_PI * t) + 0.45f * zc_audio_noise(&v->seed)) * 0.72f;
        }
        v->max_age = (uint32_t)(sr * 0.85f);
        break;
    }
    case ZC_SFX_WAR_DRUM: {
        v->freq = (freq_override > 30.0f) ? freq_override : (112.0f * jitter);
        v->phase0 = 0.0f;
        v->env = 1.0f;
        v->max_age = (uint32_t)(sr * 0.34f);
        break;
    }
    default:
        v->active = false;
        break;
    }
}

static inline void zc_audio_trigger(ZcAudioPipe *p, uint32_t kind, float pan, float gain) {
    zc_audio_trigger_ex(p, kind, pan, gain, 0.0f, 0.0f);
}

static inline float zc_audio_step_voice(ZcAudioVoice *v, float sr) {
    float s = 0.0f;
    switch (v->kind) {
    case ZC_SFX_BOW_TWANG: {
        uint32_t pos = v->ks_pos;
        uint32_t nxt = (pos + 1u) % v->ks_len;
        float cur = v->ks_buf[pos];
        float avg = 0.4965f * (cur + v->ks_buf[nxt]);
        v->ks_buf[pos] = avg;
        v->ks_pos = nxt;
        v->env *= 0.9985f;
        float whoosh = zc_audio_noise(&v->seed) * v->env;
        v->lp += 0.14f * (whoosh - v->lp);
        s = cur * 0.80f + (whoosh - v->lp) * 0.22f;
        break;
    }
    case ZC_SFX_SWORD_CLASH: {
        float mod = 0.0f;
        for (int i = 0; i < 5; i++) mod += zc_audio_modal_step(&v->modes[i]);
        v->env *= 0.992f;
        float burst = zc_audio_noise(&v->seed) * v->env * 0.35f;
        s = tanhf((mod + burst) * 1.35f) * 0.72f;
        break;
    }
    case ZC_SFX_FORGE_ANVIL: {
        float mod = 0.0f;
        for (int i = 0; i < 5; i++) mod += zc_audio_modal_step(&v->modes[i]);
        v->env *= 0.994f;
        float strike = zc_audio_noise(&v->seed) * v->env * 0.28f;
        s = tanhf((mod + strike) * 1.25f) * 0.78f;
        break;
    }
    case ZC_SFX_WAR_HORN: {
        float t = (float)v->age / sr;
        float dur = (float)v->max_age / sr;
        float attack = t / 0.22f; if (attack > 1.0f) attack = 1.0f;
        float rel = (dur - t) / 0.45f; if (rel > 1.0f) rel = 1.0f; if (rel < 0.0f) rel = 0.0f;
        float env = attack * rel;
        float vib = 1.0f + 0.008f * sinf(ZC_AUDIO_TWO_PI * 4.8f * t);
        float dt = (v->freq * vib) / sr;
        v->phase0 += dt;         if (v->phase0 >= 1.0f) v->phase0 -= 1.0f;
        v->phase1 += dt * 1.004f; if (v->phase1 >= 1.0f) v->phase1 -= 1.0f;
        v->phase2 += dt * 1.498f; if (v->phase2 >= 1.0f) v->phase2 -= 1.0f; /* heroic fifth */
        float saw = ((2.0f * v->phase0 - 1.0f) +
                     (2.0f * v->phase1 - 1.0f) +
                     0.55f * (2.0f * v->phase2 - 1.0f)) * 0.42f;
        /* Warm brass resonant lowpass */
        float cutoff = 0.08f + 0.14f * env;
        v->lp += cutoff * (saw - v->lp);
        v->bp += (cutoff * 1.2f) * (v->lp - v->bp);
        float breath = zc_audio_noise(&v->seed) * 0.04f * env;
        s = (v->bp * 0.85f + v->lp * 0.25f + breath) * env * 0.92f;
        break;
    }
    case ZC_SFX_ELITE_STOMP: {
        v->freq = 32.0f + (v->freq - 32.0f) * 0.9990f;
        v->phase0 += v->freq / sr;
        if (v->phase0 >= 1.0f) v->phase0 -= 1.0f;
        v->env *= 0.99965f;
        v->env2 *= 0.9992f;
        float sub = sinf(ZC_AUDIO_TWO_PI * v->phase0) * v->env;
        float n = zc_audio_noise(&v->seed);
        v->lp += 0.035f * (n - v->lp);
        float dirt = v->lp * v->env2 * 1.35f;
        s = tanhf((sub * 1.15f + dirt) * 1.10f) * 0.88f;
        break;
    }
    case ZC_SFX_BUILD_HAMMER: {
        float mod = zc_audio_modal_step(&v->modes[0]) +
                    zc_audio_modal_step(&v->modes[1]) +
                    zc_audio_modal_step(&v->modes[2]);
        v->env *= 0.990f;
        float thud = zc_audio_noise(&v->seed) * v->env * 0.30f;
        s = (mod + thud) * 0.72f;
        break;
    }
    case ZC_SFX_LUTE_NOTE: {
        uint32_t pos = v->ks_pos;
        uint32_t nxt = (pos + 1u) % v->ks_len;
        float cur = v->ks_buf[pos];
        v->ks_buf[pos] = 0.4982f * (cur + v->ks_buf[nxt]);
        v->ks_pos = nxt;
        float t = (float)v->age / (float)v->max_age;
        float fade = (t > 0.7f) ? (1.0f - (t - 0.7f) / 0.3f) : 1.0f;
        s = cur * fade * 0.55f;
        break;
    }
    case ZC_SFX_WAR_DRUM: {
        v->freq = 54.0f + (v->freq - 54.0f) * 0.9985f;
        v->phase0 += v->freq / sr;
        if (v->phase0 >= 1.0f) v->phase0 -= 1.0f;
        v->env *= 0.9994f;
        float body = sinf(ZC_AUDIO_TWO_PI * v->phase0) * v->env;
        float skin = zc_audio_noise(&v->seed) * v->env * v->env * 0.25f;
        v->lp += 0.12f * (skin - v->lp);
        s = tanhf((body * 0.95f + v->lp) * 1.15f) * 0.78f;
        break;
    }
    default:
        break;
    }

    /* Smooth micro-fade on first 48 samples (1 ms) and final 96 samples (2 ms) to stop clicks */
    if (v->age < 48u) {
        s *= (float)v->age / 48.0f;
    } else if (v->age + 96u > v->max_age) {
        uint32_t rem = (v->max_age > v->age) ? (v->max_age - v->age) : 0u;
        s *= (float)rem / 96.0f;
    }

    v->age++;
    if (v->age >= v->max_age) {
        v->active = false;
    }

    /* Optional wall occlusion gentle lowpass */
    v->occl_lp += v->occl_k * (s - v->occl_lp);
    return v->occl_lp * v->gain;
}

/* Strudel-style deterministic 16-step Dorian bar sequencer (112 BPM) */
static inline void zc_audio_step_sequencer(ZcAudioPipe *p) {
    /* 16th note at 112 BPM = (60 / 112 / 4) * 48000 = 6428 samples */
    const uint64_t step_len = 6428ULL;
    int32_t step = (int32_t)((p->sample_index / step_len) & 15ULL);
    if (step == p->last_step) return;
    p->last_step = step;

    /* D Dorian scale: D3, F3, G3, A3, C4, D4, F4 */
    static const float k_lute_hz[16] = {
        146.83f, 0.0f,    220.00f, 0.0f,
        174.61f, 0.0f,    196.00f, 220.00f,
        146.83f, 0.0f,    261.63f, 0.0f,
        220.00f, 196.00f, 174.61f, 0.0f
    };
    static const uint8_t k_drum_pat[16] = {
        2, 0, 0, 1,  2, 0, 1, 0,
        2, 0, 1, 1,  2, 0, 2, 1
    };

    float intens = p->music_intensity;
    float lf = k_lute_hz[step];
    if (lf > 0.0f) {
        float lpan = (step & 2) ? -0.32f : 0.18f;
        zc_audio_trigger_ex(p, ZC_SFX_LUTE_NOTE, lpan, 0.18f + 0.10f * intens, lf, 0.0f);
    }

    uint8_t dp = k_drum_pat[step];
    if (dp == 2u && intens > 0.15f) {
        zc_audio_trigger_ex(p, ZC_SFX_WAR_DRUM, 0.0f, 0.16f + 0.28f * intens,
                            p->elite_present ? 76.0f : 104.0f, 0.0f);
    } else if (dp == 1u && intens > 0.45f) {
        zc_audio_trigger_ex(p, ZC_SFX_WAR_DRUM, (step & 4) ? 0.22f : -0.22f,
                            0.12f + 0.18f * intens, 132.0f, 0.0f);
    }

    /* Bar downbeat horn call when Siege Elite is active */
    if (step == 0 && p->elite_present && ((p->sample_index / (step_len * 16ULL)) % 2ULL) == 0ULL) {
        zc_audio_trigger_ex(p, ZC_SFX_WAR_HORN, 0.20f, 0.28f, 73.42f, 0.0f);
    }
}

/* Render `frames` interleaved stereo int16 PCM samples and update acoustic audit */
static inline void zc_audio_render_i16(ZcAudioPipe *p, int16_t *out_stereo, uint32_t frames) {
    if (p == NULL || out_stereo == NULL) return;
    float sr = (float)p->sample_rate;
    for (uint32_t i = 0u; i < frames; i++) {
        zc_audio_step_sequencer(p);

        float dry_l = 0.0f;
        float dry_r = 0.0f;

        /* Active physical voices */
        for (uint32_t vi = 0u; vi < ZC_AUDIO_MAX_VOICES; vi++) {
            ZcAudioVoice *v = &p->voices[vi];
            if (!v->active) continue;
            float s = zc_audio_step_voice(v, sr);
            dry_l += s * v->pan_l;
            dry_r += s * v->pan_r;
        }

        /* Continuous procedural twilight ambience (wind + river + forge fire) */
        if (p->ambience_enabled) {
            float nw = zc_audio_noise(&p->rng_state);
            float lfo = 0.5f + 0.5f * sinf((float)p->sample_index * (0.000045f));
            float wcut = 0.004f + 0.012f * lfo;
            p->wind_lp0 += wcut * (nw - p->wind_lp0);
            p->wind_lp1 += wcut * (p->wind_lp0 - p->wind_lp1);
            float wind = p->wind_lp1 * (0.14f + 0.06f * lfo);

            float nr = zc_audio_noise(&p->rng_state);
            p->river_lp += 0.055f * (nr - p->river_lp);
            p->river_hp = p->river_lp - p->river_prev;
            p->river_prev = p->river_lp;
            float river = (p->river_lp * 0.6f + p->river_hp * 2.2f) * 0.042f;

            /* Subtle warm forge hearth crackle on the LEFT side */
            float spark = (zc_audio_noise(&p->rng_state) > 0.9965f) ? 0.16f : 0.0f;
            p->crackle_env = p->crackle_env * 0.96f + spark;
            float fire_l = p->crackle_env * 0.18f;

            dry_l += wind * 0.9f + river * 0.85f + fire_l;
            dry_r += wind * 0.95f + river * 0.85f;
        }

        /* 4-line Schroeder/FDN reverb (prime delay lengths, static memory) */
        float mono_in = (dry_l + dry_r) * 0.5f;
        uint32_t i0 = p->rv_pos[0], i1 = p->rv_pos[1], i2 = p->rv_pos[2], i3 = p->rv_pos[3];
        float d0 = p->rv0[i0];
        float d1 = p->rv1[i1];
        float d2 = p->rv2[i2];
        float d3 = p->rv3[i3];
        /* Damping LPF in feedback path -> warm mountain twilight decay */
        p->rv_lp[0] += 0.36f * (d0 - p->rv_lp[0]);
        p->rv_lp[1] += 0.36f * (d1 - p->rv_lp[1]);
        p->rv_lp[2] += 0.36f * (d2 - p->rv_lp[2]);
        p->rv_lp[3] += 0.36f * (d3 - p->rv_lp[3]);
        const float fb = 0.42f;
        p->rv0[i0] = mono_in + p->rv_lp[1] * fb;
        p->rv1[i1] = mono_in - p->rv_lp[2] * fb;
        p->rv2[i2] = mono_in + p->rv_lp[3] * fb;
        p->rv3[i3] = mono_in - p->rv_lp[0] * fb;
        p->rv_pos[0] = (i0 + 1u) % ZC_AUDIO_RV_LEN0;
        p->rv_pos[1] = (i1 + 1u) % ZC_AUDIO_RV_LEN1;
        p->rv_pos[2] = (i2 + 1u) % ZC_AUDIO_RV_LEN2;
        p->rv_pos[3] = (i3 + 1u) % ZC_AUDIO_RV_LEN3;

        float wet_l = (d0 + d2) * 0.11f;
        float wet_r = (d1 + d3) * 0.11f;

        /* Smooth tanhf soft limiter: guarantees peak < 0.98 (zero hard clipping!) */
        float out_l = tanhf((dry_l + wet_l) * p->master_gain) * 0.94f;
        float out_r = tanhf((dry_r + wet_r) * p->master_gain) * 0.94f;

        /* Acoustic self-verification */
        ZcAudioAudit *a = &p->audit;
        float al = fabsf(out_l);
        float ar = fabsf(out_r);
        if (al > a->peak_abs) a->peak_abs = al;
        if (ar > a->peak_abs) a->peak_abs = ar;
        if (al >= 0.999f || ar >= 0.999f) a->clip_count++;
        if (a->total_frames > 0u) {
            if (fabsf(out_l - a->prev_l) > 0.45f || fabsf(out_r - a->prev_r) > 0.45f) {
                a->click_count++;
            }
            if ((a->prev_l <= 0.0f && out_l > 0.0f) || (a->prev_l >= 0.0f && out_l < 0.0f)) {
                a->zero_crossings++;
            }
        }
        a->prev_l = out_l;
        a->prev_r = out_r;
        a->sum_sq_l += (double)out_l * (double)out_l;
        a->sum_sq_r += (double)out_r * (double)out_r;
        a->sum_dc += (double)(out_l + out_r) * 0.5;
        a->total_frames++;

        int32_t ql = (int32_t)(out_l * 32767.0f);
        int32_t qr = (int32_t)(out_r * 32767.0f);
        if (ql > 32767) ql = 32767;
        if (ql < -32767) ql = -32767;
        if (qr > 32767) qr = 32767;
        if (qr < -32767) qr = -32767;
        out_stereo[i * 2u + 0u] = (int16_t)ql;
        out_stereo[i * 2u + 1u] = (int16_t)qr;

        uint8_t b[4];
        zc_eng_put_le16(&b[0], (uint16_t)(int16_t)ql);
        zc_eng_put_le16(&b[2], (uint16_t)(int16_t)qr);
        a->fnv1a = zc_eng_fnv1a_update(a->fnv1a, b, 4u);

        p->sample_index++;
    }
}

static inline void zc_audio_audit_finalize(ZcAudioAudit *a, uint32_t sample_rate) {
    if (a == NULL || a->total_frames == 0u) return;
    double n = (double)a->total_frames;
    double rms_l = sqrt(a->sum_sq_l / n);
    double rms_r = sqrt(a->sum_sq_r / n);
    double rms = sqrt((a->sum_sq_l + a->sum_sq_r) / (2.0 * n));
    a->peak_dbfs = (a->peak_abs > 1e-6f) ? (20.0f * log10f(a->peak_abs)) : -120.0f;
    a->rms_dbfs = (rms > 1e-6) ? (float)(20.0 * log10(rms)) : -120.0f;
    a->rms_l_dbfs = (rms_l > 1e-6) ? (float)(20.0 * log10(rms_l)) : -120.0f;
    a->rms_r_dbfs = (rms_r > 1e-6) ? (float)(20.0 * log10(rms_r)) : -120.0f;
    double denom = rms_l + rms_r;
    a->stereo_balance = (denom > 1e-6) ? (float)((rms_r - rms_l) / denom) : 0.0f;
    double dur_s = n / (double)sample_rate;
    a->zcr_hz = (dur_s > 0.0) ? (float)((double)a->zero_crossings / dur_s) : 0.0f;
}

/* =========================================================================
 * Zero-Malloc Streaming RIFF WAV Writer (48 kHz, 2ch, 16-bit PCM)
 * ========================================================================= */

typedef struct ZcWavWriter {
    FILE *fp;
    uint32_t sample_rate;
    uint32_t channels;
    uint32_t data_bytes;
} ZcWavWriter;

static inline bool zc_wav_open(ZcWavWriter *w, const char *path,
                               uint32_t sample_rate, uint32_t channels) {
    if (w == NULL || path == NULL || path[0] == '\0') return false;
    memset(w, 0, sizeof(*w));
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) return false;
    uint8_t hdr[44];
    memset(hdr, 0, sizeof(hdr));
    memcpy(&hdr[0], "RIFF", 4u);
    zc_eng_put_le32(&hdr[4], 36u);
    memcpy(&hdr[8], "WAVE", 4u);
    memcpy(&hdr[12], "fmt ", 4u);
    zc_eng_put_le32(&hdr[16], 16u);
    zc_eng_put_le16(&hdr[20], 1u); /* PCM */
    zc_eng_put_le16(&hdr[22], (uint16_t)channels);
    zc_eng_put_le32(&hdr[24], sample_rate);
    zc_eng_put_le32(&hdr[28], sample_rate * channels * 2u);
    zc_eng_put_le16(&hdr[32], (uint16_t)(channels * 2u));
    zc_eng_put_le16(&hdr[34], 16u);
    memcpy(&hdr[36], "data", 4u);
    zc_eng_put_le32(&hdr[40], 0u);
    if (fwrite(hdr, 1u, 44u, fp) != 44u) {
        (void)fclose(fp);
        return false;
    }
    w->fp = fp;
    w->sample_rate = sample_rate;
    w->channels = channels;
    w->data_bytes = 0u;
    return true;
}

static inline bool zc_wav_write_i16(ZcWavWriter *w, const int16_t *pcm, uint32_t frames) {
    if (w == NULL || w->fp == NULL || pcm == NULL) return false;
    uint32_t samples = frames * w->channels;
    for (uint32_t i = 0u; i < samples; i++) {
        uint8_t b[2];
        zc_eng_put_le16(b, (uint16_t)pcm[i]);
        if (fwrite(b, 1u, 2u, w->fp) != 2u) return false;
    }
    w->data_bytes += samples * 2u;
    return true;
}

static inline uint32_t zc_wav_close(ZcWavWriter *w) {
    if (w == NULL || w->fp == NULL) return 0u;
    uint32_t total_bytes = 44u + w->data_bytes;
    uint8_t b[4];
    (void)fseek(w->fp, 4L, SEEK_SET);
    zc_eng_put_le32(b, 36u + w->data_bytes);
    (void)fwrite(b, 1u, 4u, w->fp);
    (void)fseek(w->fp, 40L, SEEK_SET);
    zc_eng_put_le32(b, w->data_bytes);
    (void)fwrite(b, 1u, 4u, w->fp);
    (void)fclose(w->fp);
    w->fp = NULL;
    return total_bytes;
}

/* =========================================================================
 * Optional Dynamic ALSA Real-Time Output (Linux, dlopen, zero hard link)
 * ========================================================================= */

#if !defined(_WIN32)
typedef int (*ZcAlsaOpenFn)(void **pcm, const char *name, int stream, int mode);
typedef int (*ZcAlsaSetParamsFn)(void *pcm, int format, int access, unsigned int channels,
                                 unsigned int rate, int soft_resample, unsigned int latency);
typedef long (*ZcAlsaWriteiFn)(void *pcm, const void *buffer, unsigned long size);
typedef int (*ZcAlsaCloseFn)(void *pcm);
typedef int (*ZcAlsaPrepareFn)(void *pcm);
#endif

typedef struct ZcAlsaOut {
    bool open;
#if !defined(_WIN32)
    void *dl;
    void *pcm;
    ZcAlsaWriteiFn writei;
    ZcAlsaPrepareFn prepare;
    ZcAlsaCloseFn close_fn;
#endif
} ZcAlsaOut;

static inline bool zc_alsa_open(ZcAlsaOut *ao, uint32_t sample_rate) {
    if (ao == NULL) return false;
    memset(ao, 0, sizeof(*ao));
#if defined(__linux__)
    void *dl = dlopen("libasound.so.2", RTLD_LAZY);
    if (dl == NULL) return false;
    ZcAlsaOpenFn p_open = NULL;
    ZcAlsaSetParamsFn p_set = NULL;
    ZcAlsaWriteiFn p_writei = NULL;
    ZcAlsaPrepareFn p_prep = NULL;
    ZcAlsaCloseFn p_close = NULL;
    void *s_open = dlsym(dl, "snd_pcm_open");
    void *s_set = dlsym(dl, "snd_pcm_set_params");
    void *s_writei = dlsym(dl, "snd_pcm_writei");
    void *s_prep = dlsym(dl, "snd_pcm_prepare");
    void *s_close = dlsym(dl, "snd_pcm_close");
    if (!s_open || !s_set || !s_writei || !s_prep || !s_close) {
        (void)dlclose(dl);
        return false;
    }
    memcpy(&p_open, &s_open, sizeof(p_open));
    memcpy(&p_set, &s_set, sizeof(p_set));
    memcpy(&p_writei, &s_writei, sizeof(p_writei));
    memcpy(&p_prep, &s_prep, sizeof(p_prep));
    memcpy(&p_close, &s_close, sizeof(p_close));
    void *pcm = NULL;
    /* SND_PCM_STREAM_PLAYBACK=0, SND_PCM_NONBLOCK=1, FORMAT_S16_LE=2, ACCESS_RW_INTERLEAVED=3 */
    if (p_open(&pcm, "default", 0, 1) < 0 || pcm == NULL) {
        (void)dlclose(dl);
        return false;
    }
    if (p_set(pcm, 2, 3, 2u, sample_rate, 1, 40000u) < 0) {
        (void)p_close(pcm);
        (void)dlclose(dl);
        return false;
    }
    ao->dl = dl;
    ao->pcm = pcm;
    ao->writei = p_writei;
    ao->prepare = p_prep;
    ao->close_fn = p_close;
    ao->open = true;
    return true;
#else
    (void)sample_rate;
    return false;
#endif
}

static inline void zc_alsa_write_i16(ZcAlsaOut *ao, const int16_t *pcm, uint32_t frames) {
#if defined(__linux__)
    if (ao == NULL || !ao->open || pcm == NULL) return;
    long rc = ao->writei(ao->pcm, pcm, (unsigned long)frames);
    if (rc < 0) {
        (void)ao->prepare(ao->pcm);
    }
#else
    (void)ao; (void)pcm; (void)frames;
#endif
}

static inline void zc_alsa_close(ZcAlsaOut *ao) {
#if defined(__linux__)
    if (ao == NULL || !ao->open) return;
    (void)ao->close_fn(ao->pcm);
    (void)dlclose(ao->dl);
    memset(ao, 0, sizeof(*ao));
#else
    (void)ao;
#endif
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_AUDIO_PIPE_H */
