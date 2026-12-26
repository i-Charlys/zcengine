/*
 * test_vk_compute.c — Standalone Verification Suite for ZCEngine Vulkan 1.3 Compute Runtime
 *
 * Strictly ISO C11, ZERO stdlib heap allocation (uses ZcEngArena + stack only).
 *
 * Tests:
 *   1. Dynamic Vulkan 1.3 loader & graceful CPU SPIR-V VM fallback
 *   2. Zero-SDK Vulkan ABI handle/constant checks
 *   3. Hard 12-PSO budget enforcement (ZC_RG_MAX_PSOS = 12)
 *   4. SPIR-V header/bounds/read-only validation error paths
 *   5. In-memory real SPIR-V 1.3 Compute binaries executed on CPU_SPV_VM:
 *        - i32 add (wrapping + negative values + gid >= n guard)
 *        - u32 mul (StorageBuffer / PushConstant)
 *        - f32 fused (a * b + c, exact IEEE-754 bits)
 *        - control flow (if/else branch + arithmetic right shift)
 *        - GLSL.std.450 Fma / FClamp / FAbs
 *   6. Workgroup autotuner over {32, 64, 128, 256}
 *   7. CLI mode: execute an external `.spv` binary file (E2E integration test):
 *        ./test_vk_compute <file.spv> [--n N] [--dtype i32|u32|f32] [--op add|mul|fused]
 */

#include "zc_vk_compute.h"

#include <stdio.h>
#include <stdlib.h>

/* Compile-time Vulkan 1.3 ABI invariants */
_Static_assert(sizeof(ZcVkShaderModule) == 8u, "VkShaderModule must be 64-bit");
_Static_assert(sizeof(ZcVkPipeline) == 8u, "VkPipeline must be 64-bit");
_Static_assert(sizeof(ZcVkPipelineCache) == 8u, "VkPipelineCache must be 64-bit");
_Static_assert(sizeof(ZcVkQueryPool) == 8u, "VkQueryPool must be 64-bit");
_Static_assert(sizeof(ZcVkBuffer) == 8u, "VkBuffer must be 64-bit");
_Static_assert(sizeof(ZcVkCommandPool) == 8u, "VkCommandPool must be 64-bit");
_Static_assert(ZC_RG_MAX_PSOS == 12u, "PSO cap must remain 12");

#define ASSERT_TRUE(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg)); \
        return 1; \
    } \
} while (0)

#define ASSERT_EQ_INT(got, exp, msg) do { \
    int _g = (int)(got); \
    int _e = (int)(exp); \
    if (_g != _e) { \
        fprintf(stderr, "FAIL [%s:%d]: %s (got=%d exp=%d)\n", \
                __FILE__, __LINE__, (msg), _g, _e); \
        return 1; \
    } \
} while (0)

#define ASSERT_EQ_U32(got, exp, msg) do { \
    uint32_t _g = (uint32_t)(got); \
    uint32_t _e = (uint32_t)(exp); \
    if (_g != _e) { \
        fprintf(stderr, "FAIL [%s:%d]: %s (got=%u/0x%08x exp=%u/0x%08x)\n", \
                __FILE__, __LINE__, (msg), _g, _g, _e, _e); \
        return 1; \
    } \
} while (0)

/* Tiny stack SPIR-V 1.3 binary emitter for deterministic unit tests */
typedef struct SpvBuf {
    uint32_t words[512];
    size_t len;
} SpvBuf;

static void spv_emit(SpvBuf *b, uint32_t w) {
    if (b->len < 512u) {
        b->words[b->len++] = w;
    }
}

static void spv_op1(SpvBuf *b, uint16_t op, uint32_t a) {
    spv_emit(b, ((uint32_t)2u << 16u) | op);
    spv_emit(b, a);
}

static void spv_op2(SpvBuf *b, uint16_t op, uint32_t a, uint32_t c) {
    spv_emit(b, ((uint32_t)3u << 16u) | op);
    spv_emit(b, a);
    spv_emit(b, c);
}

static void spv_op3(SpvBuf *b, uint16_t op, uint32_t a, uint32_t c, uint32_t d) {
    spv_emit(b, ((uint32_t)4u << 16u) | op);
    spv_emit(b, a);
    spv_emit(b, c);
    spv_emit(b, d);
}

static void spv_op4(SpvBuf *b, uint16_t op, uint32_t a, uint32_t c, uint32_t d, uint32_t e) {
    spv_emit(b, ((uint32_t)5u << 16u) | op);
    spv_emit(b, a);
    spv_emit(b, c);
    spv_emit(b, d);
    spv_emit(b, e);
}

static void spv_op5(SpvBuf *b, uint16_t op, uint32_t a, uint32_t c, uint32_t d,
                    uint32_t e, uint32_t f) {
    spv_emit(b, ((uint32_t)6u << 16u) | op);
    spv_emit(b, a);
    spv_emit(b, c);
    spv_emit(b, d);
    spv_emit(b, e);
    spv_emit(b, f);
}

static void spv_header(SpvBuf *b, uint32_t bound) {
    b->len = 0u;
    spv_emit(b, ZC_SPV_MAGIC);
    spv_emit(b, 0x00010300u); /* SPIR-V 1.3 */
    spv_emit(b, 0x5A430001u); /* ZC generator ID */
    spv_emit(b, bound);
    spv_emit(b, 0u);          /* schema */
}

static void spv_emit_str_lit(SpvBuf *b, const char *s) {
    size_t n = strlen(s) + 1u;
    size_t wc = (n + 3u) / 4u;
    for (size_t i = 0u; i < wc; i++) {
        uint32_t w = 0u;
        for (size_t j = 0u; j < 4u; j++) {
            size_t idx = i * 4u + j;
            if (idx < n) {
                w |= ((uint32_t)(uint8_t)s[idx]) << (j * 8u);
            }
        }
        spv_emit(b, w);
    }
}

static void spv_entry_compute_main(SpvBuf *b, uint32_t fn_id, uint32_t gid_var_id,
                                   uint32_t iface_a, uint32_t iface_b,
                                   uint32_t iface_c, uint32_t iface_d,
                                   uint32_t ls_x) {
    uint32_t n_iface = 1u + (iface_a ? 1u : 0u) + (iface_b ? 1u : 0u) +
                       (iface_c ? 1u : 0u) + (iface_d ? 1u : 0u);
    uint32_t wc = 3u + 2u + n_iface; /* "main\0" = 2 words */
    spv_emit(b, (wc << 16u) | ZC_SPV_OP_ENTRY_POINT);
    spv_emit(b, ZC_SPV_EXEC_MODEL_GL_COMPUTE);
    spv_emit(b, fn_id);
    spv_emit_str_lit(b, "main");
    spv_emit(b, gid_var_id);
    if (iface_a) spv_emit(b, iface_a);
    if (iface_b) spv_emit(b, iface_b);
    if (iface_c) spv_emit(b, iface_c);
    if (iface_d) spv_emit(b, iface_d);
    spv_op5(b, ZC_SPV_OP_EXECUTION_MODE, fn_id, ZC_SPV_EXEC_MODE_LOCAL_SIZE, ls_x, 1u, 1u);
}

/*
 * Build real SPIR-V 1.3 binary for binary op:
 *   if (gid >= push.n) return;
 *   c[gid] = a[gid] <op> b[gid];
 *   elem_kind: 0=i32, 1=u32, 2=f32
 *   bin_op:    SPIR-V opcode (OpIAdd / OpIMul / OpFAdd / etc.)
 */
