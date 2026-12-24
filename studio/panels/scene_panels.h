#pragma once

#include "studio/editor.h"

namespace boron::studio {

class DevicePanel;

// Frame 2 panels. Each fills the current content region.
void RenderHierarchyPanel(Editor& ed);
void RenderDetailsPanel(Editor& ed);
void RenderSettingsPanel(Editor& ed, DevicePanel& device);

// Runs after any edit to the selected entity: mirrors it to its partner and records the change.
void EntityEdited(Editor& ed);

void DeleteSelected(Editor& ed);

// Moves an entity in the hierarchy. Asks first when leaving the robot would remove engines or sensors.
void RequestMove(Editor& ed, const PendingMove& move);
void RenderMovePrompt(Editor& ed);

}  // namespace boron::studio
