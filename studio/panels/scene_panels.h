#pragma once

#include "studio/editor.h"

#include <functional>
#include <string>
#include <vector>

namespace autobot::studio {

// Frame 2 panels. Each fills the current content region.
void RenderHierarchyPanel(Editor& ed);
void RenderDetailsPanel(Editor& ed);
void RenderSettingsPanel(Editor& ed);

struct AssetDrop {
    int kind = 0;           // index into the built-in asset list, or -1 for a project .glb
    char glb[200] = {};     // path relative to the project, when kind == -1
};
inline constexpr const char* kAssetPayload = "AUTOBOT_ASSET";

// `glb_assets` are paths relative to the project folder.
void RenderAssetStrip(Editor& ed, const std::vector<std::string>& glb_assets, const std::function<void()>& on_import_glb);

// Creates the dropped or clicked asset at `ground_pos`, selects it and mirrors it when mirroring is on.
void PlaceAsset(Editor& ed, const AssetDrop& asset, const core::Vec3& ground_pos);

// Runs after any edit to the selected entity: mirrors it to its partner and records the change.
void EntityEdited(Editor& ed);

void DeleteSelected(Editor& ed);

}  // namespace autobot::studio