static void build_spv_binop(SpvBuf *b, uint32_t elem_kind, uint16_t bin_op, uint32_t ls_x) {
    enum {
        T_VOID = 1, T_BOOL, T_U32, T_I32, T_F32, T_V3U32, T_FN,
        T_RARR, T_SB_STRUCT, T_PC_STRUCT,
        T_PTR_IN_V3U32, T_PTR_IN_U32,
        T_PTR_SB_STRUCT, T_PTR_SB_ELEM,
        T_PTR_PC_STRUCT, T_PTR_PC_U32,
        C_U0, C_U1,
        V_GID, V_A, V_B, V_OUT, V_PC,
        FN_MAIN, L_ENTRY, L_BODY, L_END,
        R_GID_P, R_GID, R_N_P, R_N, R_COND,
        R_PA, R_VA, R_PB, R_VB, R_VAL, R_POUT,
        BOUND_END
    };
    uint32_t elem_t = (elem_kind == 0u) ? T_I32 : (elem_kind == 1u ? T_U32 : T_F32);

    spv_header(b, BOUND_END);
    spv_op1(b, ZC_SPV_OP_CAPABILITY, 1u); /* Shader */
    spv_op2(b, ZC_SPV_OP_MEMORY_MODEL, 0u, 1u); /* Logical, GLSL450 */
    spv_entry_compute_main(b, FN_MAIN, V_GID, V_A, V_B, V_OUT, V_PC, ls_x);

    /* Decorations */
    spv_op3(b, ZC_SPV_OP_DECORATE, V_GID, ZC_SPV_DEC_BUILTIN, ZC_SPV_BUILTIN_GLOBAL_INVOCATION_ID);
    spv_op3(b, ZC_SPV_OP_DECORATE, T_RARR, ZC_SPV_DEC_ARRAY_STRIDE, 4u);
    spv_op2(b, ZC_SPV_OP_DECORATE, T_SB_STRUCT, 2u); /* Block */
    spv_op4(b, ZC_SPV_OP_MEMBER_DECORATE, T_SB_STRUCT, 0u, ZC_SPV_DEC_OFFSET, 0u);
    spv_op2(b, ZC_SPV_OP_DECORATE, T_PC_STRUCT, 2u); /* Block */
    spv_op4(b, ZC_SPV_OP_MEMBER_DECORATE, T_PC_STRUCT, 0u, ZC_SPV_DEC_OFFSET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_A, ZC_SPV_DEC_DESCRIPTOR_SET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_A, ZC_SPV_DEC_BINDING, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_B, ZC_SPV_DEC_DESCRIPTOR_SET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_B, ZC_SPV_DEC_BINDING, 1u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_OUT, ZC_SPV_DEC_DESCRIPTOR_SET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_OUT, ZC_SPV_DEC_BINDING, 2u);

    /* Types */
    spv_op1(b, ZC_SPV_OP_TYPE_VOID, T_VOID);
    spv_op1(b, ZC_SPV_OP_TYPE_BOOL, T_BOOL);
    spv_op3(b, ZC_SPV_OP_TYPE_INT, T_U32, 32u, 0u);
    spv_op3(b, ZC_SPV_OP_TYPE_INT, T_I32, 32u, 1u);
    spv_op2(b, ZC_SPV_OP_TYPE_FLOAT, T_F32, 32u);
    spv_op3(b, ZC_SPV_OP_TYPE_VECTOR, T_V3U32, T_U32, 3u);
    spv_op2(b, ZC_SPV_OP_TYPE_FUNCTION, T_FN, T_VOID);
    spv_op2(b, ZC_SPV_OP_TYPE_RUNTIME_ARRAY, T_RARR, elem_t);
    spv_op2(b, ZC_SPV_OP_TYPE_STRUCT, T_SB_STRUCT, T_RARR);
    spv_op2(b, ZC_SPV_OP_TYPE_STRUCT, T_PC_STRUCT, T_U32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_IN_V3U32, ZC_SPV_SC_INPUT, T_V3U32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_IN_U32, ZC_SPV_SC_INPUT, T_U32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_SB_STRUCT, ZC_SPV_SC_STORAGE_BUFFER, T_SB_STRUCT);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_SB_ELEM, ZC_SPV_SC_STORAGE_BUFFER, elem_t);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_PC_STRUCT, ZC_SPV_SC_PUSH_CONSTANT, T_PC_STRUCT);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_PC_U32, ZC_SPV_SC_PUSH_CONSTANT, T_U32);

    /* Constants */
    spv_op3(b, ZC_SPV_OP_CONSTANT, T_U32, C_U0, 0u);
    spv_op3(b, ZC_SPV_OP_CONSTANT, T_U32, C_U1, 1u);
    (void)C_U1;

    /* Variables */
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_IN_V3U32, V_GID, ZC_SPV_SC_INPUT);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_SB_STRUCT, V_A, ZC_SPV_SC_STORAGE_BUFFER);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_SB_STRUCT, V_B, ZC_SPV_SC_STORAGE_BUFFER);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_SB_STRUCT, V_OUT, ZC_SPV_SC_STORAGE_BUFFER);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_PC_STRUCT, V_PC, ZC_SPV_SC_PUSH_CONSTANT);

    /* Function body */
    spv_op4(b, ZC_SPV_OP_FUNCTION, T_VOID, FN_MAIN, 0u, T_FN);
    spv_op1(b, ZC_SPV_OP_LABEL, L_ENTRY);
    spv_op4(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_IN_U32, R_GID_P, V_GID, C_U0);
    spv_op3(b, ZC_SPV_OP_LOAD, T_U32, R_GID, R_GID_P);
    spv_op4(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_PC_U32, R_N_P, V_PC, C_U0);
    spv_op3(b, ZC_SPV_OP_LOAD, T_U32, R_N, R_N_P);
    spv_op4(b, ZC_SPV_OP_U_LESS_THAN, T_BOOL, R_COND, R_GID, R_N);
    spv_op2(b, ZC_SPV_OP_SELECTION_MERGE, L_END, 0u);
    spv_op3(b, ZC_SPV_OP_BRANCH_CONDITIONAL, R_COND, L_BODY, L_END);

    spv_op1(b, ZC_SPV_OP_LABEL, L_BODY);
    spv_op5(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_SB_ELEM, R_PA, V_A, C_U0, R_GID);
    spv_op3(b, ZC_SPV_OP_LOAD, elem_t, R_VA, R_PA);
    spv_op5(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_SB_ELEM, R_PB, V_B, C_U0, R_GID);
    spv_op3(b, ZC_SPV_OP_LOAD, elem_t, R_VB, R_PB);
    spv_op4(b, bin_op, elem_t, R_VAL, R_VA, R_VB);
    spv_op5(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_SB_ELEM, R_POUT, V_OUT, C_U0, R_GID);
    spv_op2(b, ZC_SPV_OP_STORE, R_POUT, R_VAL);
    spv_op1(b, ZC_SPV_OP_BRANCH, L_END);

    spv_op1(b, ZC_SPV_OP_LABEL, L_END);
    spv_emit(b, ((uint32_t)1u << 16u) | ZC_SPV_OP_RETURN);
    spv_emit(b, ((uint32_t)1u << 16u) | ZC_SPV_OP_FUNCTION_END);
}

/*
 * Build fused f32 kernel: out[i] = (a[i] * b[i]) + c[i]
 * Bindings: 0=a, 1=b, 2=c, 3=out; PushConstant: n (u32)
 */
