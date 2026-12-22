#pragma once

#include <imgui.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>

namespace autobot::studio::ui {

namespace detail {

constexpr uint8_t HexNibble(char c) noexcept {
    if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(10 + (c - 'a'));
    if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(10 + (c - 'A'));
    return 0;
}

constexpr uint8_t HexByte(char hi, char lo) noexcept {
    return static_cast<uint8_t>((HexNibble(hi) << 4u) | HexNibble(lo));
}

}  // namespace detail

// Compile-time #RRGGBB or #RRGGBBAA parser matching CSS tokens in docs/design/studio-ui-project.html
constexpr ImVec4 ColorFromHex(std::string_view hex, float alpha = 1.0f) noexcept {
    if (!hex.empty() && hex.front() == '#') {
        hex.remove_prefix(1);
    }
    if (hex.size() == 6) {
        const float r = static_cast<float>(detail::HexByte(hex[0], hex[1])) / 255.0f;
        const float g = static_cast<float>(detail::HexByte(hex[2], hex[3])) / 255.0f;
        const float b = static_cast<float>(detail::HexByte(hex[4], hex[5])) / 255.0f;
        return ImVec4(r, g, b, alpha);
    }
    if (hex.size() == 8) {
        const float r = static_cast<float>(detail::HexByte(hex[0], hex[1])) / 255.0f;
        const float g = static_cast<float>(detail::HexByte(hex[2], hex[3])) / 255.0f;
        const float b = static_cast<float>(detail::HexByte(hex[4], hex[5])) / 255.0f;
        const float a = static_cast<float>(detail::HexByte(hex[6], hex[7])) / 255.0f;
        return ImVec4(r, g, b, a * alpha);
    }
    return ImVec4(0.0f, 0.0f, 0.0f, alpha);
}

constexpr ImVec4 ColorFromRGBA(uint8_t r, uint8_t g, uint8_t b, float alpha = 1.0f) noexcept {
    return ImVec4(
        static_cast<float>(r) / 255.0f,
        static_cast<float>(g) / 255.0f,
        static_cast<float>(b) / 255.0f,
        alpha);
}

constexpr ImVec4 WithAlpha(const ImVec4& col, float alpha) noexcept {
    return ImVec4(col.x, col.y, col.z, alpha);
}

inline ImU32 ToImU32(const ImVec4& col, float alpha_scale = 1.0f) noexcept {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(col.x, col.y, col.z, col.w * alpha_scale));
}

inline std::string ColorToHexString(const ImVec4& col) {
    const auto to_u8 = [](float v) -> int {
        const float clamped = (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v);
        return static_cast<int>(std::lround(clamped * 255.0f));
    };
    char buf[8]{};
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", to_u8(col.x), to_u8(col.y), to_u8(col.z));
    return std::string(buf);
}

