#include "studio/ui/components.h"

#include "studio/ui/icons.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace autobot::studio::ui {

namespace {

std::string_view VisibleLabelText(const char* label) noexcept {
    if (!label) {
        return {};
    }
    const char* end = ImGui::FindRenderedTextEnd(label);
    return std::string_view(label, static_cast<size_t>(end - label));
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
void AppLogoIcon(float size) {
    const float s = std::max(12.0f, size);
    const ImVec2 p_min = ImGui::GetCursorScreenPos();
    const ImVec2 p_max(p_min.x + s, p_min.y + s);
    ImGui::Dummy(ImVec2(s, s));

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float scale = s / 16.0f;
    const auto pt = [&](float x, float y) -> ImVec2 {
        return ImVec2(p_min.x + x * scale, p_min.y + y * scale);
    };

    // Matches #menu-bar SVG (lines 1042-1046)
    dl->AddRectFilled(pt(1.0f, 1.0f), pt(15.0f, 15.0f), ToImU32(tokens::BgElevated), 2.5f * scale);
    dl->AddRect(pt(1.0f, 1.0f), pt(15.0f, 15.0f), ToImU32(tokens::Accent), 2.5f * scale, 0, 1.2f * scale);

    const ImVec2 tri_a = pt(8.0f, 3.2f);
    const ImVec2 tri_b = pt(12.2f, 11.8f);
    const ImVec2 tri_c = pt(3.8f, 11.8f);
    dl->AddTriangleFilled(tri_a, tri_b, tri_c, ToImU32(ColorFromRGBA(56, 182, 204, 0.22f)));
    dl->AddTriangle(tri_a, tri_b, tri_c, ToImU32(tokens::NodeInputsPin), 1.2f * scale);
    dl->AddCircleFilled(pt(8.0f, 9.2f), 1.3f * scale, ToImU32(tokens::Warning), 12);
}

namespace {

void DrawProjectThumbnailVectorArt(
    ImDrawList* dl,
    ImVec2 p_min,
    ImVec2 p_max,
    ProjectThumbKind kind) {
    const float w = p_max.x - p_min.x;
    const float h = p_max.y - p_min.y;
    if (w <= 8.0f || h <= 8.0f) {
        return;
    }

    const auto map_pt = [&](float svg_x, float svg_y) -> ImVec2 {
        return ImVec2(p_min.x + (svg_x / 280.0f) * w, p_min.y + (svg_y / 118.0f) * h);
    };

    dl->PushClipRect(p_min, p_max, true);
    dl->AddRectFilled(p_min, p_max, ToImU32(tokens::BgViewport));

    switch (kind) {
        case ProjectThumbKind::AerialFlight: {
            // Ridge silhouette (lines 1107-1114)
            const ImVec2 terrain_top[] = {
                map_pt(0, 84), map_pt(55, 58), map_pt(112, 72),
                map_pt(176, 48), map_pt(242, 68), map_pt(280, 56),
            };
            for (int i = 0; i < 5; ++i) {
                const ImVec2 quad[4] = {
                    terrain_top[i],
                    terrain_top[i + 1],
                    ImVec2(terrain_top[i + 1].x, p_max.y),
                    ImVec2(terrain_top[i].x, p_max.y),
                };
                dl->AddConvexPolyFilled(quad, 4, ToImU32(tokens::GridMinor));
            }
            dl->AddPolyline(terrain_top, 6, ToImU32(tokens::GridMajor), ImDrawFlags_None, 1.2f);

            // Tree proxies
            dl->AddRectFilled(map_pt(44, 54), map_pt(52, 78), ToImU32(tokens::BgPanel));
            dl->AddRect(map_pt(44, 54), map_pt(52, 78), ToImU32(tokens::GridMajor));
            dl->AddRectFilled(map_pt(150, 42), map_pt(159, 74), ToImU32(tokens::BgPanel));
            dl->AddRect(map_pt(150, 42), map_pt(159, 74), ToImU32(tokens::GridMajor));

            // Spawn A (cyan) & Goal B (green)
            dl->AddRectFilled(map_pt(24, 76), map_pt(44, 94), ToImU32(ColorFromRGBA(56, 182, 204, 0.18f)));
            dl->AddRect(map_pt(24, 76), map_pt(44, 94), ToImU32(tokens::NodeInputsPin));
            dl->AddRectFilled(map_pt(230, 42), map_pt(250, 60), ToImU32(ColorFromRGBA(46, 196, 134, 0.18f)));
            dl->AddRect(map_pt(230, 42), map_pt(250, 60), ToImU32(tokens::Success));

            // Flight trajectory bezier & aircraft delta
            dl->AddBezierCubic(
                map_pt(36, 84), map_pt(95, 82), map_pt(130, 52), map_pt(238, 52),
                ToImU32(tokens::Success), 1.8f, 24);
            dl->AddTriangleFilled(
                map_pt(122, 58), map_pt(138, 54), map_pt(128, 64),
                ToImU32(tokens::TextPrimary));
            break;
        }

        case ProjectThumbKind::GroundRobot: {
            // Smooth hills + quadruped/rover chassis + orange actuators (lines 1126-1132)
            const ImVec2 hill_pts[] = {
                map_pt(0, 92), map_pt(56, 66), map_pt(112, 68),
                map_pt(164, 78), map_pt(224, 66), map_pt(280, 56),
            };
            for (int i = 0; i < 5; ++i) {
                const ImVec2 quad[4] = {
                    hill_pts[i],
                    hill_pts[i + 1],
                    ImVec2(hill_pts[i + 1].x, p_max.y),
                    ImVec2(hill_pts[i].x, p_max.y),
                };
                dl->AddConvexPolyFilled(quad, 4, ToImU32(tokens::GridMinor));
            }
            dl->AddPolyline(hill_pts, 6, ToImU32(tokens::GridMajor), ImDrawFlags_None, 1.2f);

            dl->AddRectFilled(map_pt(112, 56), map_pt(150, 68), ToImU32(tokens::TextPrimary), 2.0f);
            dl->AddLine(map_pt(116, 68), map_pt(110, 84), ToImU32(tokens::NodeEnginePin), 2.4f);
            dl->AddLine(map_pt(142, 68), map_pt(148, 84), ToImU32(tokens::NodeEnginePin), 2.4f);

            dl->AddRectFilled(map_pt(226, 42), map_pt(244, 60), ToImU32(ColorFromRGBA(46, 196, 134, 0.18f)));
            dl->AddRect(map_pt(226, 42), map_pt(244, 60), ToImU32(tokens::Success));
            break;
        }

        case ProjectThumbKind::WindyCanyon: {
            // Canyon walls + wind streaks + drone body (lines 1144-1150)
            const ImVec2 left_wall[3]  = {map_pt(0, 28), map_pt(68, 118), map_pt(0, 118)};
            const ImVec2 right_wall[3] = {map_pt(280, 22), map_pt(204, 118), map_pt(280, 118)};
            dl->AddTriangleFilled(left_wall[0], left_wall[1], left_wall[2], ToImU32(tokens::GridMinor));
            dl->AddTriangle(left_wall[0], left_wall[1], left_wall[2], ToImU32(tokens::GridMajor));
            dl->AddTriangleFilled(right_wall[0], right_wall[1], right_wall[2], ToImU32(tokens::GridMinor));
            dl->AddTriangle(right_wall[0], right_wall[1], right_wall[2], ToImU32(tokens::GridMajor));

            dl->AddBezierQuadratic(map_pt(40, 44), map_pt(112, 36), map_pt(184, 50), ToImU32(tokens::WindStreak), 1.5f, 16);
            dl->AddBezierQuadratic(map_pt(62, 66), map_pt(130, 58), map_pt(212, 72), ToImU32(tokens::WindStreak), 1.5f, 16);
            dl->AddRectFilled(map_pt(122, 48), map_pt(154, 56), ToImU32(tokens::TextPrimary), 2.0f);
            break;
        }

        case ProjectThumbKind::EmptySandbox:
        default: {
            // Perspective grid + accent spawn circle (lines 1162-1169)
            dl->AddLine(map_pt(0, 64), map_pt(280, 64), ToImU32(tokens::GridMajor), 1.0f);
            dl->AddLine(map_pt(40, 64), map_pt(10, 118), ToImU32(tokens::GridMinor), 1.0f);
            dl->AddLine(map_pt(110, 64), map_pt(96, 118), ToImU32(tokens::GridMinor), 1.0f);
            dl->AddLine(map_pt(170, 64), map_pt(184, 118), ToImU32(tokens::GridMinor), 1.0f);
            dl->AddLine(map_pt(240, 64), map_pt(270, 118), ToImU32(tokens::GridMinor), 1.0f);
            dl->AddCircle(map_pt(140, 78), 10.0f * (h / 118.0f), ToImU32(tokens::Accent), 20, 1.5f);
            break;
        }
    }

    dl->AddLine(ImVec2(p_min.x, p_max.y - 1.0f), ImVec2(p_max.x, p_max.y - 1.0f), ToImU32(tokens::Border), 1.0f);
    dl->PopClipRect();
}

}  // namespace

bool ProjectCard(const char* id, const ProjectCardProps& props) {
    const float w = (props.width > 0.0f) ? props.width : std::max(160.0f, ImGui::GetContentRegionAvail().x);
    constexpr float kThumbH = 118.0f;
    constexpr float kInfoH  = 92.0f;
    constexpr float kCardH  = kThumbH + kInfoH;

    ImGui::PushID(id);
    const ImVec2 p_min = ImGui::GetCursorScreenPos();
    const ImVec2 p_max(p_min.x + w, p_min.y + kCardH);

    const bool clicked = ImGui::InvisibleButton("##proj_card", ImVec2(w, kCardH));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p_min, p_max, ToImU32(tokens::BgPanel), tokens::RadiusMd);

    // 1. Top 118px Thumbnail
    DrawProjectThumbnailVectorArt(dl, ImVec2(p_min.x + 1.0f, p_min.y + 1.0f),
                                  ImVec2(p_max.x - 1.0f, p_min.y + kThumbH), props.thumb_kind);

    // 2. Bottom .proj-info (padding: 9px 11px)
    const float info_x = p_min.x + 11.0f;
    float cur_y = p_min.y + kThumbH + 9.0f;

    // Title + Right Status Chip
    const float title_h = MeasureText(TextVariant::HeadingSm, "Ag").y;
    float status_chip_w = 0.0f;
    if (!props.status_chip_text.empty()) {
        const ImVec2 c_sz = MeasureText(TextVariant::MonoChip, props.status_chip_text);
        status_chip_w = c_sz.x + 12.0f;
        const float chip_h = c_sz.y + 4.0f;
        const ImVec2 c_min(p_max.x - 11.0f - status_chip_w, std::floor(cur_y + (title_h - chip_h) * 0.5f));
        const ImVec2 c_max(c_min.x + status_chip_w, c_min.y + chip_h);
        const ChipColors cc = GetChipColors(props.status_chip_tone);
        dl->AddRectFilled(c_min, c_max, ToImU32(cc.background), tokens::RadiusSm);
        dl->AddRect(c_min, c_max, ToImU32(cc.border), tokens::RadiusSm);
        DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(std::floor(c_min.x + 6.0f), std::floor(c_min.y + 2.0f)),
                         cc.text, props.status_chip_text, false);
    }