static void build_spv_fused_f32(SpvBuf *b, uint32_t ls_x) {
    enum {
        T_VOID = 1, T_BOOL, T_U32, T_F32, T_V3U32, T_FN,
        T_RARR, T_SB_STRUCT, T_PC_STRUCT,
        T_PTR_IN_V3U32, T_PTR_IN_U32,
        T_PTR_SB_STRUCT, T_PTR_SB_F32,
        T_PTR_PC_STRUCT, T_PTR_PC_U32,
        C_U0,
        V_GID, V_A, V_B, V_C, V_OUT, V_PC,
        FN_MAIN, L_ENTRY, L_BODY, L_END,
        R_GID_P, R_GID, R_N_P, R_N, R_COND,
        R_PA, R_VA, R_PB, R_VB, R_PC, R_VC, R_MUL, R_SUM, R_POUT,
        BOUND_END
    };

    spv_header(b, BOUND_END);
    spv_op1(b, ZC_SPV_OP_CAPABILITY, 1u);
    spv_op2(b, ZC_SPV_OP_MEMORY_MODEL, 0u, 1u);
    /* Entry point with 5 interfaces + gid */
    spv_emit(b, ((uint32_t)11u << 16u) | ZC_SPV_OP_ENTRY_POINT);
    spv_emit(b, ZC_SPV_EXEC_MODEL_GL_COMPUTE);
    spv_emit(b, FN_MAIN);
    spv_emit_str_lit(b, "main");
    spv_emit(b, V_GID);
    spv_emit(b, V_A);
    spv_emit(b, V_B);
    spv_emit(b, V_C);
    spv_emit(b, V_OUT);
    spv_emit(b, V_PC);
    spv_op5(b, ZC_SPV_OP_EXECUTION_MODE, FN_MAIN, ZC_SPV_EXEC_MODE_LOCAL_SIZE, ls_x, 1u, 1u);

    spv_op3(b, ZC_SPV_OP_DECORATE, V_GID, ZC_SPV_DEC_BUILTIN, ZC_SPV_BUILTIN_GLOBAL_INVOCATION_ID);
    spv_op3(b, ZC_SPV_OP_DECORATE, T_RARR, ZC_SPV_DEC_ARRAY_STRIDE, 4u);
    spv_op2(b, ZC_SPV_OP_DECORATE, T_SB_STRUCT, 2u);
    spv_op4(b, ZC_SPV_OP_MEMBER_DECORATE, T_SB_STRUCT, 0u, ZC_SPV_DEC_OFFSET, 0u);
    spv_op2(b, ZC_SPV_OP_DECORATE, T_PC_STRUCT, 2u);
    spv_op4(b, ZC_SPV_OP_MEMBER_DECORATE, T_PC_STRUCT, 0u, ZC_SPV_DEC_OFFSET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_A, ZC_SPV_DEC_DESCRIPTOR_SET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_A, ZC_SPV_DEC_BINDING, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_B, ZC_SPV_DEC_DESCRIPTOR_SET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_B, ZC_SPV_DEC_BINDING, 1u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_C, ZC_SPV_DEC_DESCRIPTOR_SET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_C, ZC_SPV_DEC_BINDING, 2u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_OUT, ZC_SPV_DEC_DESCRIPTOR_SET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_OUT, ZC_SPV_DEC_BINDING, 3u);

    spv_op1(b, ZC_SPV_OP_TYPE_VOID, T_VOID);
    spv_op1(b, ZC_SPV_OP_TYPE_BOOL, T_BOOL);
    spv_op3(b, ZC_SPV_OP_TYPE_INT, T_U32, 32u, 0u);
    spv_op2(b, ZC_SPV_OP_TYPE_FLOAT, T_F32, 32u);
    spv_op3(b, ZC_SPV_OP_TYPE_VECTOR, T_V3U32, T_U32, 3u);
    spv_op2(b, ZC_SPV_OP_TYPE_FUNCTION, T_FN, T_VOID);
    spv_op2(b, ZC_SPV_OP_TYPE_RUNTIME_ARRAY, T_RARR, T_F32);
    spv_op2(b, ZC_SPV_OP_TYPE_STRUCT, T_SB_STRUCT, T_RARR);
    spv_op2(b, ZC_SPV_OP_TYPE_STRUCT, T_PC_STRUCT, T_U32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_IN_V3U32, ZC_SPV_SC_INPUT, T_V3U32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_IN_U32, ZC_SPV_SC_INPUT, T_U32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_SB_STRUCT, ZC_SPV_SC_STORAGE_BUFFER, T_SB_STRUCT);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_SB_F32, ZC_SPV_SC_STORAGE_BUFFER, T_F32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_PC_STRUCT, ZC_SPV_SC_PUSH_CONSTANT, T_PC_STRUCT);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_PC_U32, ZC_SPV_SC_PUSH_CONSTANT, T_U32);

    spv_op3(b, ZC_SPV_OP_CONSTANT, T_U32, C_U0, 0u);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_IN_V3U32, V_GID, ZC_SPV_SC_INPUT);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_SB_STRUCT, V_A, ZC_SPV_SC_STORAGE_BUFFER);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_SB_STRUCT, V_B, ZC_SPV_SC_STORAGE_BUFFER);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_SB_STRUCT, V_C, ZC_SPV_SC_STORAGE_BUFFER);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_SB_STRUCT, V_OUT, ZC_SPV_SC_STORAGE_BUFFER);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_PC_STRUCT, V_PC, ZC_SPV_SC_PUSH_CONSTANT);

    spv_op4(b, ZC_SPV_OP_FUNCTION, T_VOID, FN_MAIN, 0u, T_FN);
    spv_op1(b, ZC_SPV_OP_LABEL, L_ENTRY);
    spv_op4(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_IN_U32, R_GID_P, V_GID, C_U0);
    spv_op3(b, ZC_SPV_OP_LOAD, T_U32, R_GID, R_GID_P);
    spv_op4(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_PC_U32, R_N_P, V_PC, C_U0);
    spv_op3(b, ZC_SPV_OP_LOAD, T_U32, R_N, R_N_P);
    spv_op4(b, ZC_SPV_OP_U_LESS_THAN, T_BOOL, R_COND, R_GID, R_N);
    spv_op2(b, ZC_SPV_OP_SELECTION_MERGE, L_END, 0u);
    spv_op3(b, ZC_SPV_OP_BRANCH_CONDITIONAL, R_COND, L_BODY, L_END);

    spv_op1(b, ZC_SPV_OP_LABEL, L_BODY);
    spv_op5(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_SB_F32, R_PA, V_A, C_U0, R_GID);
    spv_op3(b, ZC_SPV_OP_LOAD, T_F32, R_VA, R_PA);
    spv_op5(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_SB_F32, R_PB, V_B, C_U0, R_GID);
    spv_op3(b, ZC_SPV_OP_LOAD, T_F32, R_VB, R_PB);
    spv_op5(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_SB_F32, R_PC, V_C, C_U0, R_GID);
    spv_op3(b, ZC_SPV_OP_LOAD, T_F32, R_VC, R_PC);
    spv_op4(b, ZC_SPV_OP_F_MUL, T_F32, R_MUL, R_VA, R_VB);
    spv_op4(b, ZC_SPV_OP_F_ADD, T_F32, R_SUM, R_MUL, R_VC);
    spv_op5(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_SB_F32, R_POUT, V_OUT, C_U0, R_GID);
    spv_op2(b, ZC_SPV_OP_STORE, R_POUT, R_SUM);
    spv_op1(b, ZC_SPV_OP_BRANCH, L_END);

    spv_op1(b, ZC_SPV_OP_LABEL, L_END);
    spv_emit(b, ((uint32_t)1u << 16u) | ZC_SPV_OP_RETURN);
    spv_emit(b, ((uint32_t)1u << 16u) | ZC_SPV_OP_FUNCTION_END);
}

/*
 * Build branching i32 kernel with arithmetic shift right & GLSL.std.450 test
 *   out[i] = (a[i] < 0) ? (a[i] >> 2) : (a[i] * 3)
 */
