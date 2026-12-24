#pragma once

#include "studio/view/mesh.h"

#include <SDL3/SDL_gpu.h>
#include <imgui.h>

#include <array>
#include <span>
#include <vector>

namespace boron::studio {

using MeshId = int;     // 0 = none
using TextureId = int;  // 0 = plain white

// Draws 3D views into offscreen textures, all with the same meshes. Draw calls are queued during the UI
// frame and submitted by Render() before the UI pass. With a null device every call is a no-op.
class SceneRenderer {
public:
    static constexpr int kMaxViews = 8;

    explicit SceneRenderer(SDL_GPUDevice* device);
    ~SceneRenderer();
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    MeshId Upload(const MeshData& mesh);
    MeshId UploadLines(std::span<const Vertex> ends);  // two for each line
    void Release(MeshId id);
    TextureId UploadTexture(const uint8_t* rgba, int width, int height);
    void ReleaseTexture(TextureId id);

    // Starts `view`, from 0. What follows is drawn in it, until the next Begin().
    void Begin(int width_px, int height_px, const glm::mat4& view_proj, const glm::vec3& eye, int view = 0);
    void Mesh(MeshId mesh, const glm::mat4& model, const glm::vec4& color, TextureId texture = 0, float alpha_cutoff = 0.0f);
    void Translucent(MeshId mesh, const glm::mat4& model, const glm::vec4& color);
    void Lines(MeshId lines) { if (lines > 0) view_->line_meshes.push_back(lines); }
    // `on_top` lines ignore depth.
    void Line(const glm::vec3& a, const glm::vec3& b, const glm::vec4& color, bool on_top = false);
    void Line(const glm::vec3& a, const glm::vec3& b, const glm::vec4& color_a, const glm::vec4& color_b, bool on_top);

    void Render(SDL_GPUCommandBuffer* cmd);

    // Of the view begun last, for ImGui::Image. Zero without a device.
    ImTextureID ViewTexture() const { return view_->resolve ? reinterpret_cast<ImTextureID>(&view_->binding) : 0; }
    size_t QueuedDraws() const noexcept { return view_->solid.size() + view_->translucent.size(); }

private:
    struct GpuMesh {
        SDL_GPUBuffer* vertices = nullptr;
        SDL_GPUBuffer* indices = nullptr;
        Uint32 count = 0;  // of indices, or of vertices without them
    };
    struct DrawCall {
        MeshId mesh;
        glm::mat4 model;
        glm::vec4 color;
        TextureId texture = 0;
        float alpha_cutoff = 0.0f;
    };
    struct View {
        SDL_GPUTexture* color = nullptr;    // multisampled, when supported
        SDL_GPUTexture* resolve = nullptr;
        SDL_GPUTexture* depth = nullptr;
        SDL_GPUTextureSamplerBinding binding{};
        Uint32 width = 0, height = 0;
        glm::mat4 view_proj{1.0f};
        glm::vec3 eye{0.0f};
        std::vector<DrawCall> solid, translucent;
        std::vector<MeshId> line_meshes;
        std::vector<Vertex> lines, overlay_lines;
        bool queued = false;
    };

    void CreatePipelines();
    SDL_GPUTexture* CreateTexture(const uint8_t* rgba, Uint32 w, Uint32 h);
    void CreateTargets(View& view, Uint32 w, Uint32 h);
    void ReleaseTargets(View& view);
    void RenderView(SDL_GPUCommandBuffer* cmd, View& view);
    SDL_GPUBuffer* UploadBuffer(SDL_GPUBufferUsageFlags usage, const void* data, size_t bytes);

    SDL_GPUDevice* device_;
    SDL_GPUGraphicsPipeline* solid_pipe_ = nullptr;
    SDL_GPUGraphicsPipeline* translucent_pipe_ = nullptr;
    SDL_GPUGraphicsPipeline* line_pipe_ = nullptr;
    SDL_GPUGraphicsPipeline* overlay_pipe_ = nullptr;
    SDL_GPUSampler* sampler_ = nullptr;           // for ImGui::Image
    SDL_GPUSampler* surface_sampler_ = nullptr;   // for model textures
    SDL_GPUTexture* white_ = nullptr;
    SDL_GPUSampleCount samples_ = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTextureFormat depth_format_ = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;

    std::vector<GpuMesh> meshes_;
    std::vector<SDL_GPUTexture*> textures_;
    std::array<View, kMaxViews> views_;
    View* view_ = &views_[0];  // the one being drawn
};

}  // namespace boron::studio