// ============================================================================
// Design Tokens — Authoritative match to docs/design/studio-ui-project.html
// (See :root lines 8-59 and Frame 7 TOKENS lines 2313-2336)
// ============================================================================
namespace tokens {

// 1. UI Chrome (lines 9-20, 105, 2314-2319)
inline constexpr ImVec4 BgProto       = ColorFromHex("#0D1014");
inline constexpr ImVec4 BgVoid        = ColorFromHex("#13161B");  // Void / Base
inline constexpr ImVec4 BgPanel       = ColorFromHex("#1B1F27");  // Panel Surface
inline constexpr ImVec4 BgInset       = ColorFromHex("#171B22");  // Folder tree, asset thumbnails
inline constexpr ImVec4 BgViewport    = ColorFromHex("#202630");  // Viewport Clear
inline constexpr ImVec4 BgElevated    = ColorFromHex("#232933");  // Elevated Frame
inline constexpr ImVec4 BgHover       = ColorFromHex("#2F3744");  // Hover Fill
inline constexpr ImVec4 Border        = ColorFromHex("#323A47");  // Border / Hairline
inline constexpr ImVec4 BorderHover   = ColorFromHex("#465062");  // .btn:hover border
inline constexpr ImVec4 TileBorderHover = ColorFromHex("#4D596E");  // .cb-tile:hover border
inline constexpr ImVec4 GridMinor     = ColorFromHex("#262C36");  // Grid Minor
inline constexpr ImVec4 GridMajor     = ColorFromHex("#384150");  // Grid Major
inline constexpr ImVec4 TextPrimary   = ColorFromHex("#E6EAF0");  // Text Primary
inline constexpr ImVec4 TextSecondary = ColorFromHex("#8E98A8");  // Text Secondary
inline constexpr ImVec4 TextDisabled  = ColorFromHex("#586272");  // Text Disabled

// 2. Modes & Status (lines 22-27, 112-153, 292-295, 2320-2323)
inline constexpr ImVec4 Accent        = ColorFromHex("#3B8EEA");  // Primary Accent / Edit Mode
inline constexpr ImVec4 AccentHover   = ColorFromHex("#55A2F6");  // Accent Hover
inline constexpr ImVec4 AccentPressed = ColorFromHex("#2872C6");  // Accent Pressed
inline constexpr ImVec4 AccentBorder  = ColorFromHex("#2768B5");
inline constexpr ImVec4 Success       = ColorFromHex("#2EC486");  // Success / Preview Mode
inline constexpr ImVec4 Warning       = ColorFromHex("#F0A830");  // Warning / Train Mode
inline constexpr ImVec4 Danger        = ColorFromHex("#E55353");  // Danger / Error / Kill Zone

// UE4 Slate Button Variant Surfaces & Bevel Gradients (lines 112-153)
inline constexpr ImVec4 BtnPrimaryBevelTop      = ColorFromHex("#4B9BF2");
inline constexpr ImVec4 BtnPrimaryBevelBottom   = ColorFromHex("#2F7BD3");
inline constexpr ImVec4 BtnPrimaryBevelBorder   = ColorFromHex("#205B9E");
inline constexpr ImVec4 BtnPrimaryHoverTop      = ColorFromHex("#5EA9FA");
inline constexpr ImVec4 BtnPrimaryHoverBottom   = ColorFromHex("#3B8EEA");

inline constexpr ImVec4 BtnSuccessBg            = ColorFromHex("#1F7A56");
inline constexpr ImVec4 BtnSuccessHover         = ColorFromHex("#269368");
inline constexpr ImVec4 BtnSuccessText          = ColorFromHex("#E8FFF4");
inline constexpr ImVec4 PillPreviewBorder       = ColorFromHex("#1F9363");
inline constexpr ImVec4 PillPreviewText         = ColorFromHex("#0B1913");

inline constexpr ImVec4 BtnWarningBorder        = ColorFromHex("#B87B16");
inline constexpr ImVec4 BtnWarningHover         = ColorFromHex("#F6B94E");
inline constexpr ImVec4 BtnWarningBevelTop      = ColorFromHex("#F6B94E");
inline constexpr ImVec4 BtnWarningBevelBottom   = ColorFromHex("#D9921D");
inline constexpr ImVec4 BtnWarningBevelBorder   = ColorFromHex("#A46B0F");
inline constexpr ImVec4 BtnWarningText          = ColorFromHex("#13161B");

inline constexpr ImVec4 BtnDangerBg             = ColorFromHex("#8F2C2C");
inline constexpr ImVec4 BtnDangerHover          = ColorFromHex("#AA3535");
inline constexpr ImVec4 BtnDangerText           = ColorFromHex("#FFEAEA");

inline constexpr ImVec4 BtnToggleOnBg           = ColorFromRGBA(59, 142, 234, 0.25f);
inline constexpr ImVec4 BtnToggleOnText         = ColorFromHex("#D7EAFF");

inline constexpr ImVec4 BevelSheenTop           = ColorFromRGBA(255, 255, 255, 0.08f);
inline constexpr ImVec4 BevelShadeBottom        = ColorFromRGBA(0, 0, 0, 0.14f);
inline constexpr ImVec4 BevelInnerHighlight     = ColorFromRGBA(255, 255, 255, 0.10f);
inline constexpr ImVec4 BevelPressedInnerShadow = ColorFromRGBA(0, 0, 0, 0.45f);
inline constexpr ImVec4 ButtonTextShadow        = ColorFromRGBA(0, 0, 0, 0.45f);

// 3. Blueprint Node Categories (lines 35-46, 670-671, 1435, 2324-2328)
inline constexpr ImVec4 NodeInputsHdr      = ColorFromHex("#1F7A8C");
inline constexpr ImVec4 NodeInputsPin      = ColorFromHex("#38B6CC");
inline constexpr ImVec4 NodeCoreHdr        = ColorFromHex("#2E5FA8");
inline constexpr ImVec4 NodeCorePin        = ColorFromHex("#5C93E8");
inline constexpr ImVec4 NodeActHdr         = ColorFromHex("#2D7D5B");
inline constexpr ImVec4 NodeActPin         = ColorFromHex("#52C290");
inline constexpr ImVec4 NodeCustomHdr      = ColorFromHex("#7A4BB8");
inline constexpr ImVec4 NodeCustomPin      = ColorFromHex("#B082F0");
inline constexpr ImVec4 NodeEngineHdr      = ColorFromHex("#B85A2B");
inline constexpr ImVec4 NodeEnginePin      = ColorFromHex("#EB824B");
inline constexpr ImVec4 NodeFrozenHdr      = ColorFromHex("#46596B");
inline constexpr ImVec4 GroupFrozenBorder  = ColorFromHex("#5C768D");
inline constexpr ImVec4 GroupFrozenText    = ColorFromHex("#9CB0C4");
inline constexpr ImVec4 GroupNormalBg      = ColorFromRGBA(59, 142, 234, 0.08f);
inline constexpr ImVec4 GroupFrozenBg      = ColorFromRGBA(92, 118, 141, 0.14f);

// 4. Viewport Overlays & Telemetry (lines 29-33, 569, 580, 733-734, 750, 909, 2329-2331)
inline constexpr ImVec4 ForceVectors       = ColorFromHex("#F5B942");
inline constexpr ImVec4 WindStreak         = ColorFromRGBA(138, 200, 255, 0.40f);
inline constexpr ImVec4 SensorRay          = ColorFromRGBA(56, 182, 204, 0.35f);
inline constexpr ImVec4 ValueLoss          = ColorFromHex("#A675E8");
inline constexpr ImVec4 RadarRecede        = ColorFromHex("#65B4F0");
inline constexpr ImVec4 HudPillBg          = ColorFromRGBA(19, 22, 27, 0.88f);
inline constexpr ImVec4 FloatOverlayBg     = ColorFromRGBA(19, 22, 27, 0.92f);
inline constexpr ImVec4 HeadlessCoverBg    = ColorFromRGBA(19, 22, 27, 0.93f);
inline constexpr ImVec4 ModalBackdropBg    = ColorFromRGBA(10, 12, 16, 0.72f);
inline constexpr ImVec4 TrainBannerBg      = ColorFromRGBA(240, 168, 48, 0.14f);
inline constexpr ImVec4 TrainBannerBorder  = ColorFromRGBA(240, 168, 48, 0.45f);
inline constexpr ImVec4 TreeSelectedBg     = ColorFromRGBA(59, 142, 234, 0.22f);
inline constexpr ImVec4 MaskBtnOnBg        = ColorFromRGBA(56, 182, 204, 0.22f);

// 5. Code Editor Syntax & Validation Banners (lines 48-55, 931, 969-988, 2332-2335)
inline constexpr ImVec4 CodeGutter         = ColorFromHex("#101318");
inline constexpr ImVec4 CodeCurrentLine    = ColorFromHex("#1E242E");
inline constexpr ImVec4 CodeKeywords       = ColorFromHex("#C792EA");
inline constexpr ImVec4 CodeBuiltins       = ColorFromHex("#5CCFE6");
inline constexpr ImVec4 CodeStrings        = ColorFromHex("#7BD88F");
inline constexpr ImVec4 CodeNumbers        = ColorFromHex("#F78C6C");
inline constexpr ImVec4 CodeComments       = ColorFromHex("#677385");
inline constexpr ImVec4 CodeErrorFill      = ColorFromRGBA(229, 83, 83, 0.25f);
inline constexpr ImVec4 BannerErrorText    = ColorFromHex("#FFB6B6");
inline constexpr ImVec4 BannerOkFill       = ColorFromRGBA(46, 196, 134, 0.16f);

// 6. Geometry, Spacing & Canonical Dimensions (lines 77-80, 89, 156, 242, 323, 347, 363-436, 446-825)
inline constexpr float RadiusXs            = 2.0f;   // slider track/thumb, tree dot
inline constexpr float RadiusSm            = 3.0f;   // .btn, .input, .chip, .card-box, .hud-pill
inline constexpr float RadiusMd            = 4.0f;   // .mode-pills, .proj-card, .float-tools, .bp-node
inline constexpr float RadiusLg            = 5.0f;   // .modal-card
inline constexpr float RadiusGroup         = 6.0f;   // .bp-group

inline constexpr float SpaceXs             = 4.0f;
inline constexpr float SpaceSm             = 6.0f;
inline constexpr float SpaceMd             = 8.0f;
inline constexpr float SpaceLg             = 12.0f;
inline constexpr float SpaceXl             = 18.0f;
inline constexpr float Space2Xl            = 24.0f;

inline constexpr float MenuBarHeight       = 40.0f;
inline constexpr float StatusBarHeight     = 28.0f;
inline constexpr float PanelHeaderHeight   = 31.0f;
inline constexpr float ModalHeaderHeight   = 38.0f;
inline constexpr float TrainBannerHeight   = 32.0f;
inline constexpr float BlueprintBarHeight  = 38.0f;
inline constexpr float ScrollbarWidth      = 8.0f;

inline constexpr float HubSidebarWidth     = 236.0f;
inline constexpr float HierarchyWidth      = 225.0f;
inline constexpr float InspectorWidth      = 290.0f;
inline constexpr float TrainLeftWidth      = 258.0f;
inline constexpr float TrainRightWidth     = 292.0f;

inline constexpr float ContentBrowserHeight = 220.0f;
inline constexpr float ContentTreeWidth    = 168.0f;
inline constexpr float ContentToolbarHeight = 34.0f;
inline constexpr float MiniBlueprintHeight = 148.0f;
inline constexpr float ScrubberHeight      = 142.0f;
inline constexpr float ScrubberTrackHeight = 24.0f;

inline constexpr float ToolBtnWidth        = 28.0f;
inline constexpr float ToolBtnHeight       = 26.0f;
inline constexpr float AssetTileMinWidth   = 112.0f;
inline constexpr float AssetTileHeight     = 90.0f;
inline constexpr float AssetThumbHeight    = 48.0f;
inline constexpr float TreeDotSize         = 8.0f;
inline constexpr float PinDotDiameter      = 9.0f;
inline constexpr float DisabledAlpha       = 0.45f;

inline constexpr float GridMinorStep       = 24.0f;
inline constexpr float GridMajorStep       = 120.0f;

inline constexpr int MinLauncherWindowWidth  = 1020;
inline constexpr int MinLauncherWindowHeight = 620;
inline constexpr int MinStudioWindowWidth    = 1080;
inline constexpr int MinStudioWindowHeight   = 660;

}  // namespace tokens

