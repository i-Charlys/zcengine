/*
 * test_audio_video_studio.c — Standalone C11 Verification for Code-to-Sound & Code-to-Cinema
 */

#include "../runtime/zc_audio_pipe.h"
#include "../runtime/zc_video_studio.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static void test_audio_pipe_determinism_and_pan(void) {
    static ZcAudioPipe pa, pb, pl, pr;
    static int16_t bufa[48000u * 2u];
    static int16_t bufb[48000u * 2u];

    zc_audio_init(&pa, 0x12345678u);
    zc_audio_init(&pb, 0x12345678u);
    zc_audio_set_scene(&pa, 0.85f, true);
    zc_audio_set_scene(&pb, 0.85f, true);

    /* Trigger every semantic physical SFX primitive */
    zc_audio_trigger(&pa, ZC_SFX_BOW_TWANG, -0.2f, 0.55f);
    zc_audio_trigger(&pa, ZC_SFX_SWORD_CLASH, 0.4f, 0.60f);
    zc_audio_trigger(&pa, ZC_SFX_FORGE_ANVIL, -0.7f, 0.55f);
    zc_audio_trigger(&pa, ZC_SFX_WAR_HORN, 0.1f, 0.65f);
    zc_audio_trigger(&pa, ZC_SFX_ELITE_STOMP, 0.7f, 0.75f);
    zc_audio_trigger(&pa, ZC_SFX_BUILD_HAMMER, -0.4f, 0.55f);

    zc_audio_trigger(&pb, ZC_SFX_BOW_TWANG, -0.2f, 0.55f);
    zc_audio_trigger(&pb, ZC_SFX_SWORD_CLASH, 0.4f, 0.60f);
    zc_audio_trigger(&pb, ZC_SFX_FORGE_ANVIL, -0.7f, 0.55f);
    zc_audio_trigger(&pb, ZC_SFX_WAR_HORN, 0.1f, 0.65f);
    zc_audio_trigger(&pb, ZC_SFX_ELITE_STOMP, 0.7f, 0.75f);
    zc_audio_trigger(&pb, ZC_SFX_BUILD_HAMMER, -0.4f, 0.55f);

    zc_audio_render_i16(&pa, bufa, 48000u);
    zc_audio_render_i16(&pb, bufb, 48000u);
    zc_audio_audit_finalize(&pa.audit, ZC_AUDIO_SR);
    zc_audio_audit_finalize(&pb.audit, ZC_AUDIO_SR);

    /* Bit-exact determinism */
    assert(pa.audit.fnv1a == pb.audit.fnv1a);
    assert(memcmp(bufa, bufb, sizeof(bufa)) == 0);
    /* Zero clipping & non-silent dynamic range */
    assert(pa.audit.clip_count == 0u);
    assert(pa.audit.peak_dbfs < -0.1f);
    assert(pa.audit.rms_dbfs > -32.0f);
    assert(pa.audit.zcr_hz > 80.0f);

    /* Spatial stereo panning check (LEFT anvil vs RIGHT stomp) */
    zc_audio_init(&pl, 77u);
    zc_audio_init(&pr, 77u);
    pl.ambience_enabled = false;
    pr.ambience_enabled = false;
    pl.music_intensity = 0.0f;
    pr.music_intensity = 0.0f;
    zc_audio_trigger(&pl, ZC_SFX_FORGE_ANVIL, -0.95f, 0.8f);
    zc_audio_trigger(&pr, ZC_SFX_FORGE_ANVIL,  0.95f, 0.8f);
    zc_audio_render_i16(&pl, bufa, 12000u);
    zc_audio_render_i16(&pr, bufb, 12000u);
    zc_audio_audit_finalize(&pl.audit, ZC_AUDIO_SR);
    zc_audio_audit_finalize(&pr.audit, ZC_AUDIO_SR);
    assert(pl.audit.stereo_balance < -0.45f);
    assert(pr.audit.stereo_balance >  0.45f);

    /* ALSA probe safely returns bool without crashing on headless hosts */
    ZcAlsaOut ao;
    (void)zc_alsa_open(&ao, ZC_AUDIO_SR);
    zc_alsa_close(&ao);

    fprintf(stdout,
            "[PASS] audio_pipe: peak=%.2f dBFS rms=%.2f dBFS clips=%llu clicks=%llu "
            "panL=%.2f panR=%.2f fnv1a=0x%016llx\n",
            (double)pa.audit.peak_dbfs, (double)pa.audit.rms_dbfs,
            (unsigned long long)pa.audit.clip_count,
            (unsigned long long)pa.audit.click_count,
            (double)pl.audit.stereo_balance,
            (double)pr.audit.stereo_balance,
            (unsigned long long)pa.audit.fnv1a);
}

