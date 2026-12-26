/*
 * test_cleanroom_suite.c — Standalone C11 Verification for All 4 Clean-Room Pillars
 * (Unreal Nanite/Lumen/Niagara, Unity Q16 Physics/Jobs, Godot Scene/Signals/F-Curves/Nodes,
 *  Blender Cycles-Style BVH/Principled BSDF/Denoiser/Studio UI)
 */

#include "../runtime/zc_nanite_lumen.h"
#include "../runtime/zc_physics_q16.h"
#include "../runtime/zc_scene_studio.h"
#include "../runtime/zc_cycles_studio.h"

#include <assert.h>
#include <stdio.h>

static void job_inc(void *ctx) {
    uint32_t *order = (uint32_t *)ctx;
    order[0]++;
}

static void sig_counter(void *ctx, uint32_t sender, int32_t arg0, int32_t arg1) {
    (void)sender;
    int32_t *sum = (int32_t *)ctx;
    *sum += arg0 + arg1;
}

static void test_unreal_pillar(ZcEngArena *arena) {
    static ZcGeoMesh gm;
    static ZcGeoTriMesh tm;
    assert(zc_geo_eval_pipe("box(2,3,2) | select top_face | extrude(1) | taper(0.9) | top_face | crenellate(3, 0.45)",
                            &gm, arena, NULL, 0u) == ZC_GEO_OK);
    assert(zc_geo_triangulate(&gm, &tm) == ZC_GEO_OK);

    static ZcNaniteMesh nm;
    zc_nanite_build_from_trimesh(&nm, &tm);
    assert(nm.meshlet_count >= 1u && nm.total_tris == tm.tri_count);

    const float cam[3] = {6.0f, 3.5f, 7.0f};
    uint32_t vis_ids[ZC_NANITE_MAX_MESHLETS];
    ZcNaniteCullStats st;
    zc_nanite_cull_and_select(&nm, cam, NULL, 540.0f, 0.9f, 1.0f, vis_ids, ZC_NANITE_MAX_MESHLETS, &st);
    assert(st.visible_meshlets >= 1u);

    ZcLumenSdf sdf;
    const float bmin[3] = {-4.0f, 0.0f, -4.0f};
    const float bmax[3] = { 4.0f, 4.0f,  4.0f};
    assert(zc_lumen_init(&sdf, arena, bmin, bmax));
    ZcSdfPrim p;
    memset(&p, 0, sizeof(p));
    p.kind = ZC_SDF_BOX; p.cx = 0.0f; p.cy = 1.5f; p.cz = 0.0f;
    p.hx = 1.0f; p.hy = 1.5f; p.hz = 1.0f;
    zc_lumen_add_prim(&sdf, &p);
    ZcSdfPrim lamp;
    memset(&lamp, 0, sizeof(lamp));
    lamp.kind = ZC_SDF_SPHERE; lamp.cx = 2.0f; lamp.cy = 1.0f; lamp.cz = 0.0f;
    lamp.hx = 0.25f; lamp.emissive[0] = 2.0f; lamp.emissive[1] = 1.1f; lamp.emissive[2] = 0.4f;
    zc_lumen_add_prim(&sdf, &lamp);
    zc_lumen_bake(&sdf);

    const float ro[3] = {-2.5f, 0.8f, 0.0f};
    const float rd[3] = {1.0f, 0.1f, 0.0f};
    float sh = zc_lumen_soft_shadow(&sdf, ro, rd, 0.05f, 6.0f, 8.0f);
    assert(sh < 0.2f); /* blocked by tower box */
    const float n_up[3] = {0.0f, 1.0f, 0.0f};
    float gi[3] = {0};
    zc_lumen_sample_gi(&sdf, ro, n_up, gi);
    assert(gi[0] > 0.0f && gi[2] > 0.0f);

    static ZcNiagaraPool np;
    zc_niagara_init(&np, 42u);
    const float orig[3] = {0.0f, 1.0f, 0.0f};
    const float col[3] = {1.0f, 0.5f, 0.1f};
    zc_niagara_burst(&np, orig, 64u, 2.0f, 1.2f, col);
    assert(np.alive_count == 64u);
    zc_niagara_step(&np, 0.05f, -3.0f);
    assert(np.alive_count == 64u);
    fprintf(stdout, "[PASS] unreal_pillar: meshlets=%u vis=%u shadow=%.2f particles=%u\n",
            nm.meshlet_count, st.visible_meshlets, (double)sh, np.alive_count);
}

