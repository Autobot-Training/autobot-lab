#pragma once

#include "studio/ui/tokens.h"

#include <imgui.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace autobot::studio::ui {

// Semantic typography variants matching docs/design/studio-ui-project.html (lines 56-75, 347-531)
enum class TextVariant : uint8_t {
    Body = 0,       // 12px Sans Regular (400) — base body & hub nav
    Label,          // 11px Sans Regular (400) — .lbl, .proj-desc, .hub-sub
    TreeItem,       // 11.5px Sans Regular (400) — .tree-row, #toast
    Control,        // 11px Sans SemiBold (600, or live --btn-weight) — .btn, .mode-pill, .panel-hdr
    CardTitle,      // 10px Sans Bold (700) UPPERCASE — .card-title, .tok-sec h3, .a-type
    HeadingSm,      // 12.5px Sans SemiBold (600/700) — .proj-name, .modal-hdr, .app-title
    HeadingLg,      // 16px Sans Bold (700) — .hub-title, top-level view headers
    MonoChip,       // 10px Mono SemiBold (600) — .chip, .pin-row, .wt-btn, .a-name
    MonoValue,      // 11px Mono Regular (400) — .val, .input, #status-bar, .hw-readout
    MonoCode,       // 12px Mono Regular (400) — #code-modal Python editor
};

enum class TextTone : uint8_t {
    Primary = 0,
    Secondary,
    Disabled,
    Accent,
    Success,
    Warning,
    Danger,
};

struct FontSet {
    ImFont* sans_regular_11   = nullptr;
    ImFont* sans_regular_12   = nullptr;
    ImFont* sans_medium_11    = nullptr;
    ImFont* sans_semibold_10  = nullptr;
    ImFont* sans_semibold_11  = nullptr;
    ImFont* sans_bold_11      = nullptr;
    ImFont* sans_semibold_13  = nullptr;
    ImFont* sans_bold_16      = nullptr;

    ImFont* mono_semibold_10  = nullptr;
    ImFont* mono_regular_11   = nullptr;
    ImFont* mono_regular_12   = nullptr;
};

// Loads system/bundled Sans & Mono fonts at HiDPI pixel density (falls back cleanly to default ImGui font in headless tests)
const FontSet& ConfigureTypography(float pixel_density = 1.0f);
const FontSet& GetFonts() noexcept;

ImFont* ResolveFont(TextVariant variant) noexcept;
ImVec4 ResolveTextColor(TextTone tone) noexcept;
std::string ToUppercaseAscii(std::string_view text);
ImVec2 MeasureText(TextVariant variant, std::string_view text);

// Reusable <Text> primitives (React-style)
void Text(TextVariant variant, TextTone tone, std::string_view text);
void Text(TextVariant variant, std::string_view text);
void TextColored(TextVariant variant, const ImVec4& color, std::string_view text);

// Draws text onto an ImDrawList with optional UE4 `0 1px 0 rgba(0, 0, 0, 0.45)` drop shadow
void DrawTextShadowed(
    ImDrawList* draw_list,
    TextVariant variant,
    ImVec2 pos,
    const ImVec4& color,
    std::string_view text,
    bool enable_shadow = true,
    float alpha_scale = 1.0f);

// Inline "Key: Value" readout used in #status-bar, .hw-readout, and .scrub-readout
void KeyValueReadout(
    std::string_view key,
    std::string_view value,
    const ImVec4& value_color = tokens::TextPrimary);

}  // namespace autobot::studio::ui
