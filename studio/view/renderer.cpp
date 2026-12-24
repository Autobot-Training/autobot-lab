#include "studio/view/renderer.h"

#include "studio/shaders/scene_msl.h"
#include "studio/shaders/scene_spv.h"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

namespace boron::studio {

namespace {

constexpr SDL_GPUTextureFormat kColorFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

struct Uniforms {
    glm::mat4 view_proj;
    glm::mat4 model;
    glm::mat4 normal_mat;
    glm::vec4 tint;
    glm::vec4 eye_lit;
    glm::vec4 params;
};

SDL_GPUShader* LoadShader(SDL_GPUDevice* dev, bool vertex) {
    SDL_GPUShaderCreateInfo info{};
    info.stage = vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT;
    info.num_uniform_buffers = vertex ? 1 : 0;
    info.num_samplers = vertex ? 0 : 1;
    const SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(dev);
    if (formats & SDL_GPU_SHADERFORMAT_MSL) {
        info.format = SDL_GPU_SHADERFORMAT_MSL;
        info.code = reinterpret_cast<const Uint8*>(shaders::kSceneMsl);
        info.code_size = std::strlen(shaders::kSceneMsl);
        info.entrypoint = vertex ? "scene_vs" : "scene_fs";
    } else if (formats & SDL_GPU_SHADERFORMAT_SPIRV) {
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        info.code = reinterpret_cast<const Uint8*>(vertex ? shaders::kSceneSpv_vert : shaders::kSceneSpv_frag);
        info.code_size = vertex ? sizeof(shaders::kSceneSpv_vert) : sizeof(shaders::kSceneSpv_frag);
        info.entrypoint = "main";
    } else {
        SDL_Log("3D view disabled: the GPU backend accepts neither MSL nor SPIR-V");
        return nullptr;
    }
    SDL_GPUShader* shader = SDL_CreateGPUShader(dev, &info);
    if (!shader) SDL_Log("Shader creation failed: %s", SDL_GetError());
    return shader;
}

}  // namespace

SceneRenderer::SceneRenderer(SDL_GPUDevice* device) : device_(device) {
    if (!device_) return;
    if (SDL_GPUTextureSupportsSampleCount(device_, kColorFormat, SDL_GPU_SAMPLECOUNT_4)) {
        samples_ = SDL_GPU_SAMPLECOUNT_4;
    }
    if (!SDL_GPUTextureSupportsFormat(device_, depth_format_, SDL_GPU_TEXTURETYPE_2D,
                                      SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
        depth_format_ = SDL_GPU_TEXTUREFORMAT_D24_UNORM;
    }
    SDL_GPUSamplerCreateInfo si{};
    si.min_filter = si.mag_filter = SDL_GPU_FILTER_LINEAR;
    sampler_ = SDL_CreateGPUSampler(device_, &si);
    si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    si.max_lod = 32.0f;
    surface_sampler_ = SDL_CreateGPUSampler(device_, &si);
    const uint8_t white[4] = {255, 255, 255, 255};
    white_ = CreateTexture(white, 1, 1);
    CreatePipelines();
}

SceneRenderer::~SceneRenderer() {
    if (!device_) return;
    SDL_WaitForGPUIdle(device_);
    for (MeshId id = 1; id <= static_cast<MeshId>(meshes_.size()); ++id) Release(id);
    for (TextureId id = 1; id <= static_cast<TextureId>(textures_.size()); ++id) ReleaseTexture(id);
    if (white_) SDL_ReleaseGPUTexture(device_, white_);
    for (View& view : views_) ReleaseTargets(view);
    for (auto* p : {solid_pipe_, translucent_pipe_, line_pipe_, overlay_pipe_}) {
        if (p) SDL_ReleaseGPUGraphicsPipeline(device_, p);
    }
    if (sampler_) SDL_ReleaseGPUSampler(device_, sampler_);
    if (surface_sampler_) SDL_ReleaseGPUSampler(device_, surface_sampler_);
}

void SceneRenderer::CreatePipelines() {
    SDL_GPUShader* vs = LoadShader(device_, true);
    SDL_GPUShader* fs = LoadShader(device_, false);
    if (vs && fs) {
        SDL_GPUVertexBufferDescription vb{};
        vb.pitch = sizeof(Vertex);
        const SDL_GPUVertexAttribute attrs[] = {
            {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, pos)},
            {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, normal)},
            {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(Vertex, rgba)},
            {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, uv)},
        };
        const auto make = [&](SDL_GPUPrimitiveType prim, bool blend, bool depth_test, bool depth_write) {
            SDL_GPUColorTargetDescription ct{};
            ct.format = kColorFormat;
            ct.blend_state.enable_blend = blend;
            ct.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            ct.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            ct.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            ct.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            ct.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            ct.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;

            SDL_GPUGraphicsPipelineCreateInfo pi{};
            pi.vertex_shader = vs;
            pi.fragment_shader = fs;
            pi.vertex_input_state.vertex_buffer_descriptions = &vb;
            pi.vertex_input_state.num_vertex_buffers = 1;
            pi.vertex_input_state.vertex_attributes = attrs;
            pi.vertex_input_state.num_vertex_attributes = 4;
            pi.primitive_type = prim;
            pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            pi.multisample_state.sample_count = samples_;
            pi.depth_stencil_state.enable_depth_test = depth_test;
            pi.depth_stencil_state.enable_depth_write = depth_write;
            pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
            pi.target_info.color_target_descriptions = &ct;
            pi.target_info.num_color_targets = 1;
            pi.target_info.has_depth_stencil_target = true;
            pi.target_info.depth_stencil_format = depth_format_;
            SDL_GPUGraphicsPipeline* p = SDL_CreateGPUGraphicsPipeline(device_, &pi);
            if (!p) SDL_Log("Pipeline creation failed: %s", SDL_GetError());
            return p;
        };
        solid_pipe_ = make(SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, false, true, true);
        translucent_pipe_ = make(SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, true, true, false);
        line_pipe_ = make(SDL_GPU_PRIMITIVETYPE_LINELIST, true, true, false);
        overlay_pipe_ = make(SDL_GPU_PRIMITIVETYPE_LINELIST, true, false, false);
    }
    if (vs) SDL_ReleaseGPUShader(device_, vs);
    if (fs) SDL_ReleaseGPUShader(device_, fs);
}

