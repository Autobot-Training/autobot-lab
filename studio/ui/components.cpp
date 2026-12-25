#include "studio/ui/components.h"

#include "core/text.h"
#include "studio/ui/icons.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <type_traits>

namespace boron::studio::ui {

namespace {

std::string_view VisibleLabelText(const char* label) noexcept {
    if (!label) {
        return {};
    }
    const char* end = ImGui::FindRenderedTextEnd(label);
    return std::string_view(label, static_cast<size_t>(end - label));
}

std::string FitText(TextVariant variant, std::string_view text, float max_w) {
    if (MeasureText(variant, text).x <= max_w) return std::string(text);
    std::string out(text);
    while (!out.empty()) {
        // Drop one whole UTF-8 character.
        while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) out.pop_back();
        if (!out.empty()) out.pop_back();
        if (MeasureText(variant, out + "...").x <= max_w) break;
    }
    return out + "...";
}

struct ResolvedButtonPalette {
    ImVec4 fill_top;
    ImVec4 fill_bottom;
    ImVec4 border;
    ImVec4 text;
    bool apply_generic_bevel_overlay = false;
    bool enable_text_shadow = true;
};

ResolvedButtonPalette ResolveButtonPalette(
    ButtonVariant variant,
    bool hovered,
    bool held,
    bool disabled,
    bool bevel_on) noexcept {
    ResolvedButtonPalette p{};
    const bool interactive_hover = hovered && !disabled;
    const bool interactive_held = held && !disabled;

    switch (variant) {
        case ButtonVariant::Primary:
            if (bevel_on) {
                p.fill_top = interactive_hover ? tokens::BtnPrimaryHoverTop : tokens::BtnPrimaryBevelTop;
                p.fill_bottom = interactive_hover ? tokens::BtnPrimaryHoverBottom : tokens::BtnPrimaryBevelBottom;
                if (interactive_held) {
                    p.fill_top = tokens::AccentPressed;
                    p.fill_bottom = tokens::AccentPressed;
                }
                p.border = interactive_hover ? tokens::Accent : tokens::BtnPrimaryBevelBorder;
            } else {
                const ImVec4 flat = interactive_held
                    ? tokens::AccentPressed
                    : (interactive_hover ? tokens::AccentHover : tokens::Accent);
                p.fill_top = flat;
                p.fill_bottom = flat;
                p.border = interactive_hover ? tokens::Accent : tokens::AccentBorder;
            }
            p.text = tokens::TextOnColor;
            p.enable_text_shadow = !disabled;
            break;

        case ButtonVariant::Success: {
            const ImVec4 base = interactive_hover ? tokens::BtnSuccessHover : tokens::BtnSuccessBg;
            p.fill_top = base;
            p.fill_bottom = base;
            p.border = tokens::Success;
            p.text = tokens::BtnSuccessText;
            p.apply_generic_bevel_overlay = bevel_on;
            p.enable_text_shadow = !disabled;
            break;
        }

        case ButtonVariant::Warning:
            if (bevel_on) {
                p.fill_top = tokens::BtnWarningBevelTop;
                p.fill_bottom = tokens::BtnWarningBevelBottom;
                p.border = tokens::BtnWarningBevelBorder;
            } else {
                const ImVec4 flat = interactive_hover ? tokens::BtnWarningHover : tokens::Warning;
                p.fill_top = flat;
                p.fill_bottom = flat;
                p.border = tokens::BtnWarningBorder;
            }
            p.text = tokens::BtnWarningText;
            p.enable_text_shadow = false;  // Dark #13161B text on amber uses text-shadow: none (line 116 & 152)
            break;

        case ButtonVariant::Danger: {
            const ImVec4 base = interactive_hover ? tokens::BtnDangerHover : tokens::BtnDangerBg;
            p.fill_top = base;
            p.fill_bottom = base;
            p.border = tokens::Danger;
            p.text = tokens::BtnDangerText;
            p.apply_generic_bevel_overlay = bevel_on;
            p.enable_text_shadow = !disabled;
            break;
        }

        case ButtonVariant::ToggleOn: {
            p.fill_top = tokens::BtnToggleOnBg;
            p.fill_bottom = tokens::BtnToggleOnBg;
            p.border = tokens::Accent;
            p.text = tokens::BtnToggleOnText;
            p.apply_generic_bevel_overlay = bevel_on;
            p.enable_text_shadow = !disabled;
            break;
        }

        case ButtonVariant::Ghost: {
            const ImVec4 base = interactive_hover ? tokens::BgHover : ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
            p.fill_top = base;
            p.fill_bottom = base;
            p.border = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
            p.text = interactive_hover ? tokens::TextPrimary : tokens::TextSecondary;
            p.enable_text_shadow = false;
            break;
        }

        case ButtonVariant::Secondary:
        default: {
            const ImVec4 base = interactive_hover ? tokens::BgHover : tokens::BgElevated;
            p.fill_top = base;
            p.fill_bottom = base;
            p.border = interactive_hover ? tokens::BorderHover : tokens::Border;
            p.text = tokens::TextPrimary;
            p.apply_generic_bevel_overlay = bevel_on;
            p.enable_text_shadow = !disabled;
            break;
        }
    }

    return p;
}

void DrawSlateFrame(
    ImDrawList* dl,
    ImVec2 p_min,
    ImVec2 p_max,
    float rounding,
    const ResolvedButtonPalette& palette,
    bool bevel_on,
    bool pressed,
    float alpha_scale) {
    if (!dl) {
        return;
    }

    if (palette.fill_top.w > 0.0f || palette.fill_bottom.w > 0.0f) {
        const bool is_gradient =
            std::abs(palette.fill_top.x - palette.fill_bottom.x) > 1e-4f ||
            std::abs(palette.fill_top.y - palette.fill_bottom.y) > 1e-4f ||
            std::abs(palette.fill_top.z - palette.fill_bottom.z) > 1e-4f;

        if (is_gradient) {
            // Rounded base + vertical gradient interior
            dl->AddRectFilled(p_min, p_max, ToImU32(palette.fill_bottom, alpha_scale), rounding);
            const ImVec2 inner_min(p_min.x + 0.5f, p_min.y + 0.5f);
            const ImVec2 inner_max(p_max.x - 0.5f, p_max.y - 0.5f);
            const ImU32 top_u32 = ToImU32(palette.fill_top, alpha_scale);
            const ImU32 bot_u32 = ToImU32(palette.fill_bottom, alpha_scale);
            dl->AddRectFilledMultiColor(inner_min, inner_max, top_u32, top_u32, bot_u32, bot_u32);
        } else {
            dl->AddRectFilled(p_min, p_max, ToImU32(palette.fill_top, alpha_scale), rounding);
        }

        if (palette.apply_generic_bevel_overlay && bevel_on) {
            const ImVec2 inner_min(p_min.x + 1.0f, p_min.y + 1.0f);
            const ImVec2 inner_max(p_max.x - 1.0f, p_max.y - 1.0f);
            if (inner_max.x > inner_min.x && inner_max.y > inner_min.y) {
                const ImU32 sheen_top = ToImU32(tokens::BevelSheenTop, alpha_scale);
                const ImU32 shade_bot = ToImU32(tokens::BevelShadeBottom, alpha_scale);
                dl->AddRectFilledMultiColor(inner_min, inner_max, sheen_top, sheen_top, shade_bot, shade_bot);
            }
        }

        if (bevel_on) {
            if (pressed) {
                dl->AddLine(
                    ImVec2(p_min.x + 1.5f, p_min.y + 1.5f),
                    ImVec2(p_max.x - 1.5f, p_min.y + 1.5f),
                    ToImU32(tokens::BevelPressedInnerShadow, alpha_scale),
                    1.5f);
            } else {
                // inset 0 1px 0 rgba(255, 255, 255, 0.10)
                dl->AddLine(
                    ImVec2(p_min.x + 1.5f, p_min.y + 1.0f),
                    ImVec2(p_max.x - 1.5f, p_min.y + 1.0f),
                    ToImU32(tokens::BevelInnerHighlight, alpha_scale),
                    1.0f);
            }
        }
    }

    if (palette.border.w > 0.0f) {
        dl->AddRect(p_min, p_max, ToImU32(palette.border, alpha_scale), rounding, 0, 1.0f);
    }
}

void DrawDashedRect(
    ImDrawList* dl,
    ImVec2 p_min,
    ImVec2 p_max,
    ImU32 col,
    float dash_len = 5.0f,
    float gap_len = 4.0f) {
    auto draw_dashed_edge = [&](ImVec2 a, ImVec2 b) {
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float total = std::hypot(dx, dy);
        if (total <= 0.5f) return;
        const float ux = dx / total;
        const float uy = dy / total;
        for (float t = 0.0f; t < total; t += (dash_len + gap_len)) {
            const float t_end = std::min(total, t + dash_len);
            dl->AddLine(
                ImVec2(a.x + ux * t, a.y + uy * t),
                ImVec2(a.x + ux * t_end, a.y + uy * t_end),
                col,
                1.0f);
        }
    };

    draw_dashed_edge(p_min, ImVec2(p_max.x, p_min.y));
    draw_dashed_edge(ImVec2(p_max.x, p_min.y), p_max);
    draw_dashed_edge(p_max, ImVec2(p_min.x, p_max.y));
    draw_dashed_edge(ImVec2(p_min.x, p_max.y), p_min);
}

}  // namespace

// ============================================================================
// 0. Brand Icon & Project Hub Cards
// ============================================================================
void AppLogo(float size) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(size, size));
    DrawLogo(ImGui::GetWindowDrawList(), ImVec2(at.x + size * 0.5f, at.y + size * 0.5f), size, tokens::TextOnColor);
}

namespace {

ImVec2 CardChipSize(std::string_view label) {
    const ImVec2 text = MeasureText(TextVariant::MonoChip, label);
    return ImVec2(text.x + 12.0f, text.y + 4.0f);
}

void DrawCardChip(ImDrawList* dl, ImVec2 at, std::string_view label, ChipTone tone) {
    const ImVec2 size = CardChipSize(label);
    const ImVec2 end(at.x + size.x, at.y + size.y);
    const ChipColors colors = GetChipColors(tone);
    dl->AddRectFilled(at, end, ToImU32(colors.background), tokens::RadiusSm);
    dl->AddRect(at, end, ToImU32(colors.border), tokens::RadiusSm);
    DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(std::floor(at.x + 6.0f), std::floor(at.y + 2.0f)), colors.text, label, false);
}

}  // namespace

bool ProjectCard(const char* id, const ProjectCardProps& props) {
    constexpr float kThumbH = 118.0f, kPadX = 11.0f, kPadY = 9.0f, kChipGap = 5.0f;

    ImGui::PushID(id);
    const ImVec2 p_min = ImGui::GetCursorScreenPos();
    const ImVec2 p_max(p_min.x + kProjectCardSize.x, p_min.y + kProjectCardSize.y);

    const bool clicked = ImGui::InvisibleButton("##proj_card", kProjectCardSize);
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p_min, p_max, ToImU32(tokens::BgPanel), tokens::RadiusMd);

    // The logo, dimmed, until projects have pictures of their own
    const float thumb_y = p_min.y + kThumbH;
    dl->AddRectFilled(ImVec2(p_min.x + 1, p_min.y + 1), ImVec2(p_max.x - 1, thumb_y), ToImU32(tokens::BgViewport), tokens::RadiusMd, ImDrawFlags_RoundCornersTop);
    dl->AddLine(ImVec2(p_min.x + 1, thumb_y - 1), ImVec2(p_max.x - 1, thumb_y - 1), ToImU32(tokens::Border));
    DrawLogo(dl, ImVec2(std::floor((p_min.x + p_max.x) * 0.5f), p_min.y + std::floor(kThumbH * 0.5f)), 64.0f, tokens::TextSecondary);

    const float left = p_min.x + kPadX, right = p_max.x - kPadX;
    float y = thumb_y + kPadY;

    // Title, with the status on the right
    const float title_h = MeasureText(TextVariant::HeadingSm, "Ag").y;
    float title_right = right;
    if (!props.status_chip_text.empty()) {
        const ImVec2 size = CardChipSize(props.status_chip_text);
        DrawCardChip(dl, ImVec2(right - size.x, std::floor(y + (title_h - size.y) * 0.5f)), props.status_chip_text, props.status_chip_tone);
        title_right -= size.x + kChipGap;
    }
    const std::string title = FitText(TextVariant::HeadingSm, props.title, title_right - left);
    DrawTextShadowed(dl, TextVariant::HeadingSm, ImVec2(left, y), tokens::TextPrimary, title, false);
    y += title_h + 5.0f;

    const std::string description = FitText(TextVariant::Label, props.description, right - left);
    DrawTextShadowed(dl, TextVariant::Label, ImVec2(left, y), tokens::TextSecondary, description, false);

    // Chips along the bottom, as many as fit beside the stamp
    y = std::floor(p_max.y - kPadX - CardChipSize("Ag").y);
    float chips_right = right;
    if (!props.stamp.label.empty()) {
        const ImVec2 size = CardChipSize(props.stamp.label);
        DrawCardChip(dl, ImVec2(right - size.x, y), props.stamp.label, props.stamp.tone);
        chips_right -= size.x + kChipGap;
    }
    float x = left;
    for (const auto& chip : props.meta_chips) {
        const float chip_w = CardChipSize(chip.label).x;
        if (x + chip_w > chips_right) break;
        DrawCardChip(dl, ImVec2(x, y), chip.label, chip.tone);
        x += chip_w + kChipGap;
    }

    dl->AddRect(p_min, p_max, ToImU32(hovered ? tokens::Accent : tokens::Border), tokens::RadiusMd);
    if (hovered && (title != props.title || description != props.description)) {
        Tooltip((std::string(props.title) + "\n" + std::string(props.description)).c_str());
    }
    ImGui::PopID();
    return clicked;
}

WrapLayout::WrapLayout(float gap) : gap_(gap), left_(ImGui::GetCursorScreenPos().x), room_(ImGui::GetContentRegionAvail().x) {}

void WrapLayout::Next(float width) {
    if (used_ >= 0 && used_ + gap_ + width <= room_) {
        ImGui::SameLine(0.0f, gap_);
        used_ += gap_ + width;
        return;
    }
    if (used_ >= 0) {  // the same gap below as beside
        ImGui::SetCursorScreenPos(ImVec2(left_, ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y + gap_));
    }
    used_ = width;
}

// ============================================================================
// 1. Buttons & Viewport Tool Buttons
// ============================================================================
std::string ShortLabel(std::string_view label, const LabelLimit& limit) {
    const auto starts = [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; };  // of a UTF-8 character
    const auto length = [&](std::string_view text) { return static_cast<size_t>(std::count_if(text.begin(), text.end(), starts)); };
    if (limit.max_length == 0 || length(label) <= limit.max_length) return std::string(label);
    const std::string_view end = label.ends_with(limit.keep_end) ? limit.keep_end : std::string_view{};
    const size_t taken = length(end) + 3;
    size_t left = limit.max_length > taken ? limit.max_length - taken : 1, at = 0;
    for (; at < label.size() - end.size(); ++at) if (starts(label[at]) && left-- == 0) break;
    while (at > 0 && label[at - 1] == ' ') --at;
    return std::string(label.substr(0, at)) + "..." + std::string(end);
}