static void build_spv_branch_i32(SpvBuf *b) {
    enum {
        T_VOID = 1, T_BOOL, T_U32, T_I32, T_V3U32, T_FN,
        T_RARR, T_SB_STRUCT, T_PC_STRUCT,
        T_PTR_IN_V3U32, T_PTR_IN_U32,
        T_PTR_SB_STRUCT, T_PTR_SB_I32,
        T_PTR_PC_STRUCT, T_PTR_PC_U32,
        C_U0, C_I0, C_I2, C_I3,
        V_GID, V_A, V_OUT, V_PC,
        FN_MAIN, L_ENTRY, L_BODY, L_NEG, L_POS, L_MERGE, L_END,
        R_GID_P, R_GID, R_N_P, R_N, R_INB,
        R_PA, R_VA, R_ISNEG, R_NEG_V, R_POS_V, R_RES, R_POUT,
        BOUND_END
    };

    spv_header(b, BOUND_END);
    spv_op1(b, ZC_SPV_OP_CAPABILITY, 1u);
    spv_op2(b, ZC_SPV_OP_MEMORY_MODEL, 0u, 1u);
    spv_entry_compute_main(b, FN_MAIN, V_GID, V_A, V_OUT, V_PC, 0u, 64u);

    spv_op3(b, ZC_SPV_OP_DECORATE, V_GID, ZC_SPV_DEC_BUILTIN, ZC_SPV_BUILTIN_GLOBAL_INVOCATION_ID);
    spv_op3(b, ZC_SPV_OP_DECORATE, T_RARR, ZC_SPV_DEC_ARRAY_STRIDE, 4u);
    spv_op2(b, ZC_SPV_OP_DECORATE, T_SB_STRUCT, 2u);
    spv_op4(b, ZC_SPV_OP_MEMBER_DECORATE, T_SB_STRUCT, 0u, ZC_SPV_DEC_OFFSET, 0u);
    spv_op2(b, ZC_SPV_OP_DECORATE, T_PC_STRUCT, 2u);
    spv_op4(b, ZC_SPV_OP_MEMBER_DECORATE, T_PC_STRUCT, 0u, ZC_SPV_DEC_OFFSET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_A, ZC_SPV_DEC_DESCRIPTOR_SET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_A, ZC_SPV_DEC_BINDING, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_OUT, ZC_SPV_DEC_DESCRIPTOR_SET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_OUT, ZC_SPV_DEC_BINDING, 1u);

    spv_op1(b, ZC_SPV_OP_TYPE_VOID, T_VOID);
    spv_op1(b, ZC_SPV_OP_TYPE_BOOL, T_BOOL);
    spv_op3(b, ZC_SPV_OP_TYPE_INT, T_U32, 32u, 0u);
    spv_op3(b, ZC_SPV_OP_TYPE_INT, T_I32, 32u, 1u);
    spv_op3(b, ZC_SPV_OP_TYPE_VECTOR, T_V3U32, T_U32, 3u);
    spv_op2(b, ZC_SPV_OP_TYPE_FUNCTION, T_FN, T_VOID);
    spv_op2(b, ZC_SPV_OP_TYPE_RUNTIME_ARRAY, T_RARR, T_I32);
    spv_op2(b, ZC_SPV_OP_TYPE_STRUCT, T_SB_STRUCT, T_RARR);
    spv_op2(b, ZC_SPV_OP_TYPE_STRUCT, T_PC_STRUCT, T_U32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_IN_V3U32, ZC_SPV_SC_INPUT, T_V3U32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_IN_U32, ZC_SPV_SC_INPUT, T_U32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_SB_STRUCT, ZC_SPV_SC_STORAGE_BUFFER, T_SB_STRUCT);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_SB_I32, ZC_SPV_SC_STORAGE_BUFFER, T_I32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_PC_STRUCT, ZC_SPV_SC_PUSH_CONSTANT, T_PC_STRUCT);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_PC_U32, ZC_SPV_SC_PUSH_CONSTANT, T_U32);

    spv_op3(b, ZC_SPV_OP_CONSTANT, T_U32, C_U0, 0u);
    spv_op3(b, ZC_SPV_OP_CONSTANT, T_I32, C_I0, 0u);
    spv_op3(b, ZC_SPV_OP_CONSTANT, T_I32, C_I2, 2u);
    spv_op3(b, ZC_SPV_OP_CONSTANT, T_I32, C_I3, 3u);

    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_IN_V3U32, V_GID, ZC_SPV_SC_INPUT);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_SB_STRUCT, V_A, ZC_SPV_SC_STORAGE_BUFFER);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_SB_STRUCT, V_OUT, ZC_SPV_SC_STORAGE_BUFFER);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_PC_STRUCT, V_PC, ZC_SPV_SC_PUSH_CONSTANT);

    spv_op4(b, ZC_SPV_OP_FUNCTION, T_VOID, FN_MAIN, 0u, T_FN);
    spv_op1(b, ZC_SPV_OP_LABEL, L_ENTRY);
    spv_op4(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_IN_U32, R_GID_P, V_GID, C_U0);
    spv_op3(b, ZC_SPV_OP_LOAD, T_U32, R_GID, R_GID_P);
    spv_op4(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_PC_U32, R_N_P, V_PC, C_U0);
    spv_op3(b, ZC_SPV_OP_LOAD, T_U32, R_N, R_N_P);
    spv_op4(b, ZC_SPV_OP_U_LESS_THAN, T_BOOL, R_INB, R_GID, R_N);
    spv_op2(b, ZC_SPV_OP_SELECTION_MERGE, L_END, 0u);
    spv_op3(b, ZC_SPV_OP_BRANCH_CONDITIONAL, R_INB, L_BODY, L_END);

    spv_op1(b, ZC_SPV_OP_LABEL, L_BODY);
    spv_op5(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_SB_I32, R_PA, V_A, C_U0, R_GID);
    spv_op3(b, ZC_SPV_OP_LOAD, T_I32, R_VA, R_PA);
    spv_op4(b, ZC_SPV_OP_S_LESS_THAN, T_BOOL, R_ISNEG, R_VA, C_I0);
    spv_op2(b, ZC_SPV_OP_SELECTION_MERGE, L_MERGE, 0u);
    spv_op3(b, ZC_SPV_OP_BRANCH_CONDITIONAL, R_ISNEG, L_NEG, L_POS);

    spv_op1(b, ZC_SPV_OP_LABEL, L_NEG);
    spv_op4(b, ZC_SPV_OP_SHIFT_RIGHT_ARITHMETIC, T_I32, R_NEG_V, R_VA, C_I2);
    spv_op1(b, ZC_SPV_OP_BRANCH, L_MERGE);

    spv_op1(b, ZC_SPV_OP_LABEL, L_POS);
    spv_op4(b, ZC_SPV_OP_I_MUL, T_I32, R_POS_V, R_VA, C_I3);
    spv_op1(b, ZC_SPV_OP_BRANCH, L_MERGE);

    spv_op1(b, ZC_SPV_OP_LABEL, L_MERGE);
    spv_emit(b, ((uint32_t)7u << 16u) | ZC_SPV_OP_PHI);
    spv_emit(b, T_I32);
    spv_emit(b, R_RES);
    spv_emit(b, R_NEG_V);
    spv_emit(b, L_NEG);
    spv_emit(b, R_POS_V);
    spv_emit(b, L_POS);
    spv_op5(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_SB_I32, R_POUT, V_OUT, C_U0, R_GID);
    spv_op2(b, ZC_SPV_OP_STORE, R_POUT, R_RES);
    spv_op1(b, ZC_SPV_OP_BRANCH, L_END);

    spv_op1(b, ZC_SPV_OP_LABEL, L_END);
    spv_emit(b, ((uint32_t)1u << 16u) | ZC_SPV_OP_RETURN);
    spv_emit(b, ((uint32_t)1u << 16u) | ZC_SPV_OP_FUNCTION_END);
}

/*
 * Build GLSL.std.450 Fma + FClamp kernel:
 *   out[i] = clamp(fma(a[i], 2.0, -3.0), -1.0, 5.0)
 */