static void test_video_studio_avi_wav_sync(void) {
    ZcEngArena arena;
    assert(zc_eng_arena_init(&arena, 8u * 1024u * 1024u) == ZC_ENG_OK);

    static ZcCinemaStudio st;
    const char *avi_path = "/tmp/zc_test_studio.avi";
    const char *wav_path = "/tmp/zc_test_studio.wav";
    const char *sb_path = "/tmp/zc_test_studio_sb.ppm";
    const uint32_t tf = 30u;

    assert(zc_studio_init(&st, &arena, 320u, 180u, 30u, tf, avi_path, wav_path, sb_path));
    zc_eng_arena_seal(&arena);

    ZcCinemaShot s0;
    memset(&s0, 0, sizeof(s0));
    s0.start_frame = 0u; s0.end_frame = 15u;
    s0.zoom_start = 1.30f; s0.zoom_end = 1.05f;
    s0.cx_start = 0.35f; s0.cx_end = 0.65f;
    s0.cy_start = 0.50f; s0.cy_end = 0.50f;
    s0.shake_amp = 1.2f; s0.fade_in = 4u; s0.letterbox_px = 12u;
    s0.motion_blur = 0.2f; s0.music_intensity = 0.45f;
    snprintf(s0.title, sizeof(s0.title), "TEST SHOT 1");
    zc_studio_add_shot(&st, &s0);

    ZcCinemaShot s1 = s0;
    s1.start_frame = 15u; s1.end_frame = 30u;
    s1.fade_in = 0u; s1.fade_out = 4u; s1.music_intensity = 0.90f;
    snprintf(s1.title, sizeof(s1.title), "TEST SHOT 2");
    zc_studio_add_shot(&st, &s1);

    /* Synthetic gradient test source image 320x180 */
    static uint8_t src_rgb[320u * 180u * 3u];
    zc_audio_trigger(&st.audio, ZC_SFX_WAR_HORN, 0.0f, 0.6f);
    for (uint32_t f = 0u; f < tf; f++) {
        for (uint32_t y = 0u; y < 180u; y++) {
            for (uint32_t x = 0u; x < 320u; x++) {
                size_t o = ((size_t)y * 320u + (size_t)x) * 3u;
                src_rgb[o + 0u] = (uint8_t)((x + f * 3u) & 255u);
                src_rgb[o + 1u] = (uint8_t)((y * 2u) & 255u);
                src_rgb[o + 2u] = (uint8_t)((180u - y / 2u) & 255u);
            }
        }
        if (f == 10u) zc_audio_trigger(&st.audio, ZC_SFX_SWORD_CLASH, 0.5f, 0.7f);
        assert(zc_studio_step_frame(&st, f, src_rgb, 320u, 180u, f >= 15u));
    }

    uint32_t avi_bytes = 0u, wav_bytes = 0u;
    zc_studio_finish(&st, &avi_bytes, &wav_bytes);
    assert(st.avi.frames_written == tf);
    assert(st.avi.audio_samples_written == (uint64_t)tf * 1600ULL);
    assert(st.audio.audit.clip_count == 0u);
    assert(avi_bytes > (uint32_t)(tf * 320u * 180u * 3u));
    assert(wav_bytes == 44u + tf * 1600u * 4u);
    assert(st.sb_mask == 0xFFu);

    zc_eng_arena_release(&arena);
    fprintf(stdout,
            "[PASS] video_studio: frames=%u audio_samples=%llu avi=%u B wav=%u B "
            "video_fnv1a=0x%016llx\n",
            tf, (unsigned long long)(tf * 1600u), avi_bytes, wav_bytes,
            (unsigned long long)st.video_fnv1a);
}

int main(void) {
    test_audio_pipe_determinism_and_pan();
    test_video_studio_avi_wav_sync();
    fprintf(stdout, "[PASS] ALL AUDIO/VIDEO STUDIO TESTS PASSED\n");
    return 0;
}
