#include "studio/ui/theme.h"

#include <imgui.h>

#include <algorithm>

namespace autobot::studio::ui {

namespace {
ChromeConfig g_chrome_config{};
}  // namespace

ChromeConfig& GetChromeConfig() noexcept {
    return g_chrome_config;
}

void SetChromeConfig(const ChromeConfig& cfg) noexcept {
    g_chrome_config.ue4_bevel_enabled = cfg.ue4_bevel_enabled;
    if (cfg.button_font_weight <= 450) {
        g_chrome_config.button_font_weight = 400;
    } else if (cfg.button_font_weight <= 550) {
        g_chrome_config.button_font_weight = 500;
    } else if (cfg.button_font_weight <= 650) {
        g_chrome_config.button_font_weight = 600;
    } else {
        g_chrome_config.button_font_weight = 700;
    }
}

void ApplySlateTheme(float layout_scale) {
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();

    // Matches CSS box model in docs/design/studio-ui-project.html (lines 77-105, 340-423)
    style.WindowPadding        = ImVec2(tokens::SpaceMd, tokens::SpaceMd);
    style.FramePadding         = ImVec2(7.0f, 4.0f);   // .input padding: 4px 7px
    style.CellPadding          = ImVec2(6.0f, 4.0f);
    style.ItemSpacing          = ImVec2(8.0f, 6.0f);
    style.ItemInnerSpacing     = ImVec2(5.0f, 4.0f);
    style.IndentSpacing        = 14.0f;
    style.ScrollbarSize        = tokens::ScrollbarWidth;
    style.GrabMinSize          = 11.0f;                // range slider thumb 11x11

    style.WindowBorderSize     = 1.0f;
    style.ChildBorderSize      = 1.0f;
    style.PopupBorderSize      = 1.0f;
    style.FrameBorderSize      = 1.0f;
    style.TabBorderSize        = 1.0f;
    style.DockingSeparatorSize = 1.0f;

    style.WindowRounding       = tokens::RadiusMd;
    style.ChildRounding        = tokens::RadiusSm;
    style.FrameRounding        = tokens::RadiusSm;     // 3px radius on buttons/inputs/chips
    style.PopupRounding        = tokens::RadiusLg;     // 5px radius on modals/popups
    style.ScrollbarRounding    = tokens::RadiusSm;
    style.GrabRounding         = tokens::RadiusXs;     // 2px radius on slider thumb
    style.TabRounding          = tokens::RadiusSm;
    style.DisabledAlpha        = tokens::DisabledAlpha; // .btn:disabled opacity: 0.45

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]                  = tokens::TextPrimary;
    c[ImGuiCol_TextDisabled]          = tokens::TextDisabled;
    c[ImGuiCol_WindowBg]              = tokens::BgPanel;
    c[ImGuiCol_ChildBg]               = tokens::BgVoid;
    c[ImGuiCol_PopupBg]               = tokens::BgPanel;
    c[ImGuiCol_Border]                = tokens::Border;
    c[ImGuiCol_BorderShadow]          = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);

    c[ImGuiCol_FrameBg]               = tokens::BgElevated;
    c[ImGuiCol_FrameBgHovered]        = tokens::BgHover;
    c[ImGuiCol_FrameBgActive]         = tokens::BgHover;

    c[ImGuiCol_TitleBg]               = tokens::BgVoid;
    c[ImGuiCol_TitleBgActive]         = tokens::BgVoid;
    c[ImGuiCol_TitleBgCollapsed]      = tokens::BgVoid;
    c[ImGuiCol_MenuBarBg]             = tokens::BgVoid;

    c[ImGuiCol_ScrollbarBg]           = tokens::BgVoid;
    c[ImGuiCol_ScrollbarGrab]         = tokens::Border;
    c[ImGuiCol_ScrollbarGrabHovered]  = tokens::GridMajor;
    c[ImGuiCol_ScrollbarGrabActive]   = tokens::Accent;

    c[ImGuiCol_CheckMark]             = tokens::Accent;
    c[ImGuiCol_SliderGrab]            = tokens::Accent;
    c[ImGuiCol_SliderGrabActive]      = tokens::AccentHover;

    c[ImGuiCol_Button]                = tokens::BgElevated;
    c[ImGuiCol_ButtonHovered]         = tokens::BgHover;
    c[ImGuiCol_ButtonActive]          = tokens::AccentPressed;

    c[ImGuiCol_Header]                = tokens::BgElevated;
    c[ImGuiCol_HeaderHovered]         = tokens::BgHover;
    c[ImGuiCol_HeaderActive]          = tokens::TreeSelectedBg;

    c[ImGuiCol_Separator]             = tokens::Border;
    c[ImGuiCol_SeparatorHovered]      = tokens::Accent;
    c[ImGuiCol_SeparatorActive]       = tokens::AccentHover;

    c[ImGuiCol_ResizeGrip]            = WithAlpha(tokens::Accent, 0.20f);
    c[ImGuiCol_ResizeGripHovered]     = WithAlpha(tokens::Accent, 0.65f);
    c[ImGuiCol_ResizeGripActive]      = tokens::Accent;

    c[ImGuiCol_Tab]                   = tokens::BgVoid;
    c[ImGuiCol_TabHovered]            = tokens::BgHover;
    c[ImGuiCol_TabSelected]           = tokens::BgElevated;
    c[ImGuiCol_TabSelectedOverline]   = tokens::Accent;
    c[ImGuiCol_TabDimmed]             = tokens::BgVoid;
    c[ImGuiCol_TabDimmedSelected]     = tokens::BgPanel;

    c[ImGuiCol_DockingPreview]        = WithAlpha(tokens::Accent, 0.50f);
    c[ImGuiCol_DockingEmptyBg]        = tokens::BgVoid;

    c[ImGuiCol_TableHeaderBg]         = tokens::BgVoid;
    c[ImGuiCol_TableBorderStrong]     = tokens::Border;
    c[ImGuiCol_TableBorderLight]      = tokens::GridMinor;
    c[ImGuiCol_TableRowBg]            = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_TableRowBgAlt]         = ImVec4(1.0f, 1.0f, 1.0f, 0.02f);

    c[ImGuiCol_TextSelectedBg]        = WithAlpha(tokens::Accent, 0.32f);
    c[ImGuiCol_NavCursor]             = tokens::Accent;
    c[ImGuiCol_ModalWindowDimBg]      = tokens::ModalBackdropBg;

    if (layout_scale > 1.0f) {
        style.ScaleAllSizes(std::clamp(layout_scale, 1.0f, 3.0f));
    }
}

}  // namespace autobot::studio::ui