void SceneRenderer::ReleaseTargets(View& view) {
    for (auto** t : {&view.color, &view.resolve, &view.depth}) {
        if (*t) SDL_ReleaseGPUTexture(device_, *t);
        *t = nullptr;
    }
}

void SceneRenderer::CreateTargets(View& view, Uint32 w, Uint32 h) {
    ReleaseTargets(view);
    view.width = w;
    view.height = h;
    const auto make = [&](SDL_GPUTextureFormat fmt, SDL_GPUTextureUsageFlags usage, SDL_GPUSampleCount samples) {
        SDL_GPUTextureCreateInfo ti{};
        ti.type = SDL_GPU_TEXTURETYPE_2D;
        ti.format = fmt;
        ti.usage = usage;
        ti.width = w;
        ti.height = h;
        ti.layer_count_or_depth = 1;
        ti.num_levels = 1;
        ti.sample_count = samples;
        return SDL_CreateGPUTexture(device_, &ti);
    };
    view.resolve = make(kColorFormat, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER, SDL_GPU_SAMPLECOUNT_1);
    if (samples_ != SDL_GPU_SAMPLECOUNT_1) view.color = make(kColorFormat, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, samples_);
    view.depth = make(depth_format_, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, samples_);
    view.binding = {view.resolve, sampler_};
}