namespace {
constexpr ImVec2 ButtonPadding(ButtonSize size) { return size == ButtonSize::Sm ? ImVec2(8.0f, 3.0f) : ImVec2(10.0f, 5.0f); }
}  // namespace

float ButtonWidth(const char* label, ButtonSize size) {
    return MeasureText(TextVariant::Control, VisibleLabelText(label)).x + ButtonPadding(size).x * 2.0f;
}

bool Button(const char* label, const ButtonProps& props) {
    const std::string_view whole = VisibleLabelText(label);
    const std::string visible = ShortLabel(whole, props.limit);
    const ImVec2 text_sz = MeasureText(TextVariant::Control, visible);

    const ImVec2 pad = ButtonPadding(props.size);
    float btn_w = props.width;
    if (btn_w < 0.0f) {
        btn_w = std::max(16.0f, ImGui::GetContentRegionAvail().x);
    } else if (btn_w == 0.0f) {
        btn_w = text_sz.x + pad.x * 2.0f;
    }
    const float btn_h = (props.height > 0.0f) ? props.height : (text_sz.y + pad.y * 2.0f);

    const bool clicked_raw = ImGui::InvisibleButton(label, ImVec2(btn_w, btn_h));
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive() && !props.disabled;

    if (hovered && !props.disabled) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    if (props.tooltip && props.tooltip[0] != '\0' && hovered) {
        Tooltip(props.tooltip);
    } else if (hovered && visible.size() != whole.size()) {
        Tooltip(std::string(whole).c_str());
    }

    const bool bevel_on = GetChromeConfig().ue4_bevel_enabled;
    const float y_shift = (bevel_on && held) ? 1.0f : 0.0f;
    const float alpha_scale = props.disabled ? tokens::DisabledAlpha : 1.0f;

    ImVec2 p_min = ImGui::GetItemRectMin();
    ImVec2 p_max = ImGui::GetItemRectMax();
    p_min.y += y_shift;
    p_max.y += y_shift;

    const auto palette = ResolveButtonPalette(props.variant, hovered, held, props.disabled, bevel_on);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawSlateFrame(dl, p_min, p_max, tokens::RadiusSm, palette, bevel_on, held, alpha_scale);

    const ImVec2 text_pos(
        std::floor(p_min.x + (btn_w - text_sz.x) * 0.5f),
        std::floor(p_min.y + (btn_h - text_sz.y) * 0.5f));
    DrawTextShadowed(
        dl,
        TextVariant::Control,
        text_pos,
        palette.text,
        visible,
        palette.enable_text_shadow,
        alpha_scale);

    return !props.disabled && clicked_raw;
}

bool PrimaryButton(const char* label, ButtonSize size, float width, bool disabled) {
    return Button(label, ButtonProps{
        .variant = ButtonVariant::Primary,
        .size = size,
        .disabled = disabled,
        .width = width,
    });
}

bool ToggleButton(const char* label, bool* active, ButtonSize size, bool disabled) {
    const bool is_on = active && *active;
    const bool clicked = Button(label, ButtonProps{
        .variant = is_on ? ButtonVariant::ToggleOn : ButtonVariant::Secondary,
        .size = size,
        .disabled = disabled,
    });
    if (clicked && active) {
        *active = !(*active);
    }
    return clicked;
}

int ButtonGrid(const char* id, std::span<const char* const> labels, int columns, int active) {
    int clicked = -1;
    ImGui::PushID(id);
    const float width = (ImGui::GetContentRegionAvail().x - tokens::SpaceXs * static_cast<float>(columns - 1)) / static_cast<float>(columns);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(tokens::SpaceXs, tokens::SpaceXs));
    for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
        if (i % columns) ImGui::SameLine();
        if (Button(labels[static_cast<size_t>(i)], {.variant = i == active ? ButtonVariant::Primary : ButtonVariant::Secondary, .size = ButtonSize::Sm, .width = std::floor(width)})) clicked = i;
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
    return clicked;
}

bool ToolButton(const char* id, const char* short_glyph, bool active, const char* tooltip) {
    ImGui::PushID(id);
    const bool clicked = Button("##tool", ButtonProps{
        .variant = active ? ButtonVariant::Primary : ButtonVariant::Secondary,
        .size = ButtonSize::Sm,
        .width = tokens::ToolBtnWidth,
        .height = tokens::ToolBtnHeight,
        .tooltip = tooltip,
    });

    // Overlay crisp centered glyph if short_glyph provided (since label was ##tool)
    if (short_glyph && short_glyph[0] != '\0') {
        const ImVec2 p_min = ImGui::GetItemRectMin();
        const ImVec2 p_max = ImGui::GetItemRectMax();
        const ImVec2 g_sz = MeasureText(TextVariant::Control, short_glyph);
        const ImVec4 g_col = active ? tokens::TextOnColor : tokens::TextSecondary;
        if (HasIcon(short_glyph)) {
            DrawIcon(ImGui::GetWindowDrawList(), short_glyph, ImVec2((p_min.x + p_max.x) * 0.5f, (p_min.y + p_max.y) * 0.5f), tokens::TreeIconSize, g_col);
        } else
        DrawTextShadowed(
            ImGui::GetWindowDrawList(),
            TextVariant::Control,
            ImVec2(std::floor(p_min.x + ((p_max.x - p_min.x) - g_sz.x) * 0.5f),
                   std::floor(p_min.y + ((p_max.y - p_min.y) - g_sz.y) * 0.5f)),
            g_col,
            short_glyph,
            active);
    }

    ImGui::PopID();
    return clicked;
}

// ============================================================================
// 2. Mode Pills, Segmented Filter Bars & GeomGroup Masks
// ============================================================================
bool ModePills(const char* id, StudioMode* active_mode) {
    if (!active_mode) {
        return false;
    }

    struct ModeSpec {
        const char* label;
        StudioMode mode;
    };
    const ModeSpec kModes[3] = {
        {core::Word("mode.edit"), StudioMode::Edit},
        {core::Word("mode.preview"), StudioMode::Preview},
        {core::Word("mode.train"), StudioMode::Train},
    };

    ImGui::PushID(id);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 start_pos = ImGui::GetCursorScreenPos();

    constexpr float kPad = 2.0f;
    constexpr float kGap = 2.0f;
    constexpr float kPillPadX = 13.0f;
    constexpr float kPillPadY = 3.0f;

    float total_w = kPad * 2.0f + kGap * 2.0f;
    float pill_h = 0.0f;
    ImVec2 label_sizes[3]{};
    for (int i = 0; i < 3; ++i) {
        label_sizes[i] = MeasureText(TextVariant::Control, kModes[i].label);
        total_w += label_sizes[i].x + kPillPadX * 2.0f;
        pill_h = std::max(pill_h, label_sizes[i].y + kPillPadY * 2.0f);
    }
    const float outer_h = pill_h + kPad * 2.0f;

    // Draw outer .mode-pills shell
    dl->AddRectFilled(start_pos, ImVec2(start_pos.x + total_w, start_pos.y + outer_h), ToImU32(tokens::BgPanel), tokens::RadiusMd);
    dl->AddRect(start_pos, ImVec2(start_pos.x + total_w, start_pos.y + outer_h), ToImU32(tokens::Border), tokens::RadiusMd);

    bool changed = false;
    float cursor_x = start_pos.x + kPad;
    const float cursor_y = start_pos.y + kPad;
    const bool bevel_on = GetChromeConfig().ue4_bevel_enabled;

    for (int i = 0; i < 3; ++i) {
        const float w = label_sizes[i].x + kPillPadX * 2.0f;
        ImGui::SetCursorScreenPos(ImVec2(cursor_x, cursor_y));
        ImGui::PushID(i);

        const bool clicked = ImGui::InvisibleButton("##mode_pill", ImVec2(w, pill_h));
        const bool hovered = ImGui::IsItemHovered();
        const bool held = ImGui::IsItemActive();
        const bool is_active = (*active_mode == kModes[i].mode);

        if (hovered) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }

        const ImVec2 p_min(cursor_x, cursor_y + ((bevel_on && held) ? 1.0f : 0.0f));
        const ImVec2 p_max(cursor_x + w, p_min.y + pill_h);

        ResolvedButtonPalette pal{};
        if (is_active) {
            if (kModes[i].mode == StudioMode::Edit) {
                pal = ResolveButtonPalette(ButtonVariant::Primary, hovered, held, false, bevel_on);
            } else if (kModes[i].mode == StudioMode::Preview) {
                pal.fill_top = tokens::Success;
                pal.fill_bottom = tokens::Success;
                pal.border = tokens::PillPreviewBorder;
                pal.text = tokens::PillPreviewText;
                pal.apply_generic_bevel_overlay = bevel_on;
                pal.enable_text_shadow = false;
            } else {
                pal = ResolveButtonPalette(ButtonVariant::Warning, hovered, held, false, bevel_on);
            }
        } else {
            const ImVec4 bg = hovered ? tokens::BgHover : ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
            pal.fill_top = bg;
            pal.fill_bottom = bg;
            pal.border = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
            pal.text = hovered ? tokens::TextPrimary : tokens::TextSecondary;
            pal.enable_text_shadow = false;
        }

        DrawSlateFrame(dl, p_min, p_max, tokens::RadiusSm, pal, bevel_on && is_active, held, 1.0f);
        DrawTextShadowed(
            dl,
            TextVariant::Control,
            ImVec2(std::floor(p_min.x + (w - label_sizes[i].x) * 0.5f),
                   std::floor(p_min.y + (pill_h - label_sizes[i].y) * 0.5f)),
            pal.text,
            kModes[i].label,
            pal.enable_text_shadow);

        if (clicked && !is_active) {
            *active_mode = kModes[i].mode;
            changed = true;
        }

        ImGui::PopID();
        cursor_x += w + kGap;
    }

    ImGui::SetCursorScreenPos(start_pos);
    ImGui::Dummy(ImVec2(total_w, outer_h));
    ImGui::PopID();
    return changed;
}

bool FilterPills(const char* id, std::span<const std::string_view> whole, int* active_index, const LabelLimit& limit) {
    if (!active_index || whole.empty()) {
        return false;
    }
    std::vector<std::string> labels;
    for (const auto& text : whole) labels.push_back(ShortLabel(text, limit));

    ImGui::PushID(id);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 start_pos = ImGui::GetCursorScreenPos();

    constexpr float kPad = 2.0f;
    constexpr float kGap = 2.0f;
    constexpr float kPillPadX = 9.0f;
    constexpr float kPillPadY = 3.0f;

    float total_w = kPad * 2.0f + kGap * static_cast<float>(labels.size() - 1);
    float pill_h = 0.0f;
    for (const auto& lbl : labels) {
        const ImVec2 sz = MeasureText(TextVariant::Control, lbl);
        total_w += sz.x + kPillPadX * 2.0f;
        pill_h = std::max(pill_h, sz.y + kPillPadY * 2.0f);
    }
    const float outer_h = pill_h + kPad * 2.0f;

    dl->AddRectFilled(start_pos, ImVec2(start_pos.x + total_w, start_pos.y + outer_h), ToImU32(tokens::BgPanel), tokens::RadiusSm);
    dl->AddRect(start_pos, ImVec2(start_pos.x + total_w, start_pos.y + outer_h), ToImU32(tokens::Border), tokens::RadiusSm);

    bool changed = false;
    float cursor_x = start_pos.x + kPad;
    const float cursor_y = start_pos.y + kPad;
    const bool bevel_on = GetChromeConfig().ue4_bevel_enabled;

    for (size_t i = 0; i < labels.size(); ++i) {
        const ImVec2 sz = MeasureText(TextVariant::Control, labels[i]);
        const float w = sz.x + kPillPadX * 2.0f;

        ImGui::SetCursorScreenPos(ImVec2(cursor_x, cursor_y));
        ImGui::PushID(static_cast<int>(i));

        const bool clicked = ImGui::InvisibleButton("##filter_pill", ImVec2(w, pill_h));
        const bool hovered = ImGui::IsItemHovered();
        const bool is_active = (*active_index == static_cast<int>(i));

        if (hovered) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (labels[i].size() != whole[i].size()) Tooltip(std::string(whole[i]).c_str());
        }

        ResolvedButtonPalette pal{};
        if (is_active) {
            pal.fill_top = tokens::BgElevated;
            pal.fill_bottom = tokens::BgElevated;
            pal.border = tokens::Border;
            pal.text = tokens::TextPrimary;
            pal.apply_generic_bevel_overlay = bevel_on;
            pal.enable_text_shadow = true;
        } else {
            const ImVec4 bg = hovered ? tokens::BgHover : ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
            pal.fill_top = bg;
            pal.fill_bottom = bg;
            pal.border = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
            pal.text = hovered ? tokens::TextPrimary : tokens::TextSecondary;
            pal.enable_text_shadow = false;
        }

        DrawSlateFrame(dl, ImVec2(cursor_x, cursor_y), ImVec2(cursor_x + w, cursor_y + pill_h),
                       tokens::RadiusSm, pal, bevel_on && is_active, false, 1.0f);
        DrawTextShadowed(
            dl,
            TextVariant::Control,
            ImVec2(std::floor(cursor_x + (w - sz.x) * 0.5f),
                   std::floor(cursor_y + (pill_h - sz.y) * 0.5f)),
            pal.text,
            labels[i],
            pal.enable_text_shadow);

        if (clicked && !is_active) {
            *active_index = static_cast<int>(i);
            changed = true;
        }

        ImGui::PopID();
        cursor_x += w + kGap;
    }

    ImGui::SetCursorScreenPos(start_pos);
    ImGui::Dummy(ImVec2(total_w, outer_h));
    ImGui::PopID();
    return changed;
}

