#include "studio/panels/blueprint_panel.h"

#include "core/graph.h"
#include "core/scene_ops.h"
#include "core/text.h"

#include <imgui_node_editor.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace boron::studio {

namespace ed_ = ax::NodeEditor;
using namespace ui;
using core::Say;
using core::Word;
using core::EntityKind;
using core::NodeType;
using core::PinKind;

namespace {

NodeCategory CategoryOf(NodeType type) {
    switch (type) {
        case NodeType::RobotInput: return NodeCategory::Inputs;
        case NodeType::EngineOutput: return NodeCategory::EngineOutputs;
        case NodeType::CustomCode: return NodeCategory::Custom;
        case NodeType::Activation:
        case NodeType::MathOp:
        case NodeType::Concat:
        case NodeType::Split: return NodeCategory::Activations;
        default: return NodeCategory::CoreLayers;
    }
}

std::string ShapeText(const std::vector<int>& shape) {
    std::string out;
    for (const int d : shape) out += (out.empty() ? "" : ", ") + std::to_string(d);
    return "[" + out + "]";
}

struct NodeView {
    std::string title, size;
    std::vector<BlueprintNodeRow> rows;
    std::vector<std::pair<int, int>> pins;  // the input and output pin of each row, 0 = none
    int header_pin = 0;

    void Add(std::string text, const core::GraphPin* in = nullptr, const core::GraphPin* out = nullptr, bool problem = false) {
        rows.push_back({std::move(text), in != nullptr, out != nullptr, problem});
        pins.push_back({in ? in->id : 0, out ? out->id : 0});
    }
};

bool PinHasIssue(const core::GraphReport& report, int pin_id) {
    return std::any_of(report.issues.begin(), report.issues.end(), [&](const auto& i) { return pin_id != 0 && i.pin_id == pin_id; });
}

NodeView Describe(const core::ProjectData& p, const core::GraphNode& node, const core::GraphReport& report) {
    NodeView v;
    v.title = core::NodeTitle(node);
    const auto shape = [&](const core::GraphPin* pin) {
        const auto it = pin ? report.shapes.find(pin->id) : report.shapes.end();
        return it == report.shapes.end() ? std::string("[?]") : ShapeText(it->second);
    };
    std::vector<const core::GraphPin*> in, out;
    for (const auto& pin : p.blueprint.pins) {
        if (pin.node_id == node.id) (pin.kind == PinKind::Input ? in : out).push_back(&pin);
    }
    if (node.type == NodeType::RobotInput) {
        int total = 0;
        v.header_pin = core::AllSignalsPin(p.blueprint);
        for (const auto* pin : out) {
            if (pin->id == v.header_pin) continue;
            const bool hidden = core::IsHidden(p, pin->source_id);  // the network does not read it, but its wires stay
            v.Add(core::PinLabel(p, *pin) + " " + (hidden ? Word("blueprint.hidden") : shape(pin)), nullptr, pin, PinHasIssue(report, pin->id));
            total += report.SizeOf(pin->id);
        }
        v.size = "[" + std::to_string(total) + "]";
    } else if (node.type == NodeType::EngineOutput) {
        const auto engines = core::NetworkEngines(p);
        v.size = "[" + std::to_string(engines.size()) + "]";
        v.Add("in", in.empty() ? nullptr : in.front(), nullptr, !in.empty() && PinHasIssue(report, in.front()->id));
        for (const auto* e : engines) v.Add(e->name + " [1]");
    } else {
        const auto* from = in.empty() ? nullptr : in.front();
        for (size_t i = 0; i < std::max<size_t>(1, out.size()); ++i) {
            const auto* to = i < out.size() ? out[i] : nullptr;
            std::string size = out.size() > 1 ? to->name + " " + shape(to) : shape(from) + " > " + shape(to);
            v.Add(std::move(size), i == 0 ? from : nullptr, to, i == 0 && from && PinHasIssue(report, from->id));
        }
    }
    return v;
}

// What "+ Add Node" offers: its name in the code, and the keys of its group and its hint. Custom code nodes come later.
struct NodeChoice {
    NodeType type;
    SearchMenuItem item;
};
constexpr NodeChoice kChoices[] = {
    {NodeType::Linear, {"Linear", "node_group.layers", "node_hint.linear"}},
    {NodeType::LayerNorm, {"LayerNorm", "node_group.layers", "node_hint.layernorm"}},
    {NodeType::RunningNorm, {"RunningNorm", "node_group.layers", "node_hint.runningnorm"}},
    {NodeType::Dropout, {"Dropout", "node_group.layers", "node_hint.dropout"}},
    {NodeType::HistoryStack, {"HistoryStack", "node_group.memory", "node_hint.historystack"}},
    {NodeType::GRU, {"GRU", "node_group.memory", "node_hint.gru"}},
    {NodeType::LSTM, {"LSTM", "node_group.memory", "node_hint.lstm"}},
    {NodeType::Activation, {"Tanh", "node_group.activations", "node_hint.tanh"}},
    {NodeType::Activation, {"SiLU", "node_group.activations", "node_hint.silu"}},
    {NodeType::Activation, {"ReLU", "node_group.activations", "node_hint.relu"}},
    {NodeType::Activation, {"GELU", "node_group.activations", "node_hint.gelu"}},
    {NodeType::Activation, {"Sigmoid", "node_group.activations", "node_hint.sigmoid"}},
    {NodeType::Concat, {"Concat", "node_group.combine", "node_hint.concat"}},
    {NodeType::Split, {"Split", "node_group.combine", "node_hint.split"}},
    {NodeType::MathOp, {"Add", "node_group.combine", "node_hint.add"}},
    {NodeType::MathOp, {"Multiply", "node_group.combine", "node_hint.multiply"}},
};
std::array<SearchMenuItem, std::size(kChoices)> ChoiceItems() {
    std::array<SearchMenuItem, std::size(kChoices)> items;
    for (size_t i = 0; i < items.size(); ++i) items[i] = {kChoices[i].item.label, Word(kChoices[i].item.group), Word(kChoices[i].item.hint)};
    return items;
}

int FirstPin(const core::BlueprintGraph& g, int node_id, PinKind kind) {
    for (const auto& pin : g.pins) if (pin.node_id == node_id && pin.kind == kind) return pin.id;
    return 0;
}

// The design's 24 / 120 px grid. Call right after ed_::Begin(), in canvas coordinates.
void DrawGrid(ImVec2 screen_min, ImVec2 screen_max, float zoom) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 a = ed_::ScreenToCanvas(screen_min), b = ed_::ScreenToCanvas(screen_max);
    const float px = 1.0f / zoom;
    for (const auto& [step, color] : {std::pair{tokens::GridMinorStep, tokens::GridMinor}, {tokens::GridMajorStep, tokens::GridMajor}}) {
        const ImU32 c = ToImU32(color);
        for (float x = std::floor(a.x / step) * step; x < b.x; x += step) dl->AddRectFilled(ImVec2(x, a.y), ImVec2(x + px, b.y), c);
        for (float y = std::floor(a.y / step) * step; y < b.y; y += step) dl->AddRectFilled(ImVec2(a.x, y), ImVec2(b.x, y + px), c);
    }
}

}  // namespace

