/*
 * test_zc_geo.c — Standalone verification suite for runtime/zc_geo_pipe.h
 *
 * Strictly ISO C11, ZERO malloc/calloc/realloc/free:
 *   - Tests primitives (box, cylinder, cone)
 *   - Tests semantic selectors (top_face, bottom_face, side_faces, all)
 *   - Tests ops (extrude, taper, bevel subset & full, crenellate quad & round,
 *     translate, mirror_x centered & offset/seam-welded)
 *   - Verifies strict watertight 2-manifoldness & Euler characteristic + JSON report
 *   - Verifies verifier catches open edges & degenerate triangles
 *   - Exports crenellated tower to /tmp/zc_geo_tower.glb and validates via zc_gltf_parse_glb
 *   - Exports Rerun-style timeline to /tmp/zc_geo_timeline.jsonl and validates lines
 */

#include "zc_geo_pipe.h"

#include <stdio.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond, msg)                                                                 \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg));            \
            g_failures++;                                                                \
            return 1;                                                                    \
        }                                                                                \
    } while (0)

static int check_pipe_manifold(const char *label, const char *pipe_src,
                               ZcGeoMesh *mesh, ZcEngArena *arena,
                               int32_t expected_euler, bool check_euler,
                               float min_vol) {
    char err[128];
    int rc = zc_geo_eval_pipe(pipe_src, mesh, arena, err, sizeof(err));
    if (rc != ZC_GEO_OK) {
        fprintf(stderr, "FAIL [%s]: eval rc=%d err=%s\n", label, rc, err);
        g_failures++;
        return 1;
    }
    ZcGeoVerifyReport rep;
    rc = zc_geo_verify_mesh(mesh, arena, &rep);
    CHECK(rc == ZC_GEO_OK, "verify_mesh failed");

    char json[512];
    CHECK(zc_geo_report_to_json(&rep, json, sizeof(json)) == ZC_GEO_OK,
          "report_to_json failed");

    printf("[OK?] %-24s V=%4u F=%4u T=%4u E=%4u open=%u nm=%u wind=%u deg=%u "
           "euler=%d vol=%.3f area=%.3f watertight=%d manifold=%d\n",
           label, rep.topo_vert_count, rep.face_count, rep.tri_count,
           rep.unique_edge_count, rep.open_edges, rep.non_manifold_edges,
           rep.winding_errors, rep.degenerate_tris, rep.euler_characteristic,
           (double)rep.signed_volume, (double)rep.surface_area,
           rep.is_watertight ? 1 : 0, rep.is_manifold ? 1 : 0);

    if (!rep.is_watertight || !rep.is_manifold) {
        fprintf(stderr, "FAIL [%s]: not manifold! json=%s\n", label, json);
        g_failures++;
        return 1;
    }
    if (check_euler && rep.euler_characteristic != expected_euler) {
        fprintf(stderr, "FAIL [%s]: euler=%d expected=%d json=%s\n",
                label, rep.euler_characteristic, expected_euler, json);
        g_failures++;
        return 1;
    }
    if (rep.signed_volume < min_vol) {
        fprintf(stderr, "FAIL [%s]: signed_volume=%.4f < %.4f\n",
                label, (double)rep.signed_volume, (double)min_vol);
        g_failures++;
        return 1;
    }
    return 0;
}