static void test_unity_pillar(void) {
    static ZcPhysWorld wa, wb, snap;
    zc_phys_init(&wa, -zc_q16_from_int(10));
    zc_phys_init(&wb, -zc_q16_from_int(10));
    (void)zc_phys_add_sphere(&wa, 0, zc_q16_from_int(4), 0, ZC_Q16_ONE / 2, ZC_Q16_ONE, ZC_Q16_ONE / 2);
    (void)zc_phys_add_box(&wa, ZC_Q16_ONE / 4, zc_q16_from_int(1), 0, ZC_Q16_ONE / 2, ZC_Q16_ONE / 2, ZC_Q16_ONE / 2, ZC_Q16_ONE, ZC_Q16_ONE / 3);
    zc_phys_snapshot(&wa, &wb);

    zc_q16_t dt = ZC_Q16_ONE / 60;
    for (int i = 0; i < 60; i++) zc_phys_step(&wa, dt);
    zc_phys_snapshot(&wa, &snap);
    uint64_t h1 = zc_phys_hash_state(&wa);

    /* Bit-exact rollback & replay */
    zc_phys_restore(&wa, &wb);
    for (int i = 0; i < 60; i++) zc_phys_step(&wa, dt);
    assert(zc_phys_hash_state(&wa) == h1);
    assert(wa.last_contacts == snap.last_contacts);

    ZcPhysHit hit = zc_phys_raycast(&wa, -zc_q16_from_int(5), wa.py[1], 0, ZC_Q16_ONE, 0, 0, zc_q16_from_int(20));
    assert(hit.hit);

    /* Job Graph wave compilation + cycle rejection */
    ZcJobGraph jg;
    zc_job_init(&jg);
    uint32_t j0 = zc_job_add(&jg, "Input", job_inc);
    uint32_t j1 = zc_job_add(&jg, "Physics", job_inc);
    uint32_t j2 = zc_job_add(&jg, "Cull", job_inc);
    uint32_t j3 = zc_job_add(&jg, "Render", job_inc);
    assert(zc_job_add_dep(&jg, j0, j1) && zc_job_add_dep(&jg, j0, j2));
    assert(zc_job_add_dep(&jg, j1, j3) && zc_job_add_dep(&jg, j2, j3));
    assert(zc_job_compile(&jg) == 0 && jg.wave_count == 3u);
    uint32_t ran_cnt = 0u;
    assert(zc_job_run(&jg, &ran_cnt) == 4u && ran_cnt == 4u);
    /* Inject cycle */
    assert(zc_job_add_dep(&jg, j3, j0));
    assert(zc_job_compile(&jg) == ZC_JOB_ERR_CYCLE);

    fprintf(stdout, "[PASS] unity_pillar: q16_hash=0x%016llx rollback=exact waves=%u cycle_rejected=true\n",
            (unsigned long long)h1, jg.wave_count);
}

