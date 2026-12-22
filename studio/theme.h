#pragma once

// Legacy compatibility header forwarding to the authoritative `studio/ui/` design system.
// New UI code must include `studio/ui/tokens.h`, `studio/ui/typography.h`, `studio/ui/theme.h`,
// and `studio/ui/components.h` directly.

#include "studio/ui/theme.h"
#include "studio/ui/tokens.h"
#include "studio/ui/typography.h"

namespace autobot::studio {

struct ThemeTokens {
    static constexpr ImVec4 BgCanvas     = ui::tokens::BgVoid;
    static constexpr ImVec4 BgPanel      = ui::tokens::BgPanel;
    static constexpr ImVec4 BgElevated   = ui::tokens::BgElevated;
    static constexpr ImVec4 BgHeader     = ui::tokens::BgElevated;
    static constexpr ImVec4 BorderSubtle = ui::tokens::Border;
    static constexpr ImVec4 TextPrimary  = ui::tokens::TextPrimary;
    static constexpr ImVec4 TextMuted    = ui::tokens::TextSecondary;
    static constexpr ImVec4 AccentBlue   = ui::tokens::Accent;
    static constexpr ImVec4 AccentBlueHov= ui::tokens::AccentHover;
    static constexpr ImVec4 AccentBlueAct= ui::tokens::AccentPressed;
    static constexpr ImVec4 AccentGreen  = ui::tokens::Success;
    static constexpr ImVec4 AccentAmber  = ui::tokens::Warning;
    static constexpr ImVec4 AccentCyan   = ui::tokens::NodeInputsPin;
    static constexpr ImVec4 AccentPurple = ui::tokens::NodeCustomHdr;
    static constexpr ImVec4 AccentDanger = ui::tokens::Danger;
};

struct StudioFonts {
    ImFont* ui_regular = nullptr;
    ImFont* ui_heading = nullptr;
    ImFont* mono       = nullptr;
};

inline StudioFonts ConfigureStudioFonts(float pixel_density = 1.0f) {
    const auto& f = ui::ConfigureTypography(pixel_density);
    return StudioFonts{
        .ui_regular = f.sans_regular_12,
        .ui_heading = f.sans_bold_16,
        .mono       = f.mono_regular_11,
    };
}

inline void ApplyStudioTheme() {
    ui::ApplySlateTheme();
}

}  // namespace autobot::studio