static int test_primitives_and_ops(ZcGeoMesh *mesh, ZcEngArena *arena) {
    /* Primitives */
    if (check_pipe_manifold("box", "box(2, 6, 2)", mesh, arena, 2, true, 23.9f)) return 1;
    if (check_pipe_manifold("box_cube", "box(2)", mesh, arena, 2, true, 7.9f)) return 1;
    if (check_pipe_manifold("cylinder_16", "cylinder(1.5, 5, 16)", mesh, arena, 2, true, 30.0f)) return 1;
    if (check_pipe_manifold("cone_12", "cone(2, 4, 12)", mesh, arena, 2, true, 15.0f)) return 1;

    /* Selectors & ops */
    if (check_pipe_manifold("extrude_top",
                            "box(2, 4, 2) | select top_face | extrude(1.5)",
                            mesh, arena, 2, true, 21.9f)) return 1;
    if (check_pipe_manifold("extrude_bottom",
                            "box(2, 4, 2) | bottom_face | extrude(1.0)",
                            mesh, arena, 2, true, 19.9f)) return 1;
    if (check_pipe_manifold("extrude_sides",
                            "box(2, 4, 2) | side_faces | extrude(0.3)",
                            mesh, arena, 2, true, 16.0f)) return 1;
    if (check_pipe_manifold("taper_top",
                            "box(2, 4, 2) | top_face | taper(0.6)",
                            mesh, arena, 2, true, 8.0f)) return 1;
    if (check_pipe_manifold("bevel_top",
                            "box(2, 4, 2) | top_face | bevel(0.25)",
                            mesh, arena, 2, true, 16.0f)) return 1;
    if (check_pipe_manifold("bevel_all",
                            "box(2, 2, 2) | all | bevel(0.2)",
                            mesh, arena, 2, true, 5.0f)) return 1;
    if (check_pipe_manifold("crenellate_quad",
                            "box(2, 5, 2) | top_face | crenellate(3, 0.5)",
                            mesh, arena, 2, true, 20.0f)) return 1;
    if (check_pipe_manifold("crenellate_round",
                            "cylinder(1.5, 5, 16) | top_face | crenellate(8, 0.6)",
                            mesh, arena, 2, true, 30.0f)) return 1;
    if (check_pipe_manifold("translate",
                            "box(1, 2, 3) | translate(4, 1, -2)",
                            mesh, arena, 2, true, 5.9f)) return 1;
    /* Mirror X: centered (reflection), offset (2 disjoint shells, Euler=4), seam-welded (Euler=2) */
    if (check_pipe_manifold("mirror_x_centered",
                            "box(2, 2, 2) | mirror_x",
                            mesh, arena, 2, true, 7.9f)) return 1;
    if (check_pipe_manifold("mirror_x_disjoint",
                            "box(1, 2, 1) | translate(2, 0, 0) | mirror_x()",
                            mesh, arena, 4, true, 3.9f)) return 1;
    if (check_pipe_manifold("mirror_x_seam",
                            "box(1, 2, 1) | translate(0.5, 0, 0) | mirror_x",
                            mesh, arena, 2, true, 3.9f)) return 1;

    /* Syntax error path must fail cleanly */
    char err[128];
    CHECK(zc_geo_eval_pipe("unknown_op(1)", mesh, arena, err, sizeof(err)) == ZC_GEO_ERR_SYNTAX,
          "expected syntax error for unknown_op");
    CHECK(zc_geo_eval_pipe("top_face | extrude(1)", mesh, arena, err, sizeof(err)) == ZC_GEO_ERR_SYNTAX,
          "expected syntax error for selector before primitive");
    CHECK(err[0] != '\0', "expected non-empty error message");

    return 0;
}

static int test_verifier_catches_defects(ZcGeoMesh *mesh, ZcEngArena *arena) {
    /* Open mesh: delete one face from a box -> 4 open edges */
    CHECK(zc_geo_prim_box(mesh, 2.0f, 2.0f, 2.0f) == ZC_GEO_OK, "prim_box failed");
    mesh->face_count--;
    ZcGeoVerifyReport rep;
    CHECK(zc_geo_verify_mesh(mesh, arena, &rep) == ZC_GEO_OK, "verify_mesh open failed");
    CHECK(!rep.is_watertight && !rep.is_manifold && rep.open_edges == 4u,
          "verifier failed to catch 4 open edges");

    char json[512];
    CHECK(zc_geo_report_to_json(&rep, json, sizeof(json)) == ZC_GEO_OK, "json failed");
    CHECK(strstr(json, "\"watertight\":false") != NULL, "json missing watertight:false");
    CHECK(strstr(json, "\"open_edges\":4") != NULL, "json missing open_edges:4");

    /* Degenerate triangle: collapse one vertex onto another */
    CHECK(zc_geo_prim_box(mesh, 2.0f, 2.0f, 2.0f) == ZC_GEO_OK, "prim_box failed");
    mesh->verts[1] = mesh->verts[0];
    CHECK(zc_geo_verify_mesh(mesh, arena, &rep) == ZC_GEO_OK, "verify_mesh degen failed");
    CHECK(!rep.is_manifold && rep.degenerate_tris > 0u,
          "verifier failed to catch degenerate triangles");

    return 0;
}

