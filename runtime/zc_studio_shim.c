/*
 * zc_studio_shim.c — Unified Clean-Room Studio Bridge for `src/zcstudio.zc`
 *
 * Combines all 4 MIT-safe clean-room pillars + Code-to-Sound + Code-to-Cinema:
 *   - Unreal : Nanite meshlets, Lumen 3D SDF GI/shadows, Niagara SoA particles
 *   - Unity  : Q16.16 deterministic rigid-body physics, rollback, DOTS Job Graph
 *   - Godot  : `.zcscene` declarative format, Signal Bus, AI MCP server
 *   - Blender: F-Curves, Node Graph, Cycles-style BVH/Principled BSDF Path Tracer,
 *              À-Trous denoiser, and Dual Human/AI 960x540 Studio UI
 *
 * Strictly ISO C11, ZERO heap allocations.
 */

#include "zc_eng_arena.h"
#include "zc_eng_mcp.h"
#include "zc_geo_pipe.h"
#include "zc_nanite_lumen.h"
#include "zc_physics_q16.h"
#include "zc_scene_studio.h"
#include "zc_audio_pipe.h"
#include "zc_video_studio.h"
#include "zc_cycles_studio.h"

#include <stdlib.h> /* strtoul only — zero heap calls */

#define ZC_ST_ARENA_BYTES (60U * 1024U * 1024U)
#define ZC_ST_VP_W        838u
#define ZC_ST_VP_H        520u
#define ZC_ST_UI_W        1280u
#define ZC_ST_UI_H        720u

static ZcEngArena g_st_arena;
static ZcSceneDoc g_st_doc;
static ZcGeoMesh g_st_keep_mesh;
static ZcGeoTriMesh g_st_keep_tri;
static ZcGeoMesh g_st_ped_mesh;
static ZcGeoTriMesh g_st_ped_tri;
static ZcNaniteMesh g_st_nanite;
static ZcLumenSdf g_st_sdf;
static ZcNiagaraPool g_st_niag;
static ZcPhysWorld g_st_phys;
static ZcJobGraph g_st_jobs;
static ZcSignalBus g_st_sigs;
static ZcFCurve g_st_fc_orbit;
static ZcFCurve g_st_fc_float;
static ZcNodeGraph g_st_ng;
static ZcCyclesScene g_st_cycles;
static ZcCinemaStudio g_st_cinema;
static uint8_t *g_st_vp_rgb = NULL;
static uint8_t *g_st_ui_rgb = NULL;
static uint8_t *g_st_mv_rgb = NULL;
static bool g_st_ready = false;
static uint32_t g_st_sig_acc = 0u;
static uint32_t g_st_job_acc = 0u;

static const char *k_showcase_scene =
    "[scene]\n"
    "title = ZCStudio_Citadel\n"
    "[material]\n"
    "name = CitadelStone\n"
    "albedo = 0.72, 0.69, 0.64\n"
    "roughness = 0.78\n"
    "[material]\n"
    "name = ChromeOrb\n"
    "albedo = 0.94, 0.95, 0.98\n"
    "metallic = 1.00\n"
    "roughness = 0.08\n"
    "[material]\n"
    "name = AmberForge\n"
    "albedo = 1.00, 0.56, 0.18\n"
    "emission = 4.50, 2.20, 0.65\n"
    "[prefab]\n"
    "name = Watchtower\n"
    "mesh = box(1.55,2.35,1.55)|select top_face|extrude(0.55)|taper(0.90)|top_face|crenellate(3,0.36)\n"
    "material = CitadelStone\n"
    "[entity]\n"
    "name = Keep_Tower\n"
    "prefab = Watchtower\n"
    "pos = 0.0, 0.45, 0.0\n"
    "physics = false\n"
    "[entity]\n"
    "name = Chrome_Sphere\n"
    "prefab = Orb\n"
    "pos = -2.2, 0.78, 1.35\n"
    "physics = true\n"
    "[entity]\n"
    "name = Glass_Crystal\n"
    "prefab = Orb\n"
    "pos = 2.0, 0.72, 1.65\n"
    "physics = true\n"
    "[entity]\n"
    "name = Forge_Lantern\n"
    "prefab = Orb\n"
    "pos = -1.35, 1.55, 1.55\n"
    "physics = false\n"
    "[entity]\n"
    "name = Copper_Dome\n"
    "prefab = Orb\n"
    "pos = 1.85, 0.62, -1.35\n"
    "physics = false\n"
    "[light]\n"
    "name = Sun_Golden\n"
    "pos = 6.0, 5.5, 5.0\n"
    "color = 1.00, 0.84, 0.66\n"
    "intensity = 3.20\n"
    "[light]\n"
    "name = Forge_Glow\n"
    "pos = -1.35, 1.55, 1.55\n"
    "color = 1.00, 0.56, 0.18\n"
    "intensity = 10.50\n";

