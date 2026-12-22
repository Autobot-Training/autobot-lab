#include "studio/panels/model_panel.h"

#include "core/scene_ops.h"

#include <array>
#include <cstdio>
#include <filesystem>

namespace autobot::studio {

using namespace ui;

namespace {
constexpr std::array<float, 3> kUnits = {1.0f, 0.01f, 0.001f};
constexpr size_t kMaxAutoSplit = 32;
}  // namespace

void AddModelDialog::Open(Editor& ed, std::string relpath, std::shared_ptr<const GlbModel> model, const core::Vec3& ground_pos) {
    relpath_ = std::move(relpath);
    model_ = std::move(model);
    ground_pos_ = ground_pos;
    open_ = model_ != nullptr;
    if (!open_) return;
    parent_id_ = core::ParentForNew(ed.project, core::EntityKind::Part, ed.selected);
    container_id_ = core::ParentForNew(ed.project, core::EntityKind::Obstacle, ed.selected);
    role = static_cast<int>(ed.project.parts.empty() ? ModelRole::Robot : ModelRole::Part);
    unit = 0;
    split = model_->nodes.size() > 1 && model_->nodes.size() <= kMaxAutoSplit;
}

void AddModelDialog::Confirm(Editor& ed) {
    if (!open_) return;
    AddModelOptions opt;
    opt.role = static_cast<ModelRole>(role);
    opt.unit_scale = kUnits[static_cast<size_t>(unit)];
    opt.split = split;
    opt.parent_id = opt.role == ModelRole::Scenery ? container_id_ : parent_id_;
    opt.ground_pos = ground_pos_;
    ed.selected = AddModel(ed.project, *model_, relpath_, opt);
    ed.project.pending_glb_import = false;
    ed.Changed();
    ed.toast.Show("Added " + std::filesystem::path(relpath_).filename().string());
    open_ = false;
}

void AddModelDialog::Render(Editor& ed) {
    if (!open_) return;
    ModalCard("##add_model", "Add 3D Model", &open_, 460,
        [&] {
            const glm::vec3 size = (model_->hi - model_->lo) * kUnits[static_cast<size_t>(unit)];
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%.3g x %.3g x %.3g m", size.x, size.y, size.z);
            PropertyValue("File", std::filesystem::path(relpath_).filename().string());
            PropertyValue("Contents", std::to_string(model_->nodes.size()) + " meshes, " + std::to_string(model_->triangles) + " triangles");

            static constexpr std::array<const char*, 3> kRoles = {"Robot", "Robot part", "Scenery"};
            PropertySelect("role", "Add as", &role, kRoles, 170);
            static constexpr std::array<const char*, 3> kUnitNames = {"Metres", "Centimetres", "Millimetres"};
            PropertySelect("unit", "Model units", &unit, kUnitNames, 170);
            PropertyValue("Size (L x W x H)", buf);
            const auto kind = static_cast<ModelRole>(role);
            if (kind != ModelRole::Scenery && model_->nodes.size() > 1) PropertyToggle("split", "One part per mesh", &split);

            if (kind == ModelRole::Robot && !ed.project.parts.empty()) {
                Text(TextVariant::Label, TextTone::Warning, "Replaces the current robot. You can undo it.");
            }
            if (kind == ModelRole::Part) {
                const auto parent = core::FindEntity(ed.project, parent_id_);
                Text(TextVariant::Label, TextTone::Secondary, parent ? "Attaches to " + core::EntityName(ed.project, *parent) : "Becomes the robot body");
            }
            if (model_->missing_textures) {
                Text(TextVariant::Label, TextTone::Warning, "Some textures are not inside the file and will not show.");
            }
        },
        [&] {
            if (Button("Add", {.variant = ButtonVariant::Primary})) {
                Confirm(ed);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (Button("Cancel")) {
                open_ = false;
                ImGui::CloseCurrentPopup();
            }
        });
}

}  // namespace autobot::studio
