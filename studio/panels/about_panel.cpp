#include "studio/panels/about_panel.h"

#include "core/scene_compiler.h"
#include "core/text.h"
#include "studio/ui/components.h"

#include <cmath>
#include <string>

namespace boron::studio {

using namespace ui;
using core::Word;

void RenderAbout(bool* open, const core::BuildInfo& info) {
    if (!*open) return;
    constexpr float kWidth = 380.0f, kLogo = 72.0f;
    ModalCard("##about", Word("about.title"), open, kWidth, [&] {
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
                  Word("about.license"));
        Gap(tokens::SpaceSm);
        PropertyValue(Word("about.system"), info.platform);
        PropertyValue(Word("field.physics"), "MuJoCo " + std::string(core::PhysicsVersion()));
        PropertyValue(Word("about.learning"), "PyTorch");
        PropertyValue(Word("about.interface"), "SDL, Dear ImGui, Tabler Icons");
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            *open = false;
            ImGui::CloseCurrentPopup();
        }
    });
}

}  // namespace boron::studio
