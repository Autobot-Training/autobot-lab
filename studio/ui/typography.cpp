#include "studio/ui/typography.h"

#include "studio/ui/icons.h"
#include "studio/ui/theme.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <span>

namespace autobot::studio::ui {

namespace {

FontSet g_fonts{};

ImFont* TryLoadFontCandidates(
    ImGuiIO& io,
    std::span<const char* const> candidates,
    float size_px) {
    std::error_code ec;
    for (const char* path : candidates) {
        if (path && std::filesystem::exists(path, ec) && !ec) {
            ImFontConfig cfg;
            cfg.OversampleH = 2;
            cfg.OversampleV = 2;
            // Latin with accents used across Europe and Turkey, plus dashes, quotes, bullet and ellipsis.
            static constexpr ImWchar kGlyphs[] = {0x20, 0xFF, 0x100, 0x17F, 0x2010, 0x2026, 0};
            cfg.GlyphRanges = kGlyphs;
            if (ImFont* f = io.Fonts->AddFontFromFileTTF(path, size_px, &cfg)) {
                return f;
            }
        }
    }
    return nullptr;
}

ImFont* LoadOrFallbackDefault(
    ImGuiIO& io,
    std::span<const char* const> candidates,
    float size_px) {
    if (ImFont* f = TryLoadFontCandidates(io, candidates, size_px)) {
        return f;
    }
    ImFontConfig fallback_cfg;
    fallback_cfg.SizePixels = std::max(10.0f, size_px);
    return io.Fonts->AddFontDefault(&fallback_cfg);
}

}  // namespace

const FontSet& ConfigureTypography(float pixel_density) {
    ImGuiIO& io = ImGui::GetIO();
    const float density = std::clamp(pixel_density, 1.0f, 3.0f);

    static constexpr const char* kSansRegularCandidates[] = {
        "assets/fonts/Inter-Regular.ttf",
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

    static constexpr const char* kSansSemiBoldCandidates[] = {
        "assets/fonts/Inter-SemiBold.ttf",
#if defined(AUTOBOT_PLATFORM_MACOS)
        "/System/Library/Fonts/SFNS.ttf",
        "/System/Library/Fonts/Helvetica.ttc",
#elif defined(AUTOBOT_PLATFORM_WINDOWS)
        "C:/Windows/Fonts/seguisb.ttf",
        "C:/Windows/Fonts/segoeuib.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
#else
        "/usr/share/fonts/truetype/inter/Inter-SemiBold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
#endif
    };

    static constexpr const char* kSansBoldCandidates[] = {
        "assets/fonts/Inter-Bold.ttf",
#if defined(AUTOBOT_PLATFORM_MACOS)
        "/System/Library/Fonts/SFNS.ttf",
        "/System/Library/Fonts/Helvetica.ttc",
#elif defined(AUTOBOT_PLATFORM_WINDOWS)
        "C:/Windows/Fonts/segoeuib.ttf",
        "C:/Windows/Fonts/arialbd.ttf",
#else
        "/usr/share/fonts/truetype/inter/Inter-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
#endif
    };

    static constexpr const char* kMonoCandidates[] = {
        "assets/fonts/JetBrainsMono-Regular.ttf",
#if defined(AUTOBOT_PLATFORM_MACOS)
        "/System/Library/Fonts/Menlo.ttc",
#elif defined(AUTOBOT_PLATFORM_WINDOWS)
        "C:/Windows/Fonts/CascadiaMono.ttf",
        "C:/Windows/Fonts/consola.ttf",
#else
        "/usr/share/fonts/truetype/jetbrains-mono/JetBrainsMono-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
#endif
    };

    g_fonts = FontSet{};
    // Scaled up for comfortable desktop legibility (stb_truetype em-size != CSS cap height)
    g_fonts.sans_regular_12  = LoadOrFallbackDefault(io, kSansRegularCandidates, 15.0f * density);
    g_fonts.sans_regular_11  = LoadOrFallbackDefault(io, kSansRegularCandidates, 13.5f * density);
    g_fonts.sans_medium_11   = LoadOrFallbackDefault(io, kSansSemiBoldCandidates, 13.5f * density);
    g_fonts.sans_semibold_10 = LoadOrFallbackDefault(io, kSansBoldCandidates, 12.0f * density);
    g_fonts.sans_semibold_11 = LoadOrFallbackDefault(io, kSansSemiBoldCandidates, 13.5f * density);
    g_fonts.sans_bold_11     = LoadOrFallbackDefault(io, kSansBoldCandidates, 13.5f * density);
    g_fonts.sans_semibold_13 = LoadOrFallbackDefault(io, kSansSemiBoldCandidates, 15.5f * density);
    g_fonts.sans_bold_16     = LoadOrFallbackDefault(io, kSansBoldCandidates, 19.5f * density);

    g_fonts.mono_semibold_10 = LoadOrFallbackDefault(io, kMonoCandidates, 12.0f * density);
    g_fonts.mono_regular_11  = LoadOrFallbackDefault(io, kMonoCandidates, 13.0f * density);
    g_fonts.mono_regular_12  = LoadOrFallbackDefault(io, kMonoCandidates, 14.5f * density);

    io.FontDefault = g_fonts.sans_regular_12;
    io.FontGlobalScale = 1.0f / density;
    AddIconsToAtlas(density);
    return g_fonts;
}

const FontSet& GetFonts() noexcept {
    return g_fonts;
}

ImFont* ResolveFont(TextVariant variant) noexcept {
    ImFont* fallback = ImGui::GetFont();
    const auto pick = [fallback](ImFont* f) noexcept -> ImFont* {
        return f ? f : fallback;
    };

    switch (variant) {
        case TextVariant::Body:
        case TextVariant::TreeItem:
            return pick(g_fonts.sans_regular_12);
        case TextVariant::Label:
            return pick(g_fonts.sans_regular_11);
        case TextVariant::Control: {
            const int wt = GetChromeConfig().button_font_weight;
            if (wt <= 450) return pick(g_fonts.sans_regular_11);
            if (wt <= 550) return pick(g_fonts.sans_medium_11);
            if (wt <= 650) return pick(g_fonts.sans_semibold_11);
            return pick(g_fonts.sans_bold_11);
        }
        case TextVariant::CardTitle:
            return pick(g_fonts.sans_semibold_10);
        case TextVariant::HeadingSm:
            return pick(g_fonts.sans_semibold_13);
        case TextVariant::HeadingLg:
            return pick(g_fonts.sans_bold_16);
        case TextVariant::MonoChip:
            return pick(g_fonts.mono_semibold_10);
        case TextVariant::MonoValue:
            return pick(g_fonts.mono_regular_11);
        case TextVariant::MonoCode:
            return pick(g_fonts.mono_regular_12);
    }
    return fallback;
}

ImVec4 ResolveTextColor(TextTone tone) noexcept {
    switch (tone) {
        case TextTone::Primary:   return tokens::TextPrimary;
        case TextTone::Secondary: return tokens::TextSecondary;
        case TextTone::Disabled:  return tokens::TextDisabled;
        case TextTone::Accent:    return tokens::AccentHover;
        case TextTone::Success:   return tokens::Success;
        case TextTone::Warning:   return tokens::Warning;
        case TextTone::Danger:    return tokens::Danger;
    }
    return tokens::TextPrimary;
}

std::string ToUppercaseAscii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char ch : text) {
        out.push_back(static_cast<char>(std::toupper(ch)));
    }
    return out;
}