bool DockTabs(const char* id, std::span<const std::string_view> labels, int* active_index) {
    constexpr float kTabH = 25.0f, kPadX = 12.0f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x, bottom = at.y + tokens::DockTabBarHeight;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(at, ImVec2(at.x + w, bottom), ToImU32(tokens::BgVoid));
    dl->AddLine(ImVec2(at.x, bottom - 1), ImVec2(at.x + w, bottom - 1), ToImU32(tokens::Border));
    bool changed = false;
    float x = at.x + 6;
    ImGui::PushID(id);
    for (size_t i = 0; i < labels.size(); ++i) {
        const ImVec2 sz = MeasureText(TextVariant::Control, labels[i]);
        const ImVec2 a(x, bottom - kTabH), b(std::floor(x + sz.x + kPadX * 2), bottom);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(static_cast<int>(i));
        const bool clicked = ImGui::InvisibleButton("##tab", ImVec2(b.x - a.x, kTabH));
        const bool hovered = ImGui::IsItemHovered(), active = *active_index == static_cast<int>(i);
        ImGui::PopID();
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (active) {
            dl->AddRectFilled(a, b, ToImU32(tokens::BgPanel), 3.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(a, ImVec2(b.x, b.y + 1), ToImU32(tokens::Border), 3.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRectFilled(ImVec2(a.x + 1, a.y), ImVec2(b.x - 1, a.y + 2), ToImU32(tokens::Accent));
        } else if (hovered) {
            dl->AddRectFilled(a, b, ToImU32(tokens::BgHover), 3.0f, ImDrawFlags_RoundCornersTop);
        }
        DrawTextShadowed(dl, TextVariant::Control, ImVec2(a.x + kPadX, std::floor(a.y + (kTabH - sz.y) * 0.5f)),
                         active || hovered ? tokens::TextPrimary : tokens::TextSecondary, labels[i], false);
        if (clicked && !active) {
            *active_index = static_cast<int>(i);
            changed = true;
        }
        x = b.x + 2;
    }
    ImGui::PopID();
    ImGui::SetCursorScreenPos(at);
    ImGui::Dummy(ImVec2(w, tokens::DockTabBarHeight));
    return changed;
}

bool GeomGroupMaskRow(const char* id, uint32_t* mask_bits, int bit_count, float total_width) {
    if (!mask_bits || bit_count <= 0) {
        return false;
    }

    ImGui::PushID(id);
    const float avail_w = (total_width > 0.0f) ? total_width : std::max(80.0f, ImGui::GetContentRegionAvail().x);
    constexpr float kGap = 4.0f;
    const float btn_w = std::max(18.0f, (avail_w - kGap * static_cast<float>(bit_count - 1)) / static_cast<float>(bit_count));
    constexpr float kBtnH = 22.0f;

    bool changed = false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool bevel_on = GetChromeConfig().ue4_bevel_enabled;

    for (int bit = 0; bit < bit_count; ++bit) {
        if (bit > 0) {
            ImGui::SameLine(0.0f, kGap);
        }
        ImGui::PushID(bit);

        const bool clicked = ImGui::InvisibleButton("##mask_bit", ImVec2(btn_w, kBtnH));
        const bool hovered = ImGui::IsItemHovered();
        const bool held = ImGui::IsItemActive();
        const uint32_t bit_flag = (1u << static_cast<uint32_t>(bit));
        bool is_on = ((*mask_bits) & bit_flag) != 0u;

        if (clicked) {
            *mask_bits ^= bit_flag;
            is_on = !is_on;
            changed = true;
        }
        if (hovered) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }

        const ImVec2 p_min = ImGui::GetItemRectMin();
        const ImVec2 p_max = ImGui::GetItemRectMax();

        ResolvedButtonPalette pal{};
        pal.fill_top = is_on ? tokens::MaskBtnOnBg : (hovered ? tokens::BgHover : tokens::BgElevated);
        pal.fill_bottom = pal.fill_top;
        pal.border = is_on ? tokens::NodeInputsPin : tokens::Border;
        pal.text = is_on ? tokens::NodeInputsPin : tokens::TextSecondary;
        pal.apply_generic_bevel_overlay = bevel_on;
        pal.enable_text_shadow = false;

        DrawSlateFrame(dl, p_min, p_max, tokens::RadiusSm, pal, bevel_on, held, 1.0f);

        char digit_buf[8]{};
        std::snprintf(digit_buf, sizeof(digit_buf), "%d", bit);
        const ImVec2 d_sz = MeasureText(TextVariant::MonoValue, digit_buf);
        DrawTextShadowed(
            dl,
            TextVariant::MonoValue,
            ImVec2(std::floor(p_min.x + (btn_w - d_sz.x) * 0.5f),
                   std::floor(p_min.y + (kBtnH - d_sz.y) * 0.5f)),
            pal.text,
            digit_buf,
            false);

        ImGui::PopID();
    }

    ImGui::PopID();
    return changed;
}

// ============================================================================
// 3. Semantic Chips, Readout Badges & Viewport HUD Pills
// ============================================================================
constexpr float kChipPadX = 6.0f, kChipPadY = 2.0f;

ImVec2 ChipSize(std::string_view label) {
    const ImVec2 text = MeasureText(TextVariant::MonoChip, label);
    return ImVec2(text.x + kChipPadX * 2, text.y + kChipPadY * 2);
}

bool Chip(std::string_view label, ChipTone tone, bool clickable) {
    const ImVec2 box_sz = ChipSize(label);

    bool clicked = false;
    ImVec2 p_min = ImGui::GetCursorScreenPos();
    if (clickable) {
        std::string btn_id = "##chip_";
        btn_id.append(label);
        clicked = ImGui::InvisibleButton(btn_id.c_str(), box_sz);
        if (ImGui::IsItemHovered()) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        p_min = ImGui::GetItemRectMin();
    } else {
        ImGui::Dummy(box_sz);
    }

    const ImVec2 p_max(p_min.x + box_sz.x, p_min.y + box_sz.y);
    const ChipColors cols = GetChipColors(tone);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(p_min, p_max, ToImU32(cols.background), tokens::RadiusSm);
    dl->AddRect(p_min, p_max, ToImU32(cols.border), tokens::RadiusSm);
    DrawTextShadowed(
        dl,
        TextVariant::MonoChip,
        ImVec2(std::floor(p_min.x + kChipPadX), std::floor(p_min.y + kChipPadY)),
        cols.text,
        label,
        false);

    return clicked;
}

void HwReadoutPill(std::string_view readout_text) {
    const ImVec2 text_sz = MeasureText(TextVariant::MonoValue, readout_text);
    constexpr float kPadX = 9.0f;
    constexpr float kPadY = 3.0f;
    const ImVec2 box_sz(text_sz.x + kPadX * 2.0f, text_sz.y + kPadY * 2.0f);

    const ImVec2 p_min = ImGui::GetCursorScreenPos();
    const ImVec2 p_max(p_min.x + box_sz.x, p_min.y + box_sz.y);
    ImGui::Dummy(box_sz);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p_min, p_max, ToImU32(tokens::BgPanel), tokens::RadiusSm);
    dl->AddRect(p_min, p_max, ToImU32(tokens::Border), tokens::RadiusSm);
    DrawTextShadowed(
        dl,
        TextVariant::MonoValue,
        ImVec2(std::floor(p_min.x + kPadX), std::floor(p_min.y + kPadY)),
        tokens::TextSecondary,
        readout_text,
        false);
}

void ControlRow(const char* id, std::initializer_list<std::function<void()>> controls, float gap) {
    ImGui::PushID(id);
    // Heights are only known once drawn, so each frame uses those of the last one.
    ImGuiStorage* heights = ImGui::GetStateStorage();
    const ImGuiID row_id = ImGui::GetID("##row");
    const float row_h = heights->GetFloat(row_id);
    const ImVec2 start = ImGui::GetCursorScreenPos();
    float x = start.x, tallest = 0;
    int index = 0;
    for (const auto& control : controls) {
        ImGui::PushID(index);
        const ImGuiID own_id = ImGui::GetID("##height");
        const float own_h = heights->GetFloat(own_id, row_h);
        ImGui::SetCursorScreenPos(ImVec2(x, start.y + std::floor(std::max(0.0f, row_h - own_h) * 0.5f)));
        ImGui::BeginGroup();
        control();
        ImGui::EndGroup();
        const ImVec2 size = ImGui::GetItemRectSize();
        heights->SetFloat(own_id, size.y);
        tallest = std::max(tallest, size.y);
        x += size.x + gap;
        ImGui::PopID();
        ++index;
    }
    heights->SetFloat(row_id, tallest);
    ImGui::SetCursorScreenPos(start);
    ImGui::Dummy(ImVec2(std::max(0.0f, x - gap - start.x), tallest));
    ImGui::PopID();
}

void HudPill(const char* id, const std::function<void()>& content) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::HudPillBg);
    ImGui::PushStyleColor(ImGuiCol_Border, tokens::Border);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, tokens::RadiusSm);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 3.0f));

    if (ImGui::BeginChild(id, ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY)) {
        if (content) {
            content();
        }
    }
    ImGui::EndChild();

    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

// ============================================================================
// 4. Panels, Card Boxes, Dashed Action Cards & Modals
// ============================================================================
void PanelHeader(
    std::string_view title,
    std::string_view right_mono_sub,
    std::optional<std::pair<std::string_view, ChipTone>> right_chip) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p_min = ImGui::GetCursorScreenPos();
    const float width = std::max(40.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 p_max(p_min.x + width, p_min.y + tokens::PanelHeaderHeight);

    dl->AddRectFilled(p_min, p_max, ToImU32(tokens::BgVoid));
    dl->AddLine(ImVec2(p_min.x, p_max.y - 1.0f), ImVec2(p_max.x, p_max.y - 1.0f), ToImU32(tokens::Border), 1.0f);

    const ImVec2 title_sz = MeasureText(TextVariant::Control, title);
    DrawTextShadowed(
        dl,
        TextVariant::Control,
        ImVec2(p_min.x + 9.0f, std::floor(p_min.y + (tokens::PanelHeaderHeight - title_sz.y) * 0.5f)),
        tokens::TextPrimary,
        title,
        false);

    if (right_chip.has_value()) {
        const ImVec2 chip_txt_sz = MeasureText(TextVariant::MonoChip, right_chip->first);
        const float chip_w = chip_txt_sz.x + 12.0f;
        const float chip_h = chip_txt_sz.y + 4.0f;
        ImGui::SetCursorScreenPos(ImVec2(p_max.x - chip_w - 8.0f, p_min.y + (tokens::PanelHeaderHeight - chip_h) * 0.5f));
        Chip(right_chip->first, right_chip->second, false);
    } else if (!right_mono_sub.empty()) {
        const ImVec2 sub_sz = MeasureText(TextVariant::MonoChip, right_mono_sub);
        DrawTextShadowed(
            dl,
            TextVariant::MonoChip,
            ImVec2(p_max.x - sub_sz.x - 9.0f, std::floor(p_min.y + (tokens::PanelHeaderHeight - sub_sz.y) * 0.5f)),
            tokens::TextSecondary,
            right_mono_sub,
            false);
    }

    ImGui::SetCursorScreenPos(p_min);
    ImGui::Dummy(ImVec2(width, tokens::PanelHeaderHeight));
}

void CardBox(
    const char* id,
    std::string_view uppercase_title,
    const std::function<void()>& body,
    const std::function<void()>& header_right) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgVoid);
    ImGui::PushStyleColor(ImGuiCol_Border, tokens::Border);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, tokens::RadiusSm);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));

    if (ImGui::BeginChild(id, ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
        if (!uppercase_title.empty() || header_right) {
            Text(TextVariant::CardTitle, TextTone::Secondary, uppercase_title);
            if (header_right) {
                ImGui::SameLine();
                header_right();
            }
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
        }
        if (body) {
            body();
        }
    }
    ImGui::EndChild();

    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

bool DashedActionCard(
    const char* id,
    ImVec2 size,
    std::string_view icon_text,
    const ImVec4& icon_color,
    std::string_view title,
    std::string_view subtitle) {
    const float w = (size.x <= 0.0f) ? std::max(120.0f, ImGui::GetContentRegionAvail().x) : size.x;
    const float h = (size.y <= 0.0f) ? 196.0f : size.y;

    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    const ImVec2 p_min = ImGui::GetItemRectMin();
    const ImVec2 p_max = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (hovered) {
        dl->AddRectFilled(p_min, p_max, ToImU32(ColorFromRGBA(59, 142, 234, 0.05f)), tokens::RadiusMd);
    }

    const ImU32 border_col = ToImU32(hovered ? tokens::Accent : tokens::GridMajor);
    DrawDashedRect(dl, p_min, p_max, border_col, 6.0f, 4.0f);

    const ImVec2 icon_sz = MeasureText(TextVariant::HeadingLg, icon_text);
    const ImVec2 title_sz = MeasureText(TextVariant::HeadingSm, title);
    const ImVec2 sub_sz = MeasureText(TextVariant::Label, subtitle);

    const float block_h = icon_sz.y + title_sz.y + sub_sz.y + 12.0f;
    float cur_y = p_min.y + (h - block_h) * 0.5f;

    DrawTextShadowed(
        dl,
        TextVariant::HeadingLg,
        ImVec2(std::floor(p_min.x + (w - icon_sz.x) * 0.5f), std::floor(cur_y)),
        icon_color,
        icon_text,
        false);
    cur_y += icon_sz.y + 6.0f;

    DrawTextShadowed(
        dl,
        TextVariant::HeadingSm,
        ImVec2(std::floor(p_min.x + (w - title_sz.x) * 0.5f), std::floor(cur_y)),
        tokens::TextPrimary,
        title,
        false);
    cur_y += title_sz.y + 6.0f;

    DrawTextShadowed(
        dl,
        TextVariant::Label,
        ImVec2(std::floor(p_min.x + (w - sub_sz.x) * 0.5f), std::floor(cur_y)),
        hovered ? tokens::TextPrimary : tokens::TextSecondary,
        subtitle,
        false);

    return clicked;
}

namespace {

// The title bar of a modal or floating window. Returns true when x is clicked, and leaves the cursor below it.
bool WindowHeader(std::string_view title, float width) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + width, a.y + tokens::ModalHeaderHeight);
    dl->AddRectFilled(a, b, ToImU32(tokens::BgVoid), tokens::RadiusLg, ImDrawFlags_RoundCornersTop);
    dl->AddLine(ImVec2(a.x, b.y - 1.0f), ImVec2(b.x, b.y - 1.0f), ToImU32(tokens::Border));
    const ImVec2 size = MeasureText(TextVariant::HeadingSm, title);
    DrawTextShadowed(dl, TextVariant::HeadingSm, ImVec2(a.x + 14.0f, std::floor(a.y + (tokens::ModalHeaderHeight - size.y) * 0.5f)),
                     tokens::TextPrimary, title, false);
    ImGui::SetCursorScreenPos(ImVec2(b.x - 38.0f, a.y + 6.0f));
    const bool close = Button("x##modal_close", ButtonProps{.size = ButtonSize::Sm, .width = 24.0f, .height = 22.0f});
    ImGui::SetCursorScreenPos(ImVec2(a.x, b.y));
    return close;
}

}  // namespace

void FloatingWindow(const char* id, std::string_view title, bool* open, ImVec2 pos, ImVec2 size, bool raise, const std::function<void()>& body) {
    if (!*open) return;
    ImGui::SetNextWindowPos(pos, ImGuiCond_Appearing);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    if (raise) ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, tokens::RadiusLg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, tokens::BgPanel);
    ImGui::PushStyleColor(ImGuiCol_Border, tokens::Accent);
    ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking |
                                  ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor(2);
    if (WindowHeader(title, size.x) || (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false))) *open = false;
    // Only the header moves the window.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##body", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    body();
    ImGui::EndChild();
    ImGui::End();
    ImGui::PopStyleVar(4);
}

void ModalCard(
    const char* modal_id,
    std::string_view title,
    bool* is_open,
    float width,
    const std::function<void()>& body,
    const std::function<void()>& footer) {
    if (is_open && *is_open && !ImGui::IsPopupOpen(modal_id)) {
        ImGui::OpenPopup(modal_id);
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    if (vp) {
        ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    }
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Always);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, tokens::RadiusLg);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, tokens::BgPanel);

    if (ImGui::BeginPopupModal(modal_id, nullptr,
                               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);

        // Esc closes it like x, but first what is open or being edited in it.
        const ImGuiID busy = ImGui::GetID("##busy");
        const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::GetStateStorage()->GetBool(busy);
        if (WindowHeader(title, width) || escape) {
            if (is_open) *is_open = false;
            ImGui::CloseCurrentPopup();
        }

        // Modal Body (14px padding)
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgPanel);
        if (ImGui::BeginChild("##modal_body", ImVec2(width, 0.0f),
                              ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding)) {
            if (body) {
                body();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        // Modal Footer
        if (footer) {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 10.0f));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgVoid);
            if (ImGui::BeginChild("##modal_footer", ImVec2(width, 0.0f),
                                  ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding)) {
                footer();
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
        }

        ImGui::GetStateStorage()->SetBool(busy, ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || ImGui::IsAnyItemActive());
        ImGui::EndPopup();
    } else {
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }
}