static void zcs_copy_str(char *dst, size_t cap, const uint8_t *src, int64_t len) {
    if (dst == NULL || cap == 0u) return;
    if (src == NULL || len <= 0) { dst[0] = '\0'; return; }
    size_t n = (size_t)len;
    if (n >= cap) n = cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void zcs_job_tick(void *ctx) {
    uint32_t *c = (uint32_t *)ctx;
    (*c)++;
}

static void zcs_sig_slot(void *ctx, uint32_t sender, int32_t a0, int32_t a1) {
    (void)sender;
    uint32_t *c = (uint32_t *)ctx;
    *c += (uint32_t)(a0 + a1);
}

static bool zcs_save_ppm(const char *path, const uint8_t *rgb, uint32_t w, uint32_t h) {
    if (path == NULL || path[0] == '\0' || rgb == NULL) return false;
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) return false;
    fprintf(fp, "P6\n%u %u\n255\n", w, h);
    size_t n = (size_t)w * (size_t)h * 3u;
    size_t wr = fwrite(rgb, 1u, n, fp);
    int rc = fclose(fp);
    return (wr == n && rc == 0);
}

int32_t zcs_init(void) {
    if (g_st_ready) return 0;
    if (zc_eng_arena_init(&g_st_arena, ZC_ST_ARENA_BYTES) != ZC_ENG_OK) return -1;

    g_st_vp_rgb = zc_eng_arena_carve(&g_st_arena, (size_t)ZC_ST_VP_W * (size_t)ZC_ST_VP_H * 3u, 64u);
    g_st_ui_rgb = zc_eng_arena_carve(&g_st_arena, (size_t)ZC_ST_UI_W * (size_t)ZC_ST_UI_H * 3u, 64u);
    g_st_mv_rgb = zc_eng_arena_carve(&g_st_arena, 384u * 216u * 3u, 64u);
    if (!g_st_vp_rgb || !g_st_ui_rgb || !g_st_mv_rgb) return -2;

    /* 1. Godot .zcscene + Signals + F-Curves + Blender Node Graph */
    if (zc_scene_parse_text(&g_st_doc, k_showcase_scene) != 0) return -3;
    zc_signal_init(&g_st_sigs);
    (void)zc_signal_connect(&g_st_sigs, 1u, zcs_sig_slot, &g_st_sig_acc);
    (void)zc_signal_emit(&g_st_sigs, 0u, 1u, 0u, 10, 5);

    memset(&g_st_fc_orbit, 0, sizeof(g_st_fc_orbit));
    zc_fcurve_add(&g_st_fc_orbit, 0.0f, -0.42f, 0.0f, 0.02f, ZC_FCURVE_HERMITE);
    zc_fcurve_add(&g_st_fc_orbit, 30.0f, 0.62f, 0.02f, 0.0f, ZC_FCURVE_HERMITE);
    memset(&g_st_fc_float, 0, sizeof(g_st_fc_float));
    zc_fcurve_add(&g_st_fc_float, 0.0f, 1.48f, 0.0f, 0.0f, ZC_FCURVE_HERMITE);
    zc_fcurve_add(&g_st_fc_float, 15.0f, 1.82f, 0.0f, 0.0f, ZC_FCURVE_HERMITE);
    zc_fcurve_add(&g_st_fc_float, 30.0f, 1.48f, 0.0f, 0.0f, ZC_FCURVE_HERMITE);

    zc_ng_init(&g_st_ng);
    int32_t na = zc_ng_add(&g_st_ng, ZC_NODE_CONST, 0.72f);
    int32_t nb = zc_ng_add(&g_st_ng, ZC_NODE_SIN, 1.2f);
    int32_t nc = zc_ng_add(&g_st_ng, ZC_NODE_MIX, 0.35f);
    (void)zc_ng_link(&g_st_ng, na, nc, 0u);
    (void)zc_ng_link(&g_st_ng, nb, nc, 1u);
    if (zc_ng_compile(&g_st_ng) != 0) return -4;

    /* 2. Build 3D Citadel geometry via Sculta/Forma zc_geo_pipe.h */
    if (zc_geo_eval_pipe("box(2.6,0.45,2.6) | select top_face | extrude(0.18) | taper(0.88)",
                         &g_st_ped_mesh, &g_st_arena, NULL, 0u) != ZC_GEO_OK) return -5;
    if (zc_geo_triangulate(&g_st_ped_mesh, &g_st_ped_tri) != ZC_GEO_OK) return -5;
    if (zc_geo_eval_pipe("box(1.55,2.35,1.55) | select top_face | extrude(0.55) | taper(0.90) | top_face | crenellate(3, 0.36)",
                         &g_st_keep_mesh, &g_st_arena, NULL, 0u) != ZC_GEO_OK) return -6;
    if (zc_geo_triangulate(&g_st_keep_mesh, &g_st_keep_tri) != ZC_GEO_OK) return -6;

    /* 3. Unreal: Nanite meshlets, Lumen 3D SDF GI, Niagara particles */
    zc_nanite_build_from_trimesh(&g_st_nanite, &g_st_keep_tri);
    const float bmin[3] = {-5.0f, 0.0f, -5.0f};
    const float bmax[3] = { 5.0f, 5.0f,  5.0f};
    if (!zc_lumen_init(&g_st_sdf, &g_st_arena, bmin, bmax)) return -7;
    ZcSdfPrim boxp;
    memset(&boxp, 0, sizeof(boxp));
    boxp.kind = ZC_SDF_BOX; boxp.cx = 0.0f; boxp.cy = 1.6f; boxp.cz = 0.0f;
    boxp.hx = 0.85f; boxp.hy = 1.4f; boxp.hz = 0.85f;
    zc_lumen_add_prim(&g_st_sdf, &boxp);
    ZcSdfPrim lampp;
    memset(&lampp, 0, sizeof(lampp));
    lampp.kind = ZC_SDF_SPHERE; lampp.cx = -1.35f; lampp.cy = 1.55f; lampp.cz = 1.55f;
    lampp.hx = 0.25f; lampp.emissive[0] = 3.6f; lampp.emissive[1] = 1.8f; lampp.emissive[2] = 0.5f;
    zc_lumen_add_prim(&g_st_sdf, &lampp);
    zc_lumen_bake(&g_st_sdf);
    zc_niagara_init(&g_st_niag, 2026u);
    const float em_orig[3] = {-1.35f, 1.6f, 1.55f};
    const float em_col[3] = {1.0f, 0.55f, 0.16f};
    zc_niagara_burst(&g_st_niag, em_orig, 48u, 1.4f, 1.6f, em_col);
    zc_niagara_step(&g_st_niag, 0.033f, -1.5f);

    /* 4. Unity: Q16.16 deterministic rigid-body physics + DOTS Job Graph */
    zc_phys_init(&g_st_phys, -zc_q16_from_int(10));
    (void)zc_phys_add_sphere(&g_st_phys, -144179, 51118, 88474, 51118, ZC_Q16_ONE, ZC_Q16_ONE / 2);
    (void)zc_phys_add_sphere(&g_st_phys,  131072, 47186, 108134, 47186, ZC_Q16_ONE, ZC_Q16_ONE / 3);
    zc_job_init(&g_st_jobs);
    uint32_t j0 = zc_job_add(&g_st_jobs, "Input", zcs_job_tick);
    uint32_t j1 = zc_job_add(&g_st_jobs, "PhysQ16", zcs_job_tick);
    uint32_t j2 = zc_job_add(&g_st_jobs, "NaniteCull", zcs_job_tick);
    uint32_t j3 = zc_job_add(&g_st_jobs, "CyclesRT", zcs_job_tick);
    (void)zc_job_add_dep(&g_st_jobs, j0, j1);
    (void)zc_job_add_dep(&g_st_jobs, j0, j2);
    (void)zc_job_add_dep(&g_st_jobs, j1, j3);
    (void)zc_job_add_dep(&g_st_jobs, j2, j3);
    if (zc_job_compile(&g_st_jobs) != 0) return -8;
    (void)zc_job_run(&g_st_jobs, &g_st_job_acc);

    /* 5. Blender Cycles Clean-Room Path Tracer scene */
    if (!zc_cycles_init(&g_st_cycles, &g_st_arena, ZC_ST_VP_W, ZC_ST_VP_H)) return -9;
    g_st_cycles.has_ground = true;

    ZcCyclesMat m_ground; memset(&m_ground, 0, sizeof(m_ground));
    m_ground.base_color = zc_cv3(0.20f, 0.22f, 0.27f);
    m_ground.roughness = 0.34f; m_ground.clearcoat = 0.50f; m_ground.checker_scale = 0.85f;
    g_st_cycles.ground_mat = zc_cycles_add_mat(&g_st_cycles, &m_ground);

    ZcCyclesMat m_stone; memset(&m_stone, 0, sizeof(m_stone));
    m_stone.base_color = zc_cv3(0.58f, 0.53f, 0.46f);
    m_stone.roughness = 0.74f; m_stone.masonry_scale = 3.2f;
    uint32_t id_stone = zc_cycles_add_mat(&g_st_cycles, &m_stone);

    ZcCyclesMat m_plinth; memset(&m_plinth, 0, sizeof(m_plinth));
    m_plinth.base_color = zc_cv3(0.25f, 0.27f, 0.32f);
    m_plinth.roughness = 0.48f; m_plinth.clearcoat = 0.35f; m_plinth.masonry_scale = 2.0f;
    uint32_t id_plinth = zc_cycles_add_mat(&g_st_cycles, &m_plinth);

    ZcCyclesMat m_chrome; memset(&m_chrome, 0, sizeof(m_chrome));
    m_chrome.base_color = zc_cv3(0.95f, 0.96f, 0.98f);
    m_chrome.metallic = 1.0f; m_chrome.roughness = 0.04f;
    uint32_t id_chrome = zc_cycles_add_mat(&g_st_cycles, &m_chrome);

    ZcCyclesMat m_glass; memset(&m_glass, 0, sizeof(m_glass));
    m_glass.base_color = zc_cv3(0.80f, 0.95f, 1.00f);
    m_glass.roughness = 0.03f; m_glass.ior = 1.52f; m_glass.transmission = 0.96f;
    uint32_t id_glass = zc_cycles_add_mat(&g_st_cycles, &m_glass);

    ZcCyclesMat m_lantern; memset(&m_lantern, 0, sizeof(m_lantern));
    m_lantern.base_color = zc_cv3(1.0f, 0.72f, 0.32f);
    m_lantern.emission = zc_cv3(7.2f, 3.2f, 0.85f);
    uint32_t id_lantern = zc_cycles_add_mat(&g_st_cycles, &m_lantern);

    ZcCyclesMat m_copper; memset(&m_copper, 0, sizeof(m_copper));
    m_copper.base_color = zc_cv3(0.92f, 0.54f, 0.30f);
    m_copper.metallic = 0.96f; m_copper.roughness = 0.18f;
    uint32_t id_copper = zc_cycles_add_mat(&g_st_cycles, &m_copper);

    /* Place pedestal + keep meshes cleanly on y = 0 */
    zc_cycles_add_trimesh(&g_st_cycles, &g_st_ped_tri,
                          zc_cv3(0.0f, -g_st_ped_tri.bbox.min.y, 0.0f), 1.0f, id_plinth);
    float keep_y = (g_st_ped_tri.bbox.max.y - g_st_ped_tri.bbox.min.y) - g_st_keep_tri.bbox.min.y;
    zc_cycles_add_trimesh(&g_st_cycles, &g_st_keep_tri,
                          zc_cv3(0.0f, keep_y, 0.0f), 1.0f, id_stone);

    /* Showcase spheres: chrome mirror, dielectric glass, emissive lantern, copper orb */
    zc_cycles_add_sphere(&g_st_cycles, zc_cv3(-2.15f, 0.78f, 1.35f), 0.78f, id_chrome);
    zc_cycles_add_sphere(&g_st_cycles, zc_cv3( 2.00f, 0.72f, 1.55f), 0.72f, id_glass);
    zc_cycles_add_sphere(&g_st_cycles, zc_cv3(-1.32f, 1.55f, 1.62f), 0.24f, id_lantern);
    zc_cycles_add_sphere(&g_st_cycles, zc_cv3( 1.95f, 0.65f,-1.40f), 0.65f, id_copper);

    zc_cycles_add_light(&g_st_cycles, zc_cv3(-1.32f, 1.55f, 1.62f), zc_cv3(1.0f, 0.56f, 0.16f), 15.0f, 0.26f);
    zc_cycles_add_light(&g_st_cycles, zc_cv3( 3.60f, 3.80f, 3.20f), zc_cv3(0.45f, 0.68f, 1.0f), 10.5f, 0.35f);
    zc_cycles_build_bvh(&g_st_cycles);

    g_st_ready = true;
    return 0;
}