void BlueprintPanel::Close::operator()(ax::NodeEditor::EditorContext* c) const { ed_::DestroyEditor(c); }

BlueprintPanel::BlueprintPanel() = default;
BlueprintPanel::~BlueprintPanel() = default;

void BlueprintPanel::Render(Editor& ed) {
    if (!canvas_) {
        ed_::Config config;
        config.SettingsName = nullptr;  // the project keeps the layout, not imgui.ini
        for (float z = kMinZoom; z < kMaxZoom - 0.05f; z += 0.1f) config.CustomZoomLevels.push_back(z);
        config.CustomZoomLevels.push_back(kMaxZoom);
        canvas_.reset(ed_::CreateEditor(&config));
        ed_::SetCurrentEditor(canvas_.get());
        ed_::EnableShortcuts(false);  // the workspace owns Delete and undo
        auto& style = ed_::GetStyle();
        style.NodePadding = ImVec4(0, 0, 0, 0);
        style.NodeRounding = 4;
        style.NodeBorderWidth = 1;
        style.HoveredNodeBorderWidth = 1;
        style.SelectedNodeBorderWidth = 2;
        style.Colors[ed_::StyleColor_Bg] = tokens::BgVoid;
        style.Colors[ed_::StyleColor_Grid] = ImVec4(0, 0, 0, 0);
        style.Colors[ed_::StyleColor_NodeBg] = tokens::BgPanel;
        style.Colors[ed_::StyleColor_NodeBorder] = tokens::Border;
        style.Colors[ed_::StyleColor_HovNodeBorder] = tokens::Accent;
        style.Colors[ed_::StyleColor_SelNodeBorder] = tokens::AccentHover;
        style.Colors[ed_::StyleColor_HovLinkBorder] = tokens::Accent;
        style.Colors[ed_::StyleColor_SelLinkBorder] = tokens::AccentHover;
    }
    ed_::SetCurrentEditor(canvas_.get());
    const auto report = core::CheckGraph(ed.project);
    Toolbar(ed, report);
    Canvas(ed, report);
    ed_::SetCurrentEditor(nullptr);
}