static void build_spv_glsl_ext_f32(SpvBuf *b) {
    enum {
        EXT_GLSL = 1,
        T_VOID, T_BOOL, T_U32, T_F32, T_V3U32, T_FN,
        T_RARR, T_SB_STRUCT, T_PC_STRUCT,
        T_PTR_IN_V3U32, T_PTR_IN_U32,
        T_PTR_SB_STRUCT, T_PTR_SB_F32,
        T_PTR_PC_STRUCT, T_PTR_PC_U32,
        C_U0, C_F2, C_FN3, C_FN1, C_F5,
        V_GID, V_A, V_OUT, V_PC,
        FN_MAIN, L_ENTRY, L_BODY, L_END,
        R_GID_P, R_GID, R_N_P, R_N, R_COND,
        R_PA, R_VA, R_FMA, R_CLAMP, R_POUT,
        BOUND_END
    };

    spv_header(b, BOUND_END);
    spv_op1(b, ZC_SPV_OP_CAPABILITY, 1u);
    /* OpExtInstImport %EXT_GLSL "GLSL.std.450" (13 bytes = 4 words) */
    spv_emit(b, ((uint32_t)6u << 16u) | ZC_SPV_OP_EXT_INST_IMPORT);
    spv_emit(b, EXT_GLSL);
    spv_emit_str_lit(b, "GLSL.std.450");
    spv_op2(b, ZC_SPV_OP_MEMORY_MODEL, 0u, 1u);
    spv_entry_compute_main(b, FN_MAIN, V_GID, V_A, V_OUT, V_PC, 0u, 32u);

    spv_op3(b, ZC_SPV_OP_DECORATE, V_GID, ZC_SPV_DEC_BUILTIN, ZC_SPV_BUILTIN_GLOBAL_INVOCATION_ID);
    spv_op3(b, ZC_SPV_OP_DECORATE, T_RARR, ZC_SPV_DEC_ARRAY_STRIDE, 4u);
    spv_op2(b, ZC_SPV_OP_DECORATE, T_SB_STRUCT, 2u);
    spv_op4(b, ZC_SPV_OP_MEMBER_DECORATE, T_SB_STRUCT, 0u, ZC_SPV_DEC_OFFSET, 0u);
    spv_op2(b, ZC_SPV_OP_DECORATE, T_PC_STRUCT, 2u);
    spv_op4(b, ZC_SPV_OP_MEMBER_DECORATE, T_PC_STRUCT, 0u, ZC_SPV_DEC_OFFSET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_A, ZC_SPV_DEC_DESCRIPTOR_SET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_A, ZC_SPV_DEC_BINDING, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_OUT, ZC_SPV_DEC_DESCRIPTOR_SET, 0u);
    spv_op3(b, ZC_SPV_OP_DECORATE, V_OUT, ZC_SPV_DEC_BINDING, 1u);

    spv_op1(b, ZC_SPV_OP_TYPE_VOID, T_VOID);
    spv_op1(b, ZC_SPV_OP_TYPE_BOOL, T_BOOL);
    spv_op3(b, ZC_SPV_OP_TYPE_INT, T_U32, 32u, 0u);
    spv_op2(b, ZC_SPV_OP_TYPE_FLOAT, T_F32, 32u);
    spv_op3(b, ZC_SPV_OP_TYPE_VECTOR, T_V3U32, T_U32, 3u);
    spv_op2(b, ZC_SPV_OP_TYPE_FUNCTION, T_FN, T_VOID);
    spv_op2(b, ZC_SPV_OP_TYPE_RUNTIME_ARRAY, T_RARR, T_F32);
    spv_op2(b, ZC_SPV_OP_TYPE_STRUCT, T_SB_STRUCT, T_RARR);
    spv_op2(b, ZC_SPV_OP_TYPE_STRUCT, T_PC_STRUCT, T_U32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_IN_V3U32, ZC_SPV_SC_INPUT, T_V3U32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_IN_U32, ZC_SPV_SC_INPUT, T_U32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_SB_STRUCT, ZC_SPV_SC_STORAGE_BUFFER, T_SB_STRUCT);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_SB_F32, ZC_SPV_SC_STORAGE_BUFFER, T_F32);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_PC_STRUCT, ZC_SPV_SC_PUSH_CONSTANT, T_PC_STRUCT);
    spv_op3(b, ZC_SPV_OP_TYPE_POINTER, T_PTR_PC_U32, ZC_SPV_SC_PUSH_CONSTANT, T_U32);

    spv_op3(b, ZC_SPV_OP_CONSTANT, T_U32, C_U0, 0u);
    spv_op3(b, ZC_SPV_OP_CONSTANT, T_F32, C_F2, zc_spv_f32_to_u32(2.0f));
    spv_op3(b, ZC_SPV_OP_CONSTANT, T_F32, C_FN3, zc_spv_f32_to_u32(-3.0f));
    spv_op3(b, ZC_SPV_OP_CONSTANT, T_F32, C_FN1, zc_spv_f32_to_u32(-1.0f));
    spv_op3(b, ZC_SPV_OP_CONSTANT, T_F32, C_F5, zc_spv_f32_to_u32(5.0f));

    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_IN_V3U32, V_GID, ZC_SPV_SC_INPUT);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_SB_STRUCT, V_A, ZC_SPV_SC_STORAGE_BUFFER);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_SB_STRUCT, V_OUT, ZC_SPV_SC_STORAGE_BUFFER);
    spv_op3(b, ZC_SPV_OP_VARIABLE, T_PTR_PC_STRUCT, V_PC, ZC_SPV_SC_PUSH_CONSTANT);

    spv_op4(b, ZC_SPV_OP_FUNCTION, T_VOID, FN_MAIN, 0u, T_FN);
    spv_op1(b, ZC_SPV_OP_LABEL, L_ENTRY);
    spv_op4(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_IN_U32, R_GID_P, V_GID, C_U0);
    spv_op3(b, ZC_SPV_OP_LOAD, T_U32, R_GID, R_GID_P);
    spv_op4(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_PC_U32, R_N_P, V_PC, C_U0);
    spv_op3(b, ZC_SPV_OP_LOAD, T_U32, R_N, R_N_P);
    spv_op4(b, ZC_SPV_OP_U_LESS_THAN, T_BOOL, R_COND, R_GID, R_N);
    spv_op2(b, ZC_SPV_OP_SELECTION_MERGE, L_END, 0u);
    spv_op3(b, ZC_SPV_OP_BRANCH_CONDITIONAL, R_COND, L_BODY, L_END);

    spv_op1(b, ZC_SPV_OP_LABEL, L_BODY);
    spv_op5(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_SB_F32, R_PA, V_A, C_U0, R_GID);
    spv_op3(b, ZC_SPV_OP_LOAD, T_F32, R_VA, R_PA);
    /* OpExtInst %f32 %R_FMA %EXT_GLSL Fma %a %2.0 %-3.0 */
    spv_emit(b, ((uint32_t)8u << 16u) | ZC_SPV_OP_EXT_INST);
    spv_emit(b, T_F32);
    spv_emit(b, R_FMA);
    spv_emit(b, EXT_GLSL);
    spv_emit(b, ZC_GLSL450_FMA);
    spv_emit(b, R_VA);
    spv_emit(b, C_F2);
    spv_emit(b, C_FN3);
    /* OpExtInst %f32 %R_CLAMP %EXT_GLSL FClamp %fma %-1.0 %5.0 */
    spv_emit(b, ((uint32_t)8u << 16u) | ZC_SPV_OP_EXT_INST);
    spv_emit(b, T_F32);
    spv_emit(b, R_CLAMP);
    spv_emit(b, EXT_GLSL);
    spv_emit(b, ZC_GLSL450_FCLAMP);
    spv_emit(b, R_FMA);
    spv_emit(b, C_FN1);
    spv_emit(b, C_F5);
    spv_op5(b, ZC_SPV_OP_ACCESS_CHAIN, T_PTR_SB_F32, R_POUT, V_OUT, C_U0, R_GID);
    spv_op2(b, ZC_SPV_OP_STORE, R_POUT, R_CLAMP);
    spv_op1(b, ZC_SPV_OP_BRANCH, L_END);

    spv_op1(b, ZC_SPV_OP_LABEL, L_END);
    spv_emit(b, ((uint32_t)1u << 16u) | ZC_SPV_OP_RETURN);
    spv_emit(b, ((uint32_t)1u << 16u) | ZC_SPV_OP_FUNCTION_END);
}