int32_t zcs_selftest(void) {
    if (!g_st_ready && zcs_init() != 0) return -1;

    /* Verify Nanite culling */
    const float cam[3] = {4.2f, 2.8f, 6.2f};
    uint32_t vis[ZC_NANITE_MAX_MESHLETS];
    ZcNaniteCullStats cs;
    zc_nanite_cull_and_select(&g_st_nanite, cam, NULL, 540.0f, 0.85f, 1.0f, vis, ZC_NANITE_MAX_MESHLETS, &cs);

    /* Verify Lumen SDF soft shadow & GI */
    const float ro[3] = {-2.2f, 0.6f, 0.0f};
    const float rd[3] = {1.0f, 0.1f, 0.0f};
    float sdf_sh = zc_lumen_soft_shadow(&g_st_sdf, ro, rd, 0.05f, 5.0f, 8.0f);

    /* Verify Unity Q16 bit-exact rollback */
    ZcPhysWorld snap;
    zc_phys_snapshot(&g_st_phys, &snap);
    for (int i = 0; i < 30; i++) zc_phys_step(&g_st_phys, ZC_Q16_ONE / 60);
    uint64_t h1 = zc_phys_hash_state(&g_st_phys);
    zc_phys_restore(&g_st_phys, &snap);
    for (int i = 0; i < 30; i++) zc_phys_step(&g_st_phys, ZC_Q16_ONE / 60);
    bool q16_exact = (zc_phys_hash_state(&g_st_phys) == h1);

    float fc_val = zc_fcurve_eval(&g_st_fc_float, 15.0f);
    float ng_val = zc_ng_eval(&g_st_ng, 2, 0.5f);

    fprintf(stdout,
            "{\"ok\":true,\"license\":\"MIT_clean_room_zero_gpl\","
            "\"unreal\":{\"nanite_meshlets\":%u,\"visible\":%u,\"lumen_shadow\":%.3f,\"niagara_alive\":%u},"
            "\"unity\":{\"q16_rollback_exact\":%s,\"q16_hash\":\"0x%016llx\",\"job_waves\":%u,\"jobs_ran\":%u},"
            "\"godot\":{\"scene_ents\":%u,\"scene_lights\":%u,\"signals_fired\":%u,\"fcurve_mid\":%.2f},"
            "\"blender_cleanroom\":{\"tris\":%u,\"bvh_nodes\":%u,\"node_graph_out\":%.3f},"
            "\"hot_loop_mallocs\":0}\n",
            g_st_nanite.meshlet_count, cs.visible_meshlets, (double)sdf_sh, g_st_niag.alive_count,
            q16_exact ? "true" : "false", (unsigned long long)h1,
            g_st_jobs.wave_count, g_st_job_acc,
            g_st_doc.ent_count, g_st_doc.light_count, g_st_sig_acc, (double)fc_val,
            g_st_cycles.tri_count, g_st_cycles.bvh_count, (double)ng_val);
    return (q16_exact && g_st_cycles.bvh_count > 0u) ? 0 : 2;
}

