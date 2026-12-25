#pragma once

#include "studio/editor.h"

namespace boron::studio {

class DevicePanel;

// Frame 2 panels. Each fills the current content region.
void RenderDetailsPanel(Editor& ed);
void RenderSettingsPanel(Editor& ed, DevicePanel& device);

// Runs after any edit to what is selected: mirrors it to its partner and records the change.
void EntityEdited(Editor& ed);

}  // namespace boron::studio