    const float max_title_x = p_max.x - 14.0f - status_chip_w;
    dl->PushClipRect(ImVec2(info_x, cur_y), ImVec2(std::max(info_x + 10.0f, max_title_x), cur_y + title_h + 4.0f), true);
    DrawTextShadowed(dl, TextVariant::HeadingSm, ImVec2(info_x, cur_y), tokens::TextPrimary, props.title, false);
    dl->PopClipRect();

    cur_y += title_h + 5.0f;

    // Description (.proj-desc)
    const float desc_h = MeasureText(TextVariant::Label, "Ag").y;
    dl->PushClipRect(ImVec2(info_x, cur_y), ImVec2(p_max.x - 11.0f, cur_y + desc_h + 4.0f), true);
    DrawTextShadowed(dl, TextVariant::Label, ImVec2(info_x, cur_y), tokens::TextSecondary, props.description, false);
    dl->PopClipRect();

    cur_y += desc_h + 7.0f;

    // Meta Chips (.proj-meta)
    float chip_x = info_x;
    for (const auto& mc : props.meta_chips) {
        const ImVec2 c_sz = MeasureText(TextVariant::MonoChip, mc.label);
        const float cw = c_sz.x + 12.0f;
        const float ch = c_sz.y + 4.0f;
        if (chip_x + cw > p_max.x - 10.0f) {
            break;
        }
        const ImVec2 c_min(chip_x, cur_y);
        const ImVec2 c_max(chip_x + cw, cur_y + ch);
        const ChipColors cc = GetChipColors(mc.tone);
        dl->AddRectFilled(c_min, c_max, ToImU32(cc.background), tokens::RadiusSm);
        dl->AddRect(c_min, c_max, ToImU32(cc.border), tokens::RadiusSm);
        DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(std::floor(c_min.x + 6.0f), std::floor(c_min.y + 2.0f)),
                         cc.text, mc.label, false);
        chip_x += cw + 5.0f;
    }

    // Outer card border (accent on hover)
    dl->AddRect(p_min, p_max, ToImU32(hovered ? tokens::Accent : tokens::Border), tokens::RadiusMd);
    ImGui::PopID();
    return clicked;
}