SDL_GPUBuffer* SceneRenderer::UploadBuffer(SDL_GPUBufferUsageFlags usage, const void* data, size_t bytes) {
    SDL_GPUBufferCreateInfo bi{};
    bi.usage = usage;
    bi.size = static_cast<Uint32>(bytes);
    SDL_GPUBuffer* buf = SDL_CreateGPUBuffer(device_, &bi);
    SDL_GPUTransferBufferCreateInfo ti{};
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    ti.size = bi.size;
    SDL_GPUTransferBuffer* staging = SDL_CreateGPUTransferBuffer(device_, &ti);
    void* mapped = staging ? SDL_MapGPUTransferBuffer(device_, staging, false) : nullptr;
    if (buf && mapped) {
        std::memcpy(mapped, data, bytes);
        SDL_UnmapGPUTransferBuffer(device_, staging);
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
        SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
        const SDL_GPUTransferBufferLocation src{staging, 0};
        const SDL_GPUBufferRegion dst{buf, 0, bi.size};
        SDL_UploadToGPUBuffer(pass, &src, &dst, false);
        SDL_EndGPUCopyPass(pass);
        SDL_SubmitGPUCommandBuffer(cmd);
    }
    if (staging) SDL_ReleaseGPUTransferBuffer(device_, staging);
    return buf;
}

MeshId SceneRenderer::Upload(const MeshData& mesh) {
    GpuMesh g;
    if (device_ && !mesh.indices.empty()) {
        g.vertices = UploadBuffer(SDL_GPU_BUFFERUSAGE_VERTEX, mesh.vertices.data(), mesh.vertices.size() * sizeof(Vertex));
        g.indices = UploadBuffer(SDL_GPU_BUFFERUSAGE_INDEX, mesh.indices.data(), mesh.indices.size() * sizeof(uint32_t));
        g.count = static_cast<Uint32>(mesh.indices.size());
    }
    meshes_.push_back(g);
    return static_cast<MeshId>(meshes_.size());
}

MeshId SceneRenderer::UploadLines(std::span<const Vertex> ends) {
    GpuMesh g;
    if (device_ && !ends.empty()) {
        g.vertices = UploadBuffer(SDL_GPU_BUFFERUSAGE_VERTEX, ends.data(), ends.size_bytes());
        g.count = static_cast<Uint32>(ends.size());
    }
    meshes_.push_back(g);
    return static_cast<MeshId>(meshes_.size());
}

void SceneRenderer::Release(MeshId id) {
    if (id <= 0 || id > static_cast<MeshId>(meshes_.size())) return;
    GpuMesh& g = meshes_[static_cast<size_t>(id - 1)];
    if (g.vertices) SDL_ReleaseGPUBuffer(device_, g.vertices);
    if (g.indices) SDL_ReleaseGPUBuffer(device_, g.indices);
    g = {};
}

SDL_GPUTexture* SceneRenderer::CreateTexture(const uint8_t* rgba, Uint32 w, Uint32 h) {
    SDL_GPUTextureCreateInfo ti{};
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = kColorFormat;
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;  // a target, to build mipmaps
    ti.width = w;
    ti.height = h;
    ti.layer_count_or_depth = 1;
    ti.num_levels = static_cast<Uint32>(std::bit_width(std::max(w, h)));
    ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture* tex = SDL_CreateGPUTexture(device_, &ti);
    SDL_GPUTransferBufferCreateInfo bi{};
    bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    bi.size = w * h * 4;
    SDL_GPUTransferBuffer* staging = SDL_CreateGPUTransferBuffer(device_, &bi);
    void* mapped = staging ? SDL_MapGPUTransferBuffer(device_, staging, false) : nullptr;
    if (tex && mapped) {
        std::memcpy(mapped, rgba, bi.size);
        SDL_UnmapGPUTransferBuffer(device_, staging);
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
        SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo src{};
        src.transfer_buffer = staging;
        SDL_GPUTextureRegion dst{};
        dst.texture = tex;
        dst.w = w;
        dst.h = h;
        dst.d = 1;
        SDL_UploadToGPUTexture(pass, &src, &dst, false);
        SDL_EndGPUCopyPass(pass);
        if (ti.num_levels > 1) SDL_GenerateMipmapsForGPUTexture(cmd, tex);
        SDL_SubmitGPUCommandBuffer(cmd);
    }
    if (staging) SDL_ReleaseGPUTransferBuffer(device_, staging);
    return tex;
}