static int run_cli_spv_file(const char *path, int argc, char **argv) {
    uint32_t n = 16u;
    const char *dtype = "auto";
    const char *op_name = "auto";
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--n") == 0 && i + 1 < argc) {
            long parsed = strtol(argv[++i], NULL, 10);
            if (parsed > 0 && parsed <= 65536) {
                n = (uint32_t)parsed;
            }
        } else if (strcmp(argv[i], "--dtype") == 0 && i + 1 < argc) {
            dtype = argv[++i];
        } else if (strcmp(argv[i], "--op") == 0 && i + 1 < argc) {
            op_name = argv[++i];
        }
    }

    ZcEngArena arena;
    ASSERT_EQ_INT(zc_eng_arena_init(&arena, 8u * 1024u * 1024u), ZC_ENG_OK, "arena init");

    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        fprintf(stderr, "FAIL: cannot open SPIR-V file: %s\n", path);
        zc_eng_arena_release(&arena);
        return 1;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        zc_eng_arena_release(&arena);
        return 1;
    }
    long fsz = ftell(fp);
    if (fsz <= 0 || (fsz % 4L) != 0L) {
        fprintf(stderr, "FAIL: invalid SPIR-V file size: %ld\n", fsz);
        fclose(fp);
        zc_eng_arena_release(&arena);
        return 1;
    }
    rewind(fp);

    uint8_t *raw = zc_eng_arena_carve(&arena, (size_t)fsz, 16u);
    ASSERT_TRUE(raw != NULL, "carve spv file");
    size_t got = fread(raw, 1u, (size_t)fsz, fp);
    fclose(fp);
    ASSERT_TRUE(got == (size_t)fsz, "fread spv file");

    size_t word_count = (size_t)fsz / 4u;
    uint32_t *words = (uint32_t *)(void *)zc_eng_arena_carve(&arena, word_count * 4u, 16u);
    ASSERT_TRUE(words != NULL, "carve spv words");
    for (size_t i = 0u; i < word_count; i++) {
        words[i] = zc_eng_get_le32(raw + i * 4u);
    }

    ZcVkComputeContext ctx;
    ASSERT_EQ_INT(zc_vk_compute_init(&ctx, true), ZC_VK_OK, "vk compute init");

    ZcSpvParsedModule mod;
    size_t saved = arena.used_bytes;
    int prc = zc_spv_parse(&arena, words, word_count, &mod);
    if (prc != ZC_VK_OK) {
        fprintf(stderr, "FAIL: zc_spv_parse(%s) returned %d\n", path, prc);
        zc_vk_compute_destroy(&ctx);
        zc_eng_arena_release(&arena);
        return 1;
    }

    printf("[spv] path=%s words=%zu version=%u.%u bound=%u entry=%s local_size=(%u,%u,%u)\n",
           path, word_count, mod.hdr.version_major, mod.hdr.version_minor,
           mod.hdr.bound, mod.hdr.entry_name,
           mod.hdr.local_size_x, mod.hdr.local_size_y, mod.hdr.local_size_z);

    /* Discover declared StorageBuffer / Uniform bindings */
    uint32_t sb_count = 0u;
    uint32_t sb_sets[ZC_SPV_MAX_BINDINGS];
    uint32_t sb_binds[ZC_SPV_MAX_BINDINGS];
    uint32_t sb_elem_kind[ZC_SPV_MAX_BINDINGS]; /* 0=i32, 1=u32, 2=f32 */
    bool has_push_const = false;
    bool has_n_scalar_buf = false;
    uint32_t n_scalar_bind = 0u;

    for (uint32_t vid = 1u; vid < mod.hdr.bound; vid++) {
        const ZcSpvVarMeta *vm = &mod.vars[vid];
        if (!vm->active) continue;
        if (vm->storage_class == ZC_SPV_SC_PUSH_CONSTANT) {
            has_push_const = true;
            continue;
        }
        if ((vm->storage_class == ZC_SPV_SC_STORAGE_BUFFER ||
             vm->storage_class == ZC_SPV_SC_UNIFORM) &&
            sb_count < ZC_SPV_MAX_BINDINGS) {
            uint32_t ek = 0u;
            uint32_t ptr_t = vm->type_id;
            uint32_t st_t = (ptr_t < mod.hdr.bound) ? mod.types[ptr_t].elem_type : 0u;
            const ZcSpvMemberMeta *m0 = zc_spv_find_member(&mod, st_t, 0u);
            if (m0 != NULL && m0->type_id < mod.hdr.bound) {
                const ZcSpvType *mt = &mod.types[m0->type_id];
                if (mt->kind == ZC_SPV_TK_RUNTIME_ARRAY || mt->kind == ZC_SPV_TK_ARRAY) {
                    uint32_t et = mt->elem_type;
                    if (et < mod.hdr.bound) {
                        if (mod.types[et].kind == ZC_SPV_TK_FLOAT) ek = 2u;
                        else if (mod.types[et].kind == ZC_SPV_TK_INT &&
                                 mod.types[et].signedness == 0u) ek = 1u;
                        else ek = 0u;
                    }
                } else if (mt->kind == ZC_SPV_TK_INT || mt->kind == ZC_SPV_TK_FLOAT) {
                    has_n_scalar_buf = true;
                    n_scalar_bind = vm->has_binding ? vm->binding : 0u;
                    ek = 1u;
                }
            }
            sb_sets[sb_count] = vm->has_set ? vm->set : 0u;
            sb_binds[sb_count] = vm->has_binding ? vm->binding : 0u;
            sb_elem_kind[sb_count] = ek;
            printf("[spv]   binding(set=%u, binding=%u) elem=%s%s\n",
                   sb_sets[sb_count], sb_binds[sb_count],
                   ek == 2u ? "f32" : (ek == 1u ? "u32" : "i32"),
                   (has_n_scalar_buf && sb_binds[sb_count] == n_scalar_bind) ? " (scalar/params)" : "");
            sb_count++;
        }
    }

    if (strcmp(dtype, "f32") == 0) {
        for (uint32_t i = 0u; i < sb_count; i++) {
            if (!(has_n_scalar_buf && sb_binds[i] == n_scalar_bind)) sb_elem_kind[i] = 2u;
        }
    } else if (strcmp(dtype, "u32") == 0) {
        for (uint32_t i = 0u; i < sb_count; i++) {
            if (!(has_n_scalar_buf && sb_binds[i] == n_scalar_bind)) sb_elem_kind[i] = 1u;
        }
    } else if (strcmp(dtype, "i32") == 0) {
        for (uint32_t i = 0u; i < sb_count; i++) {
            if (!(has_n_scalar_buf && sb_binds[i] == n_scalar_bind)) sb_elem_kind[i] = 0u;
        }
    }

    arena.used_bytes = saved;

    /* Allocate deterministic host buffers for every declared binding */
    ZcVkBufferBinding bindings[ZC_SPV_MAX_BINDINGS];
    size_t buf_bytes = (size_t)n * 4u;
    if (buf_bytes < 16u) buf_bytes = 16u;

    for (uint32_t i = 0u; i < sb_count; i++) {
        uint8_t *buf = zc_eng_arena_carve(&arena, buf_bytes, 16u);
        ASSERT_TRUE(buf != NULL, "carve buffer");
        memset(buf, 0, buf_bytes);

        if (has_n_scalar_buf && sb_binds[i] == n_scalar_bind) {
            zc_eng_put_le32(buf, n);
        } else {
            for (uint32_t k = 0u; k < n; k++) {
                if (sb_elem_kind[i] == 2u) {
                    float v = (float)(k + 1u) * (float)(i + 1u) * 0.5f;
                    zc_eng_put_le32(buf + (size_t)k * 4u, zc_spv_f32_to_u32(v));
                } else {
                    uint32_t v = (k + 1u) * (i == 0u ? 3u : (i == 1u ? 7u : 11u));
                    zc_eng_put_le32(buf + (size_t)k * 4u, v);
                }
            }
        }
        bindings[i].set = sb_sets[i];
        bindings[i].binding = sb_binds[i];
        bindings[i].data = buf;
        bindings[i].size_bytes = buf_bytes;
        bindings[i].read_only = false;
    }

    uint8_t pc_buf[16];
    memset(pc_buf, 0, sizeof(pc_buf));
    zc_eng_put_le32(pc_buf, n);

    uint32_t ls_x = mod.hdr.local_size_x > 0u ? mod.hdr.local_size_x : 1u;
    uint32_t gx = (n + ls_x - 1u) / ls_x;
    uint64_t elapsed_ns = 0u;

    int rc = zc_vk_dispatch_compute(
        &ctx, &arena, words, word_count, bindings, sb_count,
        has_push_const ? pc_buf : NULL, has_push_const ? sizeof(pc_buf) : 0u,
        gx, 1u, 1u, &elapsed_ns);
    if (rc != ZC_VK_OK) {
        fprintf(stderr, "FAIL: zc_vk_dispatch_compute(%s) returned %d\n", path, rc);
        zc_vk_compute_destroy(&ctx);
        zc_eng_arena_release(&arena);
        return 1;
    }

    /* Dump last binding (conventionally output) */
    if (sb_count > 0u) {
        uint32_t out_idx = sb_count - 1u;
        uint32_t show = n < 8u ? n : 8u;
        printf("[spv] dispatch OK backend=%s groups_x=%u elapsed_ns=%llu out(b=%u):",
               zc_vk_backend_name(ctx.backend), gx,
               (unsigned long long)elapsed_ns, sb_binds[out_idx]);
        for (uint32_t k = 0u; k < show; k++) {
            uint32_t raw_w = zc_eng_get_le32(bindings[out_idx].data + (size_t)k * 4u);
            if (sb_elem_kind[out_idx] == 2u) {
                printf(" %.3f", (double)zc_spv_u32_to_f32(raw_w));
            } else {
                printf(" %u", raw_w);
            }
        }
        printf("\n");

        if (strcmp(op_name, "add") == 0 && sb_count >= 3u) {
            for (uint32_t k = 0u; k < n; k++) {
                uint32_t wa = zc_eng_get_le32(bindings[0].data + (size_t)k * 4u);
                uint32_t wb = zc_eng_get_le32(bindings[1].data + (size_t)k * 4u);
                uint32_t wc = zc_eng_get_le32(bindings[out_idx].data + (size_t)k * 4u);
                if (sb_elem_kind[out_idx] == 2u) {
                    float expf = zc_spv_u32_to_f32(wa) + zc_spv_u32_to_f32(wb);
                    ASSERT_EQ_U32(wc, zc_spv_f32_to_u32(expf), "cli f32 add mismatch");
                } else {
                    ASSERT_EQ_U32(wc, wa + wb, "cli int add mismatch");
                }
            }
            printf("[spv] VERIFIED --op add (%u elements exact)\n", n);
        } else if (strcmp(op_name, "mul") == 0 && sb_count >= 3u) {
            for (uint32_t k = 0u; k < n; k++) {
                uint32_t wa = zc_eng_get_le32(bindings[0].data + (size_t)k * 4u);
                uint32_t wb = zc_eng_get_le32(bindings[1].data + (size_t)k * 4u);
                uint32_t wc = zc_eng_get_le32(bindings[out_idx].data + (size_t)k * 4u);
                if (sb_elem_kind[out_idx] == 2u) {
                    float expf = zc_spv_u32_to_f32(wa) * zc_spv_u32_to_f32(wb);
                    ASSERT_EQ_U32(wc, zc_spv_f32_to_u32(expf), "cli f32 mul mismatch");
                } else {
                    ASSERT_EQ_U32(wc, wa * wb, "cli int mul mismatch");
                }
            }
            printf("[spv] VERIFIED --op mul (%u elements exact)\n", n);
        } else if (strcmp(op_name, "fused") == 0 && sb_count >= 4u) {
            /* Matches CubeCL zc_cubecl_fused.spv: out[i] = (a[i] + b[i]) * c[i] */
            for (uint32_t k = 0u; k < n; k++) {
                uint32_t wa = zc_eng_get_le32(bindings[0].data + (size_t)k * 4u);
                uint32_t wb = zc_eng_get_le32(bindings[1].data + (size_t)k * 4u);
                uint32_t wc = zc_eng_get_le32(bindings[2].data + (size_t)k * 4u);
                uint32_t wo = zc_eng_get_le32(bindings[out_idx].data + (size_t)k * 4u);
                if (sb_elem_kind[out_idx] == 2u) {
                    float expf = (zc_spv_u32_to_f32(wa) + zc_spv_u32_to_f32(wb)) *
                                 zc_spv_u32_to_f32(wc);
                    ASSERT_EQ_U32(wo, zc_spv_f32_to_u32(expf), "cli f32 fused (a+b)*c mismatch");
                } else {
                    ASSERT_EQ_U32(wo, (wa + wb) * wc, "cli int fused (a+b)*c mismatch");
                }
            }
            printf("[spv] VERIFIED --op fused (a+b)*c (%u elements exact)\n", n);
        } else if (strcmp(op_name, "fma") == 0 && sb_count >= 4u) {
            for (uint32_t k = 0u; k < n; k++) {
                uint32_t wa = zc_eng_get_le32(bindings[0].data + (size_t)k * 4u);
                uint32_t wb = zc_eng_get_le32(bindings[1].data + (size_t)k * 4u);
                uint32_t wc = zc_eng_get_le32(bindings[2].data + (size_t)k * 4u);
                uint32_t wo = zc_eng_get_le32(bindings[out_idx].data + (size_t)k * 4u);
                if (sb_elem_kind[out_idx] == 2u) {
                    float expf = (zc_spv_u32_to_f32(wa) * zc_spv_u32_to_f32(wb)) +
                                 zc_spv_u32_to_f32(wc);
                    ASSERT_EQ_U32(wo, zc_spv_f32_to_u32(expf), "cli f32 fma (a*b)+c mismatch");
                } else {
                    ASSERT_EQ_U32(wo, (wa * wb) + wc, "cli int fma (a*b)+c mismatch");
                }
            }
            printf("[spv] VERIFIED --op fma (a*b)+c (%u elements exact)\n", n);
        }
    }

    zc_vk_compute_destroy(&ctx);
    zc_eng_arena_release(&arena);
    return 0;
}