bool TemplateCard(
    const char* id,
    std::string_view title,
    std::string_view description,
    float width) {
    const float w = (width > 0.0f) ? width : std::max(150.0f, ImGui::GetContentRegionAvail().x);
    constexpr float kHeight = 90.0f;

    ImGui::PushID(id);
    const ImVec2 p_min = ImGui::GetCursorScreenPos();
    const ImVec2 p_max(p_min.x + w, p_min.y + kHeight);

    const bool clicked = ImGui::InvisibleButton("##tpl_card", ImVec2(w, kHeight));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p_min, p_max, ToImU32(tokens::BgPanel), tokens::RadiusMd);
    dl->AddRect(p_min, p_max, ToImU32(hovered ? tokens::Accent : tokens::Border), tokens::RadiusMd);

    const float title_h = MeasureText(TextVariant::HeadingSm, title).y;
    DrawTextShadowed(
        dl,
        TextVariant::HeadingSm,
        ImVec2(p_min.x + 11.0f, p_min.y + 10.0f),
        tokens::TextPrimary,
        title,
        false);

    // Word-wrapped description inside card bounds
    ImFont* font = ResolveFont(TextVariant::Label);
    if (font) ImGui::PushFont(font);
    dl->AddText(
        ImGui::GetFont(),
        ImGui::GetFontSize(),
        ImVec2(p_min.x + 11.0f, std::floor(p_min.y + 10.0f + title_h + 5.0f)),
        ToImU32(tokens::TextSecondary),
        description.data(),
        description.data() + description.size(),
        w - 22.0f);
    if (font) ImGui::PopFont();

    ImGui::PopID();
    return clicked;
}

