#version 450
#extension GL_EXT_nonuniform_qualifier : enable
// ZCEngine HD-2D Bindless G-Buffer Fragment Shader (PSO #0)
// Writes Albedo, Normal Map XY, Roughness/Metallic, and HDR Emissive in one fixed PSO.

layout(location = 0) in vec2 in_uv;
layout(location = 1) flat in uint in_mat_id;
layout(location = 2) in float in_depth;

layout(set = 0, binding = 0) uniform sampler2D u_albedo[];
layout(set = 0, binding = 1) uniform sampler2D u_normal[];
layout(set = 0, binding = 2) uniform sampler2D u_orm[];      // R=AO, G=Roughness, B=Metallic
layout(set = 0, binding = 3) uniform sampler2D u_emissive[];

layout(location = 0) out vec4 g_albedo;     // RGBA8 sRGB/linear
layout(location = 1) out vec4 g_normal;     // RG=XY normal [-1,1], B=depth, A=1
layout(location = 2) out vec4 g_orm;        // R=AO, G=Roughness, B=Metallic
layout(location = 3) out vec4 g_emissive;   // RGBA16F HDR emissive

void main() {
    uint id = nonuniformEXT(in_mat_id);
    vec4 alb = texture(u_albedo[id], in_uv);
    if (alb.a < 0.5) discard;
    vec2 nxy = texture(u_normal[id], in_uv).xy * 2.0 - 1.0;
    vec3 orm = texture(u_orm[id], in_uv).rgb;
    vec3 emi = texture(u_emissive[id], in_uv).rgb;

    g_albedo = alb;
    g_normal = vec4(nxy, in_depth, 1.0);
    g_orm = vec4(orm, 1.0);
    g_emissive = vec4(emi, 1.0);
}