// ============================================================================
// 5. Inspector Property Rows & Form Inputs
// ============================================================================
std::optional<double> ParseNumber(std::string_view text, std::string_view unit) {
    const auto trim = [](std::string_view s) {
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
        return s;
    };
    text = trim(text);
    if (!unit.empty() && text.size() > unit.size()) {
        const std::string_view tail = text.substr(text.size() - unit.size());
        if (std::equal(tail.begin(), tail.end(), unit.begin(), [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); })) {
            text = trim(text.substr(0, text.size() - unit.size()));
        }
    }
    if (text.empty() || text.size() > 40 || text.find_first_not_of("0123456789+-.,eE") != std::string_view::npos) return std::nullopt;
    std::string number(text);
    if (const size_t comma = number.find(','); comma != std::string::npos) {
        // A decimal comma. "1,500" could also be one thousand five hundred, so it is not accepted.
        const std::string_view whole = std::string_view(number).substr(0, comma);
        const bool zero = whole.find_first_of("123456789") == std::string_view::npos;
        if (number.find_first_of(".,", comma + 1) != std::string::npos || whole.find('.') != std::string_view::npos) return std::nullopt;
        if (!zero && number.size() - comma - 1 == 3) return std::nullopt;
        number[comma] = '.';
    }
    char* end = nullptr;
    const double value = std::strtod(number.c_str(), &end);
    if (end != number.c_str() + number.size() || !std::isfinite(value)) return std::nullopt;
    return value;
}

std::string GroupedNumber(int64_t n) {
    std::string text = std::to_string(n);
    for (int at = static_cast<int>(text.size()) - 3; at > 0; at -= 3) text.insert(static_cast<size_t>(at), ",");
    return text;
}

std::string FormatNumber(double value) {
    if (value == 0 || !std::isfinite(value)) return "0";
    // Six digits that matter, which is what a float can hold.
    const int decimals = std::clamp(5 - static_cast<int>(std::floor(std::log10(std::abs(value)))), 0, 12);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", decimals, value);
    std::string out = buf;
    if (out.find('.') != std::string::npos) {
        out.erase(out.find_last_not_of('0') + 1);
        if (out.back() == '.') out.pop_back();
    }
    return out == "-0" ? "0" : out;
}

namespace {

// Pasting replaces the whole number, and only when the clipboard holds exactly one. Call it before drawing
// the field `id`: it keeps the paste away from Dear ImGui, which would only leave out the letters.
std::optional<double> PastedNumber(ImGuiID id, std::string_view unit, bool whole) {
    if (ImGui::GetActiveID() != id || !ImGui::GetInputTextState(id)) return std::nullopt;
    for (const auto& [mod, key] : {std::pair{ImGuiMod_Ctrl, ImGuiKey_V}, {ImGuiMod_Shift, ImGuiKey_Insert}}) {
        if (!ImGui::IsKeyDown(mod) || !ImGui::IsKeyPressed(key)) continue;
        ImGui::SetKeyOwner(key, ImHashStr("##number_paste"), ImGuiInputFlags_LockThisFrame);
        const char* text = ImGui::GetClipboardText();
        const auto number = ParseNumber(text ? text : "", unit);
        if (number && whole && *number != std::floor(*number)) return std::nullopt;
        return number;
    }
    return std::nullopt;
}

void ReloadField(ImGuiID id) {
    if (auto* state = ImGui::GetInputTextState(id)) state->ReloadUserBufAndSelectAll();
}

struct NumberFilter {
    bool whole, negative, scientific;
};

int FilterNumberChar(ImGuiInputTextCallbackData* data) {
    const auto& allow = *static_cast<const NumberFilter*>(data->UserData);
    if (data->EventChar == ',') data->EventChar = '.';
    const ImWchar c = data->EventChar;
    const bool ok = (c >= '0' && c <= '9') || (c == '.' && !allow.whole) || (c == '-' && (allow.negative || allow.scientific)) ||
                    ((c == 'e' || c == 'E') && allow.scientific);
    return ok ? 0 : 1;
}

const RowHelp* g_row_help = nullptr;  // set while WithRowHelp draws its rows
std::string g_row_help_clicked;

// Room for the question mark behind a label, or 0 when the row has none.
float HelpMarkWidth(std::string_view label) {
    return g_row_help && g_row_help->has(label) ? 22.0f : 0.0f;
}

// The question mark behind a label, as tall as the row so that it is easy to hit.
void HelpMark(std::string_view label, ImVec2 pos, float height) {
    const float w = HelpMarkWidth(label);
    if (w == 0) return;
    ImGui::PushID(label.data(), label.data() + label.size());
    ImGui::SetCursorScreenPos(pos);
    if (ImGui::InvisibleButton("##help", ImVec2(w, height))) g_row_help_clicked = label;
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    DrawIcon(ImGui::GetWindowDrawList(), "help-circle", ImVec2(pos.x + 13, std::floor(pos.y + height * 0.5f)), 15,
             hovered || g_row_help->lit == label ? tokens::AccentHover : tokens::TextDisabled);
    ImGui::PopID();
}

// The label of a row that places its control with SameLine.
void RowLabel(std::string_view label) {
    Text(TextVariant::Label, TextTone::Secondary, label);
    if (HelpMarkWidth(label) == 0) return;
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImGui::SameLine(0, 0);
    HelpMark(label, ImVec2(b.x, a.y + 1), b.y - a.y);
}

// Dragging gives round numbers: about a thousand steps at most over the whole slider.
double SliderStep(const NumberProps& props, bool whole) {
    const double step = std::pow(10.0, std::ceil(std::log10((props.slider_max - props.slider_min) / 1000.0) - 1e-9));
    return whole ? std::max(1.0, step) : step;
}

bool NumberRow(const char* id, std::string_view label, double* value, NumberProps props, bool whole) {
    props.max = std::max(props.min, props.max);  // limits can depend on other values, which a file may have wrong
    constexpr float kFieldW = 110.0f, kSliderFieldW = 78.0f, kGap = tokens::SpaceMd, kThumb = 11.0f;
    const float kLabelW = g_row_help ? 104.0f : 84.0f;  // the same for all rows, so that the sliders line up
    const bool has_slider = props.slider_min < props.slider_max;
    const double before = *value;
    ImGui::PushID(id);
    ImFont* mono = ResolveFont(TextVariant::MonoValue);
    if (mono) ImGui::PushFont(mono);
    const float h = ImGui::GetFrameHeight();
    if (mono) ImGui::PopFont();
    const ImVec2 row = ImGui::GetCursorScreenPos();
    const float field_w = has_slider ? kSliderFieldW : kFieldW;
    const float total_w = std::max(kLabelW + field_w + kGap * 2 + 24.0f, ImGui::GetContentRegionAvail().x);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 label_sz = MeasureText(TextVariant::Label, label);
    DrawTextShadowed(dl, TextVariant::Label, ImVec2(row.x, std::floor(row.y + (h - label_sz.y) * 0.5f)), tokens::TextSecondary, label, false);
    HelpMark(label, ImVec2(row.x + label_sz.x, row.y), h);

    if (has_slider) {
        const float x = row.x + kLabelW + kGap, w = total_w - kLabelW - field_w - kGap * 2;
        ImGui::SetCursorScreenPos(ImVec2(x, row.y));
        ImGui::InvisibleButton("##slider", ImVec2(w, h));
        const bool lit = ImGui::IsItemHovered() || ImGui::IsItemActive();
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        // Pressing the thumb without moving it leaves the value alone.
        const bool moved = ImGui::IsItemActive() && (ImGui::IsItemActivated() || ImGui::GetIO().MouseDelta.x != 0);
        const double range = props.slider_max - props.slider_min;
        const auto thumb_x = [&] { return x + static_cast<float>(std::clamp((*value - props.slider_min) / range, 0.0, 1.0)) * w; };
        const float mouse_x = ImGui::GetIO().MousePos.x;
        if (moved && !(ImGui::IsItemActivated() && std::abs(mouse_x - thumb_x()) <= kThumb * 0.5f)) {
            const double step = SliderStep(props, whole);
            const double at = props.slider_min + std::clamp(static_cast<double>((mouse_x - x) / w), 0.0, 1.0) * range;
            *value = std::clamp(std::round(at / step) * step, props.slider_min, props.slider_max);
        }
        const float track_y = std::floor(row.y + (h - 4.0f) * 0.5f), cx = thumb_x();
        dl->AddRectFilled(ImVec2(x, track_y), ImVec2(x + w, track_y + 4), ToImU32(tokens::BgElevated), tokens::RadiusXs);
        dl->AddRect(ImVec2(x, track_y), ImVec2(x + w, track_y + 4), ToImU32(tokens::Border), tokens::RadiusXs);
        const ImVec2 a(std::floor(cx - kThumb * 0.5f), std::floor(row.y + (h - kThumb) * 0.5f)), b(a.x + kThumb, a.y + kThumb);
        dl->AddRectFilled(a, b, ToImU32(lit ? tokens::AccentHover : tokens::Accent), tokens::RadiusXs);
        dl->AddRect(a, b, ToImU32(ColorFromRGBA(255, 255, 255, 0.25f)), tokens::RadiusXs);
    }

    ImGui::SetCursorScreenPos(ImVec2(row.x + total_w - field_w, row.y));
    const ImGuiID field = ImGui::GetID("##field");
    if (const auto pasted = PastedNumber(field, props.unit, whole)) {
        *value = std::clamp(*pasted, props.min, props.max);
        ReloadField(field);
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s", FormatNumber(*value).c_str());
    NumberFilter filter{whole, props.min < 0, props.scientific};
    if (mono) ImGui::PushFont(mono);
    ImGui::SetNextItemWidth(field_w);
    const bool typed = ImGui::InputText("##field", buf, sizeof(buf), ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_CallbackCharFilter, FilterNumberChar, &filter);
    const float text_w = ImGui::CalcTextSize(buf).x;
    if (mono) ImGui::PopFont();
    if (typed) {
        if (const auto number = ParseNumber(buf); number && !(whole && *number != std::floor(*number))) *value = std::clamp(*number, props.min, props.max);
    }
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const float pad = ImGui::GetStyle().FramePadding.x;
    const ImVec2 unit_sz = MeasureText(TextVariant::MonoChip, props.unit);
    if (!props.unit.empty() && text_w + unit_sz.x + pad * 2 + tokens::SpaceXs <= b.x - a.x) {
        DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(std::floor(b.x - pad - unit_sz.x), std::floor(a.y + (h - unit_sz.y) * 0.5f)),
                         tokens::TextDisabled, props.unit, false);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && !ImGui::IsItemActive()) {
        const std::string limits = core::Say("common.from_to", {{"from", FormatNumber(props.min)}, {"to", FormatNumber(props.max)}}) + (props.unit.empty() ? "" : " ") + std::string(props.unit);
        Tooltip(limits.c_str());
    }
    ImGui::SetCursorScreenPos(row);
    ImGui::Dummy(ImVec2(total_w, h));
    ImGui::PopID();
    return *value != before;
}

template <typename T>
bool NumberRowOf(const char* id, std::string_view label, T* value, const NumberProps& props) {
    double v = static_cast<double>(*value);
    if (!NumberRow(id, label, &v, props, !std::is_floating_point_v<T>)) return false;
    const T next = static_cast<T>(v);
    if (next == *value) return false;
    *value = next;
    return true;
}

}  // namespace

bool PropertyNumber(const char* id, std::string_view label, float* value, const NumberProps& props) { return NumberRowOf(id, label, value, props); }
bool PropertyNumber(const char* id, std::string_view label, int* value, const NumberProps& props) { return NumberRowOf(id, label, value, props); }
bool PropertyNumber(const char* id, std::string_view label, uint32_t* value, const NumberProps& props) { return NumberRowOf(id, label, value, props); }

std::string WithRowHelp(const RowHelp& help, const std::function<void()>& rows) {
    g_row_help = &help;
    g_row_help_clicked.clear();
    rows();
    g_row_help = nullptr;
    return std::exchange(g_row_help_clicked, {});
}

bool PropertyInputText(
    const char* id,
    std::string_view label,
    char* buffer,
    size_t buffer_size,
    float input_width) {
    ImGui::PushID(id);
    const float row_x = ImGui::GetCursorPosX(), avail_w = ImGui::GetContentRegionAvail().x;
    Text(TextVariant::Label, TextTone::Secondary, label);
    ImGui::SameLine(row_x + std::max(80.0f, avail_w - input_width));

    ImFont* mono = ResolveFont(TextVariant::MonoValue);
    if (mono) ImGui::PushFont(mono);
    ImGui::SetNextItemWidth(input_width);
    const bool changed = ImGui::InputText("##prop_in", buffer, buffer_size);
    if (mono) ImGui::PopFont();

    ImGui::PopID();
    return changed;
}