TextureId SceneRenderer::UploadTexture(const uint8_t* rgba, int width, int height) {
    textures_.push_back(device_ && width > 0 && height > 0
                            ? CreateTexture(rgba, static_cast<Uint32>(width), static_cast<Uint32>(height)) : nullptr);
    return static_cast<TextureId>(textures_.size());
}

void SceneRenderer::ReleaseTexture(TextureId id) {
    if (id <= 0 || id > static_cast<TextureId>(textures_.size())) return;
    auto& tex = textures_[static_cast<size_t>(id - 1)];
    if (tex) SDL_ReleaseGPUTexture(device_, tex);
    tex = nullptr;
}

void SceneRenderer::Begin(int width_px, int height_px, const glm::mat4& view_proj, const glm::vec3& eye, int view) {
    view_ = &views_[static_cast<size_t>(std::clamp(view, 0, kMaxViews - 1))];
    view_->solid.clear();
    view_->translucent.clear();
    view_->line_meshes.clear();
    view_->lines.clear();
    view_->overlay_lines.clear();
    view_->view_proj = view_proj;
    view_->eye = eye;
    view_->queued = true;
    const auto w = static_cast<Uint32>(std::clamp(width_px, 1, 8192));
    const auto h = static_cast<Uint32>(std::clamp(height_px, 1, 8192));
    if (device_ && (w != view_->width || h != view_->height)) CreateTargets(*view_, w, h);
}

void SceneRenderer::Mesh(MeshId mesh, const glm::mat4& model, const glm::vec4& color, TextureId texture, float alpha_cutoff) {
    if (mesh > 0) view_->solid.push_back({mesh, model, color, texture, alpha_cutoff});
}

void SceneRenderer::Translucent(MeshId mesh, const glm::mat4& model, const glm::vec4& color) {
    if (mesh > 0) view_->translucent.push_back({mesh, model, color});
}

void SceneRenderer::Line(const glm::vec3& a, const glm::vec3& b, const glm::vec4& color, bool on_top) {
    Line(a, b, color, color, on_top);
}

void SceneRenderer::Line(const glm::vec3& a, const glm::vec3& b, const glm::vec4& ca, const glm::vec4& cb, bool on_top) {
    auto& out = on_top ? view_->overlay_lines : view_->lines;
    out.push_back({a, {0, 0, 1}, PackRgba(ca)});
    out.push_back({b, {0, 0, 1}, PackRgba(cb)});
}

void SceneRenderer::Render(SDL_GPUCommandBuffer* cmd) {
    if (!device_ || !solid_pipe_ || !translucent_pipe_ || !line_pipe_ || !overlay_pipe_ || !white_ || !surface_sampler_) return;
    for (View& view : views_) {
        if (std::exchange(view.queued, false) && view.resolve && view.depth) RenderView(cmd, view);
    }
}