// Semantic Chip tones matching .chip-* (lines 425-443)
enum class ChipTone : uint8_t {
    Neutral = 0,
    Blue,
    Teal,
    Green,
    Amber,
    Red,
    Purple,
    Orange,
};

struct ChipColors {
    ImVec4 background;
    ImVec4 border;
    ImVec4 text;
};

constexpr ChipColors GetChipColors(ChipTone tone) noexcept {
    switch (tone) {
        case ChipTone::Blue:
            return {ColorFromRGBA(59, 142, 234, 0.16f), tokens::Accent, ColorFromHex("#90C3FF")};
        case ChipTone::Teal:
            return {ColorFromRGBA(56, 182, 204, 0.15f), tokens::NodeInputsHdr, tokens::NodeInputsPin};
        case ChipTone::Green:
            return {ColorFromRGBA(46, 196, 134, 0.15f), tokens::Success, tokens::Success};
        case ChipTone::Amber:
            return {ColorFromRGBA(240, 168, 48, 0.16f), tokens::Warning, tokens::Warning};
        case ChipTone::Red:
            return {ColorFromRGBA(229, 83, 83, 0.18f), tokens::Danger, ColorFromHex("#FF9C9C")};
        case ChipTone::Purple:
            return {ColorFromRGBA(176, 130, 240, 0.18f), tokens::NodeCustomHdr, tokens::NodeCustomPin};
        case ChipTone::Orange:
            return {ColorFromRGBA(235, 130, 75, 0.16f), tokens::NodeEngineHdr, tokens::NodeEnginePin};
        case ChipTone::Neutral:
        default:
            return {tokens::BgElevated, tokens::Border, tokens::TextSecondary};
    }
}

