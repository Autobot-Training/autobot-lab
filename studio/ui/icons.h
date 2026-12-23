#pragma once

#include <imgui.h>

#include <string_view>

namespace autobot::studio::ui {

// Tabler Icons (assets/icons/*.svg, MIT), built into the program and drawn into the font atlas.
// To add or change an icon, put its SVG in that folder and use its file name without ".svg".

// Largest size icons are shown at without getting blurry.
inline constexpr float kIconSize = 26.0f;

// Call once, after all fonts are added and before the atlas is uploaded.
void AddIconsToAtlas(float pixel_density);

bool HasIcon(std::string_view name);
void DrawIcon(ImDrawList* dl, std::string_view name, ImVec2 center, float size, const ImVec4& color);

}  // namespace autobot::studio::ui