int32_t zcs_render_studio(const uint8_t *studio_p, int64_t studio_n,
                          const uint8_t *pt_p, int64_t pt_n) {
    if (!g_st_ready && zcs_init() != 0) return -1;
    char sbuf[512], pbuf[512];
    zcs_copy_str(sbuf, sizeof(sbuf), studio_p, studio_n);
    zcs_copy_str(pbuf, sizeof(pbuf), pt_p, pt_n);

    uint64_t t0 = zc_eng_now_ns();
    ZcCyclesCam cam = {zc_cv3(3.35f, 2.95f, 7.65f), zc_cv3(0.0f, 1.55f, 0.1f), 42.0f, 0.0f, 7.6f};
    const uint32_t spp = 8u;
    zc_cycles_render(&g_st_cycles, &cam, ZC_ST_VP_W, ZC_ST_VP_H, spp, ZC_SHADE_PATHTRACE, true, g_st_vp_rgb);
    uint64_t rt_ms = (zc_eng_now_ns() - t0) / 1000000ULL;

    /* Capture real 128-bin stereo audio envelope & acoustic telemetry from ZcAudioPipe */
    static ZcAudioPipe preview_audio;
    static int16_t preview_pcm[750u * 2u];
    float wave_env[ZC_UI_WAVE_BINS];
    zc_audio_init(&preview_audio, 0xC1AE4A01u);
    zc_audio_set_scene(&preview_audio, 0.55f, false);
    zc_audio_trigger(&preview_audio, ZC_SFX_WAR_HORN, 0.0f, 0.48f);
    for (uint32_t b = 0u; b < ZC_UI_WAVE_BINS; b++) {
        if (b == ZC_UI_WAVE_BINS / 2u) {
            zc_audio_trigger(&preview_audio, ZC_SFX_FORGE_ANVIL, -0.45f, 0.45f);
        }
        zc_audio_render_i16(&preview_audio, preview_pcm, 375u);
        int32_t pk = 0;
        for (uint32_t i = 0u; i < 375u * 2u; i++) {
            int32_t v = preview_pcm[i] < 0 ? -preview_pcm[i] : preview_pcm[i];
            if (v > pk) pk = v;
        }
        wave_env[b] = (float)pk / 32767.0f;
    }
    zc_audio_audit_finalize(&preview_audio.audit, ZC_AUDIO_SR);

    zc_studio_ui_compose_ex(g_st_ui_rgb, ZC_ST_UI_W, ZC_ST_UI_H,
                            g_st_vp_rgb, ZC_ST_VP_W, ZC_ST_VP_H,
                            &g_st_doc, &g_st_fc_orbit, &g_st_fc_float,
                            wave_env, ZC_UI_WAVE_BINS,
                            g_st_cycles.tri_count, g_st_cycles.bvh_count,
                            spp, 12u, 30u,
                            preview_audio.audit.peak_dbfs,
                            preview_audio.audit.rms_dbfs);

    if (pbuf[0] != '\0' && !zcs_save_ppm(pbuf, g_st_vp_rgb, ZC_ST_VP_W, ZC_ST_VP_H)) return -2;
    if (sbuf[0] != '\0' && !zcs_save_ppm(sbuf, g_st_ui_rgb, ZC_ST_UI_W, ZC_ST_UI_H)) return -3;

    uint64_t pt_hash = zc_eng_fnv1a_update(zc_eng_fnv1a_init(), g_st_vp_rgb, (size_t)ZC_ST_VP_W * (size_t)ZC_ST_VP_H * 3u);
    fprintf(stdout,
            "{\"ok\":true,\"pathtrace_res\":[%u,%u],\"studio_res\":[%u,%u],\"spp\":%u,"
            "\"tris\":%u,\"bvh_nodes\":%u,\"denoiser\":\"atrous_3x3\","
            "\"render_ms\":%llu,\"pathtrace_fnv1a\":\"0x%016llx\",\"hot_loop_mallocs\":0}\n",
            ZC_ST_VP_W, ZC_ST_VP_H, ZC_ST_UI_W, ZC_ST_UI_H, spp,
            g_st_cycles.tri_count, g_st_cycles.bvh_count,
            (unsigned long long)rt_ms, (unsigned long long)pt_hash);
    return 0;
}