// Blueprint Node category palette lookup matching Frame 4 & Frame 7
enum class NodeCategory : uint8_t {
    Inputs = 0,
    CoreLayers,
    Activations,
    Custom,
    EngineOutputs,
    Frozen,
};

struct NodeCategoryColors {
    ImVec4 header;
    ImVec4 pin;
};

constexpr NodeCategoryColors GetNodeCategoryColors(NodeCategory category) noexcept {
    switch (category) {
        case NodeCategory::Inputs:        return {tokens::NodeInputsHdr, tokens::NodeInputsPin};
        case NodeCategory::CoreLayers:    return {tokens::NodeCoreHdr, tokens::NodeCorePin};
        case NodeCategory::Activations:   return {tokens::NodeActHdr, tokens::NodeActPin};
        case NodeCategory::Custom:        return {tokens::NodeCustomHdr, tokens::NodeCustomPin};
        case NodeCategory::EngineOutputs: return {tokens::NodeEngineHdr, tokens::NodeEnginePin};
        case NodeCategory::Frozen:        return {tokens::NodeFrozenHdr, tokens::GroupFrozenBorder};
    }
    return {tokens::NodeCoreHdr, tokens::NodeCorePin};
}

// Swatch metadata table mirroring Frame 7 `TOKENS` (lines 2313-2336) for Design Tokens view & tests
struct TokenSwatchSpec {
    std::string_view section;
    std::string_view role;
    std::string_view hex;
    ImVec4 color;
};

