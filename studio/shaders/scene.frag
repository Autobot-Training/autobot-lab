#version 450
layout(location = 0) in vec4 in_color;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec3 in_world;
layout(location = 3) in vec4 in_eye_lit;
layout(location = 4) in vec3 in_uv_cutoff;
layout(set = 2, binding = 0) uniform sampler2D base_color;
layout(location = 0) out vec4 out_color;

void main() {
    vec4 texel = texture(base_color, in_uv_cutoff.xy);
    if (texel.a < in_uv_cutoff.z) discard;
    vec3 rgb = in_color.rgb * texel.rgb;
    if (in_eye_lit.w > 0.5) {
        vec3 n = normalize(in_normal);
        vec3 to_eye = normalize(in_eye_lit.xyz - in_world);
        if (dot(n, to_eye) < 0.0) n = -n;
        float sun = max(dot(n, normalize(vec3(0.35, 0.45, 0.82))), 0.0);
        float sky = 0.5 + 0.5 * n.z;
        rgb *= 0.30 + 0.25 * sky + 0.60 * sun;
    }
    out_color = vec4(rgb, in_color.a);
}