static int test_tower_glb_and_timeline(ZcGeoMesh *mesh, ZcEngArena *arena) {
    static const char k_tower_pipe[] =
        "box(2.4, 5.0, 2.4) | select top_face | extrude(1.6) | taper(0.82) | "
        "top_face | bevel(0.22) | top_face | crenellate(3, 0.55) | translate(0, 0, 0)";
    static const char k_glb_path[] = "/tmp/zc_geo_tower.glb";
    static const char k_tl_path[]  = "/tmp/zc_geo_timeline.jsonl";

    ZcGeoTimelineEvent events[16];
    size_t ev_count = 0u;
    char err[128];
    int rc = zc_geo_eval_pipe_traced(k_tower_pipe, mesh, arena,
                                     "world/castle/watchtower",
                                     events, 16u, &ev_count,
                                     err, sizeof(err));
    if (rc != ZC_GEO_OK) {
        fprintf(stderr, "FAIL [tower_pipe]: rc=%d err=%s\n", rc, err);
        g_failures++;
        return 1;
    }
    CHECK(ev_count == 9u, "expected 9 timeline ticks for tower pipe");
    for (size_t i = 0u; i < ev_count; i++) {
        CHECK(events[i].is_watertight && events[i].is_manifold,
              "tower intermediate stage not manifold");
    }

    ZcGeoVerifyReport rep;
    CHECK(zc_geo_verify_mesh(mesh, arena, &rep) == ZC_GEO_OK, "tower verify failed");
    char rep_json[512];
    CHECK(zc_geo_report_to_json(&rep, rep_json, sizeof(rep_json)) == ZC_GEO_OK,
          "tower report json failed");
    printf("Tower report: %s\n", rep_json);
    CHECK(rep.is_watertight && rep.is_manifold && rep.euler_characteristic == 2,
          "tower must be watertight 2-manifold with Euler=2");

    /* Custom PBR stone + subtle torch emissive material */
    ZcGeoPbrMaterial mat = zc_geo_default_material();
    memcpy(mat.name, "CastleGranite", 14u);
    mat.base_color[0] = 0.62f;
    mat.base_color[1] = 0.60f;
    mat.base_color[2] = 0.56f;
    mat.base_color[3] = 1.0f;
    mat.metallic = 0.18f;
    mat.roughness = 0.72f;
    mat.has_emissive = false;

    size_t glb_size = 0u;
    rc = zc_geo_export_glb_file(mesh, k_glb_path, "Watchtower", &mat, arena, &glb_size);
    CHECK(rc == ZC_GEO_OK && glb_size > 100u, "export_glb_file failed");
    printf("Exported GLB: %s (%zu bytes)\n", k_glb_path, glb_size);

    /* Read back from disk and validate via runtime/zc_eng_gltf.h */
    size_t saved = arena->used_bytes;
    const size_t read_cap = 2u * 1024u * 1024u;
    uint8_t *glb_bytes = zc_eng_arena_carve(arena, read_cap, ZC_ENG_ARENA_ALIGN);
    CHECK(glb_bytes != NULL, "arena carve for GLB readback failed");

    FILE *fp = fopen(k_glb_path, "rb");
    CHECK(fp != NULL, "fopen tower.glb failed");
    size_t nread = fread(glb_bytes, 1u, read_cap, fp);
    fclose(fp);
    CHECK(nread == glb_size, "GLB readback size mismatch");

    ZcGltfInfo info;
    rc = zc_gltf_parse_glb(glb_bytes, nread, &info);
    CHECK(rc == ZC_GLTF_OK, "zc_gltf_parse_glb failed on exported tower.glb");
    CHECK(info.mesh_count == 1u, "GLB mesh_count != 1");
    CHECK(info.material_count == 1u, "GLB material_count != 1");
    CHECK(info.node_count == 1u, "GLB node_count != 1");
    CHECK(info.has_bin && info.bin_bytes > 0u, "GLB missing BIN chunk");
    CHECK(info.has_pbr_metallic_roughness, "GLB missing pbrMetallicRoughness");
    CHECK(zc_gltf_mem_contains(glb_bytes + info.json_offset, info.json_bytes, "\"POSITION\""),
          "GLB missing POSITION attribute");
    CHECK(zc_gltf_mem_contains(glb_bytes + info.json_offset, info.json_bytes, "\"NORMAL\""),
          "GLB missing NORMAL attribute");
    CHECK(zc_gltf_mem_contains(glb_bytes + info.json_offset, info.json_bytes, "\"TEXCOORD_0\""),
          "GLB missing TEXCOORD_0 attribute");
    CHECK(zc_gltf_mem_contains(glb_bytes + info.json_offset, info.json_bytes, "\"metallicFactor\""),
          "GLB missing metallicFactor");
    CHECK(zc_gltf_mem_contains(glb_bytes + info.json_offset, info.json_bytes, "\"roughnessFactor\""),
          "GLB missing roughnessFactor");
    printf("GLB validated: total=%u json=%u bin=%u meshes=%u mats=%u nodes=%u pbr=%d\n",
           info.total_bytes, info.json_bytes, info.bin_bytes,
           info.mesh_count, info.material_count, info.node_count,
           info.has_pbr_metallic_roughness ? 1 : 0);
    arena->used_bytes = saved;

    /* Export & verify Rerun-style timeline JSONL */
    rc = zc_geo_export_timeline_jsonl(k_tl_path, events, ev_count);
    CHECK(rc == ZC_GEO_OK, "export_timeline_jsonl failed");

    fp = fopen(k_tl_path, "rb");
    CHECK(fp != NULL, "fopen timeline.jsonl failed");
    char line[1024];
    size_t lines = 0u;
    while (fgets(line, (int)sizeof(line), fp) != NULL) {
        CHECK(line[0] == '{', "JSONL line must start with '{'");
        CHECK(strstr(line, "\"tick\":") != NULL, "JSONL missing tick");
        CHECK(strstr(line, "\"entity\":\"world/castle/watchtower\"") != NULL,
              "JSONL missing entity");
        CHECK(strstr(line, "\"bbox\":") != NULL, "JSONL missing bbox");
        CHECK(strstr(line, "\"metrics\":") != NULL, "JSONL missing metrics");
        CHECK(strstr(line, "\"watertight\":true") != NULL, "JSONL missing watertight:true");
        CHECK(strstr(line, "\"manifold\":true") != NULL, "JSONL missing manifold:true");
        lines++;
    }
    fclose(fp);
    CHECK(lines == ev_count, "timeline.jsonl line count mismatch");
    printf("Timeline validated: %s (%zu lines)\n", k_tl_path, lines);

    /* Also run zc_gltf_selftest for good measure */
    CHECK(zc_gltf_selftest() == 0, "zc_gltf_selftest failed");
    return 0;
}

int main(void) {
    ZcEngArena arena;
    if (zc_eng_arena_init(&arena, 16u * 1024u * 1024u) != ZC_ENG_OK) {
        fprintf(stderr, "FAIL: arena init\n");
        return 1;
    }

    ZcGeoMesh *mesh = zc_geo_mesh_alloc(&arena);
    if (mesh == NULL) {
        fprintf(stderr, "FAIL: mesh alloc\n");
        zc_eng_arena_release(&arena);
        return 1;
    }

    (void)test_primitives_and_ops(mesh, &arena);
    (void)test_verifier_catches_defects(mesh, &arena);
    (void)test_tower_glb_and_timeline(mesh, &arena);

    zc_eng_arena_release(&arena);

    if (g_failures != 0) {
        fprintf(stderr, "FAILED with %d failure(s)\n", g_failures);
        return 1;
    }
    printf("ALL zc_geo_pipe tests PASSED (0 failures)\n");
    return 0;
}