bool PropertySelect(
    const char* id,
    std::string_view label,
    int* current_index,
    std::span<const char* const> options,
    float select_width) {
    if (!current_index || options.empty()) {
        return false;
    }
    ImGui::PushID(id);
    const float row_x = ImGui::GetCursorPosX(), avail_w = ImGui::GetContentRegionAvail().x;
    RowLabel(label);
    ImGui::SameLine(row_x + std::max(80.0f, avail_w - select_width));

    const int safe_idx = std::clamp(*current_index, 0, static_cast<int>(options.size()) - 1);
    bool changed = false;

    ImFont* mono = ResolveFont(TextVariant::MonoValue);
    if (mono) ImGui::PushFont(mono);
    ImGui::SetNextItemWidth(select_width);
    if (ImGui::BeginCombo("##prop_sel", options[static_cast<size_t>(safe_idx)])) {
        for (int i = 0; i < static_cast<int>(options.size()); ++i) {
            const bool is_sel = (i == safe_idx);
            if (ImGui::Selectable(options[static_cast<size_t>(i)], is_sel)) {
                *current_index = i;
                changed = true;
            }
            if (is_sel) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    if (mono) ImGui::PopFont();

    ImGui::PopID();
    return changed;
}

bool ColorSelect(const char* id, int* current_index, std::span<const ColorOption> options, float width) {
    if (!current_index || options.empty()) return false;
    const ColorOption& now = options[static_cast<size_t>(std::clamp(*current_index, 0, static_cast<int>(options.size()) - 1))];
    const std::string shown(now.chosen_text.empty() ? now.text : now.chosen_text);
    ImVec4 color = now.color;
    if (now.faint) color.w *= 0.6f;
    bool changed = false;
    ImFont* font = ResolveFont(TextVariant::Label);
    if (font) ImGui::PushFont(font);
    ImGui::SetNextItemWidth(width);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(tokens::SpaceSm, ImGui::GetStyle().FramePadding.y));
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    const bool open = ImGui::BeginCombo(id, shown.c_str(), ImGuiComboFlags_NoArrowButton | ImGuiComboFlags_HeightLargest);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (open) {
        for (int i = 0; i < static_cast<int>(options.size()); ++i) {
            const ColorOption& o = options[static_cast<size_t>(i)];
            ImGui::PushStyleColor(ImGuiCol_Text, o.color);
            ImGui::PushID(i);  // two options may have the same text
            if (ImGui::Selectable(std::string(o.text).c_str(), i == *current_index) && i != *current_index) {
                *current_index = i;
                changed = true;
            }
            ImGui::PopID();
            ImGui::PopStyleColor();
        }
        ImGui::EndCombo();
    }
    if (font) ImGui::PopFont();
    return changed;
}

namespace {
// Where the columns of a MatchRow start, and how wide the list is.
struct MatchColumns {
    float arrow, choice, choice_w, status;
};
MatchColumns MatchColumnsOf(float w) {
    constexpr float kArrow = 26, kStatus = 118;
    const float name = std::floor((w - kArrow - kStatus) * 0.46f);
    return {name, name + kArrow, w - kStatus - name - kArrow, w - kStatus + tokens::SpaceLg};
}
}  // namespace

void MatchHeader(std::string_view name, std::string_view choice) {
    const MatchColumns at = MatchColumnsOf(ImGui::GetContentRegionAvail().x);
    const float x = ImGui::GetCursorPosX();
    Text(TextVariant::Label, TextTone::Secondary, name);
    ImGui::SameLine(x + at.choice);
    Text(TextVariant::Label, TextTone::Secondary, choice);
}

bool MatchRow(const char* id, const MatchRowProps& props, int* current_index, std::span<const std::string> options) {
    if (!current_index || options.empty()) return false;
    ImGui::PushID(id);
    const MatchColumns at = MatchColumnsOf(ImGui::GetContentRegionAvail().x);
    const float x = ImGui::GetCursorPosX();
    ImGui::BeginGroup();
    ShortText(TextVariant::Body, TextTone::Primary, props.name, at.arrow);
    ShortText(TextVariant::Label, TextTone::Secondary, props.detail, at.arrow);
    ImGui::EndGroup();
    ImGui::SameLine(x + at.choice);
    ImGui::BeginGroup();
    std::vector<ColorOption> choices;
    for (const auto& o : options) choices.push_back({o, tokens::TextPrimary});
    choices.front().color = tokens::TextSecondary;
    const bool changed = ColorSelect("##choice", current_index, choices, at.choice_w);
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    if (!props.reason.empty()) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + at.choice_w);
        TextColored(TextVariant::Label, props.color, props.reason);
        ImGui::PopTextWrapPos();
    }
    ImGui::EndGroup();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float mid = std::floor((a.y + b.y) * 0.5f);
    DrawIcon(dl, "arrow-right", ImVec2(a.x - 13, mid), 14, tokens::TextSecondary);
    const ImVec2 size = MeasureText(TextVariant::Label, props.status);
    const ImVec2 status(a.x - at.choice + at.status, std::floor(mid - size.y * 0.5f));
    DrawTextShadowed(dl, TextVariant::Label, status, props.color, props.status, false);
    if (!props.tip.empty()) {
        constexpr float kMark = 14;
        const float mark = status.x + size.x + tokens::SpaceXs + kMark * 0.5f;
        const bool hovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(ImVec2(status.x, a.y), ImVec2(mark + kMark * 0.5f, b.y));
        DrawIcon(dl, "help-circle", ImVec2(mark, mid), kMark, hovered ? tokens::AccentHover : tokens::TextDisabled);
        if (hovered) Tooltip(std::string(props.tip).c_str());
    }
    ImGui::PopID();
    return changed;
}

void PropertyValue(
    std::string_view label,
    std::string_view mono_value,
    const ImVec4& value_color) {
    const float avail_w = ImGui::GetContentRegionAvail().x;
    RowLabel(label);
    const ImVec2 val_sz = MeasureText(TextVariant::MonoValue, mono_value);
    ImGui::SameLine(std::max(72.0f, avail_w - val_sz.x));
    TextColored(TextVariant::MonoValue, value_color, mono_value);
}

bool PropertyVec3(const char* id, std::string_view label, float* xyz, float speed, const char* fmt) {
    ImGui::PushID(id);
    Text(TextVariant::Label, TextTone::Secondary, label);
    ImFont* mono = ResolveFont(TextVariant::MonoValue);
    if (mono) ImGui::PushFont(mono);
    ImGui::SetNextItemWidth(-1.0f);
    bool changed = false;
    ImGui::PushID("##v3");
    for (int i = 0; i < 3; ++i) {  // the ids DragFloat3 gives its fields
        ImGui::PushID(i);
        const ImGuiID field = ImGui::GetID("");
        ImGui::PopID();
        if (const auto pasted = PastedNumber(field, {}, false)) {
            xyz[i] = static_cast<float>(std::clamp(*pasted, -1e9, 1e9));
            ReloadField(field);
            changed = true;
        }
    }
    ImGui::PopID();
    changed |= ImGui::DragFloat3("##v3", xyz, speed, 0.0f, 0.0f, fmt);
    if (mono) ImGui::PopFont();
    ImGui::PopID();
    return changed;
}

bool PropertyString(const char* id, std::string_view label, std::string* value, float input_width) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", value->c_str());
    if (!PropertyInputText(id, label, buf, sizeof(buf), input_width)) {
        return false;
    }
    *value = buf;
    return true;
}

bool PropertyToggle(const char* id, std::string_view label, bool* value, const char* tooltip) {
    ImGui::PushID(id);
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    RowLabel(label);
    ImGui::SameLine(std::max(80.0f, right - ImGui::GetFrameHeight()));
    const bool changed = ImGui::Checkbox("##tg", value);
    if (tooltip && ImGui::IsItemHovered()) Tooltip(tooltip);
    ImGui::PopID();
    return changed;
}

bool TextField(const char* id, const char* placeholder, char* buffer, size_t buffer_size, float width) {
    ImFont* mono = ResolveFont(TextVariant::MonoValue);
    if (mono) ImGui::PushFont(mono);
    if (width != 0.0f) ImGui::SetNextItemWidth(width);
    const bool changed = ImGui::InputTextWithHint(id, placeholder ? placeholder : "", buffer, buffer_size);
    if (mono) ImGui::PopFont();
    return changed;
}

void CodeView(const char* id, const std::string& text, float height) {
    ImFont* mono = ResolveFont(TextVariant::MonoValue);
    if (mono) ImGui::PushFont(mono);
    // Read-only, so the text is never written to.
    ImGui::InputTextMultiline(id, const_cast<char*>(text.c_str()), text.size() + 1, ImVec2(-FLT_MIN, height), ImGuiInputTextFlags_ReadOnly);
    if (mono) ImGui::PopFont();
}

bool ChoiceRow(const char* id, const ChoiceRowProps& props) {
    constexpr float kPad = 10, kDot = 6, kGap = 14;
    const float line = MeasureText(TextVariant::Body, "Ag").y, small = MeasureText(TextVariant::Label, "Ag").y;
    const float w = std::max(120.0f, ImGui::GetContentRegionAvail().x), h = line + small + 16;
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h)) && !props.disabled;
    const bool hovered = ImGui::IsItemHovered();
    if (hovered && !props.disabled) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (hovered && props.tooltip) Tooltip(props.tooltip);

    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (props.selected || (hovered && !props.disabled)) {
        dl->AddRectFilled(a, b, ToImU32(props.selected ? tokens::BgElevated : tokens::BgHover), tokens::RadiusSm);
    }
    const ImVec2 dot(std::floor(a.x + kPad + kDot), std::floor((a.y + b.y) * 0.5f));
    dl->AddCircle(dot, kDot, ToImU32(props.selected ? tokens::Accent : props.disabled ? tokens::Border : tokens::TextSecondary), 0, 1.5f);
    if (props.selected) dl->AddCircleFilled(dot, kDot - 3, ToImU32(tokens::Accent));

    const ImVec4 strong = props.disabled ? tokens::TextDisabled : tokens::TextPrimary, soft = props.disabled ? tokens::TextDisabled : tokens::TextSecondary;
    float right = b.x - kPad;
    if (!props.chip.empty()) {
        const ImVec2 size = MeasureText(TextVariant::MonoChip, props.chip);
        const ImVec2 min(std::floor(right - size.x - 12), std::floor((a.y + b.y - size.y) * 0.5f) - 2), max(min.x + size.x + 12, min.y + size.y + 4);
        const ChipColors colors = GetChipColors(props.tone);
        dl->AddRectFilled(min, max, ToImU32(colors.background), tokens::RadiusSm);
        dl->AddRect(min, max, ToImU32(colors.border), tokens::RadiusSm);
        DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(min.x + 6, min.y + 2), colors.text, props.chip, false);
        right = min.x - kPad;
    }
    const float x = dot.x + kDot + kGap, y = std::floor(a.y + 7);
    dl->PushClipRect(a, ImVec2(right, b.y), true);
    DrawTextShadowed(dl, TextVariant::Body, ImVec2(x, y), strong, props.title, false);
    DrawTextShadowed(dl, TextVariant::Body, ImVec2(x + std::max(130.0f, MeasureText(TextVariant::Body, props.title).x + kGap), y), soft, props.value, false);
    DrawTextShadowed(dl, TextVariant::Label, ImVec2(x, y + line + 2), soft, props.detail, false);
    dl->PopClipRect();
    return clicked;
}

void ActionRow(const char* id, const ActionRowProps& props, const std::function<void()>& actions) {
    ImGui::PushID(id);
    const float line = MeasureText(TextVariant::Body, "Ag").y, small = MeasureText(TextVariant::Label, "Ag").y;
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const float w = std::max(120.0f, ImGui::GetContentRegionAvail().x), h = line + small + 14;
    // The size of the buttons is only known once drawn, so each frame uses that of the last one.
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID width_id = ImGui::GetID("##width"), height_id = ImGui::GetID("##height");
    const float actions_w = storage->GetFloat(width_id), actions_h = storage->GetFloat(height_id);
    const float right = a.x + w - actions_w;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(a, ImVec2(right - tokens::SpaceMd, a.y + h), true);
    const float y = std::floor(a.y + 6);
    DrawTextShadowed(dl, TextVariant::Body, ImVec2(a.x, y), tokens::TextPrimary, props.title, false);
    if (!props.chip.empty()) {
        const ImVec2 size = MeasureText(TextVariant::MonoChip, props.chip);
        const ImVec2 min(std::floor(a.x + MeasureText(TextVariant::Body, props.title).x + tokens::SpaceMd), std::floor(y + (line - size.y) * 0.5f) - 2);
        const ImVec2 max(min.x + size.x + 12, min.y + size.y + 4);
        const ChipColors colors = GetChipColors(props.tone);
        dl->AddRectFilled(min, max, ToImU32(colors.background), tokens::RadiusSm);
        dl->AddRect(min, max, ToImU32(colors.border), tokens::RadiusSm);
        DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(min.x + 6, min.y + 2), colors.text, props.chip, false);
    }
    DrawTextShadowed(dl, TextVariant::Label, ImVec2(a.x, y + line + 2), tokens::TextSecondary, props.detail, false);
    dl->PopClipRect();

    ImGui::SetCursorScreenPos(ImVec2(right, std::floor(a.y + (h - actions_h) * 0.5f)));
    ImGui::BeginGroup();
    if (actions) actions();
    ImGui::EndGroup();
    const ImVec2 size = ImGui::GetItemRectSize();
    storage->SetFloat(width_id, size.x);
    storage->SetFloat(height_id, size.y);
    ImGui::SetCursorScreenPos(a);
    ImGui::Dummy(ImVec2(w, h));
    ImGui::PopID();
}

void Paragraph(TextVariant variant, TextTone tone, std::string_view text) {
    ImGui::PushTextWrapPos(0.0f);
    Text(variant, tone, text);
    ImGui::PopTextWrapPos();
}

void ShortText(TextVariant variant, TextTone tone, std::string_view text, float max_w) {
    const std::string shown = FitText(variant, text, max_w);
    Text(variant, tone, shown);
    if (shown.size() != text.size() && ImGui::IsItemHovered()) Tooltip(std::string(text).c_str());
}

void Gap(float height) { ImGui::Dummy(ImVec2(0.0f, height)); }

float BarArea::CenterY(float item_height) const noexcept { return std::floor(min.y + (height - item_height) * 0.5f); }

BarArea DrawBar(float height, const ImVec4& fill) {
    const BarArea bar{ImGui::GetCursorScreenPos(), ImGui::GetContentRegionAvail().x, height};
    const ImVec2 max(bar.Right(), bar.min.y + height);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(bar.min, max, ToImU32(fill));
    dl->AddLine(ImVec2(bar.min.x, max.y - 1), ImVec2(max.x, max.y - 1), ToImU32(tokens::Border));
    return bar;
}

float AppBrand(const BarArea& bar, std::string_view version) {
    constexpr float kLogo = 24.0f;
    float x = bar.min.x + tokens::SpaceLg;
    ImGui::SetCursorScreenPos(ImVec2(x, bar.CenterY(kLogo)));
    AppLogo(kLogo);
    x += kLogo;

    if (!version.empty()) {
        const std::string label = "v" + std::string(version);
        const ImVec2 size = MeasureText(TextVariant::MonoValue, label);
        x += tokens::SpaceMd;
        ImGui::SetCursorScreenPos(ImVec2(x, bar.CenterY(size.y)));
        Text(TextVariant::MonoValue, TextTone::Secondary, label);
        x += size.x;
    }
    return x;
}

bool MenuItem(const char* label, const MenuItemProps& props) {
    return ImGui::MenuItem(label, props.shortcut, props.selected, !props.disabled);
}

void SubMenu(const char* label, const std::function<void()>& items, bool disabled) {
    if (!ImGui::BeginMenu(label, !disabled)) return;
    items();
    ImGui::EndMenu();
}

void MenuPopup(const char* id, const std::function<void()>& items) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(tokens::SpaceSm, tokens::SpaceSm));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(tokens::SpaceMd, tokens::SpaceSm));
    if (ImGui::BeginPopup(id)) {
        items();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void HoverCard(const char* id, float right, float width, const std::function<void()>& body) {
    constexpr float kStay = 0.25f;  // seconds, enough to cross the gap between the item and the card
    ImGuiStorage* memory = ImGui::GetStateStorage();
    const ImGuiID open_until = ImGui::GetID(id), dismissed = open_until + 1;
    const float now = static_cast<float>(ImGui::GetTime());
    const bool on_item = ImGui::IsItemHovered();
    const float top = ImGui::GetItemRectMax().y + tokens::SpaceXs;
    if (!on_item) memory->SetBool(dismissed, false);
    if (ImGui::IsItemClicked()) {
        memory->SetBool(dismissed, true);
        memory->SetFloat(open_until, 0);
    }
    if (on_item && !memory->GetBool(dismissed)) memory->SetFloat(open_until, now + kStay);
    if (memory->GetFloat(open_until) <= now) return;

    ImGui::SetNextWindowPos(ImVec2(right - width, top));
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0), ImVec2(width, FLT_MAX));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(tokens::SpaceLg, tokens::SpaceLg));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, tokens::RadiusLg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, tokens::BgPanel);
    ImGui::PushStyleColor(ImGuiCol_Border, tokens::Border);
    ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
                                  ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
    if (ImGui::IsWindowAppearing()) ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) memory->SetFloat(open_until, now + kStay);
    body();
    ImGui::End();
}