ImVec2 MeasureText(TextVariant variant, std::string_view text) {
    ImFont* font = ResolveFont(variant);
    const std::string upper = (variant == TextVariant::CardTitle) ? ToUppercaseAscii(text) : std::string();
    const std::string_view rendered = (variant == TextVariant::CardTitle) ? std::string_view(upper) : text;

    if (!font) {
        return ImGui::CalcTextSize(rendered.data(), rendered.data() + rendered.size());
    }

    ImGui::PushFont(font);
    const ImVec2 sz = ImGui::CalcTextSize(rendered.data(), rendered.data() + rendered.size());
    ImGui::PopFont();
    return sz;
}

void TextColored(TextVariant variant, const ImVec4& color, std::string_view text) {
    ImFont* font = ResolveFont(variant);
    if (font) ImGui::PushFont(font);
    ImGui::PushStyleColor(ImGuiCol_Text, color);

    if (variant == TextVariant::CardTitle) {
        const std::string upper = ToUppercaseAscii(text);
        ImGui::TextUnformatted(upper.data(), upper.data() + upper.size());
    } else {
        ImGui::TextUnformatted(text.data(), text.data() + text.size());
    }

    ImGui::PopStyleColor();
    if (font) ImGui::PopFont();
}

void Text(TextVariant variant, TextTone tone, std::string_view text) {
    TextColored(variant, ResolveTextColor(tone), text);
}

void Text(TextVariant variant, std::string_view text) {
    const TextTone default_tone =
        (variant == TextVariant::Label || variant == TextVariant::CardTitle)
            ? TextTone::Secondary
            : TextTone::Primary;
    Text(variant, default_tone, text);
}

void DrawTextShadowed(
    ImDrawList* draw_list,
    TextVariant variant,
    ImVec2 pos,
    const ImVec4& color,
    std::string_view text,
    bool enable_shadow,
    float alpha_scale) {
    if (!draw_list || text.empty()) {
        return;
    }

    ImFont* font = ResolveFont(variant);
    if (font) ImGui::PushFont(font);
    const float font_size = ImGui::GetFontSize();
    ImFont* active_font = ImGui::GetFont();

    if (enable_shadow) {
        draw_list->AddText(
            active_font,
            font_size,
            ImVec2(pos.x, pos.y + 1.0f),
            ToImU32(tokens::ButtonTextShadow, alpha_scale),
            text.data(),
            text.data() + text.size());
    }

    draw_list->AddText(
        active_font,
        font_size,
        pos,
        ToImU32(color, alpha_scale),
        text.data(),
        text.data() + text.size());

    if (font) ImGui::PopFont();
}

void KeyValueReadout(
    std::string_view key,
    std::string_view value,
    const ImVec4& value_color) {
    ImFont* font = ResolveFont(TextVariant::MonoValue);
    if (font) ImGui::PushFont(font);

    ImGui::PushStyleColor(ImGuiCol_Text, tokens::TextSecondary);
    ImGui::TextUnformatted(key.data(), key.data() + key.size());
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 3.0f);

    ImGui::PushStyleColor(ImGuiCol_Text, value_color);
    ImGui::TextUnformatted(value.data(), value.data() + value.size());
    ImGui::PopStyleColor();

    if (font) ImGui::PopFont();
}

}  // namespace autobot::studio::ui
