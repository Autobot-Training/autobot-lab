#pragma once

#include "core/scene_ops.h"
#include "studio/editor.h"
#include "studio/view/camera.h"
#include "studio/view/renderer.h"

#include <optional>
#include <string>
#include <vector>

namespace autobot::studio {

// World poses to draw. Edit Mode derives them from the project; a simulation supplies its own.
struct ScenePoses {
    std::vector<core::Rigid> parts;
    std::vector<core::Rigid> obstacles;
};
ScenePoses EditPoses(const core::ProjectData& p);

// The 3D view: camera, input and scene drawing.
class Viewport {
public:
    explicit Viewport(SDL_GPUDevice* device);

    // Fills the current ImGui window. Overlay widgets drawn afterwards sit on top.
    void EditFrame(Editor& ed);

    void RenderGpu(SDL_GPUCommandBuffer* cmd) { renderer_.Render(cmd); }

    // Nearest entity under the ray, or empty.
    static std::string Pick(const core::ProjectData& p, const ScenePoses& poses, const Ray& ray);

    OrbitCamera camera;

private:
    void BeginScene(const core::ProjectData& p, uint64_t revision);
    void DrawScene(const core::ProjectData& p, const ScenePoses& poses, const std::string& selected);
    void DrawShape(core::ProxyShape shape, const core::Vec3& half, const glm::mat4& model, const glm::vec4& color, bool translucent = false);
    void WireBox(const glm::mat4& model, const core::Vec3& half, const glm::vec4& color, bool on_top);
    void HandleCamera(bool hovered);
    void HandleDrop(Editor& ed, const std::optional<Ray>& ray);
    void Focus(const core::ProjectData& p, const ScenePoses& poses, const std::string& id);

    SceneRenderer renderer_;
    MeshId box_, sphere_, cylinder_, cone_, terrain_ = 0;
    std::vector<float> terrain_cache_;
    uint64_t terrain_revision_ = 0;
    ImVec2 origin_{}, size_{};
    bool framed_ = false;
    int drag_button_ = -1;
};

}  // namespace autobot::studio