void Tooltip(const char* text) { ImGui::SetTooltip("%s", text); }

int SearchMenu(const char* placeholder, std::span<const SearchMenuItem> items, SearchMenuState* state) {
    constexpr float kWidth = 340.0f, kMaxHeight = 330.0f, kRowH = 23.0f, kGroupH = 24.0f, kHintX = 112.0f;
    if (ImGui::IsWindowAppearing()) {
        *state = {};
        ImGui::SetKeyboardFocusHere();
    }
    if (SearchInput("##search", placeholder, state->text, sizeof(state->text), kWidth)) state->highlighted = 0;

    const auto contains = [&](std::string_view text) {
        const std::string_view want = state->text;
        return std::search(text.begin(), text.end(), want.begin(), want.end(), [](unsigned char a, unsigned char b) {
                   return std::tolower(a) == std::tolower(b);
               }) != text.end() || want.empty();
    };
    std::vector<int> shown;
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        const auto& item = items[static_cast<size_t>(i)];
        if (contains(item.label) || contains(item.group) || contains(item.hint)) shown.push_back(i);
    }
    // A match in the name comes before one in the description when Enter is pressed.
    if (state->text[0] && state->highlighted == 0) {
        for (size_t i = 0; i < shown.size(); ++i) {
            if (contains(items[static_cast<size_t>(shown[i])].label)) {
                state->highlighted = static_cast<int>(i);
                break;
            }
        }
    }
    const int count = static_cast<int>(shown.size());
    int step = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) step = 1;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) step = -1;
    state->highlighted = std::clamp(state->highlighted + step, 0, std::max(0, count - 1));
    int picked = -1;
    if (count > 0 && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
        picked = shown[static_cast<size_t>(state->highlighted)];
    }

    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::BeginChild("##items", ImVec2(kWidth, kMaxHeight));
    if (count == 0) Text(TextVariant::Label, TextTone::Secondary, core::Word("common.nothing_found"));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    std::string_view group;
    for (int i = 0; i < count; ++i) {
        const int index = shown[static_cast<size_t>(i)];
        const auto& item = items[static_cast<size_t>(index)];
        if (item.group != group) {
            group = item.group;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const ImVec2 sz = MeasureText(TextVariant::CardTitle, group);
            DrawTextShadowed(dl, TextVariant::CardTitle, ImVec2(at.x + tokens::SpaceSm, std::floor(at.y + (kGroupH - sz.y) * 0.5f)),
                             tokens::TextDisabled, group, false);
            ImGui::Dummy(ImVec2(1, kGroupH));
        }
        ImGui::PushID(index);
        const ImVec2 a = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        if (ImGui::InvisibleButton("##item", ImVec2(w, kRowH))) picked = index;
        const ImVec2 moved = ImGui::GetIO().MouseDelta;
        if (ImGui::IsItemHovered() && (moved.x != 0 || moved.y != 0)) state->highlighted = i;
        if (i == state->highlighted) {
            dl->AddRectFilled(a, ImVec2(a.x + w, a.y + kRowH), ToImU32(tokens::BgHover), tokens::RadiusSm);
            if (step != 0) ImGui::SetScrollHereY(0.5f);
        }
        const auto draw = [&](TextVariant variant, float x, const ImVec4& color, std::string_view text) {
            const ImVec2 sz = MeasureText(variant, text);
            DrawTextShadowed(dl, variant, ImVec2(a.x + x, std::floor(a.y + (kRowH - sz.y) * 0.5f)), color, text, false);
        };
        draw(TextVariant::Body, tokens::SpaceSm, tokens::TextPrimary, item.label);
        draw(TextVariant::Label, kHintX, tokens::TextSecondary, item.hint);
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopItemFlag();
    if (picked >= 0 || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    return picked;
}

void ContextMenu(const char* id, const std::function<void()>& items) {
    ImGui::OpenPopupOnItemClick(id, ImGuiPopupFlags_MouseButtonRight);
    MenuPopup(id, items);
}

void MenuBarMenu(const char* label, const std::function<void()>& items, bool can_switch) {
    const std::string popup = std::string("##menu_") + label;
    const bool clicked = Button(label, {.variant = ButtonVariant::Ghost, .size = ButtonSize::Sm});
    const ImVec2 below(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 2);
    const bool any_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    if (clicked || (can_switch && any_open && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup) &&
                    !ImGui::IsPopupOpen(popup.c_str()))) {
        ImGui::OpenPopup(popup.c_str());
    }
    ImGui::SetNextWindowPos(below);
    MenuPopup(popup.c_str(), items);
}

bool SearchInput(
    const char* id,
    const char* placeholder,
    char* buffer,
    size_t buffer_size,
    float width) {
    return TextField(id, placeholder, buffer, buffer_size, width);
}

// ============================================================================
// 6. Navigation, Hierarchy, Assets, Blueprint Chrome, Scrubber & Status/Toast
// ============================================================================
bool HubNavItem(const char* id, std::string_view label, bool active) {
    const float w = std::max(80.0f, ImGui::GetContentRegionAvail().x);
    constexpr float kHeight = 34.0f;

    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, kHeight));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    const ImVec2 p_min = ImGui::GetItemRectMin();
    const ImVec2 p_max = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (active) {
        dl->AddRectFilled(p_min, p_max, ToImU32(tokens::BgElevated), tokens::RadiusSm);
        // box-shadow: inset 3px 0 0 var(--accent)
        dl->AddRectFilled(p_min, ImVec2(p_min.x + 3.0f, p_max.y), ToImU32(tokens::Accent), tokens::RadiusXs);
    } else if (hovered) {
        dl->AddRectFilled(p_min, p_max, ToImU32(tokens::BgHover), tokens::RadiusSm);
    }

    const ImVec2 txt_sz = MeasureText(TextVariant::Body, label);
    const ImVec4 txt_col = (active || hovered) ? tokens::TextPrimary : tokens::TextSecondary;
    DrawTextShadowed(
        dl,
        TextVariant::Body,
        ImVec2(p_min.x + 10.0f, std::floor(p_min.y + (kHeight - txt_sz.y) * 0.5f)),
        txt_col,
        label,
        false);

    return clicked;
}

namespace {

void DrawTreeArrow(ImDrawList* dl, FolderArrow arrow, ImVec2 left_middle) {
    const float x = left_middle.x, y = left_middle.y;
    const ImU32 color = ToImU32(tokens::TextSecondary);
    if (arrow == FolderArrow::Open) {
        dl->AddTriangleFilled(ImVec2(x + 1, y - 2), ImVec2(x + 8, y - 2), ImVec2(x + 4.5f, y + 3), color);
    } else if (arrow == FolderArrow::Closed) {
        dl->AddTriangleFilled(ImVec2(x + 2, y - 4), ImVec2(x + 7, y), ImVec2(x + 2, y + 4), color);
    }
}

}  // namespace

bool Foldout(const char* id, std::string_view label) {
    bool* open = ImGui::GetStateStorage()->GetBoolRef(ImGui::GetID(id));
    const float height = MeasureText(TextVariant::Control, label).y + 8;
    if (ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x), height))) *open = !*open;
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const ImVec2 a = ImGui::GetItemRectMin();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawTreeArrow(dl, *open ? FolderArrow::Open : FolderArrow::Closed, ImVec2(a.x, std::floor(a.y + height * 0.5f)));
    DrawTextShadowed(dl, TextVariant::Control, ImVec2(a.x + 13, a.y + 4), ImGui::IsItemHovered() ? tokens::TextPrimary : tokens::TextSecondary, label, false);
    return *open;
}

bool InlineRename(const char* id, std::string* value, bool* focus, float width) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", value->c_str());
    if (*focus) {
        ImGui::SetKeyboardFocusHere();
        *focus = false;
    }
    ImGui::SetNextItemWidth(width);
    if (ImGui::InputText(id, buf, sizeof(buf), ImGuiInputTextFlags_AutoSelectAll)) *value = buf;
    return ImGui::IsItemDeactivated();
}

namespace {

// Matches .tree-row (8px), .t-i1 (20px), .t-i2 (34px).
float HierarchyIndent(int level) {
    return level <= 0 ? 8.0f : 20.0f + 14.0f * static_cast<float>(level - 1);
}
constexpr float kHierarchyArrowWidth = 11.0f;
constexpr float kHierarchyIconGap = 5.0f;
constexpr float kRowSwitchWidth = 20.0f;

}  // namespace

float HierarchyLabelOffset(int indent_level) {
    return HierarchyIndent(indent_level) + kHierarchyArrowWidth + tokens::TreeIconSize + kHierarchyIconGap;
}

TreeRowClick HierarchyTreeRow(const char* id, const TreeRowProps& props) {
    constexpr float kRowH = 27.0f, kSwitchIcon = 14.0f;
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(std::max(80.0f, ImGui::GetContentRegionAvail().x), kRowH));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax(), mouse = ImGui::GetIO().MousePos;
    const float mid = std::floor((a.y + b.y) * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (props.selected) {
        dl->AddRectFilled(a, b, ToImU32(tokens::TreeSelectedBg), tokens::RadiusSm);
        dl->AddRectFilled(a, ImVec2(a.x + 2.0f, b.y), ToImU32(tokens::Accent));
    } else if (hovered) {
        dl->AddRectFilled(a, b, ToImU32(tokens::BgHover), tokens::RadiusSm);
    }

    // From below the arrow of each row above to this one. A row begins one pixel after the one before it.
    const float left = a.x + HierarchyIndent(props.depth);
    const ImU32 line = ToImU32(tokens::TreeLine);
    for (int level = 0; level < std::min(props.depth, 64); ++level) {
        const float x = std::floor(a.x + HierarchyIndent(level) + 1.0f);
        const bool on = props.lines >> level & 1, own = level == props.depth - 1;
        if (on || own) dl->AddRectFilled(ImVec2(x, a.y - 1), ImVec2(x + 1, on ? b.y : mid + 1), line);
        if (own) dl->AddRectFilled(ImVec2(x, mid), ImVec2(props.arrow == FolderArrow::None ? left + 8 : left - 3, mid + 1), line);
    }
    DrawTreeArrow(dl, props.arrow, ImVec2(left - 3, mid));
    if (!props.icon.empty()) {
        ImVec4 color = props.color;
        if (props.faded) color.w *= 0.4f;
        DrawIcon(dl, props.icon, ImVec2(left + kHierarchyArrowWidth + tokens::TreeIconSize * 0.5f, mid), tokens::TreeIconSize, color);
    }

    TreeRowClick on = props.arrow != FolderArrow::None && mouse.x < left + 12 ? TreeRowClick::Arrow : TreeRowClick::Row;
    float right = b.x - 2;
    const auto cell = [&](std::string_view icon, const ImVec4& color, std::string_view tip) {
        const bool over = hovered && mouse.x >= right - kRowSwitchWidth && mouse.x < right;
        DrawIcon(dl, icon, ImVec2(right - kRowSwitchWidth * 0.5f, mid), kSwitchIcon, color);
        if (over && !tip.empty()) Tooltip(std::string(tip).c_str());
        return over;
    };
    const auto button = [&](RowSwitch state, std::string_view on_icon, std::string_view off_icon, std::string_view tip, TreeRowClick click) {
        if (state == RowSwitch::None) return;
        if (state != RowSwitch::Off || hovered) {
            const bool over = hovered && mouse.x >= right - kRowSwitchWidth && mouse.x < right;
            const ImVec4& color = state == RowSwitch::Fixed ? tokens::TextDisabled : over ? tokens::TextPrimary : tokens::TextSecondary;
            if (cell(state == RowSwitch::Off ? off_icon : on_icon, color, tip)) on = state == RowSwitch::Fixed ? TreeRowClick::None : click;
        }
        right -= kRowSwitchWidth;  // the other one stays in its place
    };
    button(props.locked, "lock", "lock-open", props.locked_tip, TreeRowClick::Locked);
    button(props.hidden, "eye-off", "eye", props.hidden_tip, TreeRowClick::Hidden);
    // The name has the room of buttons that are not showing.
    if (!hovered) {
        const auto free = [](RowSwitch s) { return s == RowSwitch::Off; };
        if (free(props.hidden)) right += kRowSwitchWidth;
        if (free(props.hidden) && free(props.locked)) right += kRowSwitchWidth;
    }
    if (!props.warning.empty()) {
        cell("alert-triangle", tokens::Warning, props.warning);
        right -= kRowSwitchWidth;
    }

    const float text_x = a.x + HierarchyLabelOffset(props.depth);
    const std::string label = FitText(TextVariant::TreeItem, props.label, std::max(10.0f, right - text_x - 2));
    const ImVec4& text = props.faded ? tokens::TextDisabled : props.selected || hovered ? tokens::TextPrimary : tokens::TextSecondary;
    DrawTextShadowed(dl, TextVariant::TreeItem, ImVec2(text_x, std::floor(a.y + (kRowH - MeasureText(TextVariant::TreeItem, label).y) * 0.5f)), text, label, false);
    if (hovered && label.size() != props.label.size() && on == TreeRowClick::Row && mouse.x < right) Tooltip(std::string(props.label).c_str());
    return clicked ? on : TreeRowClick::None;
}

std::string_view AssetIconName(AssetIcon icon) noexcept {
    switch (icon) {
        case AssetIcon::Folder:     return "folder";
        case AssetIcon::Mesh:       return "hexagon-3d";
        case AssetIcon::Thruster:   return "rocket";
        case AssetIcon::Hinge:      return "angle";
        case AssetIcon::Piston:     return "arrow-bar-both";
        case AssetIcon::RayFan:     return "topology-star-3";
        case AssetIcon::Sonar:      return "volume";
        case AssetIcon::Radar:      return "radar";
        case AssetIcon::Altimeter:  return "arrow-bar-to-down";
        case AssetIcon::DepthGrid:  return "grid-dots";
        case AssetIcon::Tracker:    return "focus-2";
        case AssetIcon::Spawn:      return "map-pin";
        case AssetIcon::Goal:       return "target";
        case AssetIcon::Kill:       return "skull";
        case AssetIcon::Terrain:    return "mountain";
        case AssetIcon::Cylinder:   return "cylinder";
        case AssetIcon::Sphere:     return "sphere";
        case AssetIcon::Box:        return "cube";
        case AssetIcon::Blueprint:  return "schema";
        case AssetIcon::Checkpoint: return "bookmark-check";
        case AssetIcon::Container:  return "box-multiple";
        case AssetIcon::World:      return "world";
        case AssetIcon::Robot:      return "robot";
    }
    return "cube";
}

