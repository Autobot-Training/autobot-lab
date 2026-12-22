#pragma once

#include "studio/ui/tokens.h"

namespace autobot::studio::ui {

// Live-configurable UE4 Slate chrome controls (mirrors `BTN WT` 400/500/600/700 & `UE4 Bevel: ON/OFF` in HTML)
struct ChromeConfig {
    bool ue4_bevel_enabled = true;
    int button_font_weight = 600;  // 400, 500, 600 (default), or 700
};

ChromeConfig& GetChromeConfig() noexcept;
void SetChromeConfig(const ChromeConfig& cfg) noexcept;

// Applies all tokens from docs/design/studio-ui-project.html to the active Dear ImGui context
void ApplySlateTheme(float layout_scale = 1.0f);

}  // namespace autobot::studio::ui
