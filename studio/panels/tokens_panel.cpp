#include "studio/panels/tokens_panel.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace autobot::studio {

using namespace ui;

namespace {

std::string Slug(std::string_view text) {
    std::string out;
    for (const unsigned char c : text) {
        if (std::isalnum(c)) out += static_cast<char>(std::tolower(c));
        else if (!out.empty() && out.back() != '_') out += '_';
    }
    return out;
}

std::string TokensAsJson() {
    std::string out = "{";
    std::string_view section;
    for (const auto& t : kDesignTokenSwatches) {
        if (t.section != section) {
            out += section.empty() ? "\n" : "\n  },\n";
            out += "  \"" + Slug(t.section) + "\": {\n";
            section = t.section;
        } else {
            out += ",\n";
        }
        out += "    \"" + Slug(t.role) + "\": { \"$type\": \"color\", \"$value\": \"" + std::string(t.hex) + "\" }";
    }
    return out + "\n  }\n}\n";
}

void SectionTitle(std::string_view title) {
    ImGui::Dummy(ImVec2(0, 10));
    Text(TextVariant::CardTitle, TextTone::Secondary, ToUppercaseAscii(title));
    ImGui::PushStyleColor(ImGuiCol_Separator, tokens::Border);
    ImGui::Separator();
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, 4));
}

bool Swatch(const TokenSwatchSpec& t, float width) {
    constexpr float kColorH = 40.0f;
    const float text_h = MeasureText(TextVariant::Control, "A").y;
    const ImVec2 size(width, kColorH + text_h * 2 + 14);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(t.role.data(), size);
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 q(p.x + size.x, p.y + size.y);
    dl->AddRectFilled(p, q, ToImU32(tokens::BgPanel), tokens::RadiusSm);
    dl->AddRectFilled(p, ImVec2(q.x, p.y + kColorH), ToImU32(t.color), tokens::RadiusSm, ImDrawFlags_RoundCornersTop);
    dl->AddRect(p, q, ToImU32(hovered ? tokens::Accent : tokens::Border), tokens::RadiusSm);
    DrawTextShadowed(dl, TextVariant::Control, ImVec2(p.x + 8, p.y + kColorH + 5), tokens::TextPrimary, t.role, false);
    DrawTextShadowed(dl, TextVariant::MonoValue, ImVec2(p.x + 8, p.y + kColorH + 7 + text_h), tokens::AccentHover, t.hex, false);
    return clicked;
}

}  // namespace

void RenderTokensPanel(ToastManager& toast) {
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(9, 9));
    Text(TextVariant::HeadingLg, "Design Tokens & Slate Button Gallery");
    Text(TextVariant::Label, TextTone::Secondary, "Click any swatch to copy its #HEX value.");
    if (Button("Copy W3C Tokens JSON", {.variant = ButtonVariant::Primary, .size = ButtonSize::Sm})) {
        ImGui::SetClipboardText(TokensAsJson().c_str());
        toast.Show("Copied design tokens JSON");
    }

    SectionTitle("UE4 Slate Button Gallery");
    ChromeConfig chrome = GetChromeConfig();
    if (ToggleButton("UE4 Bevel", &chrome.ue4_bevel_enabled, ButtonSize::Sm)) SetChromeConfig(chrome);
    Button("Primary Blue", {.variant = ButtonVariant::Primary});
    ImGui::SameLine();
    Button("Secondary Dark");
    ImGui::SameLine();
    Button("Success", {.variant = ButtonVariant::Success});
    ImGui::SameLine();
    Button("Warning", {.variant = ButtonVariant::Warning});
    ImGui::SameLine();
    Button("Danger", {.variant = ButtonVariant::Danger});
    ImGui::SameLine();
    Button("Disabled", {.disabled = true});
    ImGui::SameLine();
    Button("Toggle Active", {.variant = ButtonVariant::ToggleOn});
    static StudioMode demo_mode = StudioMode::Edit;
    ModePills("##gallery_pills", &demo_mode);
    ImGui::SameLine();
    ToolButton("##g_m", "M", true);
    ImGui::SameLine();
    ToolButton("##g_r", "R", false);

    std::string_view section;
    const float avail = ImGui::GetContentRegionAvail().x;
    const int cols = std::max(1, static_cast<int>(avail / 199.0f));
    const float width = (avail - 9.0f * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    int col = 0;
    for (const auto& t : kDesignTokenSwatches) {
        if (t.section != section) {
            section = t.section;
            SectionTitle(section);
            col = 0;
        }
        if (col > 0) ImGui::SameLine();
        if (Swatch(t, width)) {
            ImGui::SetClipboardText(std::string(t.hex).c_str());
            toast.Show("Copied " + std::string(t.hex));
        }
        col = (col + 1) % cols;
    }
    ImGui::PopStyleVar();
}

}  // namespace autobot::studio