bool AssetTile(
    const char* id,
    AssetIcon icon,
    const ImVec4& color,
    std::string_view name,
    std::string_view type,
    bool selected,
    ImVec2 size,
    bool dimmed) {
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(std::max(60.0f, size.x), std::max(70.0f, size.y)));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(dimmed ? ImGuiMouseCursor_NotAllowed : ImGuiMouseCursor_Hand);

    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float thumb_y = a.y + tokens::AssetThumbHeight;
    dl->AddRectFilled(a, b, ToImU32(hovered ? tokens::BgElevated : tokens::BgPanel), tokens::RadiusSm);
    dl->AddRectFilled(a, ImVec2(b.x, thumb_y), ToImU32(tokens::BgInset), tokens::RadiusSm, ImDrawFlags_RoundCornersTop);
    dl->AddRectFilled(ImVec2(a.x, thumb_y), ImVec2(b.x, thumb_y + 3), ToImU32(dimmed ? tokens::Border : color));
    DrawIcon(dl, AssetIconName(icon), ImVec2((a.x + b.x) * 0.5f, (a.y + thumb_y) * 0.5f), kIconSize, dimmed ? tokens::TextDisabled : color);
    if (selected) {
        dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), ToImU32(tokens::Accent, 0.45f), tokens::RadiusSm);
    }
    dl->AddRect(a, b, ToImU32(selected ? tokens::Accent : hovered ? tokens::TileBorderHover : tokens::Border), tokens::RadiusSm);

    const float text_w = b.x - a.x - 12;
    const float name_y = thumb_y + 7;
    DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(a.x + 6, name_y), dimmed ? tokens::TextDisabled : tokens::TextPrimary,
                     FitText(TextVariant::MonoChip, name, text_w), false);
    DrawTextShadowed(dl, TextVariant::Label, ImVec2(a.x + 6, name_y + MeasureText(TextVariant::MonoChip, "A").y + 2),
                     dimmed ? tokens::TextDisabled : tokens::TextSecondary, FitText(TextVariant::Label, type, text_w), false);
    return clicked;
}

bool FolderTreeRow(
    const char* id,
    std::string_view label,
    int depth,
    const ImVec4& color,
    int count,
    FolderArrow arrow,
    bool selected,
    bool* arrow_clicked) {
    constexpr float kRowH = 24.0f;
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(std::max(80.0f, ImGui::GetContentRegionAvail().x), kRowH));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const float mid = std::floor((a.y + b.y) * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (selected) {
        dl->AddRectFilled(a, b, ToImU32(tokens::TreeSelectedBg), tokens::RadiusSm);
        dl->AddRectFilled(a, ImVec2(a.x + 2, b.y), ToImU32(tokens::Accent));
    } else if (hovered) {
        dl->AddRectFilled(a, b, ToImU32(tokens::BgHover), tokens::RadiusSm);
    }

    float x = a.x + 6 + 12.0f * static_cast<float>(depth);
    DrawTreeArrow(dl, arrow, ImVec2(x, mid));
    const bool on_arrow = arrow != FolderArrow::None && ImGui::GetIO().MousePos.x < x + 12;
    x += 15;
    dl->AddRectFilled(ImVec2(x, mid - 3), ImVec2(x + 8, mid + 3), ToImU32(color), 1.0f);
    x += 14;

    const std::string number = std::to_string(count);
    const ImVec2 n = MeasureText(TextVariant::MonoChip, number);
    const ImVec2 box_a(b.x - n.x - 12, mid - 8), box_b(b.x - 4, mid + 8);
    dl->AddRectFilled(box_a, box_b, ToImU32(tokens::BgVoid), tokens::RadiusXs);
    dl->AddRect(box_a, box_b, ToImU32(tokens::Border), tokens::RadiusXs);
    DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(box_a.x + 4, std::floor(mid - n.y * 0.5f)), tokens::TextSecondary, number, false);

    const std::string text = FitText(TextVariant::Label, label, box_a.x - x - 4);
    DrawTextShadowed(dl, TextVariant::Label, ImVec2(x, std::floor(mid - MeasureText(TextVariant::Label, text).y * 0.5f)),
                     selected || hovered ? tokens::TextPrimary : tokens::TextSecondary, text, false);

    if (pressed && on_arrow && arrow_clicked) {
        *arrow_clicked = true;
        return false;
    }
    return pressed;
}

int Breadcrumbs(const char* id, std::span<const std::string> parts, float height) {
    constexpr float kPad = 7.0f, kGap = 4.0f;
    const float sep_w = MeasureText(TextVariant::MonoValue, ">").x;
    float w = kPad * 2;
    for (size_t i = 0; i < parts.size(); ++i) {
        w += MeasureText(TextVariant::MonoValue, parts[i]).x + (i ? sep_w + kGap * 2 : 0);
    }
    ImGui::PushID(id);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + height), ToImU32(tokens::BgVoid), tokens::RadiusSm);
    dl->AddRect(p, ImVec2(p.x + w, p.y + height), ToImU32(tokens::Border), tokens::RadiusSm);

    int clicked = -1;
    float x = p.x + kPad;
    for (size_t i = 0; i < parts.size(); ++i) {
        const ImVec2 sz = MeasureText(TextVariant::MonoValue, parts[i]);
        const float y = std::floor(p.y + (height - sz.y) * 0.5f);
        if (i) {
            DrawTextShadowed(dl, TextVariant::MonoValue, ImVec2(x + kGap, y), tokens::TextDisabled, ">", false);
            x += sep_w + kGap * 2;
        }
        ImGui::SetCursorScreenPos(ImVec2(x, p.y));
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::InvisibleButton("##crumb", ImVec2(std::max(1.0f, sz.x), height))) clicked = static_cast<int>(i);
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        DrawTextShadowed(dl, TextVariant::MonoValue, ImVec2(x, y),
                         hovered ? tokens::AccentHover : i + 1 == parts.size() ? tokens::TextPrimary : tokens::TextSecondary,
                         parts[i], false);
        x += sz.x;
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, height));
    ImGui::PopID();
    return clicked;
}

SplitterEvent HorizontalSplitter(const char* id, float width, float* height, float min_height, float max_height, float default_height) {
    ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, width), tokens::SplitterHeight));
    const bool active = ImGui::IsItemActive();
    const bool hot = active || ImGui::IsItemHovered();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, ToImU32(hot ? tokens::Accent : tokens::BgVoid));
    if (hot) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    } else {
        const float mid = std::floor((a.y + b.y) * 0.5f), x = std::floor((a.x + b.x) * 0.5f);
        dl->AddRectFilled(ImVec2(x - 16, mid - 1), ImVec2(x + 16, mid + 1), ToImU32(tokens::BorderHover), 1.0f);
    }

    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        *height = std::clamp(default_height, min_height, max_height);
        ImGui::ClearActiveID();  // so the rest of this press does not drag
        return SplitterEvent::Done;
    }
    // Where the bar was grabbed, relative to the panel's top edge.
    ImGuiStorage* store = ImGui::GetStateStorage();
    const ImGuiID key = ImGui::GetItemID();
    const float mouse_y = ImGui::GetIO().MousePos.y;
    if (ImGui::IsItemActivated()) store->SetFloat(key, *height + mouse_y);
    if (active) {
        const float wanted = std::clamp(store->GetFloat(key) - mouse_y, min_height, max_height);
        if (wanted == *height) return SplitterEvent::None;
        *height = wanted;
        return SplitterEvent::Dragging;
    }
    return ImGui::IsItemDeactivated() ? SplitterEvent::Done : SplitterEvent::None;
}

void LinePlot(const char* id, std::span<const float> values, const LinePlotProps& props) {
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const ImVec2 b(a.x + std::max(40.0f, ImGui::GetContentRegionAvail().x), a.y + props.height);
    ImGui::PushID(id);
    ImGui::Dummy(ImVec2(b.x - a.x, b.y - a.y));
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, ToImU32(tokens::BgInset), tokens::RadiusSm);
    dl->AddRect(a, b, ToImU32(tokens::Border), tokens::RadiusSm);

    float lo = props.lowest, hi = props.highest;
    for (const float v : values) {
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    if (hi - lo < 1e-6f) hi = lo + 1;
    const float text_h = MeasureText(TextVariant::MonoValue, "0").y;
    const float top = a.y + 5, bottom = b.y - 5;
    const auto y_of = [&](float v) { return bottom - (v - lo) / (hi - lo) * (bottom - top); };
    if (lo < 0 && hi > 0) dl->AddLine(ImVec2(a.x + 1, y_of(0)), ImVec2(b.x - 1, y_of(0)), ToImU32(tokens::GridMajor));

    const size_t n = std::min(values.size(), props.capacity);
    const float step = (b.x - a.x - 2) / static_cast<float>(std::max<size_t>(props.capacity, 2) - 1);
    std::vector<ImVec2> line;
    line.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        line.emplace_back(b.x - 1 - step * static_cast<float>(n - 1 - i), y_of(values[values.size() - n + i]));
    }
    if (n > 1) dl->AddPolyline(line.data(), static_cast<int>(n), ToImU32(props.color), 0, 1.5f);

    const auto label = [&](float value, float y) {
        char text[48];
        std::snprintf(text, sizeof(text), "%.3g %.*s", static_cast<double>(value), static_cast<int>(props.unit.size()), props.unit.data());
        DrawTextShadowed(dl, TextVariant::MonoValue, ImVec2(a.x + 6, y), tokens::TextSecondary, text, true);
    };
    label(hi, a.y + 4);
    label(lo, b.y - 4 - text_h);
}

void PolarScope(const char* id, std::span<const ScopePoint> points, std::string_view range_label, float size) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float room = ImGui::GetContentRegionAvail().x;
    ImGui::PushID(id);
    ImGui::Dummy(ImVec2(std::max(room, size), size));
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = size * 0.5f - 1;
    const ImVec2 c(std::floor(at.x + std::max(room, size) * 0.5f), std::floor(at.y + size * 0.5f));
    dl->AddCircleFilled(c, r, ToImU32(tokens::BgInset), 64);
    for (const float ring : {0.25f, 0.5f, 0.75f}) dl->AddCircle(c, r * ring, ToImU32(tokens::GridMinor), 64);
    dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r, c.y), ToImU32(tokens::GridMinor));
    dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r), ToImU32(tokens::GridMinor));
    dl->AddCircle(c, r, ToImU32(tokens::Border), 64);
    const auto place = [&](const ScopePoint& p) {
        const float d = r * std::clamp(p.distance, 0.0f, 1.0f);
        return ImVec2(c.x - std::sin(p.angle) * d, c.y - std::cos(p.angle) * d);
    };
    for (const ScopePoint& p : points) dl->AddLine(c, place(p), ToImU32(p.color, p.hit ? 0.35f : 0.12f));
    for (const ScopePoint& p : points) if (p.hit) dl->AddCircleFilled(place(p), 2.5f, ToImU32(p.color));
    dl->AddCircleFilled(c, 3, ToImU32(tokens::TextPrimary));
    const ImVec2 text = MeasureText(TextVariant::MonoValue, range_label);
    DrawTextShadowed(dl, TextVariant::MonoValue, ImVec2(at.x + std::max(room, size) - text.x, at.y + size - text.y), tokens::TextSecondary, range_label, false);
}

void DepthImage(const char* id, std::span<const float> values, size_t columns, std::string_view range_label) {
    columns = std::max<size_t>(columns, 1);
    const size_t rows = std::max<size_t>(1, values.size() / columns);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float room = ImGui::GetContentRegionAvail().x;
    // Square cells, unless the picture would become taller than the scope.
    const float h = std::min(room / static_cast<float>(columns) * static_cast<float>(rows), tokens::ScopeSize), w = h / static_cast<float>(rows) * static_cast<float>(columns);
    ImGui::PushID(id);
    ImGui::Dummy(ImVec2(room, h));
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 a(std::floor(at.x + (room - std::min(w, room)) * 0.5f), at.y), b(a.x + std::min(w, room), at.y + h);
    dl->AddRectFilled(a, b, ToImU32(tokens::BgInset), tokens::RadiusSm);
    const float cw = (b.x - a.x) / static_cast<float>(columns), ch = h / static_cast<float>(rows);
    for (size_t i = 0; i < std::min(values.size(), rows * columns); ++i) {
        if (values[i] >= 1) continue;
        const float x = b.x - cw * static_cast<float>(i % columns + 1), y = a.y + ch * static_cast<float>(i / columns);
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cw, y + ch), ToImU32(tokens::NodeInputsPin, 1 - 0.85f * std::clamp(values[i], 0.0f, 1.0f)));
    }
    dl->AddRect(a, b, ToImU32(tokens::Border), tokens::RadiusSm);
    const ImVec2 text = MeasureText(TextVariant::MonoValue, range_label);
    DrawTextShadowed(dl, TextVariant::MonoValue, ImVec2(b.x - text.x - 6, b.y - text.y - 4), tokens::TextSecondary, range_label, false);
}

void BlueprintPinDot(const ImVec4& pin_color, bool is_error) {
    const ImVec2 p_min = ImGui::GetCursorScreenPos();
    const float d = tokens::PinDotDiameter;
    ImGui::Dummy(ImVec2(d, d));

    const ImVec2 center(p_min.x + d * 0.5f, p_min.y + d * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddCircleFilled(center, d * 0.5f, ToImU32(is_error ? tokens::Danger : pin_color), 16);
    dl->AddCircle(center, d * 0.5f, ToImU32(tokens::BgVoid), 16, 1.5f);
}

void BlueprintNode(const BlueprintNodeProps& props,
                   const std::function<void(size_t row, bool input, ImVec2 min, ImVec2 max)>& on_pin) {
    constexpr float kHeaderH = tokens::NodeHeaderHeight, kRowH = 19.0f, kPad = 9.0f, kDotSpace = 15.0f, kMinW = 110.0f;
    const NodeCategoryColors colors = GetNodeCategoryColors(props.category);
    const ImVec2 title = MeasureText(TextVariant::Control, props.title), size = MeasureText(TextVariant::MonoChip, props.size);
    const float header_dot = props.header_output ? kDotSpace : 0;
    float w = std::max(kMinW, title.x + size.x + kPad * 2 + 14 + header_dot);
    for (const auto& row : props.rows) w = std::max(w, MeasureText(TextVariant::MonoChip, row.text).x + (kPad + kDotSpace) * 2);
    w = std::ceil(w);
    const float h = kHeaderH + 10 + kRowH * static_cast<float>(props.rows.size());

    const ImVec2 at = ImGui::GetCursorScreenPos(), end(at.x + w, at.y + h);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (props.frame) dl->AddRectFilled(at, end, ToImU32(tokens::BgPanel), tokens::RadiusMd);
    dl->AddRectFilled(at, ImVec2(end.x, at.y + kHeaderH), ToImU32(colors.header), tokens::RadiusSm, ImDrawFlags_RoundCornersTop);
    if (props.frame) dl->AddRect(at, end, ToImU32(props.problem ? tokens::Danger : tokens::Border), tokens::RadiusMd);
    DrawTextShadowed(dl, TextVariant::Control, ImVec2(at.x + kPad, std::floor(at.y + (kHeaderH - title.y) * 0.5f)),
                     tokens::TextOnColor, props.title, false);
    DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(end.x - kPad - header_dot - size.x, std::floor(at.y + (kHeaderH - size.y) * 0.5f)),
                     tokens::TextOnColor, props.size, false);

    const auto pin = [&](size_t row, bool input, float cx, float top, float height, bool problem) {
        const float mid = top + height * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(cx - tokens::PinDotDiameter * 0.5f, mid - tokens::PinDotDiameter * 0.5f));
        BlueprintPinDot(colors.pin, problem);
        if (on_pin) on_pin(row, input, ImVec2(cx - kRowH * 0.5f, top), ImVec2(cx + kRowH * 0.5f, top + height));
    };
    if (props.header_output) pin(kNodeHeaderRow, false, end.x - kPad - 3, at.y, kHeaderH, false);
    for (size_t i = 0; i < props.rows.size(); ++i) {
        const auto& row = props.rows[i];
        const float y = at.y + kHeaderH + 5 + kRowH * static_cast<float>(i), mid = y + kRowH * 0.5f;
        const ImVec2 text = MeasureText(TextVariant::MonoChip, row.text);
        const float x = row.output && !row.input ? end.x - kPad - kDotSpace - text.x : at.x + kPad + (row.input ? kDotSpace : 0);
        DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(std::floor(x), std::floor(mid - text.y * 0.5f)),
                         row.problem ? tokens::BannerErrorText : tokens::TextPrimary, row.text, false);
        if (row.input) pin(i, true, at.x + kPad + 3, y, kRowH, row.problem);
        if (row.output) pin(i, false, end.x - kPad - 3, y, kRowH, row.problem);
    }
    if (props.problem) {
        const ImVec2 mark = MeasureText(TextVariant::MonoChip, "!");
        dl->AddCircleFilled(ImVec2(end.x, at.y), 7.5f, ToImU32(tokens::Danger), 20);
        DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(end.x - mark.x * 0.5f, at.y - mark.y * 0.5f), tokens::TextOnColor, "!", false);
    }
    ImGui::SetCursorScreenPos(at);
    ImGui::Dummy(ImVec2(w, h));
}

