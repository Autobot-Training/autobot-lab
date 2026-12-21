#pragma once

#include <imgui.h>

#include <algorithm>
#include <filesystem>
#include <span>

namespace autobot::studio {

// Semantic color tokens used across Welcome Hub, UE4 DockSpace, and Blueprint pins
struct ThemeTokens {
    static constexpr ImVec4 BgCanvas       = ImVec4(0.082f, 0.090f, 0.106f, 1.00f);  // #15171B
    static constexpr ImVec4 BgPanel        = ImVec4(0.110f, 0.122f, 0.145f, 1.00f);  // #1C1F25
    static constexpr ImVec4 BgElevated     = ImVec4(0.145f, 0.161f, 0.192f, 1.00f);  // #252931
    static constexpr ImVec4 BgHeader       = ImVec4(0.165f, 0.184f, 0.220f, 1.00f);  // #2A2F38
    static constexpr ImVec4 BorderSubtle   = ImVec4(0.220f, 0.243f, 0.290f, 0.85f);
    static constexpr ImVec4 TextPrimary    = ImVec4(0.925f, 0.937f, 0.957f, 1.00f);
    static constexpr ImVec4 TextMuted      = ImVec4(0.576f, 0.616f, 0.682f, 1.00f);
    static constexpr ImVec4 AccentBlue     = ImVec4(0.208f, 0.518f, 0.961f, 1.00f);  // UE4 / Studio Primary
    static constexpr ImVec4 AccentBlueHov  = ImVec4(0.302f, 0.592f, 0.988f, 1.00f);
    static constexpr ImVec4 AccentBlueAct  = ImVec4(0.149f, 0.431f, 0.851f, 1.00f);
    static constexpr ImVec4 AccentGreen    = ImVec4(0.180f, 0.761f, 0.494f, 1.00f);  // Ready / Scalar pin
    static constexpr ImVec4 AccentAmber    = ImVec4(0.945f, 0.682f, 0.204f, 1.00f);  // Warning / Vec3 pin
    static constexpr ImVec4 AccentCyan     = ImVec4(0.176f, 0.788f, 0.890f, 1.00f);  // Sensor pin
    static constexpr ImVec4 AccentPurple   = ImVec4(0.616f, 0.369f, 0.929f, 1.00f);  // Custom Python override
    static constexpr ImVec4 AccentDanger   = ImVec4(0.910f, 0.298f, 0.325f, 1.00f);  // Error / Crash
};

struct StudioFonts {
    ImFont* ui_regular = nullptr;
    ImFont* ui_heading = nullptr;
    ImFont* mono       = nullptr;
};

inline ImFont* TryLoadFirstAvailableFont(
    ImGuiIO& io,
    std::span<const char* const> candidate_paths,
    float size_px) {
    std::error_code ec;
    for (const char* path : candidate_paths) {
        if (std::filesystem::exists(path, ec) && !ec) {
            ImFontConfig cfg;
            cfg.OversampleH = 2;
            cfg.OversampleV = 2;
            if (ImFont* font = io.Fonts->AddFontFromFileTTF(path, size_px, &cfg)) {
                return font;
            }
        }
    }
    return nullptr;
}

inline StudioFonts ConfigureStudioFonts(float pixel_density = 1.0f) {
    ImGuiIO& io = ImGui::GetIO();
    const float density = std::clamp(pixel_density, 1.0f, 3.0f);

    static constexpr const char* kUiFontCandidates[] = {
#if defined(AUTOBOT_PLATFORM_MACOS)
        "/System/Library/Fonts/SFNS.ttf",
        "/System/Library/Fonts/Helvetica.ttc",
#elif defined(AUTOBOT_PLATFORM_WINDOWS)
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
#else
        "/usr/share/fonts/truetype/inter/Inter-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
#endif
    };

    static constexpr const char* kMonoFontCandidates[] = {
#if defined(AUTOBOT_PLATFORM_MACOS)
        "/System/Library/Fonts/Menlo.ttc",
#elif defined(AUTOBOT_PLATFORM_WINDOWS)
        "C:/Windows/Fonts/consola.ttf",
#else
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
#endif
    };

    StudioFonts fonts{};
    fonts.ui_regular = TryLoadFirstAvailableFont(io, kUiFontCandidates, 14.5f * density);
    if (!fonts.ui_regular) {
        ImFontConfig fallback_cfg;
        fallback_cfg.SizePixels = 14.0f * density;
        fonts.ui_regular = io.Fonts->AddFontDefault(&fallback_cfg);
    }

    fonts.ui_heading = TryLoadFirstAvailableFont(io, kUiFontCandidates, 20.0f * density);
    if (!fonts.ui_heading) {
        fonts.ui_heading = fonts.ui_regular;
    }

    fonts.mono = TryLoadFirstAvailableFont(io, kMonoFontCandidates, 13.5f * density);
    if (!fonts.mono) {
        fonts.mono = fonts.ui_regular;
    }

    io.FontGlobalScale = 1.0f / density;
    return fonts;
}

inline void ApplyStudioTheme() {
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();

    // UE4-inspired crisp geometry & spacing
    style.WindowPadding        = ImVec2(12.0f, 10.0f);
    style.FramePadding         = ImVec2(9.0f, 5.5f);
    style.CellPadding          = ImVec2(8.0f, 5.0f);
    style.ItemSpacing          = ImVec2(8.0f, 6.0f);
    style.ItemInnerSpacing     = ImVec2(6.0f, 4.0f);
    style.IndentSpacing        = 18.0f;
    style.ScrollbarSize        = 12.0f;
    style.GrabMinSize          = 10.0f;

    style.WindowBorderSize     = 1.0f;
    style.ChildBorderSize      = 1.0f;
    style.PopupBorderSize      = 1.0f;
    style.FrameBorderSize      = 1.0f;
    style.TabBorderSize        = 0.0f;
    style.DockingSeparatorSize = 2.0f;

    style.WindowRounding       = 6.0f;
    style.ChildRounding        = 6.0f;
    style.FrameRounding        = 4.0f;
    style.PopupRounding        = 6.0f;
    style.ScrollbarRounding    = 6.0f;
    style.GrabRounding         = 3.0f;
    style.TabRounding          = 4.0f;

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]                  = ThemeTokens::TextPrimary;
    c[ImGuiCol_TextDisabled]          = ThemeTokens::TextMuted;
    c[ImGuiCol_WindowBg]              = ThemeTokens::BgPanel;
    c[ImGuiCol_ChildBg]               = ThemeTokens::BgCanvas;
    c[ImGuiCol_PopupBg]               = ImVec4(0.118f, 0.131f, 0.157f, 0.98f);
    c[ImGuiCol_Border]                = ThemeTokens::BorderSubtle;
    c[ImGuiCol_BorderShadow]          = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);

    c[ImGuiCol_FrameBg]               = ThemeTokens::BgCanvas;
    c[ImGuiCol_FrameBgHovered]        = ThemeTokens::BgElevated;
    c[ImGuiCol_FrameBgActive]         = ImVec4(0.180f, 0.204f, 0.247f, 1.00f);

    c[ImGuiCol_TitleBg]               = ThemeTokens::BgCanvas;
    c[ImGuiCol_TitleBgActive]         = ThemeTokens::BgPanel;
    c[ImGuiCol_TitleBgCollapsed]      = ThemeTokens::BgCanvas;
    c[ImGuiCol_MenuBarBg]             = ThemeTokens::BgCanvas;

    c[ImGuiCol_ScrollbarBg]           = ThemeTokens::BgCanvas;
    c[ImGuiCol_ScrollbarGrab]         = ThemeTokens::BgHeader;
    c[ImGuiCol_ScrollbarGrabHovered]  = ImVec4(0.24f, 0.27f, 0.32f, 1.00f);
    c[ImGuiCol_ScrollbarGrabActive]   = ThemeTokens::AccentBlue;

    c[ImGuiCol_CheckMark]             = ThemeTokens::AccentBlue;
    c[ImGuiCol_SliderGrab]            = ThemeTokens::AccentBlue;
    c[ImGuiCol_SliderGrabActive]      = ThemeTokens::AccentBlueHov;

    c[ImGuiCol_Button]                = ThemeTokens::BgElevated;
    c[ImGuiCol_ButtonHovered]         = ImVec4(0.204f, 0.227f, 0.275f, 1.00f);
    c[ImGuiCol_ButtonActive]          = ThemeTokens::AccentBlueAct;

    c[ImGuiCol_Header]                = ThemeTokens::BgHeader;
    c[ImGuiCol_HeaderHovered]         = ImVec4(0.212f, 0.243f, 0.302f, 1.00f);
    c[ImGuiCol_HeaderActive]          = ThemeTokens::AccentBlueAct;

    c[ImGuiCol_Separator]             = ThemeTokens::BorderSubtle;
    c[ImGuiCol_SeparatorHovered]      = ThemeTokens::AccentBlue;
    c[ImGuiCol_SeparatorActive]       = ThemeTokens::AccentBlueHov;

    c[ImGuiCol_ResizeGrip]            = ImVec4(0.21f, 0.52f, 0.96f, 0.20f);
    c[ImGuiCol_ResizeGripHovered]     = ImVec4(0.21f, 0.52f, 0.96f, 0.65f);
    c[ImGuiCol_ResizeGripActive]      = ThemeTokens::AccentBlue;

    c[ImGuiCol_Tab]                   = ThemeTokens::BgCanvas;
    c[ImGuiCol_TabHovered]            = ThemeTokens::BgHeader;
    c[ImGuiCol_TabSelected]           = ThemeTokens::BgPanel;
    c[ImGuiCol_TabSelectedOverline]   = ThemeTokens::AccentBlue;
    c[ImGuiCol_TabDimmed]             = ThemeTokens::BgCanvas;
    c[ImGuiCol_TabDimmedSelected]     = ThemeTokens::BgPanel;

    c[ImGuiCol_DockingPreview]        = ImVec4(0.208f, 0.518f, 0.961f, 0.55f);
    c[ImGuiCol_DockingEmptyBg]        = ThemeTokens::BgCanvas;

    c[ImGuiCol_TableHeaderBg]         = ThemeTokens::BgHeader;
    c[ImGuiCol_TableBorderStrong]     = ThemeTokens::BorderSubtle;
    c[ImGuiCol_TableBorderLight]      = ImVec4(0.18f, 0.20f, 0.24f, 0.65f);
    c[ImGuiCol_TableRowBg]            = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_TableRowBgAlt]         = ImVec4(1.0f, 1.0f, 1.0f, 0.02f);

    c[ImGuiCol_TextSelectedBg]        = ImVec4(0.208f, 0.518f, 0.961f, 0.35f);
    c[ImGuiCol_NavCursor]             = ThemeTokens::AccentBlue;
}

}  // namespace autobot::studio
