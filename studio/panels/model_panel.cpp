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

void AddModelDialog::Open(std::string relpath, std::shared_ptr<const GlbModel> model, const AssetPlace& place) {
    relpath_ = std::move(relpath);
    model_ = std::move(model);
    open_ = model_ != nullptr;
    if (!open_) return;
    place_ = place;
    unit = IsStlFile(relpath_) ? 2 : 0;  // a .glb is in metres; CAD tools write .stl in millimetres
    split = model_->nodes.size() > 1 && model_->nodes.size() <= kMaxAutoSplit;
}

void AddModelDialog::Confirm(Editor& ed) {
    if (!open_) return;
    AddModelOptions opt;
    opt.unit_scale = kUnits[static_cast<size_t>(unit)];
    opt.split = split;
    opt.ground_pos = ed.StartPoint(place_);
    const std::string id = AddModel(ed.project, *model_, relpath_, opt);
    ed.Place(id, place_);
    ed.SelectAdded(id, place_.parent);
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

            static constexpr std::array<const char*, 3> kUnitNames = {"Metres", "Centimetres", "Millimetres"};
            PropertySelect("unit", "Model units", &unit, kUnitNames, 170);
            PropertyValue("Size (L x W x H)", buf);
            if (IsStlFile(relpath_)) Text(TextVariant::Label, TextTone::Secondary, "STL files do not store their units. Check that the size is right.");
            if (model_->nodes.size() > 1) PropertyToggle("split", "Keep pieces separate", &split);
            if (const auto parent = core::FindEntity(ed.project, place_.parent)) PropertyValue("Goes into", core::EntityName(ed.project, *parent));
            if (!core::InRobot(ed.project, place_.parent)) {
                Text(TextVariant::Label, TextTone::Secondary, "To make it part of the robot, drag it onto Robot in the Hierarchy.");
            }
            if (model_->missing_textures) {
                Text(TextVariant::Label, TextTone::Warning, "Some colors or textures could not be found and will not show.");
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