void SceneRenderer::RenderView(SDL_GPUCommandBuffer* cmd, View& view) {
    std::vector<Vertex> all_lines = view.lines;
    all_lines.insert(all_lines.end(), view.overlay_lines.begin(), view.overlay_lines.end());
    SDL_GPUBuffer* line_buf = all_lines.empty()
        ? nullptr
        : UploadBuffer(SDL_GPU_BUFFERUSAGE_VERTEX, all_lines.data(), all_lines.size() * sizeof(Vertex));

    SDL_GPUColorTargetInfo ct{};
    ct.clear_color = {0.1255f, 0.149f, 0.188f, 1.0f};  // #202630
    ct.load_op = SDL_GPU_LOADOP_CLEAR;
    if (view.color) {
        ct.texture = view.color;
        ct.resolve_texture = view.resolve;
        ct.store_op = SDL_GPU_STOREOP_RESOLVE;
    } else {
        ct.texture = view.resolve;
        ct.store_op = SDL_GPU_STOREOP_STORE;
    }
    SDL_GPUDepthStencilTargetInfo dt{};
    dt.texture = view.depth;
    dt.clear_depth = 1.0f;
    dt.load_op = SDL_GPU_LOADOP_CLEAR;
    dt.store_op = SDL_GPU_STOREOP_DONT_CARE;
    dt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;

    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &ct, 1, &dt);
    const auto push = [&](const glm::mat4& model, const glm::vec4& tint, bool lit, TextureId texture, float alpha_cutoff) {
        Uniforms u;
        u.view_proj = view.view_proj;
        u.model = model;
        u.normal_mat = glm::transpose(glm::inverse(model));
        u.tint = tint;
        u.eye_lit = glm::vec4(view.eye, lit ? 1.0f : 0.0f);
        u.params = glm::vec4(alpha_cutoff, 0, 0, 0);
        SDL_PushGPUVertexUniformData(cmd, 0, &u, sizeof(u));
        SDL_GPUTexture* tex = texture > 0 ? textures_[static_cast<size_t>(texture - 1)] : nullptr;
        const SDL_GPUTextureSamplerBinding ts{tex ? tex : white_, surface_sampler_};
        SDL_BindGPUFragmentSamplers(pass, 0, &ts, 1);
    };
    const auto draw = [&](const std::vector<DrawCall>& calls) {
        for (const auto& c : calls) {
            const GpuMesh& g = meshes_[static_cast<size_t>(c.mesh - 1)];
            if (!g.vertices || !g.indices) continue;
            push(c.model, c.color, true, c.texture, c.alpha_cutoff);
            const SDL_GPUBufferBinding vb{g.vertices, 0}, ib{g.indices, 0};
            SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
            SDL_BindGPUIndexBuffer(pass, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            SDL_DrawGPUIndexedPrimitives(pass, g.count, 1, 0, 0, 0);
        }
    };
    const auto draw_lines = [&](SDL_GPUGraphicsPipeline* pipe, size_t first, size_t count) {
        if (!line_buf || count == 0) return;
        SDL_BindGPUGraphicsPipeline(pass, pipe);
        push(glm::mat4(1.0f), glm::vec4(1.0f), false, 0, 0);
        const SDL_GPUBufferBinding vb{line_buf, 0};
        SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
        SDL_DrawGPUPrimitives(pass, static_cast<Uint32>(count), 1, static_cast<Uint32>(first), 0);
    };

    SDL_BindGPUGraphicsPipeline(pass, solid_pipe_);
    draw(view.solid);
    SDL_BindGPUGraphicsPipeline(pass, line_pipe_);
    for (const MeshId id : view.line_meshes) {
        const GpuMesh& g = meshes_[static_cast<size_t>(id - 1)];
        if (!g.vertices) continue;
        push(glm::mat4(1.0f), glm::vec4(1.0f), false, 0, 0);
        const SDL_GPUBufferBinding vb{g.vertices, 0};
        SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
        SDL_DrawGPUPrimitives(pass, g.count, 1, 0, 0);
    }
    draw_lines(line_pipe_, 0, view.lines.size());
    SDL_BindGPUGraphicsPipeline(pass, translucent_pipe_);
    draw(view.translucent);
    draw_lines(overlay_pipe_, view.lines.size(), view.overlay_lines.size());
    SDL_EndGPURenderPass(pass);
    if (line_buf) SDL_ReleaseGPUBuffer(device_, line_buf);
}

}  // namespace boron::studio
