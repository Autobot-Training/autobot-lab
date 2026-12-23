#pragma once

#include "studio/editor.h"

#include <memory>
#include <set>

namespace ax::NodeEditor {
struct EditorContext;
}

namespace autobot::studio {

// The NN Blueprint tab: toolbar and node canvas. The project holds the graph and where its nodes are;
// the canvas library only keeps the view and what is being dragged.
class BlueprintPanel {
public:
    BlueprintPanel();
    ~BlueprintPanel();

    // Fills the current content region.
    void Render(Editor& ed);

    static constexpr float kMinZoom = 0.5f, kMaxZoom = 1.8f;
    float Zoom() const noexcept { return zoom_; }
    // Where a node is on the screen, for tests.
    ImVec2 HeaderOf(int node_id) const;

private:
    void Toolbar();
    void Canvas(Editor& ed);
    void TakeProjectChanges(const Editor& ed);
    void ReportEdits(Editor& ed);
    void SetZoom(float zoom);
    void Fit(const Editor& ed);

    struct Close { void operator()(ax::NodeEditor::EditorContext* c) const; };
    std::unique_ptr<ax::NodeEditor::EditorContext, Close> canvas_;
    uint64_t seen_revision_ = 0;
    std::set<int> known_;     // nodes the canvas has been told about
    float zoom_ = 1.0f;
    float wanted_zoom_ = 0;   // set by the buttons, 0 = none
    int fit_in_ = 2;          // frames until the view is fitted; sizes are known after the first one
};

// Inspector card for what is selected in the blueprint.
void RenderNodeDetails(Editor& ed);
// The name for the Inspector's header.
std::string GraphSelectionName(const Editor& ed);
// Deletes the selected nodes and wires. The robot's own nodes stay.
void DeleteGraphSelection(Editor& ed);

}  // namespace autobot::studio
