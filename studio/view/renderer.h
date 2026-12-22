#pragma once

#include "studio/view/mesh.h"

#include <SDL3/SDL_gpu.h>
#include <imgui.h>

#include <vector>

namespace autobot::studio {

using MeshId = int;     // 0 = none
using TextureId = int;  // 0 = plain white

// Draws one 3D view into an offscreen texture. Draw calls are queued during the UI frame and
// submitted by Render() before the UI pass. With a null device every call is a no-op.
class SceneRenderer {
public:
    explicit SceneRenderer(SDL_GPUDevice* device);
    ~SceneRenderer();
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    MeshId Upload(const MeshData& mesh);
    void Release(MeshId id);
    TextureId UploadTexture(const uint8_t* rgba, int width, int height);
    void ReleaseTexture(TextureId id);

    void Begin(int width_px, int height_px, const glm::mat4& view_proj, const glm::vec3& eye);
    void Mesh(MeshId mesh, const glm::mat4& model, const glm::vec4& color, TextureId texture = 0, float alpha_cutoff = 0.0f);
    void Translucent(MeshId mesh, const glm::mat4& model, const glm::vec4& color);
    // `on_top` lines ignore depth.
    void Line(const glm::vec3& a, const glm::vec3& b, const glm::vec4& color, bool on_top = false);
    void Line(const glm::vec3& a, const glm::vec3& b, const glm::vec4& color_a, const glm::vec4& color_b, bool on_top);

    void Render(SDL_GPUCommandBuffer* cmd);

    // For ImGui::Image. Zero until the first Begin() with a device.
    ImTextureID ViewTexture() const { return resolve_ ? reinterpret_cast<ImTextureID>(&binding_) : 0; }
    size_t QueuedDraws() const noexcept { return solid_.size() + translucent_.size(); }

private:
    struct GpuMesh {
        SDL_GPUBuffer* vertices = nullptr;
        SDL_GPUBuffer* indices = nullptr;
        Uint32 index_count = 0;
    };
    struct DrawCall {
        MeshId mesh;
        glm::mat4 model;
        glm::vec4 color;
        TextureId texture = 0;
        float alpha_cutoff = 0.0f;
    };

    void CreatePipelines();
    SDL_GPUTexture* CreateTexture(const uint8_t* rgba, Uint32 w, Uint32 h);
    void CreateTargets(Uint32 w, Uint32 h);
    void ReleaseTargets();
    SDL_GPUBuffer* UploadBuffer(SDL_GPUBufferUsageFlags usage, const void* data, size_t bytes);

    SDL_GPUDevice* device_;
    SDL_GPUGraphicsPipeline* solid_pipe_ = nullptr;
    SDL_GPUGraphicsPipeline* translucent_pipe_ = nullptr;
    SDL_GPUGraphicsPipeline* line_pipe_ = nullptr;
    SDL_GPUGraphicsPipeline* overlay_pipe_ = nullptr;
    SDL_GPUSampler* sampler_ = nullptr;           // for ImGui::Image
    SDL_GPUSampler* surface_sampler_ = nullptr;   // for model textures
    SDL_GPUTexture* white_ = nullptr;
    SDL_GPUTexture* color_ = nullptr;    // multisampled, when supported
    SDL_GPUTexture* resolve_ = nullptr;
    SDL_GPUTexture* depth_ = nullptr;
    SDL_GPUTextureSamplerBinding binding_{};
    SDL_GPUSampleCount samples_ = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTextureFormat depth_format_ = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    Uint32 width_ = 0, height_ = 0;

    std::vector<GpuMesh> meshes_;
    std::vector<SDL_GPUTexture*> textures_;
    glm::mat4 view_proj_{1.0f};
    glm::vec3 eye_{0.0f};
    std::vector<DrawCall> solid_, translucent_;
    std::vector<Vertex> lines_, overlay_lines_;
    bool queued_ = false;
};

}  // namespace autobot::studio