static int run_self_tests(void) {
    ZcEngArena arena;
    ASSERT_EQ_INT(zc_eng_arena_init(&arena, 4u * 1024u * 1024u), ZC_ENG_OK, "arena init");

    /* 1. Dynamic loader & backend selection */
    ZcVkComputeContext ctx;
    ASSERT_EQ_INT(zc_vk_compute_init(&ctx, true), ZC_VK_OK, "init with cpu fallback");
    ASSERT_TRUE(ctx.backend == ZC_VK_BACKEND_CPU_SPV_VM || ctx.backend == ZC_VK_BACKEND_VULKAN,
                "valid backend selected");
    ASSERT_EQ_U32(ctx.pso_cap, ZC_RG_MAX_PSOS, "pso_cap == 12");
    printf("[test] loader_found=%d vk_available=%d backend=%s\n",
           ctx.probe.loader_found ? 1 : 0,
           ctx.probe.available ? 1 : 0,
           zc_vk_backend_name(ctx.backend));

    if (!ctx.probe.available) {
        ZcVkComputeContext strict_ctx;
        int rc = zc_vk_compute_init(&strict_ctx, false);
        ASSERT_TRUE(rc == ZC_VK_ERR_NO_LOADER || rc == ZC_VK_ERR_NO_DEVICE,
                    "strict init fails gracefully without Vulkan GPU");
        zc_vk_compute_destroy(&strict_ctx);
    }

    /* 2. Fixed 12-PSO budget enforcement */
    for (uint32_t i = 0u; i < ZC_RG_MAX_PSOS; i++) {
        uint32_t id = 999u;
        ASSERT_EQ_INT(zc_vk_register_pso(&ctx, "main", 0x1000ULL + i, 64u, 1u, 1u, &id),
                      ZC_VK_OK, "register PSO within budget");
        ASSERT_EQ_U32(id, i, "sequential PSO id");
    }
    uint32_t overflow_id = 0u;
    ASSERT_EQ_INT(zc_vk_register_pso(&ctx, "overflow", 0x9999ULL, 64u, 1u, 1u, &overflow_id),
                  ZC_VK_ERR_PSO_BUDGET, "13th PSO must be rejected");
    ASSERT_EQ_U32(ctx.pso_count, ZC_RG_MAX_PSOS, "pso_count remains capped at 12");
    printf("[test] PSO cap enforcement OK (12 allowed, 13th rejected with ZC_VK_ERR_PSO_BUDGET)\n");

    /* 3. Malformed SPIR-V validation */
    uint32_t bad_magic[5] = { 0xDEADBEEFu, 0x00010300u, 0u, 8u, 0u };
    ASSERT_EQ_INT(zc_spv_validate_header(bad_magic, 5u, NULL), ZC_VK_ERR_SPV_MAGIC, "bad magic");
    uint32_t bad_ver[5] = { ZC_SPV_MAGIC, 0x00020000u, 0u, 8u, 0u };
    ASSERT_EQ_INT(zc_spv_validate_header(bad_ver, 5u, NULL), ZC_VK_ERR_SPV_VERSION, "bad version");
    ASSERT_EQ_INT(zc_spv_validate_header(bad_magic, 3u, NULL), ZC_VK_ERR_SPV_MALFORMED, "short hdr");

    /* 4. i32 add (incl. negative values & wrapping INT32_MAX + 1) */
    enum { N = 131 }; /* intentionally non-multiple of workgroup size to test gid >= n guard */
    SpvBuf spv_i32_add;
    build_spv_binop(&spv_i32_add, 0u, ZC_SPV_OP_I_ADD, 64u);

    uint8_t *buf_a = zc_eng_arena_carve(&arena, N * 4u, 16u);
    uint8_t *buf_b = zc_eng_arena_carve(&arena, N * 4u, 16u);
    uint8_t *buf_c = zc_eng_arena_carve(&arena, N * 4u, 16u);
    uint8_t *buf_o = zc_eng_arena_carve(&arena, N * 4u, 16u);
    ASSERT_TRUE(buf_a && buf_b && buf_c && buf_o, "carve test buffers");

    for (uint32_t i = 0u; i < N; i++) {
        int32_t va = (i == 0u) ? 2147483647 : ((int32_t)i - 50);
        int32_t vb = (i == 0u) ? 1 : (int32_t)(i * 3u - 20u);
        zc_eng_put_le32(buf_a + (size_t)i * 4u, zc_spv_i32_to_u32(va));
        zc_eng_put_le32(buf_b + (size_t)i * 4u, zc_spv_i32_to_u32(vb));
        zc_eng_put_le32(buf_o + (size_t)i * 4u, 0xCAFEBABEu);
    }

    ZcVkBufferBinding binds3[3] = {
        { 0u, 0u, buf_a, N * 4u, true },
        { 0u, 1u, buf_b, N * 4u, true },
        { 0u, 2u, buf_o, N * 4u, false }
    };
    uint8_t pc_n[4];
    zc_eng_put_le32(pc_n, N);
    uint64_t elapsed_ns = 0u;
    uint32_t gx = (N + 63u) / 64u;
    ASSERT_EQ_INT(zc_vk_dispatch_compute(&ctx, &arena, spv_i32_add.words, spv_i32_add.len,
                                         binds3, 3u, pc_n, 4u, gx, 1u, 1u, &elapsed_ns),
                  ZC_VK_OK, "i32 add dispatch");
    for (uint32_t i = 0u; i < N; i++) {
        uint32_t ua = zc_eng_get_le32(buf_a + (size_t)i * 4u);
        uint32_t ub = zc_eng_get_le32(buf_b + (size_t)i * 4u);
        uint32_t uo = zc_eng_get_le32(buf_o + (size_t)i * 4u);
        ASSERT_EQ_U32(uo, ua + ub, "i32 add exact");
    }
    printf("[test] SPIR-V i32 add OK (N=%u, elapsed_ns=%llu)\n",
           (unsigned)N, (unsigned long long)elapsed_ns);

    /* Read-only output buffer must fail with ZC_VK_ERR_SPV_BOUNDS */
    binds3[2].read_only = true;
    ASSERT_EQ_INT(zc_vk_dispatch_compute(&ctx, &arena, spv_i32_add.words, spv_i32_add.len,
                                         binds3, 3u, pc_n, 4u, 1u, 1u, 1u, NULL),
                  ZC_VK_ERR_SPV_BOUNDS, "write to read-only buffer rejected");
    binds3[2].read_only = false;

    /* Out-of-bounds push_constant N > buffer length must fail with ZC_VK_ERR_SPV_BOUNDS */
    uint8_t pc_oob[4];
    zc_eng_put_le32(pc_oob, N + 16u);
    ASSERT_EQ_INT(zc_vk_dispatch_compute(&ctx, &arena, spv_i32_add.words, spv_i32_add.len,
                                         binds3, 3u, pc_oob, 4u, gx, 1u, 1u, NULL),
                  ZC_VK_ERR_SPV_BOUNDS, "OOB access rejected");

    /* 5. u32 mul */
    SpvBuf spv_u32_mul;
    build_spv_binop(&spv_u32_mul, 1u, ZC_SPV_OP_I_MUL, 32u);
    for (uint32_t i = 0u; i < N; i++) {
        zc_eng_put_le32(buf_a + (size_t)i * 4u, 2654435761u + i);
        zc_eng_put_le32(buf_b + (size_t)i * 4u, i * 17u + 3u);
    }
    ASSERT_EQ_INT(zc_vk_dispatch_compute(&ctx, &arena, spv_u32_mul.words, spv_u32_mul.len,
                                         binds3, 3u, pc_n, 4u, (N + 31u) / 32u, 1u, 1u, &elapsed_ns),
                  ZC_VK_OK, "u32 mul dispatch");
    for (uint32_t i = 0u; i < N; i++) {
        uint32_t ua = zc_eng_get_le32(buf_a + (size_t)i * 4u);
        uint32_t ub = zc_eng_get_le32(buf_b + (size_t)i * 4u);
        uint32_t uo = zc_eng_get_le32(buf_o + (size_t)i * 4u);
        ASSERT_EQ_U32(uo, ua * ub, "u32 mul exact");
    }
    printf("[test] SPIR-V u32 mul OK (N=%u, elapsed_ns=%llu)\n",
           (unsigned)N, (unsigned long long)elapsed_ns);

    /* 6. f32 fused: out[i] = (a[i] * b[i]) + c[i] */
    SpvBuf spv_fused;
    build_spv_fused_f32(&spv_fused, 64u);
    for (uint32_t i = 0u; i < N; i++) {
        float fa = (float)i * 0.25f - 10.0f;
        float fb = (float)(i % 13u) * 0.5f + 1.0f;
        float fc = -3.75f + (float)i * 0.125f;
        zc_eng_put_le32(buf_a + (size_t)i * 4u, zc_spv_f32_to_u32(fa));
        zc_eng_put_le32(buf_b + (size_t)i * 4u, zc_spv_f32_to_u32(fb));
        zc_eng_put_le32(buf_c + (size_t)i * 4u, zc_spv_f32_to_u32(fc));
    }
    ZcVkBufferBinding binds4[4] = {
        { 0u, 0u, buf_a, N * 4u, true },
        { 0u, 1u, buf_b, N * 4u, true },
        { 0u, 2u, buf_c, N * 4u, true },
        { 0u, 3u, buf_o, N * 4u, false }
    };
    ASSERT_EQ_INT(zc_vk_dispatch_compute(&ctx, &arena, spv_fused.words, spv_fused.len,
                                         binds4, 4u, pc_n, 4u, gx, 1u, 1u, &elapsed_ns),
                  ZC_VK_OK, "f32 fused dispatch");
    for (uint32_t i = 0u; i < N; i++) {
        float fa = zc_spv_u32_to_f32(zc_eng_get_le32(buf_a + (size_t)i * 4u));
        float fb = zc_spv_u32_to_f32(zc_eng_get_le32(buf_b + (size_t)i * 4u));
        float fc = zc_spv_u32_to_f32(zc_eng_get_le32(buf_c + (size_t)i * 4u));
        float expf = (fa * fb) + fc;
        uint32_t got_bits = zc_eng_get_le32(buf_o + (size_t)i * 4u);
        ASSERT_EQ_U32(got_bits, zc_spv_f32_to_u32(expf), "f32 fused exact bits");
    }
    printf("[test] SPIR-V f32 fused OK (N=%u, elapsed_ns=%llu)\n",
           (unsigned)N, (unsigned long long)elapsed_ns);

    /* 7. Branching i32 kernel with arithmetic shift right & OpPhi */
    SpvBuf spv_branch;
    build_spv_branch_i32(&spv_branch);
    for (uint32_t i = 0u; i < N; i++) {
        int32_t va = (int32_t)i - 64;
        zc_eng_put_le32(buf_a + (size_t)i * 4u, zc_spv_i32_to_u32(va));
    }
    ZcVkBufferBinding binds2[2] = {
        { 0u, 0u, buf_a, N * 4u, true },
        { 0u, 1u, buf_o, N * 4u, false }
    };
    ASSERT_EQ_INT(zc_vk_dispatch_compute(&ctx, &arena, spv_branch.words, spv_branch.len,
                                         binds2, 2u, pc_n, 4u, gx, 1u, 1u, &elapsed_ns),
                  ZC_VK_OK, "branch i32 dispatch");
    for (uint32_t i = 0u; i < N; i++) {
        int32_t va = zc_spv_u32_to_i32(zc_eng_get_le32(buf_a + (size_t)i * 4u));
        uint32_t exp_u = (va < 0)
                             ? (uint32_t)zc_spv_eval_int_binop(
                                   ZC_SPV_OP_SHIFT_RIGHT_ARITHMETIC,
                                   zc_spv_i32_to_u32(va), 2u, 32u)
                             : (zc_spv_i32_to_u32(va) * 3u);
        uint32_t got_u = zc_eng_get_le32(buf_o + (size_t)i * 4u);
        ASSERT_EQ_U32(got_u, exp_u, "branch + sra + phi exact");
    }
    printf("[test] SPIR-V branch/OpPhi/SRA OK (N=%u)\n", (unsigned)N);

    /* 8. GLSL.std.450 Fma + FClamp */
    SpvBuf spv_glsl;
    build_spv_glsl_ext_f32(&spv_glsl);
    for (uint32_t i = 0u; i < N; i++) {
        float fa = (float)i * 0.1f - 2.0f;
        zc_eng_put_le32(buf_a + (size_t)i * 4u, zc_spv_f32_to_u32(fa));
    }
    ASSERT_EQ_INT(zc_vk_dispatch_compute(&ctx, &arena, spv_glsl.words, spv_glsl.len,
                                         binds2, 2u, pc_n, 4u, (N + 31u) / 32u, 1u, 1u, NULL),
                  ZC_VK_OK, "GLSL.std.450 Fma+FClamp dispatch");
    for (uint32_t i = 0u; i < N; i++) {
        float fa = zc_spv_u32_to_f32(zc_eng_get_le32(buf_a + (size_t)i * 4u));
        float t = fmaf(fa, 2.0f, -3.0f);
        if (t < -1.0f) t = -1.0f;
        if (t > 5.0f) t = 5.0f;
        uint32_t got_bits = zc_eng_get_le32(buf_o + (size_t)i * 4u);
        ASSERT_EQ_U32(got_bits, zc_spv_f32_to_u32(t), "GLSL.std.450 exact");
    }
    printf("[test] SPIR-V GLSL.std.450 Fma+FClamp OK (N=%u)\n", (unsigned)N);

    /* 9. Workgroup autotuner over {32, 64, 128, 256} */
    ZcVkAutotuneResult at;
    uint32_t best_ls = zc_vk_autotune_workgroup(
        &ctx, &arena, spv_fused.words, spv_fused.len,
        binds4, 4u, pc_n, 4u, N, 5u, &at);
    ASSERT_TRUE(best_ls == 32u || best_ls == 64u || best_ls == 128u || best_ls == 256u,
                "autotune returns valid workgroup size");
    ASSERT_EQ_U32(best_ls, at.best_local_size_x, "autotune return matches struct");
    ASSERT_EQ_U32(at.candidate_count, 4u, "autotune tests all 4 candidates");
    ASSERT_EQ_U32(at.candidates[0].local_size_x, 32u, "cand 0 == 32");
    ASSERT_EQ_U32(at.candidates[1].local_size_x, 64u, "cand 1 == 64");
    ASSERT_EQ_U32(at.candidates[2].local_size_x, 128u, "cand 2 == 128");
    ASSERT_EQ_U32(at.candidates[3].local_size_x, 256u, "cand 3 == 256");
    printf("[test] autotune OK best=%u (32=%lluns, 64=%lluns, 128=%lluns, 256=%lluns)\n",
           best_ls,
           (unsigned long long)at.candidates[0].median_ns,
           (unsigned long long)at.candidates[1].median_ns,
           (unsigned long long)at.candidates[2].median_ns,
           (unsigned long long)at.candidates[3].median_ns);

    /* Ensure zero arena leaks across dispatches */
    size_t used_before = arena.used_bytes;
    ASSERT_EQ_INT(zc_vk_dispatch_compute(&ctx, &arena, spv_fused.words, spv_fused.len,
                                         binds4, 4u, pc_n, 4u, gx, 1u, 1u, NULL),
                  ZC_VK_OK, "second dispatch");
    ASSERT_TRUE(arena.used_bytes == used_before, "arena rewound cleanly after dispatch");

    zc_vk_compute_destroy(&ctx);
    zc_eng_arena_release(&arena);
    printf("ALL test_vk_compute SELF-TESTS PASSED\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 2 && argv[1][0] != '\0') {
        return run_cli_spv_file(argv[1], argc, argv);
    }
    return run_self_tests();
}
