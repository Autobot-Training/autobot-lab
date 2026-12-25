#pragma once

#include "studio/editor.h"

namespace boron::studio {

// The tree on the left: select, search, drag, and the right-click menus.
void RenderHierarchyPanel(Editor& ed);

// ---- What can be done to everything that is selected. Each is one undo step. ----
void DeleteSelected(Editor& ed);
bool CanCopySelected(const Editor& ed);
void DuplicateSelected(Editor& ed);
void CopySelected(Editor& ed);
// The rows stay, faded, until they are pasted. So moving them this way keeps their wires in the brain.
void CutSelected(Editor& ed);
bool CanPasteHere(const Editor& ed);
// Into the selected container or robot, else next to what is selected.
void PasteCopied(Editor& ed);
void GroupSelected(Editor& ed);
bool CanUngroupSelected(const Editor& ed);
void UngroupSelected(Editor& ed);
void SelectAll(Editor& ed);

// Entries for the Edit menu, and their keys. Call the keys once per frame while the scene has the focus.
void EditMenuItems(Editor& ed);
void HandleSceneKeys(Editor& ed);

// What is wrong with an entity, or empty. For a `closed` row also what is wrong inside it.
std::string HierarchyWarning(Editor& ed, const std::string& row, bool closed);

// Moves entities in the hierarchy. Asks first when leaving the robot would remove engines or sensors.
void RequestMove(Editor& ed, const PendingMove& move);
void RenderMovePrompt(Editor& ed);

}  // namespace boron::studio