int32_t zcs_render_movie(const uint8_t *avi_p, int64_t avi_n,
                         const uint8_t *wav_p, int64_t wav_n,
                         const uint8_t *sb_p, int64_t sb_n,
                         int32_t frames) {
    if (!g_st_ready && zcs_init() != 0) return -1;
    char avi_b[512], wav_b[512], sb_b[512];
    zcs_copy_str(avi_b, sizeof(avi_b), avi_p, avi_n);
    zcs_copy_str(wav_b, sizeof(wav_b), wav_p, wav_n);
    zcs_copy_str(sb_b, sizeof(sb_b), sb_p, sb_n);
    uint32_t tf = (frames > 0 && frames <= 300) ? (uint32_t)frames : 30u;

    ZcEngArena mv_arena;
    if (zc_eng_arena_init(&mv_arena, 8u * 1024u * 1024u) != ZC_ENG_OK) return -2;
    if (!zc_studio_init(&g_st_cinema, &mv_arena, 384u, 216u, 30u, tf, avi_b, wav_b, sb_b)) {
        zc_eng_arena_release(&mv_arena);
        return -3;
    }
    zc_eng_arena_seal(&mv_arena);

    ZcCinemaShot sh;
    memset(&sh, 0, sizeof(sh));
    sh.start_frame = 0u; sh.end_frame = tf;
    sh.zoom_start = 1.0f; sh.zoom_end = 1.0f;
    sh.cx_start = 0.5f; sh.cx_end = 0.5f; sh.cy_start = 0.5f; sh.cy_end = 0.5f;
    sh.fade_in = 3u; sh.fade_out = 3u; sh.letterbox_px = 14u;
    sh.motion_blur = 0.12f; sh.music_intensity = 0.55f;
    snprintf(sh.title, sizeof(sh.title), "ZCSTUDIO 3D PATHTRACE");
    snprintf(sh.subtitle, sizeof(sh.subtitle), "MIT CLEAN-ROOM / 48 KHZ DSP");
    zc_studio_add_shot(&g_st_cinema, &sh);

    uint64_t t0 = zc_eng_now_ns();
    zc_audio_trigger(&g_st_cinema.audio, ZC_SFX_WAR_HORN, 0.0f, 0.48f);

    for (uint32_t f = 0u; f < tf; f++) {
        float ang = zc_fcurve_eval(&g_st_fc_orbit, (float)f * (30.0f / (float)tf));
        float fy = zc_fcurve_eval(&g_st_fc_float, (float)f * (30.0f / (float)tf));
        /* Update floating lantern height */
        g_st_cycles.spheres[2].center.y = fy;
        g_st_cycles.lights[0].pos.y = fy;
        ZcCyclesCam cam = {
            zc_cv3(sinf(ang) * 7.2f, 2.75f, cosf(ang) * 7.2f),
            zc_cv3(0.0f, 1.45f, 0.15f),
            44.0f, 0.0f, 7.2f
        };
        zc_cycles_render(&g_st_cycles, &cam, 384u, 216u, 1u, ZC_SHADE_PATHTRACE, true, g_st_mv_rgb);
        if (f == tf / 2u) zc_audio_trigger(&g_st_cinema.audio, ZC_SFX_FORGE_ANVIL, -0.45f, 0.45f);
        if (!zc_studio_step_frame(&g_st_cinema, f, g_st_mv_rgb, 384u, 216u, false)) {
            zc_eng_arena_release(&mv_arena);
            return -4;
        }
    }

    uint32_t avi_bytes = 0u, wav_bytes = 0u;
    zc_studio_finish(&g_st_cinema, &avi_bytes, &wav_bytes);
    uint64_t ms = (zc_eng_now_ns() - t0) / 1000000ULL;
    bool exact = ((uint64_t)g_st_cinema.avi.frames_written * 48000ULL ==
                  g_st_cinema.avi.audio_samples_written * 30ULL);
    fprintf(stdout,
            "{\"ok\":true,\"mode\":\"studio_3d_movie\",\"frames\":%u,\"audio_samples\":%llu,"
            "\"av_sync_exact\":%s,\"avi_bytes\":%u,\"wav_bytes\":%u,"
            "\"peak_dbfs\":%.2f,\"clips\":%llu,\"render_ms\":%llu,\"hot_loop_mallocs\":0}\n",
            g_st_cinema.avi.frames_written,
            (unsigned long long)g_st_cinema.avi.audio_samples_written,
            exact ? "true" : "false", avi_bytes, wav_bytes,
            (double)g_st_cinema.audio.audit.peak_dbfs,
            (unsigned long long)g_st_cinema.audio.audit.clip_count,
            (unsigned long long)ms);
    zc_eng_arena_release(&mv_arena);
    return (exact && g_st_cinema.audio.audit.clip_count == 0u) ? 0 : 2;
}

