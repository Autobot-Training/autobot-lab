#version 450
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec2 in_uv;

layout(set = 1, binding = 0) uniform Draw {
    mat4 view_proj;
    mat4 model;
    mat4 normal_mat;
    vec4 tint;
    vec4 eye_lit;  // xyz = camera position, w = 1 for lit surfaces
    vec4 params;   // x = alpha cutoff
} u;

layout(location = 0) out vec4 out_color;
layout(location = 1) out vec3 out_normal;
layout(location = 2) out vec3 out_world;
layout(location = 3) out vec4 out_eye_lit;
layout(location = 4) out vec3 out_uv_cutoff;

void main() {
    vec4 world = u.model * vec4(in_pos, 1.0);
    gl_Position = u.view_proj * world;
    out_color = in_color * u.tint;
    out_normal = mat3(u.normal_mat) * in_normal;
    out_world = world.xyz;
    out_eye_lit = u.eye_lit;
    out_uv_cutoff = vec3(in_uv, u.params.x);
}
