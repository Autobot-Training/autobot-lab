#pragma once

#include "core/graph.h"
#include "studio/editor.h"

#include <map>
#include <memory>
#include <set>
#include <utility>

namespace ax::NodeEditor {
struct EditorContext;
}

namespace boron::studio {

// The NN Blueprint tab: toolbar and node canvas. The project holds the graph and where its nodes are;
// the canvas library only keeps the view and what is being dragged.
class BlueprintPanel {
public:
    BlueprintPanel();
    ~BlueprintPanel();

    // Fills the current content region.
    void Render(Editor& ed);

    // Whether "Compile to PyTorch" was pressed since the last call.
    bool TakeCompileRequest() noexcept { return std::exchange(compile_, false); }

    static constexpr float kMinZoom = 0.5f, kMaxZoom = 1.8f;
    float Zoom() const noexcept { return zoom_; }
    // Where a node or pin is on the screen, for tests.
    ImVec2 HeaderOf(int node_id) const;
    ImVec2 PinOf(int pin_id) const;

private:
    void Toolbar(Editor& ed, const core::GraphReport& report);
    void Canvas(Editor& ed, const core::GraphReport& report);
    void DrawNode(const core::ProjectData& p, const core::GraphNode& node, const core::GraphReport& report);
    void CreateWires(Editor& ed);
    void OpenAddMenu(ImVec2 screen, ImVec2 canvas, int from_pin = 0);
    void AddMenu(Editor& ed);
    void AutoLayout(Editor& ed);
    void Validate(Editor& ed, const core::GraphReport& report);
    void SelectNode(Editor& ed, int id);
    void TakeProjectChanges(const Editor& ed);
    void ReportEdits(Editor& ed);
    void SetZoom(float zoom);
    void CenterOn(int node_id);
    void Fit(const Editor& ed);

    struct Close { void operator()(ax::NodeEditor::EditorContext* c) const; };
    std::unique_ptr<ax::NodeEditor::EditorContext, Close> canvas_;
    uint64_t seen_revision_ = 0;
    std::set<int> known_;     // nodes the canvas has been told about
    float zoom_ = 1.0f;
    float wanted_zoom_ = 0;   // set by the buttons, 0 = none
    std::map<int, ImVec2> pin_at_;  // in canvas coordinates
    bool compile_ = false;
    int select_ = 0;          // node to select once the canvas knows it, 0 = none

    // The "+ Add Node" menu: where it opens, where the node goes, and the pin a wire was dragged from.
    struct {
        bool open = false;
        ImVec2 screen, canvas;
        int from_pin = 0;
        ui::SearchMenuState search;
    } menu_;
    int fit_in_ = 2;          // frames until the view is fitted; sizes are known after the first one
};

// Inspector card for what is selected in the blueprint.
void RenderNodeDetails(Editor& ed);
// The name for the Inspector's header.
std::string GraphSelectionName(const Editor& ed);
// Deletes the selected nodes and wires. The robot's own nodes stay.
void DeleteGraphSelection(Editor& ed);

}  // namespace boron::studio
