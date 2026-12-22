#pragma once

// Metal versions of scene.vert and scene.frag. Keep the three in step.
namespace autobot::studio::shaders {

inline constexpr char kSceneMsl[] = R"msl(
#include <metal_stdlib>
using namespace metal;

struct Draw {
    float4x4 view_proj;
    float4x4 model;
    float4x4 normal_mat;
    float4 tint;
    float4 eye_lit;
    float4 params;
};
struct VsIn {
    float3 pos [[attribute(0)]];
    float3 normal [[attribute(1)]];
    float4 color [[attribute(2)]];
    float2 uv [[attribute(3)]];
};
struct VsOut {
    float4 position [[position]];
    float4 color;
    float3 normal;
    float3 world;
    float4 eye_lit;
    float3 uv_cutoff;
};

vertex VsOut scene_vs(VsIn in [[stage_in]], constant Draw& u [[buffer(0)]]) {
    VsOut out;
    float4 world = u.model * float4(in.pos, 1.0);
    out.position = u.view_proj * world;
    out.color = in.color * u.tint;
    out.normal = (u.normal_mat * float4(in.normal, 0.0)).xyz;
    out.world = world.xyz;
    out.eye_lit = u.eye_lit;
    out.uv_cutoff = float3(in.uv, u.params.x);
    return out;
}

fragment float4 scene_fs(VsOut in [[stage_in]], texture2d<float> base_color [[texture(0)]],
                         sampler smp [[sampler(0)]]) {
    float4 texel = base_color.sample(smp, in.uv_cutoff.xy);
    if (texel.a < in.uv_cutoff.z) discard_fragment();
    float3 rgb = in.color.rgb * texel.rgb;
    if (in.eye_lit.w > 0.5) {
        float3 n = normalize(in.normal);
        float3 to_eye = normalize(in.eye_lit.xyz - in.world);
        if (dot(n, to_eye) < 0.0) n = -n;
        float sun = max(dot(n, normalize(float3(0.35, 0.45, 0.82))), 0.0);
        float sky = 0.5 + 0.5 * n.z;
        rgb *= 0.30 + 0.25 * sky + 0.60 * sun;
    }
    return float4(rgb, in.color.a);
}
)msl";

}  // namespace autobot::studio::shaders