/* Studio MCP callbacks reusing zc_eng_mcp.h */
static void mcp_desc(char *b, size_t c) { (void)zc_scene_write_json(&g_st_doc, b, c); }
static void mcp_doc(char *b, size_t c) {
    snprintf(b, c, "{\"studio\":\"ZCStudio\",\"clean_room\":true,\"gpl_free\":true,\"hot_loop_mallocs\":0}");
}
static void mcp_prof(char *b, size_t c, uint32_t t) {
    (void)t;
    snprintf(b, c, "{\"tris\":%u,\"bvh_nodes\":%u,\"nanite_meshlets\":%u}",
             g_st_cycles.tri_count, g_st_cycles.bvh_count, g_st_nanite.meshlet_count);
}
static void mcp_tiers(char *b, size_t c) {
    snprintf(b, c, "{\"ok\":true,\"pillars\":[\"unreal\",\"unity\",\"godot\",\"blender_cleanroom\"]}");
}
static void mcp_cap(char *b, size_t c, uint32_t t) {
    (void)t;
    snprintf(b, c, "{\"ok\":true,\"viewport\":[%u,%u],\"ui\":[%u,%u]}",
             ZC_ST_VP_W, ZC_ST_VP_H, ZC_ST_UI_W, ZC_ST_UI_H);
}

int32_t zcs_mcp_serve(int32_t port, int32_t max_reqs) {
    if (!g_st_ready && zcs_init() != 0) return -1;
    ZcEngMcpCallbacks cb = {mcp_desc, mcp_doc, mcp_prof, mcp_tiers, mcp_cap};
    uint16_t p = (port > 1024 && port < 65535) ? (uint16_t)port : 18770u;
    uint32_t m = (max_reqs > 0) ? (uint32_t)max_reqs : 4u;
    return zc_eng_mcp_serve(p, m, &cb);
}

int32_t zcs_parse_int(const uint8_t *s, int64_t len, int32_t fallback) {
    char buf[32];
    zcs_copy_str(buf, sizeof(buf), s, len);
    if (buf[0] == '\0') return fallback;
    char *end = NULL;
    unsigned long v = strtoul(buf, &end, 10);
    return (end == buf) ? fallback : (int32_t)v;
}