// ============================================================================
// 1. Buttons & Viewport Tool Buttons
// ============================================================================
bool Button(const char* label, const ButtonProps& props) {
    const std::string_view visible = VisibleLabelText(label);
    const ImVec2 text_sz = MeasureText(TextVariant::Control, visible);

    const ImVec2 pad = (props.size == ButtonSize::Sm) ? ImVec2(8.0f, 3.0f) : ImVec2(10.0f, 5.0f);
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
    static constexpr ModeSpec kModes[3] = {
        {"EDIT", StudioMode::Edit},
        {"PREVIEW", StudioMode::Preview},
        {"TRAIN", StudioMode::Train},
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

bool FilterPills(const char* id, std::span<const std::string_view> labels, int* active_index) {
    if (!active_index || labels.empty()) {
        return false;
    }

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
bool Chip(std::string_view label, ChipTone tone, bool clickable) {
    const ImVec2 text_sz = MeasureText(TextVariant::MonoChip, label);
    constexpr float kPadX = 6.0f;
    constexpr float kPadY = 2.0f;
    const ImVec2 box_sz(text_sz.x + kPadX * 2.0f, text_sz.y + kPadY * 2.0f);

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
        ImVec2(std::floor(p_min.x + kPadX), std::floor(p_min.y + kPadY)),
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

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 hdr_min = ImGui::GetCursorScreenPos();
        const ImVec2 hdr_max(hdr_min.x + width, hdr_min.y + tokens::ModalHeaderHeight);
        dl->AddRectFilled(hdr_min, hdr_max, ToImU32(tokens::BgVoid), tokens::RadiusLg, ImDrawFlags_RoundCornersTop);
        dl->AddLine(ImVec2(hdr_min.x, hdr_max.y - 1.0f), ImVec2(hdr_max.x, hdr_max.y - 1.0f), ToImU32(tokens::Border));

        const ImVec2 t_sz = MeasureText(TextVariant::HeadingSm, title);
        DrawTextShadowed(
            dl,
            TextVariant::HeadingSm,
            ImVec2(hdr_min.x + 14.0f, std::floor(hdr_min.y + (tokens::ModalHeaderHeight - t_sz.y) * 0.5f)),
            tokens::TextPrimary,
            title,
            false);

        ImGui::SetCursorScreenPos(ImVec2(hdr_max.x - 38.0f, hdr_min.y + 6.0f));
        if (Button("x##modal_close", ButtonProps{.size = ButtonSize::Sm, .width = 24.0f, .height = 22.0f})) {
            if (is_open) *is_open = false;
            ImGui::CloseCurrentPopup();
        }

        ImGui::SetCursorScreenPos(ImVec2(hdr_min.x, hdr_max.y));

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

        ImGui::EndPopup();
    } else {
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }
}

// ============================================================================
// 5. Inspector Property Rows & Form Inputs
// ============================================================================
bool PropertySliderFloat(
    const char* id,
    std::string_view label,
    float* value,
    float v_min,
    float v_max,
    const char* value_fmt,
    float label_width,
    float value_width) {
    if (!value) {
        return false;
    }

    ImGui::PushID(id);
    const ImVec2 row_start = ImGui::GetCursorScreenPos();
    const float total_w = std::max(label_width + value_width + 36.0f, ImGui::GetContentRegionAvail().x);
    constexpr float kRowH = 20.0f;
    constexpr float kGap = 8.0f;

    // 1. Left Label (.lbl)
    const ImVec2 lbl_sz = MeasureText(TextVariant::Label, label);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawTextShadowed(
        dl,
        TextVariant::Label,
        ImVec2(row_start.x, std::floor(row_start.y + (kRowH - lbl_sz.y) * 0.5f)),
        tokens::TextSecondary,
        label,
        false);

    // 2. Slim 4px Range Track + 11x11 Accent Thumb
    const float slider_x = row_start.x + label_width + kGap;
    const float slider_w = std::max(24.0f, total_w - label_width - value_width - kGap * 2.0f);
    ImGui::SetCursorScreenPos(ImVec2(slider_x, row_start.y));
    ImGui::InvisibleButton("##slider_hit", ImVec2(slider_w, kRowH));

    bool changed = false;
    if (ImGui::IsItemActive()) {
        const float mouse_x = ImGui::GetIO().MousePos.x;
        const float t = std::clamp((mouse_x - slider_x) / slider_w, 0.0f, 1.0f);
        const float next_val = v_min + t * (v_max - v_min);
        if (std::abs(next_val - *value) > 1e-6f) {
            *value = next_val;
            changed = true;
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    const float norm = (v_max > v_min) ? std::clamp((*value - v_min) / (v_max - v_min), 0.0f, 1.0f) : 0.0f;
    const float track_y = std::floor(row_start.y + (kRowH - 4.0f) * 0.5f);
    const ImVec2 track_min(slider_x, track_y);
    const ImVec2 track_max(slider_x + slider_w, track_y + 4.0f);

    dl->AddRectFilled(track_min, track_max, ToImU32(tokens::BgElevated), tokens::RadiusXs);
    dl->AddRect(track_min, track_max, ToImU32(tokens::Border), tokens::RadiusXs);

    const float thumb_cx = slider_x + norm * slider_w;
    const ImVec2 thumb_min(std::floor(thumb_cx - 5.5f), std::floor(row_start.y + (kRowH - 11.0f) * 0.5f));
    const ImVec2 thumb_max(thumb_min.x + 11.0f, thumb_min.y + 11.0f);
    const ImVec4 thumb_col = ImGui::IsItemHovered() || ImGui::IsItemActive() ? tokens::AccentHover : tokens::Accent;
    dl->AddRectFilled(thumb_min, thumb_max, ToImU32(thumb_col), tokens::RadiusXs);
    dl->AddRect(thumb_min, thumb_max, ToImU32(ColorFromRGBA(255, 255, 255, 0.25f)), tokens::RadiusXs);

    // 3. Right-Aligned Monospace Value (.val)
    char val_buf[64]{};
    std::snprintf(val_buf, sizeof(val_buf), value_fmt ? value_fmt : "%.2f", *value);
    const ImVec2 val_sz = MeasureText(TextVariant::MonoValue, val_buf);
    DrawTextShadowed(
        dl,
        TextVariant::MonoValue,
        ImVec2(row_start.x + total_w - val_sz.x, std::floor(row_start.y + (kRowH - val_sz.y) * 0.5f)),
        tokens::TextPrimary,
        val_buf,
        false);

    ImGui::SetCursorScreenPos(row_start);
    ImGui::Dummy(ImVec2(total_w, kRowH));
    ImGui::PopID();
    return changed;
}

bool PropertySliderInt(
    const char* id,
    std::string_view label,
    int* value,
    int v_min,
    int v_max,
    const char* value_fmt,
    float label_width,
    float value_width) {
    if (!value) {
        return false;
    }
    float fval = static_cast<float>(*value);
    char formatted[64]{};
    std::snprintf(formatted, sizeof(formatted), value_fmt ? value_fmt : "%d", *value);

    ImGui::PushID(id);
    const ImVec2 row_start = ImGui::GetCursorScreenPos();
    const float total_w = std::max(label_width + value_width + 36.0f, ImGui::GetContentRegionAvail().x);
    constexpr float kRowH = 20.0f;
    constexpr float kGap = 8.0f;

    const ImVec2 lbl_sz = MeasureText(TextVariant::Label, label);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawTextShadowed(
        dl,
        TextVariant::Label,
        ImVec2(row_start.x, std::floor(row_start.y + (kRowH - lbl_sz.y) * 0.5f)),
        tokens::TextSecondary,
        label,
        false);

    const float slider_x = row_start.x + label_width + kGap;
    const float slider_w = std::max(24.0f, total_w - label_width - value_width - kGap * 2.0f);
    ImGui::SetCursorScreenPos(ImVec2(slider_x, row_start.y));
    ImGui::InvisibleButton("##slider_int_hit", ImVec2(slider_w, kRowH));

    bool changed = false;
    if (ImGui::IsItemActive() && v_max > v_min) {
        const float mouse_x = ImGui::GetIO().MousePos.x;
        const float t = std::clamp((mouse_x - slider_x) / slider_w, 0.0f, 1.0f);
        const int next_int = static_cast<int>(std::lround(static_cast<float>(v_min) + t * static_cast<float>(v_max - v_min)));
        if (next_int != *value) {
            *value = next_int;
            fval = static_cast<float>(next_int);
            std::snprintf(formatted, sizeof(formatted), value_fmt ? value_fmt : "%d", *value);
            changed = true;
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    const float norm = (v_max > v_min)
        ? std::clamp((fval - static_cast<float>(v_min)) / static_cast<float>(v_max - v_min), 0.0f, 1.0f)
        : 0.0f;
    const float track_y = std::floor(row_start.y + (kRowH - 4.0f) * 0.5f);
    dl->AddRectFilled(ImVec2(slider_x, track_y), ImVec2(slider_x + slider_w, track_y + 4.0f), ToImU32(tokens::BgElevated), tokens::RadiusXs);
    dl->AddRect(ImVec2(slider_x, track_y), ImVec2(slider_x + slider_w, track_y + 4.0f), ToImU32(tokens::Border), tokens::RadiusXs);

    const float thumb_cx = slider_x + norm * slider_w;
    const ImVec2 thumb_min(std::floor(thumb_cx - 5.5f), std::floor(row_start.y + (kRowH - 11.0f) * 0.5f));
    const ImVec4 thumb_col = ImGui::IsItemHovered() || ImGui::IsItemActive() ? tokens::AccentHover : tokens::Accent;
    dl->AddRectFilled(thumb_min, ImVec2(thumb_min.x + 11.0f, thumb_min.y + 11.0f), ToImU32(thumb_col), tokens::RadiusXs);
    dl->AddRect(thumb_min, ImVec2(thumb_min.x + 11.0f, thumb_min.y + 11.0f), ToImU32(ColorFromRGBA(255, 255, 255, 0.25f)), tokens::RadiusXs);

    const ImVec2 val_sz = MeasureText(TextVariant::MonoValue, formatted);
    DrawTextShadowed(
        dl,
        TextVariant::MonoValue,
        ImVec2(row_start.x + total_w - val_sz.x, std::floor(row_start.y + (kRowH - val_sz.y) * 0.5f)),
        tokens::TextPrimary,
        formatted,
        false);

    ImGui::SetCursorScreenPos(row_start);
    ImGui::Dummy(ImVec2(total_w, kRowH));
    ImGui::PopID();
    return changed;
}

// While a field is being typed in it keeps its text, so a limit never fights with the typing.
template <typename T>
static bool PropertyNumber(const char* id, std::string_view label, T* value, T v_min, T v_max, ImGuiDataType type, const char* fmt, float input_width) {
    ImGui::PushID(id);
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    Text(TextVariant::Label, TextTone::Secondary, label);
    ImGui::SameLine(std::max(80.0f, right - input_width));
    ImFont* mono = ResolveFont(TextVariant::MonoValue);
    if (mono) ImGui::PushFont(mono);
    ImGui::SetNextItemWidth(input_width);
    T typed = *value;
    const bool edited = ImGui::InputScalar("##number", type, &typed, nullptr, nullptr, fmt, ImGuiInputTextFlags_AutoSelectAll);
    if (mono) ImGui::PopFont();
    ImGui::PopID();
    typed = std::clamp(typed, v_min, v_max);
    if (!edited || typed == *value || !std::isfinite(static_cast<double>(typed))) return false;
    *value = typed;
    return true;
}

bool PropertyInt(const char* id, std::string_view label, int* value, int v_min, int v_max, float input_width) {
    return PropertyNumber(id, label, value, v_min, v_max, ImGuiDataType_S32, "%d", input_width);
}

bool PropertyFloat(const char* id, std::string_view label, float* value, float v_min, float v_max, const char* value_fmt, float input_width) {
    return PropertyNumber(id, label, value, v_min, v_max, ImGuiDataType_Float, value_fmt, input_width);
}

bool PropertyInputText(
    const char* id,
    std::string_view label,
    char* buffer,
    size_t buffer_size,
    float input_width) {
    ImGui::PushID(id);
    const float avail_w = ImGui::GetContentRegionAvail().x;
    Text(TextVariant::Label, TextTone::Secondary, label);
    ImGui::SameLine(std::max(80.0f, avail_w - input_width));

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
    const float avail_w = ImGui::GetContentRegionAvail().x;
    Text(TextVariant::Label, TextTone::Secondary, label);
    ImGui::SameLine(std::max(80.0f, avail_w - select_width));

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

void PropertyValue(
    std::string_view label,
    std::string_view mono_value,
    const ImVec4& value_color) {
    const float avail_w = ImGui::GetContentRegionAvail().x;
    Text(TextVariant::Label, TextTone::Secondary, label);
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
    const bool changed = ImGui::DragFloat3("##v3", xyz, speed, 0.0f, 0.0f, fmt);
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

bool PropertyToggle(const char* id, std::string_view label, bool* value) {
    ImGui::PushID(id);
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    Text(TextVariant::Label, TextTone::Secondary, label);
    ImGui::SameLine(std::max(80.0f, right - ImGui::GetFrameHeight()));
    const bool changed = ImGui::Checkbox("##tg", value);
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

bool MenuItem(const char* label, const MenuItemProps& props) {
    return ImGui::MenuItem(label, props.shortcut, props.selected, !props.disabled);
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
    if (count == 0) Text(TextVariant::Label, TextTone::Secondary, "Nothing found");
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
constexpr float kHierarchyDotGap = 6.0f;

}  // namespace

float HierarchyLabelOffset(int indent_level) {
    return HierarchyIndent(indent_level) + kHierarchyArrowWidth + tokens::TreeDotSize + kHierarchyDotGap;
}

bool HierarchyTreeRow(
    const char* id,
    std::string_view label,
    int indent_level,
    const ImVec4& dot_color,
    bool selected,
    FolderArrow arrow,
    bool* arrow_clicked) {
    const float w = std::max(80.0f, ImGui::GetContentRegionAvail().x);
    constexpr float kRowH = 27.0f;

    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, kRowH));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    const ImVec2 p_min = ImGui::GetItemRectMin();
    const ImVec2 p_max = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (selected) {
        dl->AddRectFilled(p_min, p_max, ToImU32(tokens::TreeSelectedBg), tokens::RadiusSm);
        dl->AddRectFilled(p_min, ImVec2(p_min.x + 2.0f, p_max.y), ToImU32(tokens::Accent));
    } else if (hovered) {
        dl->AddRectFilled(p_min, p_max, ToImU32(tokens::BgHover), tokens::RadiusSm);
    }

    float pad_left = HierarchyIndent(indent_level);

    const bool on_arrow = arrow != FolderArrow::None && ImGui::GetIO().MousePos.x < p_min.x + pad_left + 12;
    DrawTreeArrow(dl, arrow, ImVec2(p_min.x + pad_left - 3, std::floor((p_min.y + p_max.y) * 0.5f)));
    pad_left += kHierarchyArrowWidth;

    const ImVec2 dot_min(p_min.x + pad_left, std::floor(p_min.y + (kRowH - tokens::TreeDotSize) * 0.5f));
    const ImVec2 dot_max(dot_min.x + tokens::TreeDotSize, dot_min.y + tokens::TreeDotSize);
    dl->AddRectFilled(dot_min, dot_max, ToImU32(dot_color), tokens::RadiusXs);

    const ImVec2 lbl_sz = MeasureText(TextVariant::TreeItem, label);
    const ImVec4 lbl_col = (selected || hovered) ? tokens::TextPrimary : tokens::TextSecondary;
    DrawTextShadowed(
        dl,
        TextVariant::TreeItem,
        ImVec2(p_min.x + HierarchyLabelOffset(indent_level), std::floor(p_min.y + (kRowH - lbl_sz.y) * 0.5f)),
        lbl_col,
        label,
        false);

    if (clicked && on_arrow && arrow_clicked) {
        *arrow_clicked = true;
        return false;
    }
    return clicked;
}

namespace {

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

}  // namespace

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

void ValidationBanner(bool is_valid, std::string_view message) {
    const float w = std::max(100.0f, ImGui::GetContentRegionAvail().x);
    ImFont* font = ResolveFont(TextVariant::MonoValue);
    if (font) ImGui::PushFont(font);
    const float wrap = w - 20.0f;
    const float h = ImGui::CalcTextSize(message.data(), message.data() + message.size(), false, wrap).y + 14.0f;

    const ImVec2 p_min = ImGui::GetCursorScreenPos();
    const ImVec2 p_max(p_min.x + w, p_min.y + h);
    ImGui::Dummy(ImVec2(w, h));

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec4 fill = is_valid ? tokens::BannerOkFill : tokens::CodeErrorFill;
    const ImVec4 border = is_valid ? tokens::Success : tokens::Danger;
    const ImVec4 text_col = is_valid ? tokens::Success : tokens::BannerErrorText;

    dl->AddRectFilled(p_min, p_max, ToImU32(fill), tokens::RadiusSm);
    dl->AddRect(p_min, p_max, ToImU32(border), tokens::RadiusSm);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p_min.x + 10.0f, std::floor(p_min.y + 7.0f)), ToImU32(text_col),
                message.data(), message.data() + message.size(), wrap);
    if (font) ImGui::PopFont();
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

}  // namespace autobot::studio::ui