inline constexpr std::array<TokenSwatchSpec, 36> kDesignTokenSwatches = {{
    // UI Chrome (11)
    {"UI Chrome", "Void / Base",       "#13161B", tokens::BgVoid},
    {"UI Chrome", "Panel Surface",     "#1B1F27", tokens::BgPanel},
    {"UI Chrome", "Viewport Clear",    "#202630", tokens::BgViewport},
    {"UI Chrome", "Elevated Frame",    "#232933", tokens::BgElevated},
    {"UI Chrome", "Hover Fill",        "#2F3744", tokens::BgHover},
    {"UI Chrome", "Border / Hairline", "#323A47", tokens::Border},
    {"UI Chrome", "Grid Minor",        "#262C36", tokens::GridMinor},
    {"UI Chrome", "Grid Major",        "#384150", tokens::GridMajor},
    {"UI Chrome", "Text Primary",      "#E6EAF0", tokens::TextPrimary},
    {"UI Chrome", "Text Secondary",    "#8E98A8", tokens::TextSecondary},
    {"UI Chrome", "Text Disabled",     "#586272", tokens::TextDisabled},

    // Modes & Status (6)
    {"Modes & Status", "Primary Accent",    "#3B8EEA", tokens::Accent},
    {"Modes & Status", "Accent Hover",      "#55A2F6", tokens::AccentHover},
    {"Modes & Status", "Accent Pressed",    "#2872C6", tokens::AccentPressed},
    {"Modes & Status", "Success / Preview", "#2EC486", tokens::Success},
    {"Modes & Status", "Warning / Train",   "#F0A830", tokens::Warning},
    {"Modes & Status", "Danger / Error",    "#E55353", tokens::Danger},

    // Blueprint Node Categories (10)
    {"Blueprint Node Categories", "Inputs Header",      "#1F7A8C", tokens::NodeInputsHdr},
    {"Blueprint Node Categories", "Inputs Pin",         "#38B6CC", tokens::NodeInputsPin},
    {"Blueprint Node Categories", "Core Layers Header", "#2E5FA8", tokens::NodeCoreHdr},
    {"Blueprint Node Categories", "Core Layers Pin",    "#5C93E8", tokens::NodeCorePin},
    {"Blueprint Node Categories", "Activations Header", "#2D7D5B", tokens::NodeActHdr},
    {"Blueprint Node Categories", "Activations Pin",    "#52C290", tokens::NodeActPin},
    {"Blueprint Node Categories", "Custom Header",      "#7A4BB8", tokens::NodeCustomHdr},
    {"Blueprint Node Categories", "Custom Pin",         "#B082F0", tokens::NodeCustomPin},
    {"Blueprint Node Categories", "Engine Header",      "#B85A2B", tokens::NodeEngineHdr},
    {"Blueprint Node Categories", "Engine Pin",         "#EB824B", tokens::NodeEnginePin},

    // Viewport Overlays & Telemetry (3)
    {"Viewport Overlays & Telemetry", "Force Vectors", "#F5B942", tokens::ForceVectors},
    {"Viewport Overlays & Telemetry", "Value Loss",    "#A675E8", tokens::ValueLoss},
    {"Viewport Overlays & Telemetry", "Radar Recede",  "#65B4F0", tokens::RadarRecede},

    // Code Editor Syntax (6)
    {"Code Editor Syntax", "Current Line", "#1E242E", tokens::CodeCurrentLine},
    {"Code Editor Syntax", "Keywords",     "#C792EA", tokens::CodeKeywords},
    {"Code Editor Syntax", "Builtins",     "#5CCFE6", tokens::CodeBuiltins},
    {"Code Editor Syntax", "Strings",      "#7BD88F", tokens::CodeStrings},
    {"Code Editor Syntax", "Numbers",      "#F78C6C", tokens::CodeNumbers},
    {"Code Editor Syntax", "Comments",     "#677385", tokens::CodeComments},
}};

}  // namespace autobot::studio::ui
