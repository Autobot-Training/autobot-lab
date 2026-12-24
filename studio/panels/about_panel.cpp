#include "studio/panels/about_panel.h"

#include "core/scene_compiler.h"
#include "studio/ui/components.h"

#include <cmath>
#include <string>

namespace boron::studio {

using namespace ui;

void RenderAbout(bool* open, const core::BuildInfo& info) {
    if (!*open) return;
    constexpr float kWidth = 380.0f, kLogo = 72.0f;
    ModalCard("##about", "About Boron", open, kWidth, [&] {
        const auto center = [](float w) { ImGui::SetCursorPosX(std::floor((ImGui::GetWindowWidth() - w) * 0.5f)); };
        Gap(tokens::SpaceSm);
        center(kLogo);
        AppLogo(kLogo);
        Gap(tokens::SpaceSm);
        const std::string version = "Boron v" + std::string(info.version);
        center(MeasureText(TextVariant::HeadingSm, version).x);
        Text(TextVariant::HeadingSm, version);
        Gap(tokens::SpaceSm);
        Paragraph(TextVariant::Label, TextTone::Secondary,
                  "Copyright (C) 2026 Ozan Honamlioglu. Free software under the GNU General Public License, version 3 or later. It comes without any warranty.");
        Gap(tokens::SpaceSm);
        PropertyValue("System", info.platform);
        PropertyValue("Physics", "MuJoCo " + std::string(core::PhysicsVersion()));
        PropertyValue("Learning", "PyTorch");
        PropertyValue("Interface", "SDL, Dear ImGui, Tabler Icons");
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            *open = false;
            ImGui::CloseCurrentPopup();
        }
    });
}

}  // namespace boron::studio
