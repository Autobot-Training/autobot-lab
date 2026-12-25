#include "studio/panels/model_panel.h"

#include "core/scene_ops.h"
#include "core/text.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>

namespace boron::studio {

using namespace ui;
using core::Say;
using core::Word;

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
    ed.toast.Show(Say("change.added", {{"name", std::filesystem::path(relpath_).filename().string()}}));
    open_ = false;
}

ModelPlan AddModelDialog::Plan() const {
    if (!model_) return {};
    const glm::vec3 size = (model_->hi - model_->lo) * kUnits[static_cast<size_t>(unit)];
    return {model_->file_bytes, model_->triangles, split ? model_->nodes.size() : 1, model_->smaller_images, std::max({size.x, size.y, size.z})};
}

void AddModelDialog::Render(Editor& ed) {
    if (!open_) return;
    ModalCard("##add_model", Word("model.title"), &open_, 460,
        [&] {
            const ModelPlan plan = Plan();
            const glm::vec3 size = (model_->hi - model_->lo) * kUnits[static_cast<size_t>(unit)];
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%.3g x %.3g x %.3g m", size.x, size.y, size.z);
            PropertyValue(Word("model.file"), std::filesystem::path(relpath_).filename().string());
            PropertyValue(Word("model.contents"), Say("model.contents_value", {{"meshes", model_->nodes.size()}, {"triangles", model_->triangles}}));

            const std::array<const char*, 3> kUnitNames = {Word("model.metres"), Word("model.centimetres"), Word("model.millimetres")};
            PropertySelect("unit", Word("model.units"), &unit, kUnitNames, 170);
            PropertyValue(Word("model.size"), buf);
            if (IsStlFile(relpath_)) Text(TextVariant::Label, TextTone::Secondary, Word("model.stl_units"));
            if (model_->nodes.size() > 1) PropertyToggle("split", Word("model.keep_pieces"), &split);
            if (const auto parent = core::FindEntity(ed.project, place_.parent)) PropertyValue(Word("model.goes_into"), core::EntityName(ed.project, *parent));
            if (!core::InRobot(ed.project, place_.parent)) {
                Text(TextVariant::Label, TextTone::Secondary, Word("model.robot_hint"));
            }
            if (model_->missing_textures) {
                Text(TextVariant::Label, TextTone::Warning, Word("model.colors_missing"));
            }
            for (const auto& warning : CheckModel(plan)) {
                Gap(tokens::SpaceSm);
                if (warning.about == ModelNote::Images) Paragraph(TextVariant::Label, TextTone::Secondary, warning.text);
                else if (warning.about != ModelNote::Pieces) Notice(NoticeTone::Warning, warning.text);
                else if (NoticeButton("##join", NoticeTone::Warning, warning.text, Word("model.join"))) split = false;
            }
        },
        [&] {
            if (Button(Word("common.add"), {.variant = ButtonVariant::Primary})) {
                Confirm(ed);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (Button(Word("common.cancel"))) {
                open_ = false;
                ImGui::CloseCurrentPopup();
            }
        });
}

}  // namespace boron::studio
