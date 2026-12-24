#pragma once

#include <imgui.h>

#include <string_view>
#include <vector>

namespace boron::studio::ui {

// Tabler Icons (assets/icons/*.svg, MIT), built into the program and drawn into the font atlas.
// To add or change an icon, put its SVG in that folder and use its file name without ".svg".

// Largest size icons are shown at without getting blurry.
inline constexpr float kIconSize = 26.0f;

// Call once, after all fonts are added and before the atlas is uploaded.
void AddIconsToAtlas(float pixel_density);

// The logo without the empty space around it, in white. Sharp up to the larger of these sizes.
inline constexpr float kLogoSizes[] = {24.0f, 72.0f};
void DrawLogo(ImDrawList* dl, ImVec2 center, float size, const ImVec4& color);

// The app icon as RGBA, `px` wide and high. For the window on Linux: the other systems take it from the program.
std::vector<unsigned char> AppIconPixels(int px);

bool HasIcon(std::string_view name);
void DrawIcon(ImDrawList* dl, std::string_view name, ImVec2 center, float size, const ImVec4& color);

}  // namespace boron::studio::ui
