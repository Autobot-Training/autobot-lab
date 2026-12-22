#include "studio/ui/theme.h"
#include "studio/ui/tokens.h"

#include <doctest/doctest.h>
#include <imgui.h>

#include <cmath>
#include <string>

namespace {

// Relative luminance helper for WCAG legibility sanity checks
float RelativeLuminance(const ImVec4& c) {
    auto lin = [](float v) {
        return (v <= 0.03928f) ? (v / 12.92f) : std::pow((v + 0.055f) / 1.055f, 2.4f);
    };
    return 0.2126f * lin(c.x) + 0.7152f * lin(c.y) + 0.0722f * lin(c.z);
}

float ContrastRatio(const ImVec4& fg, const ImVec4& bg) {
    const float l1 = RelativeLuminance(fg);
    const float l2 = RelativeLuminance(bg);
    const float lighter = std::max(l1, l2);
    const float darker = std::min(l1, l2);
    return (lighter + 0.05f) / (darker + 0.05f);
}

}  // namespace

TEST_CASE("Design tokens match docs/design/studio-ui-project.html hex palette verbatim") {
    using namespace autobot::studio::ui;

    SUBCASE("All 36 Frame-7 token swatches round-trip to exact uppercase #HEX") {
        CHECK(kDesignTokenSwatches.size() == 36);
        for (const auto& swatch : kDesignTokenSwatches) {
            INFO("Section: " << swatch.section << " | Role: " << swatch.role);
            CHECK(ColorToHexString(swatch.color) == std::string(swatch.hex));
            CHECK(swatch.color.w == doctest::Approx(1.0f));
        }
    }

    SUBCASE("Key CSS :root variables match exact RGB channels") {
        CHECK(ColorToHexString(tokens::BgProto)       == "#0D1014");
        CHECK(ColorToHexString(tokens::BgVoid)        == "#13161B");
        CHECK(ColorToHexString(tokens::BgPanel)       == "#1B1F27");
        CHECK(ColorToHexString(tokens::BgViewport)    == "#202630");
        CHECK(ColorToHexString(tokens::BgElevated)    == "#232933");
        CHECK(ColorToHexString(tokens::BgHover)       == "#2F3744");
        CHECK(ColorToHexString(tokens::Border)        == "#323A47");
        CHECK(ColorToHexString(tokens::Accent)        == "#3B8EEA");
        CHECK(ColorToHexString(tokens::Success)       == "#2EC486");
        CHECK(ColorToHexString(tokens::Warning)       == "#F0A830");
        CHECK(ColorToHexString(tokens::Danger)        == "#E55353");
        CHECK(ColorToHexString(tokens::NodeInputsPin) == "#38B6CC");
        CHECK(ColorToHexString(tokens::NodeCustomHdr) == "#7A4BB8");
        CHECK(ColorToHexString(tokens::NodeEnginePin) == "#EB824B");

        CHECK(tokens::WindStreak.w    == doctest::Approx(0.40f));
        CHECK(tokens::SensorRay.w     == doctest::Approx(0.35f));
        CHECK(tokens::GroupNormalBg.w == doctest::Approx(0.08f));
        CHECK(tokens::GroupFrozenBg.w == doctest::Approx(0.14f));
        CHECK(tokens::CodeErrorFill.w == doctest::Approx(0.25f));
    }

    SUBCASE("Dark-theme surface hierarchy & WCAG text contrast invariants hold") {
        CHECK(RelativeLuminance(tokens::BgProto)  < RelativeLuminance(tokens::BgVoid));
        CHECK(RelativeLuminance(tokens::BgVoid)   < RelativeLuminance(tokens::BgPanel));
        CHECK(RelativeLuminance(tokens::BgPanel)  < RelativeLuminance(tokens::BgElevated));
        CHECK(RelativeLuminance(tokens::BgElevated) < RelativeLuminance(tokens::BgHover));

        CHECK(RelativeLuminance(tokens::TextDisabled)  < RelativeLuminance(tokens::TextSecondary));
        CHECK(RelativeLuminance(tokens::TextSecondary) < RelativeLuminance(tokens::TextPrimary));

        // Primary text on void/panel surfaces exceeds WCAG AAA (> 7.0:1)
        CHECK(ContrastRatio(tokens::TextPrimary, tokens::BgVoid)  > 11.0f);
        CHECK(ContrastRatio(tokens::TextPrimary, tokens::BgPanel) > 10.0f);
        // Secondary text exceeds WCAG AA (> 4.5:1)
        CHECK(ContrastRatio(tokens::TextSecondary, tokens::BgVoid) > 5.0f);
    }

    SUBCASE("Chip and Blueprint Node category palettes are distinct and valid") {
        const auto blue_chip   = GetChipColors(ChipTone::Blue);
        const auto teal_chip   = GetChipColors(ChipTone::Teal);
        const auto purple_chip = GetChipColors(ChipTone::Purple);
        const auto orange_chip = GetChipColors(ChipTone::Orange);

        CHECK(ColorToHexString(blue_chip.border)   == "#3B8EEA");
        CHECK(ColorToHexString(teal_chip.text)     == "#38B6CC");
        CHECK(ColorToHexString(purple_chip.text)   == "#B082F0");
        CHECK(ColorToHexString(orange_chip.text)   == "#EB824B");

        CHECK(ColorToHexString(GetNodeCategoryColors(NodeCategory::Inputs).header)        == "#1F7A8C");
        CHECK(ColorToHexString(GetNodeCategoryColors(NodeCategory::CoreLayers).header)    == "#2E5FA8");
        CHECK(ColorToHexString(GetNodeCategoryColors(NodeCategory::Activations).header)   == "#2D7D5B");
        CHECK(ColorToHexString(GetNodeCategoryColors(NodeCategory::Custom).header)        == "#7A4BB8");
        CHECK(ColorToHexString(GetNodeCategoryColors(NodeCategory::EngineOutputs).header) == "#B85A2B");
    }
}