void BlueprintPanel::Toolbar(Editor& ed, const core::GraphReport& report) {
    const BarArea bar = DrawBar(tokens::BlueprintBarHeight);
    const float y = bar.CenterY(MeasureText(TextVariant::Control, "F").y + 6);
    ImGui::SetCursorScreenPos(ImVec2(bar.min.x + 10, y));
    const bool empty = ed.project.blueprint.nodes.empty();
    if (Button(Word("blueprint.add_node"), {.size = ButtonSize::Sm, .tooltip = Word("blueprint.add_node_tip")})) {
        // Into the middle of the view, beside anything that is there already.
        const auto view = ed_::GetViewState();
        ImVec2 at((view.VisibleMin.x + view.VisibleMax.x) * 0.5f - 60, (view.VisibleMin.y + view.VisibleMax.y) * 0.5f - 30);
        const auto taken = [&](const auto& n) { return std::abs(n.editor_pos[0] - at.x) < 24 && std::abs(n.editor_pos[1] - at.y) < 24; };
        while (std::any_of(ed.project.blueprint.nodes.begin(), ed.project.blueprint.nodes.end(), taken)) at = ImVec2(at.x + 32, at.y + 32);
        OpenAddMenu(ImVec2(ImGui::GetItemRectMin().x, bar.Below().y), at);
    }
    ImGui::SameLine(0, tokens::SpaceSm);
    if (Button(Word("blueprint.auto_layout"), {.size = ButtonSize::Sm, .disabled = empty, .tooltip = Word("blueprint.auto_layout_tip")})) AutoLayout(ed);
    ImGui::SameLine(0, tokens::SpaceSm);
    if (Button(Word("blueprint.validate"), {.size = ButtonSize::Sm, .disabled = empty, .tooltip = Word("blueprint.validate_tip")})) Validate(ed, report);
    ImGui::SameLine(0, tokens::SpaceSm);
    if (Button(Word("blueprint.compile"), {.variant = ButtonVariant::Primary, .size = ButtonSize::Sm, .disabled = empty, .tooltip = Word("blueprint.compile_tip")})) {
        if (report.issues.empty()) compile_ = true;
        else Validate(ed, report);
    }
    if (!report.issues.empty()) {
        ImGui::SameLine(0, tokens::SpaceLg);
        const std::string count = Say("blueprint.problems", {{"count", report.issues.size()}});
        ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, bar.CenterY(MeasureText(TextVariant::MonoChip, count).y + 4)));
        if (Chip(count, ChipTone::Red, true)) Validate(ed, report);
    }

    const std::string percent = std::to_string(static_cast<int>(std::lround(zoom_ * 100))) + "%";
    const float label_w = MeasureText(TextVariant::MonoValue, "100%").x + 12;
    const float right_w = label_w + 24 * 2 + MeasureText(TextVariant::Control, Word("blueprint.fit")).x + 16 + 12;
    ImGui::SetCursorScreenPos(ImVec2(bar.Right() - right_w - 10, y));
    if (Button("-", {.size = ButtonSize::Sm, .width = 24, .tooltip = Word("blueprint.zoom_out")})) wanted_zoom_ = zoom_ / 1.1f;
    const ImVec2 text = MeasureText(TextVariant::MonoValue, percent);
    const float label_x = bar.Right() - right_w - 10 + 24;
    DrawTextShadowed(ImGui::GetWindowDrawList(), TextVariant::MonoValue,
                     ImVec2(std::floor(label_x + (label_w - text.x) * 0.5f), bar.CenterY(text.y)), tokens::TextSecondary, percent, false);
    ImGui::SetCursorScreenPos(ImVec2(label_x + label_w, y));
    if (Button("+", {.size = ButtonSize::Sm, .width = 24, .tooltip = Word("blueprint.zoom_in")})) wanted_zoom_ = zoom_ * 1.1f;
    ImGui::SameLine(0, tokens::SpaceSm);
    if (Button(Word("blueprint.fit"), {.size = ButtonSize::Sm, .tooltip = Word("blueprint.fit_tip")})) fit_in_ = 1;
    ImGui::SetCursorScreenPos(bar.Below());
}

// Brings the canvas in line with the project after an edit made elsewhere, such as undo.
void BlueprintPanel::TakeProjectChanges(const Editor& ed) {
    if (seen_revision_ == ed.Revision()) return;
    seen_revision_ = ed.Revision();
    const auto& g = ed.project.blueprint;
    std::erase_if(known_, [&](int id) {
        if (core::FindNode(g, id)) return false;
        ed_::ForgetNode(id);
        return true;
    });
    for (const auto& n : g.nodes) {
        const ImVec2 want(n.editor_pos[0], n.editor_pos[1]);
        const ImVec2 now = known_.contains(n.id) ? ed_::GetNodePosition(n.id) : ImVec2(want.x + 1, want.y);
        if (now.x != want.x || now.y != want.y) ed_::SetNodePosition(n.id, want);
        known_.insert(n.id);
    }
}

