#version 450
// ZCEngine HD-2D Bindless G-Buffer Vertex Shader (PSO #0)
// Supports both HD-2D sprites/cards and 2.5D layered props with zero permutation explosion.

layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in uint in_mat_id;

layout(push_constant) uniform PushData {
    mat4 view_proj;
    float time_sec;
    uint style_mode; // 0 = HD-2D PBR, 1 = Voxel/Minecraft
} pc;

layout(location = 0) out vec2 out_uv;
layout(location = 1) flat out uint out_mat_id;
layout(location = 2) out float out_depth;

void main() {
    vec4 clip = pc.view_proj * vec4(in_pos, 1.0);
    gl_Position = clip;
    out_uv = in_uv;
    out_mat_id = in_mat_id;
    out_depth = clip.z / max(clip.w, 1e-4);
}