TEST_CASE("ApplySlateTheme and ChromeConfig enforce HTML CSS metrics") {
    using namespace autobot::studio::ui;

    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);

    ApplySlateTheme();
    const ImGuiStyle& s = ImGui::GetStyle();

    CHECK(s.FrameRounding     == doctest::Approx(tokens::RadiusSm));
    CHECK(s.GrabRounding      == doctest::Approx(tokens::RadiusXs));
    CHECK(s.PopupRounding     == doctest::Approx(tokens::RadiusLg));
    CHECK(s.ScrollbarSize     == doctest::Approx(tokens::ScrollbarWidth));
    CHECK(s.DisabledAlpha     == doctest::Approx(tokens::DisabledAlpha));
    CHECK(s.FrameBorderSize   == doctest::Approx(1.0f));
    CHECK(ColorToHexString(s.Colors[ImGuiCol_WindowBg]) == "#1B1F27");
    CHECK(ColorToHexString(s.Colors[ImGuiCol_ChildBg])  == "#13161B");
    CHECK(ColorToHexString(s.Colors[ImGuiCol_Border])   == "#323A47");

    // Chrome weight quantization (400 / 500 / 600 / 700)
    SetChromeConfig({.ue4_bevel_enabled = false, .button_font_weight = 420});
    CHECK(!GetChromeConfig().ue4_bevel_enabled);
    CHECK(GetChromeConfig().button_font_weight == 400);

    SetChromeConfig({.ue4_bevel_enabled = true, .button_font_weight = 700});
    CHECK(GetChromeConfig().ue4_bevel_enabled);
    CHECK(GetChromeConfig().button_font_weight == 700);

    SetChromeConfig({.ue4_bevel_enabled = true, .button_font_weight = 600});
    ImGui::DestroyContext(ctx);
}