static void test_godot_blender_data_pillar(void) {
    static const char *k_scene =
        "[scene]\ntitle = Citadel\n"
        "[material]\nname = Stone\nalbedo = 0.72, 0.70, 0.66\nroughness = 0.80\n"
        "[prefab]\nname = KeepPrefab\nmesh = box(1,2,1)\nmaterial = Stone\n"
        "[entity]\nname = Keep\nprefab = KeepPrefab\npos = 0, 1, 0\nphysics = true\n"
        "[light]\nname = Lantern\npos = 2, 1.5, 1\ncolor = 1.0, 0.6, 0.2\nintensity = 6.0\n";
    static ZcSceneDoc doc, doc2;
    assert(zc_scene_parse_text(&doc, k_scene) == 0);
    assert(doc.ent_count == 1u && doc.light_count == 1u && doc.ents[0].has_physics);

    char txt[2048];
    size_t tn = zc_scene_write_text(&doc, txt, sizeof(txt));
    assert(tn > 0u && zc_scene_parse_text(&doc2, txt) == 0);
    assert(strcmp(doc2.title, "Citadel") == 0 && doc2.ent_count == 1u);

    ZcSignalBus bus;
    zc_signal_init(&bus);
    int32_t acc = 0;
    assert(zc_signal_connect(&bus, 7u, sig_counter, &acc));
    assert(zc_signal_emit(&bus, 10u, 7u, 1u, 12, 30) == 1u && acc == 42 && bus.trace_count == 1u);

    ZcFCurve fc;
    memset(&fc, 0, sizeof(fc));
    zc_fcurve_add(&fc, 0.0f, 0.0f, 0.0f, 0.0f, ZC_FCURVE_HERMITE);
    zc_fcurve_add(&fc, 30.0f, 10.0f, 0.0f, 0.0f, ZC_FCURVE_HERMITE);
    float mid = zc_fcurve_eval(&fc, 15.0f);
    assert(mid > 4.5f && mid < 5.5f);

    ZcNodeGraph ng;
    zc_ng_init(&ng);
    int32_t n0 = zc_ng_add(&ng, ZC_NODE_CONST, 2.0f);
    int32_t n1 = zc_ng_add(&ng, ZC_NODE_CONST, 3.0f);
    int32_t n2 = zc_ng_add(&ng, ZC_NODE_MUL, 0.0f);
    assert(zc_ng_link(&ng, n0, n2, 0u) && zc_ng_link(&ng, n1, n2, 1u));
    assert(zc_ng_compile(&ng) == 0);
    assert(fabsf(zc_ng_eval(&ng, n2, 0.0f) - 6.0f) < 1e-4f);

    fprintf(stdout, "[PASS] godot_blender_data: scene_roundtrip=ok signal_sum=%d fcurve_mid=%.2f ng_out=%.2f\n",
            acc, (double)mid, (double)zc_ng_eval(&ng, n2, 0.0f));
}

static void test_cycles_pillar(ZcEngArena *arena) {
    static ZcCyclesScene sc;
    assert(zc_cycles_init(&sc, arena, 160u, 90u));
    sc.has_ground = true;
    ZcCyclesMat gm; memset(&gm, 0, sizeof(gm));
    gm.base_color = zc_cv3(0.6f, 0.6f, 0.65f); gm.roughness = 0.7f; gm.checker_scale = 1.0f;
    sc.ground_mat = zc_cycles_add_mat(&sc, &gm);

    ZcCyclesMat met; memset(&met, 0, sizeof(met));
    met.base_color = zc_cv3(0.95f, 0.85f, 0.65f); met.metallic = 1.0f; met.roughness = 0.12f;
    uint32_t m_id = zc_cycles_add_mat(&sc, &met);
    zc_cycles_add_sphere(&sc, zc_cv3(0.0f, 1.0f, 0.0f), 1.0f, m_id);
    zc_cycles_add_light(&sc, zc_cv3(2.0f, 3.0f, 2.0f), zc_cv3(1.0f, 0.7f, 0.4f), 8.0f, 0.25f);
    zc_cycles_build_bvh(&sc);

    ZcCyclesCam cam = {zc_cv3(0.0f, 1.8f, 4.5f), zc_cv3(0.0f, 0.9f, 0.0f), 45.0f, 0.0f, 4.5f};
    static uint8_t rgb[160u * 90u * 3u];
    zc_cycles_render(&sc, &cam, 160u, 90u, 2u, ZC_SHADE_PATHTRACE, true, rgb);
    uint64_t h = zc_eng_fnv1a_update(zc_eng_fnv1a_init(), rgb, sizeof(rgb));
    uint32_t nonzero = 0u;
    for (size_t i = 0u; i < sizeof(rgb); i++) if (rgb[i] > 0u) nonzero++;
    assert(nonzero > sizeof(rgb) / 2u);
    fprintf(stdout, "[PASS] cycles_pillar: rendered 160x90 2spp+denoise fnv1a=0x%016llx\n",
            (unsigned long long)h);
}

int main(void) {
    ZcEngArena arena;
    assert(zc_eng_arena_init(&arena, 16u * 1024u * 1024u) == ZC_ENG_OK);
    test_unreal_pillar(&arena);
    test_unity_pillar();
    test_godot_blender_data_pillar();
    test_cycles_pillar(&arena);
    zc_eng_arena_release(&arena);
    fprintf(stdout, "[PASS] ALL 4 CLEAN-ROOM PILLARS VERIFIED\n");
    return 0;
}