void BlueprintPanel::DrawNode(const core::ProjectData& p, const core::GraphNode& node, const core::GraphReport& report) {
    const NodeView v = Describe(p, node, report);
    const bool problem = report.HasIssue(node.id);
    if (problem) {
        ed_::PushStyleColor(ed_::StyleColor_NodeBorder, tokens::Danger);
        ed_::PushStyleColor(ed_::StyleColor_HovNodeBorder, tokens::Danger);
    }
    ed_::BeginNode(node.id);
    BlueprintNode({.title = v.title, .size = v.size, .category = CategoryOf(node.type), .rows = v.rows,
                   .header_output = v.header_pin != 0, .problem = problem, .frame = false},
                  [&](size_t row, bool input, ImVec2 a, ImVec2 b) {
                      const ImVec2 mid((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
                      const int pin = row == kNodeHeaderRow ? v.header_pin : input ? v.pins[row].first : v.pins[row].second;
                      ed_::BeginPin(pin, input ? ed_::PinKind::Input : ed_::PinKind::Output);
                      ed_::PinRect(a, b);
                      ed_::PinPivotRect(mid, mid);
                      ed_::EndPin();
                      pin_at_[pin] = mid;
                  });
    ed_::EndNode();
    if (problem) ed_::PopStyleColor(2);
}

// Answers a wire being dragged: over a pin it connects, over empty space it offers the nodes to add.
void BlueprintPanel::CreateWires(Editor& ed) {
    if (!ed_::BeginCreate(tokens::AccentHover, 2.0f)) return;
    auto& g = ed.project.blueprint;
    ed_::PinId from, to;
    // Both queries suspend the canvas: from here to EndCreate the mouse is in screen coordinates.
    if (ed_::QueryNewLink(&from, &to)) {
        std::string why;
        if (!core::CanConnect(g, static_cast<int>(from.Get()), static_cast<int>(to.Get()), &why)) {
            ed_::RejectNewItem(tokens::Danger, 2.0f);
            Tooltip(why.c_str());
        } else if (ed_::AcceptNewItem(tokens::Success, 2.0f)) {
            core::Connect(g, static_cast<int>(from.Get()), static_cast<int>(to.Get()));
            ed.Changed();
        }
    }
    ed_::PinId pin;
    if (ed_::QueryNewNode(&pin) && ed_::AcceptNewItem(tokens::AccentHover, 2.0f)) {
        const ImVec2 mouse = ImGui::GetMousePos(), drop = ed_::ScreenToCanvas(mouse);
        const auto* start = core::FindPin(g, static_cast<int>(pin.Get()));
        // The new node's pin lands about where the wire was dropped.
        const ImVec2 at(drop.x - (start && start->kind == PinKind::Input ? 120.0f : 12.0f), drop.y - 38);
        OpenAddMenu(mouse, at, static_cast<int>(pin.Get()));
    }
    ed_::EndCreate();
}

void BlueprintPanel::OpenAddMenu(ImVec2 screen, ImVec2 canvas, int from_pin) {
    menu_.open = true;
    menu_.screen = screen;
    menu_.canvas = canvas;
    menu_.from_pin = from_pin;
}

void BlueprintPanel::AddMenu(Editor& ed) {
    if (std::exchange(menu_.open, false)) ImGui::OpenPopup("##add_node");
    ImGui::SetNextWindowPos(menu_.screen, ImGuiCond_Appearing);
    MenuPopup("##add_node", [&] {
        const int picked = SearchMenu(Word("blueprint.search"), ChoiceItems(), &menu_.search);
        if (picked < 0) return;
        const NodeChoice& choice = kChoices[static_cast<size_t>(picked)];
        auto& g = ed.project.blueprint;
        const auto snap = [](float v) { return std::floor(v / core::kNodeSnap) * core::kNodeSnap; };
        const int id = core::AddNode(g, choice.type, {snap(menu_.canvas.x), snap(menu_.canvas.y)});
        if (choice.type == NodeType::Activation || choice.type == NodeType::MathOp) core::FindNode(g, id)->op = choice.item.label;
        if (const auto* from = core::FindPin(g, menu_.from_pin)) {
            core::Connect(g, from->id, FirstPin(g, id, from->kind == PinKind::Input ? PinKind::Output : PinKind::Input));
        }
        ed.Changed();
        SelectNode(ed, id);
    });
}

void BlueprintPanel::AutoLayout(Editor& ed) {
    std::map<int, std::array<float, 2>> sizes;
    for (const auto& n : ed.project.blueprint.nodes) {
        const ImVec2 size = ed_::GetNodeSize(n.id);
        sizes[n.id] = {size.x, size.y};
    }
    if (core::ArrangeNodes(ed.project.blueprint, sizes)) ed.Changed();
    fit_in_ = 1;
}

void BlueprintPanel::Validate(Editor& ed, const core::GraphReport& report) {
    if (report.issues.empty()) {
        const bool robot = std::any_of(ed.project.blueprint.nodes.begin(), ed.project.blueprint.nodes.end(), [](const auto& n) { return core::IsRobotNode(n.type); });
        ed.toast.Show(Say(robot ? "blueprint.no_problems" : "blueprint.add_robot"), 3.0f);
        return;
    }
    const auto& first = report.issues.front();
    SelectNode(ed, first.node_id);
    CenterOn(first.node_id);
    ed.toast.Show(Say("blueprint.at_node", {{"node", core::NodeTitle(*core::FindNode(ed.project.blueprint, first.node_id))}, {"problem", first.text}}), 4.0f);
}

void BlueprintPanel::SelectNode(Editor& ed, int id) {
    ed.graph_focus = true;
    ed.graph_nodes = {id};
    ed.graph_links.clear();
    select_ = id;
}

void BlueprintPanel::Canvas(Editor& ed, const core::GraphReport& report) {
    const auto& p = ed.project;
    const auto& g = p.blueprint;
    const ImVec2 a = ImGui::GetCursorScreenPos(), area = ImGui::GetContentRegionAvail();
    const ImVec2 b(a.x + area.x, a.y + area.y);
    TakeProjectChanges(ed);
    if (!ed.graph_focus && !(ed.graph_nodes.empty() && ed.graph_links.empty())) {  // something in the scene was clicked since
        ed_::ClearSelection();
        ed.graph_nodes.clear();
        ed.graph_links.clear();
    }
    if (fit_in_ > 0 && --fit_in_ == 0) Fit(ed);
    if (wanted_zoom_ > 0) SetZoom(std::exchange(wanted_zoom_, 0.0f));

    pin_at_.clear();
    ed_::Begin("##blueprint", area);
    zoom_ = ed_::GetCurrentZoom();
    DrawGrid(a, b, zoom_);
    for (const auto& node : g.nodes) DrawNode(p, node, report);
    if (core::FindNode(g, select_)) ed_::SelectNode(std::exchange(select_, 0));
    for (const auto& l : g.links) {
        const auto* from = core::FindPin(g, l.start_pin_id);
        const auto* node = from ? core::FindNode(g, from->node_id) : nullptr;
        if (!node) continue;
        const bool problem = PinHasIssue(report, l.start_pin_id) || PinHasIssue(report, l.end_pin_id);
        ed_::Link(l.id, l.start_pin_id, l.end_pin_id, problem ? tokens::Danger : GetNodeCategoryColors(CategoryOf(node->type)).pin, 2.0f);
    }
    CreateWires(ed);
    if (ed_::ShowBackgroundContextMenu()) {
        const ImVec2 mouse = ImGui::GetMousePos();
        OpenAddMenu(ed_::CanvasToScreen(mouse), mouse);
    }
    ed_::End();
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                         ImGui::IsMouseHoveringRect(a, b);
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) ed.graph_focus = true;
    if (const int all = core::AllSignalsPin(g); all && hovered && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && static_cast<int>(ed_::GetHoveredPin().Get()) == all) {
        Tooltip(Word("blueprint.all_pin"));
    }
    ReportEdits(ed);
    AddMenu(ed);

    if (g.nodes.empty()) {
        const char* hint = Word("blueprint.empty");
        const ImVec2 sz = MeasureText(TextVariant::Body, hint);
        DrawTextShadowed(ImGui::GetWindowDrawList(), TextVariant::Body, ImVec2(std::floor(a.x + (area.x - sz.x) * 0.5f), std::floor(a.y + area.y * 0.5f)),
                         tokens::TextSecondary, hint, false);
    }
}

void BlueprintPanel::ReportEdits(Editor& ed) {
    if (!ed_::BeginEdits()) return;
    bool moved = false;
    ed_::Edit edit;
    while (ed_::QueryEdit(&edit)) {
        if (edit.Type == ed_::EditType::Move) {
            for (int i = 0; i < edit.NodeCount; ++i) {
                const auto& state = edit.NodesAfter[i];
                if (auto* node = core::FindNode(ed.project.blueprint, static_cast<int>(state.Id.Get()))) {
                    node->editor_pos = {state.Position.x, state.Position.y};
                    moved = true;
                }
            }
        } else if (edit.Type == ed_::EditType::Select) {
            ed.graph_nodes.clear();
            ed.graph_links.clear();
            std::array<ed_::NodeId, 256> nodes;
            std::array<ed_::LinkId, 256> links;
            const int n = ed_::GetSelectedNodes(nodes.data(), static_cast<int>(nodes.size()));
            const int l = ed_::GetSelectedLinks(links.data(), static_cast<int>(links.size()));
            for (int i = 0; i < n; ++i) ed.graph_nodes.push_back(static_cast<int>(nodes[static_cast<size_t>(i)].Get()));
            for (int i = 0; i < l; ++i) ed.graph_links.push_back(static_cast<int>(links[static_cast<size_t>(i)].Get()));
        }
    }
    ed_::EndEdits();
    if (moved) {
        ed.Changed();
        seen_revision_ = ed.Revision();  // the canvas has these positions already
    }
}

void BlueprintPanel::SetZoom(float zoom) {
    const auto view = ed_::GetViewState();
    const float k = ed_::GetCurrentZoom() / std::clamp(zoom, kMinZoom, kMaxZoom) * 0.5f;
    const ImVec2 mid((view.VisibleMin.x + view.VisibleMax.x) * 0.5f, (view.VisibleMin.y + view.VisibleMax.y) * 0.5f);
    const ImVec2 half((view.VisibleMax.x - view.VisibleMin.x) * k, (view.VisibleMax.y - view.VisibleMin.y) * k);
    ed_::SetViewState({ImVec2(mid.x - half.x, mid.y - half.y), ImVec2(mid.x + half.x, mid.y + half.y)});
}

void BlueprintPanel::CenterOn(int node_id) {
    const auto view = ed_::GetViewState();
    const ImVec2 at = ed_::GetNodePosition(node_id), size = ed_::GetNodeSize(node_id);
    const ImVec2 mid(at.x + size.x * 0.5f, at.y + size.y * 0.5f);
    const ImVec2 half((view.VisibleMax.x - view.VisibleMin.x) * 0.5f, (view.VisibleMax.y - view.VisibleMin.y) * 0.5f);
    ed_::SetViewState({ImVec2(mid.x - half.x, mid.y - half.y), ImVec2(mid.x + half.x, mid.y + half.y)});
}

// Shows every node, never larger than 100%.
void BlueprintPanel::Fit(const Editor& ed) {
    const auto& nodes = ed.project.blueprint.nodes;
    if (nodes.empty()) return;
    ImVec2 lo(FLT_MAX, FLT_MAX), hi(-FLT_MAX, -FLT_MAX);
    for (const auto& n : nodes) {
        const ImVec2 at(n.editor_pos[0], n.editor_pos[1]), size = ed_::GetNodeSize(n.id);
        lo = ImVec2(std::min(lo.x, at.x), std::min(lo.y, at.y));
        hi = ImVec2(std::max(hi.x, at.x + size.x), std::max(hi.y, at.y + size.y));
    }
    constexpr float kMargin = 40;
    const ImVec2 area = ImGui::GetContentRegionAvail();
    const float zoom = std::clamp(std::min(area.x / (hi.x - lo.x + kMargin * 2), area.y / (hi.y - lo.y + kMargin * 2)), kMinZoom, 1.0f);
    const ImVec2 half(area.x * 0.5f / zoom, area.y * 0.5f / zoom), mid((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f);
    ed_::SetViewState({ImVec2(mid.x - half.x, mid.y - half.y), ImVec2(mid.x + half.x, mid.y + half.y)});
}

ImVec2 BlueprintPanel::HeaderOf(int node_id) const {
    ed_::SetCurrentEditor(canvas_.get());
    const ImVec2 at = ed_::GetNodePosition(node_id);
    const ImVec2 out = ed_::CanvasToScreen(ImVec2(at.x + 30, at.y + tokens::NodeHeaderHeight * 0.5f));
    ed_::SetCurrentEditor(nullptr);
    return out;
}

ImVec2 BlueprintPanel::PinOf(int pin_id) const {
    ed_::SetCurrentEditor(canvas_.get());
    const auto it = pin_at_.find(pin_id);
    const ImVec2 out = ed_::CanvasToScreen(it == pin_at_.end() ? ImVec2(0, 0) : it->second);
    ed_::SetCurrentEditor(nullptr);
    return out;
}

// ---- Inspector ----

namespace {

// Everything the robot can offer, grouped by where it comes from. Ticked signals are pins on the node.
bool SignalPicker(core::ProjectData& p) {
    bool changed = false;
    std::vector<std::string> sources = {core::kRobotId};
    for (const auto& s : p.sensors) if (!core::IsHidden(p, s.id)) sources.push_back(s.id);
    for (const auto& part : p.parts) if (!core::IsHidden(p, part.id)) sources.push_back(part.id);
    for (const auto& e : p.engines) if (!core::IsHidden(p, e.id)) sources.push_back(e.id);

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(tokens::SpaceSm, 3));
    for (const auto& id : sources) {
        const auto ref = core::FindEntity(p, id);
        const auto signals = core::SignalsOf(p, id);
        const auto on = static_cast<int>(std::count_if(signals.begin(), signals.end(), [&](const auto& s) { return core::FindSignalPin(p, id, s.key) != 0; }));
        ImGui::PushID(id.c_str());
        const bool robot = ref->kind == EntityKind::Robot;
        const ImVec4 color = robot ? tokens::Success : ref->kind == EntityKind::Sensor ? tokens::NodeInputsPin
                             : ref->kind == EntityKind::Engine ? tokens::NodeEnginePin : tokens::TextPrimary;
        bool* open = ImGui::GetStateStorage()->GetBoolRef(ImGui::GetID("open"), robot || ref->kind == EntityKind::Sensor);
        bool arrow = false;
        if (FolderTreeRow("##source", robot ? std::string(Word("blueprint.goal")) : core::EntityName(p, *ref), 0, color, on,
                          *open ? FolderArrow::Open : FolderArrow::Closed, false, &arrow) || arrow) {
            *open = !*open;
        }
        if (*open) {
            ImGui::Indent(21);
            for (const auto& s : signals) {
                bool ticked = core::FindSignalPin(p, id, s.key) != 0;
                if (PropertyToggle(s.key.c_str(), s.label + " " + ShapeText(s.shape), &ticked)) {
                    if (ticked) core::AddSignal(p, id, s.key);
                    else core::RemoveSignal(p, id, s.key);
                    changed = true;
                }
            }
            ImGui::Unindent(21);
        }
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    return changed;
}

// Whether the network controls an engine, and what the engine does otherwise.
bool EngineChoice(const core::ProjectData& p, core::EngineMount& e) {
    if (const auto* leader = core::LeaderOf(p, e)) {
        PropertyValue(e.name, Say("blueprint.follows", {{"engine", leader->name}}), tokens::TextSecondary);
        return false;
    }
    ImGui::PushID(e.id.c_str());
    bool changed = PropertyToggle("on", e.name, &e.in_network);
    if (!e.in_network) {
        ImGui::Indent(tokens::SpaceLg);
        const auto [lo, hi] = core::HoldLimits(e);
        const bool thruster = e.kind == core::EngineKind::Thruster, piston = e.kind == core::EngineKind::Piston;
        const NumberProps props = {.min = lo, .max = hi, .slider_min = piston ? 0 : lo, .slider_max = piston ? 0 : hi, .unit = thruster ? "%" : piston ? "m" : "deg"};
        float hold = core::HoldValue(e);
        if (PropertyNumber("hold", thruster ? Word("blueprint.fixed_power") : Word("blueprint.stays_at"), &hold, props)) {
            e.hold = hold;
            changed = true;
        }
        ImGui::Unindent(tokens::SpaceLg);
    }
    ImGui::PopID();
    return changed;
}

// `inputs` is how many values reach the node, 0 = not known.
bool LayerDetails(core::GraphNode& node, int inputs) {
    bool changed = false;
    const core::NodeSpec& spec = core::SpecOf(node.type);
    CardBox("##node", spec.name, [&] {
        changed |= PropertyString("title", Word("field.name"), &node.title);
        if (!spec.ops.empty()) {
            const auto it = std::find(spec.ops.begin(), spec.ops.end(), node.op);
            int index = it == spec.ops.end() ? 0 : static_cast<int>(it - spec.ops.begin());
            if (PropertySelect("op", Word(spec.op_label), &index, spec.ops, 130)) {
                node.op = spec.ops[static_cast<size_t>(index)];
                changed = true;
            }
        }
        for (const auto& param : spec.params) {
            float value = core::ParamOf(node, param.key);
            bool edited = false;
            if (param.toggle) {
                bool on = value != 0;
                edited = PropertyToggle(param.key, Word(param.label), &on);
                value = on ? 1.0f : 0.0f;
            } else if (param.fraction) {
                edited = PropertyNumber(param.key, Word(param.label), &value, {.min = param.min, .max = param.max, .slider_min = param.min, .slider_max = param.max});
            } else {
                // A split must leave something for its second part.
                const double most = node.type == NodeType::Split && inputs > 1 ? std::min(param.max, static_cast<float>(inputs - 1)) : param.max;
                int whole = static_cast<int>(value);
                edited = PropertyNumber(param.key, Word(param.label), &whole, {.min = param.min, .max = most});
                value = static_cast<float>(whole);
            }
            if (edited) node.params[param.key] = value;
            changed |= edited;
        }
    });
    return changed;
}

// The selection without anything that is gone, for example after undo.
std::vector<int> Present(const core::BlueprintGraph& g, const std::vector<int>& ids, bool nodes) {
    std::vector<int> out;
    for (const int id : ids) if (nodes ? core::FindNode(g, id) != nullptr : core::FindLink(g, id) != nullptr) out.push_back(id);
    return out;
}

}  // namespace

std::string GraphSelectionName(const Editor& ed) {
    const auto& g = ed.project.blueprint;
    const auto nodes = Present(g, ed.graph_nodes, true);
    if (nodes.size() == 1) return core::NodeTitle(*core::FindNode(g, nodes.front()));
    if (nodes.size() > 1) return Say("count.nodes", {{"count", nodes.size()}});
    const auto links = Present(g, ed.graph_links, false);
    return links.empty() ? "" : links.size() == 1 ? Word("blueprint.wire_title") : Say("count.wires", {{"count", links.size()}});
}

void RenderNodeDetails(Editor& ed) {
    auto& p = ed.project;
    auto& g = p.blueprint;
    const auto nodes = Present(g, ed.graph_nodes, true);
    const auto links = Present(g, ed.graph_links, false);
    if (nodes.empty() && links.empty()) {
        Text(TextVariant::Label, TextTone::Secondary, Word("blueprint.nothing_selected"));
        return;
    }
    bool changed = false, can_delete = !links.empty();
    if (nodes.size() == 1) {
        core::GraphNode& node = *core::FindNode(g, nodes.front());
        ImGui::PushID(node.id);
        const auto report = core::CheckGraph(p);
        for (const auto& issue : report.issues) {
            if (issue.node_id != node.id) continue;
            Notice(NoticeTone::Error, issue.text);
            Gap(tokens::SpaceSm);
        }
        if (node.type == NodeType::RobotInput) {
            CardBox("##inputs", Word("blueprint.reads"), [&] { changed = SignalPicker(p); });
        } else if (node.type == NodeType::EngineOutput) {
            CardBox("##outputs", Word("blueprint.controls"), [&] {
                if (p.engines.empty()) Text(TextVariant::Label, TextTone::Secondary, Word("blueprint.no_engines"));
                for (auto& e : p.engines) if (!core::IsHidden(p, e.id)) changed |= EngineChoice(p, e);
            });
        } else {
            changed = LayerDetails(node, report.SizeOf(FirstPin(g, node.id, PinKind::Input)));
            can_delete = true;
        }
        ImGui::PopID();
    } else if (nodes.size() > 1) {
        Text(TextVariant::Body, Say("blueprint.selected", {{"count", nodes.size()}}));
        can_delete = can_delete || std::any_of(nodes.begin(), nodes.end(), [&](int id) { return !core::IsRobotNode(core::FindNode(g, id)->type); });
    } else if (links.size() == 1) {
        const auto* link = core::FindLink(g, links.front());
        const auto* from = core::FindPin(g, link->start_pin_id);
        const auto* to = core::FindPin(g, link->end_pin_id);
        CardBox("##wire", Word("blueprint.wire_title"), [&] {
            PropertyValue(Word("blueprint.from"), from->source_id.empty() ? core::NodeTitle(*core::FindNode(g, from->node_id)) : core::PinLabel(p, *from));
            PropertyValue(Word("blueprint.to"), core::NodeTitle(*core::FindNode(g, to->node_id)));
        });
    }
    if (changed) ed.Changed();
    if (can_delete && Button(Word("common.delete"), {.variant = ButtonVariant::Danger, .size = ButtonSize::Sm})) DeleteGraphSelection(ed);
}

void DeleteGraphSelection(Editor& ed) {
    auto& g = ed.project.blueprint;
    bool changed = false, kept = false;
    for (const int id : Present(g, ed.graph_links, false)) changed |= core::RemoveLink(g, id);
    for (const int id : Present(g, ed.graph_nodes, true)) {
        if (core::RemoveNode(g, id)) changed = true;
        else kept = true;
    }
    if (changed) {
        ed.graph_nodes.clear();
        ed.graph_links.clear();
        ed.Changed();
    } else if (kept) {
        ed.toast.Show(Word("blueprint.robot_node"), 4.0f);
    }
}

}  // namespace boron::studio