void ProgressBar(float share) {
    constexpr float kHeight = 6.0f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(at, ImVec2(at.x + width, at.y + kHeight), ImGui::GetColorU32(tokens::BgViewport), kHeight / 2);
    if (const float done = width * std::clamp(share, 0.0f, 1.0f); done >= 1) {
        draw->AddRectFilled(at, ImVec2(at.x + done, at.y + kHeight), ImGui::GetColorU32(tokens::Accent), kHeight / 2);
    }
    ImGui::Dummy(ImVec2(width, kHeight));
}

namespace {
// Draws the box over the last item, which must have the size of NoticeSize().
constexpr float kNoticePad = 10.0f, kNoticePadY = 7.0f;

ImVec2 NoticeSize(std::string_view message, std::string_view action) {
    const float w = std::max(100.0f, ImGui::GetContentRegionAvail().x);
    ImFont* font = ResolveFont(TextVariant::MonoValue);
    if (font) ImGui::PushFont(font);
    float h = ImGui::CalcTextSize(message.data(), message.data() + message.size(), false, w - 2 * kNoticePad).y + 2 * kNoticePadY;
    if (font) ImGui::PopFont();
    if (!action.empty()) h += MeasureText(TextVariant::Label, action).y + tokens::SpaceXs;
    return ImVec2(w, h);
}

void DrawNotice(NoticeTone tone, std::string_view message, std::string_view action, bool lit) {
    const ImVec2 p_min = ImGui::GetItemRectMin(), p_max = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    struct Look { ImVec4 fill, border, text; };
    const Look look = tone == NoticeTone::Ok      ? Look{tokens::BannerOkFill, tokens::Success, tokens::Success}
                    : tone == NoticeTone::Warning ? Look{tokens::BannerWarningFill, tokens::Warning, tokens::Warning}
                                                  : Look{tokens::CodeErrorFill, tokens::Danger, tokens::BannerErrorText};
    dl->AddRectFilled(p_min, p_max, ToImU32(look.fill), tokens::RadiusSm);
    dl->AddRect(p_min, p_max, ToImU32(look.border), tokens::RadiusSm, 0, lit ? 2.0f : 1.0f);
    ImFont* font = ResolveFont(TextVariant::MonoValue);
    if (font) ImGui::PushFont(font);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p_min.x + kNoticePad, std::floor(p_min.y + kNoticePadY)), ToImU32(look.text),
                message.data(), message.data() + message.size(), p_max.x - p_min.x - 2 * kNoticePad);
    if (font) ImGui::PopFont();
    if (action.empty()) return;
    const ImVec2 size = MeasureText(TextVariant::Label, action), at(p_min.x + kNoticePad, std::floor(p_max.y - kNoticePadY - size.y));
    const ImVec4 color = lit ? tokens::TextPrimary : look.text;
    DrawTextShadowed(dl, TextVariant::Label, at, color, action, false);
    dl->AddLine(ImVec2(at.x, at.y + size.y), ImVec2(at.x + size.x, at.y + size.y), ToImU32(color));
}
}  // namespace

void Notice(NoticeTone tone, std::string_view message) {
    ImGui::Dummy(NoticeSize(message, {}));
    DrawNotice(tone, message, {}, false);
}

bool NoticeButton(const char* id, NoticeTone tone, std::string_view message, std::string_view action) {
    const bool clicked = ImGui::InvisibleButton(id, NoticeSize(message, action));
    const bool lit = ImGui::IsItemHovered() || ImGui::IsItemFocused();
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    DrawNotice(tone, message, action, lit);
    return clicked;
}

void TrainLockBanner(std::string_view message, const std::function<void()>& right_actions) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p_min = ImGui::GetCursorScreenPos();
    const float w = std::max(120.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 p_max(p_min.x + w, p_min.y + tokens::TrainBannerHeight);

    dl->AddRectFilled(p_min, p_max, ToImU32(tokens::TrainBannerBg));
    dl->AddLine(ImVec2(p_min.x, p_max.y - 1.0f), ImVec2(p_max.x, p_max.y - 1.0f), ToImU32(tokens::TrainBannerBorder), 1.0f);

    const ImVec2 msg_sz = MeasureText(TextVariant::Control, message);
    DrawTextShadowed(
        dl,
        TextVariant::Control,
        ImVec2(p_min.x + 12.0f, std::floor(p_min.y + (tokens::TrainBannerHeight - msg_sz.y) * 0.5f)),
        tokens::Warning,
        message,
        false);

    if (right_actions) {
        ImGui::SetCursorScreenPos(ImVec2(p_min.x + 12.0f, p_min.y + 4.0f));
        right_actions();
    }

    ImGui::SetCursorScreenPos(p_min);
    ImGui::Dummy(ImVec2(w, tokens::TrainBannerHeight));
}

bool PlaybackBar(const char* id, double* seconds, double total) {
    const float w = std::max(20.0f, ImGui::GetContentRegionAvail().x);
    ImGui::InvisibleButton(id, ImVec2(w, tokens::PlaybackBarHeight));
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const bool held = ImGui::IsItemActive(), hovered = ImGui::IsItemHovered();
    if (hovered || held) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (held) *seconds = total * static_cast<double>(std::clamp((ImGui::GetIO().MousePos.x - a.x) / w, 0.0f, 1.0f));
    const float top = b.y - (hovered || held ? 6.0f : 3.0f);
    const float x = a.x + w * (total > 0 ? static_cast<float>(std::clamp(*seconds / total, 0.0, 1.0)) : 1.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(a.x, top), b, ToImU32(tokens::BgHover));
    dl->AddRectFilled(ImVec2(a.x, top), ImVec2(x, b.y), ToImU32(tokens::Accent));
    return held;
}

std::pair<size_t, size_t> GridFor(size_t count, ImVec2 area) {
    count = std::max<size_t>(count, 1);
    constexpr float kWide = 1.4f;  // the shape a view of a scene likes best
    std::pair<size_t, size_t> best{count, 1};
    float largest = -1;
    for (size_t columns = 1; columns <= count; ++columns) {
        if (count % columns != 0) continue;
        const size_t rows = count / columns;
        const float size = std::min(area.x / static_cast<float>(columns) / kWide, area.y / static_cast<float>(rows));
        if (size > largest) {
            largest = size;
            best = {columns, rows};
        }
    }
    return best;
}

bool ScrubberTrack(
    const char* id,
    int* current_step,
    int max_steps,
    bool crash_mode) {
    if (!current_step || max_steps <= 0) {
        return false;
    }

    const float w = std::max(80.0f, ImGui::GetContentRegionAvail().x);
    const float h = tokens::ScrubberTrackHeight;

    ImGui::InvisibleButton(id, ImVec2(w, h));
    const ImVec2 p_min = ImGui::GetItemRectMin();
    const ImVec2 p_max = ImGui::GetItemRectMax();

    bool changed = false;
    if (ImGui::IsItemActive() || (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
        const float rel = std::clamp((ImGui::GetIO().MousePos.x - p_min.x) / w, 0.0f, 1.0f);
        const int next = static_cast<int>(std::lround(rel * static_cast<float>(max_steps)));
        if (next != *current_step) {
            *current_step = next;
            changed = true;
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (!crash_mode) {
        // Best episode: #E55353 (0%) -> #F0A830 (30%) -> #2EC486 (60%..100%)
        const float x30 = p_min.x + w * 0.30f;
        const float x60 = p_min.x + w * 0.60f;
        const ImU32 c_red = ToImU32(tokens::Danger);
        const ImU32 c_amb = ToImU32(tokens::Warning);
        const ImU32 c_grn = ToImU32(tokens::Success);

        dl->AddRectFilledMultiColor(p_min, ImVec2(x30, p_max.y), c_red, c_amb, c_amb, c_red);
        dl->AddRectFilledMultiColor(ImVec2(x30, p_min.y), ImVec2(x60, p_max.y), c_amb, c_grn, c_grn, c_amb);
        dl->AddRectFilled(ImVec2(x60, p_min.y), p_max, c_grn);
    } else {
        // Crash episode: #F0A830 (0..38%) -> #E55353 (76..100%)
        const float x38 = p_min.x + w * 0.38f;
        const float x76 = p_min.x + w * 0.76f;
        const ImU32 c_amb = ToImU32(tokens::Warning);
        const ImU32 c_red = ToImU32(tokens::Danger);

        dl->AddRectFilled(p_min, ImVec2(x38, p_max.y), c_amb);
        dl->AddRectFilledMultiColor(ImVec2(x38, p_min.y), ImVec2(x76, p_max.y), c_amb, c_red, c_red, c_amb);
        dl->AddRectFilled(ImVec2(x76, p_min.y), p_max, c_red);
    }
    dl->AddRect(p_min, p_max, ToImU32(tokens::Border), tokens::RadiusSm);

    const float frac = std::clamp(static_cast<float>(*current_step) / static_cast<float>(max_steps), 0.0f, 1.0f);
    const float needle_x = std::floor(p_min.x + frac * (w - 3.0f));
    dl->AddRectFilled(
        ImVec2(needle_x, p_min.y - 2.0f),
        ImVec2(needle_x + 3.0f, p_max.y + 2.0f),
        IM_COL32(255, 255, 255, 255));

    return changed;
}

void StatusBar(
    std::span<const std::pair<std::string_view, std::string_view>> left_items,
    std::span<const StatusBarRightItem> right_items) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p_min = ImGui::GetCursorScreenPos();
    const float w = std::max(120.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 p_max(p_min.x + w, p_min.y + tokens::StatusBarHeight);

    dl->AddRectFilled(p_min, p_max, ToImU32(tokens::BgVoid));
    dl->AddLine(p_min, ImVec2(p_max.x, p_min.y), ToImU32(tokens::Border), 1.0f);

    float cur_x = p_min.x + 12.0f;
    const float mono_h = MeasureText(TextVariant::MonoValue, "Ag").y;
    const float text_y = std::floor(p_min.y + (tokens::StatusBarHeight - mono_h) * 0.5f);

    for (const auto& [k, v] : left_items) {
        const std::string key_colon = std::string(k) + ": ";
        const ImVec2 k_sz = MeasureText(TextVariant::MonoValue, key_colon);
        const ImVec2 v_sz = MeasureText(TextVariant::MonoValue, v);

        DrawTextShadowed(dl, TextVariant::MonoValue, ImVec2(cur_x, text_y), tokens::TextSecondary, key_colon, false);
        cur_x += k_sz.x;
        DrawTextShadowed(dl, TextVariant::MonoValue, ImVec2(cur_x, text_y), tokens::TextPrimary, v, false);
        cur_x += v_sz.x + 14.0f;
    }

    float right_w = 0.0f;
    for (size_t i = 0; i < right_items.size(); ++i) {
        const std::string key_colon = std::string(right_items[i].key) + ": ";
        right_w += MeasureText(TextVariant::MonoValue, key_colon).x +
                   MeasureText(TextVariant::MonoValue, right_items[i].value).x;
        if (i + 1 < right_items.size()) {
            right_w += 14.0f;
        }
    }

    float rx = std::max(cur_x, p_max.x - right_w - 12.0f);
    for (const auto& item : right_items) {
        const std::string key_colon = std::string(item.key) + ": ";
        const ImVec2 k_sz = MeasureText(TextVariant::MonoValue, key_colon);
        const ImVec2 v_sz = MeasureText(TextVariant::MonoValue, item.value);

        DrawTextShadowed(dl, TextVariant::MonoValue, ImVec2(rx, text_y), tokens::TextSecondary, key_colon, false);
        rx += k_sz.x;
        DrawTextShadowed(dl, TextVariant::MonoValue, ImVec2(rx, text_y), item.value_color, item.value, false);
        rx += v_sz.x + 14.0f;
    }

    ImGui::SetCursorScreenPos(p_min);
    ImGui::Dummy(ImVec2(w, tokens::StatusBarHeight));
}

void ToastManager::Show(std::string message, float duration_sec) {
    message_ = std::move(message);
    remaining_sec_ = std::max(0.1f, duration_sec);
}

void ToastManager::Render(float dt_sec) {
    if (!IsVisible()) {
        return;
    }
    remaining_sec_ = std::max(0.0f, remaining_sec_ - std::max(0.0f, dt_sec));
    if (remaining_sec_ <= 0.0f) {
        return;
    }

    const float alpha = std::clamp(remaining_sec_ / 0.18f, 0.0f, 1.0f);
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    if (!vp) {
        return;
    }

    const ImVec2 txt_sz = MeasureText(TextVariant::TreeItem, message_);
    const ImVec2 box_sz(txt_sz.x + 26.0f, txt_sz.y + 14.0f);
    const ImVec2 p_max(vp->Pos.x + vp->Size.x - 16.0f, vp->Pos.y + vp->Size.y - 32.0f);
    const ImVec2 p_min(p_max.x - box_sz.x, p_max.y - box_sz.y);

    ImDrawList* fg = ImGui::GetForegroundDrawList();
    fg->AddRectFilled(p_min, p_max, ToImU32(tokens::BgElevated, alpha), tokens::RadiusSm);
    fg->AddRect(p_min, p_max, ToImU32(tokens::Success, alpha), tokens::RadiusSm);
    DrawTextShadowed(
        fg,
        TextVariant::TreeItem,
        ImVec2(p_min.x + 13.0f, std::floor(p_min.y + 7.0f)),
        tokens::TextPrimary,
        message_,
        false,
        alpha);
}

}  // namespace boron::studio::ui
