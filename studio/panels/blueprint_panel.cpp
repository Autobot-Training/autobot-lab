#include "studio/panels/blueprint_panel.h"

#include "core/graph.h"
#include "core/scene_ops.h"

#include <imgui_node_editor.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace autobot::studio {

namespace ed_ = ax::NodeEditor;
using namespace ui;
using core::EntityKind;
using core::NodeType;
using core::PinKind;

namespace {

constexpr float kBarHeight = 34.0f, kHeaderHeight = 24.0f, kRowHeight = 19.0f, kNodePad = 9.0f, kDotSpace = 15.0f;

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

struct Row {
    const core::GraphPin* in = nullptr;
    const core::GraphPin* out = nullptr;
    std::string text;
};

struct NodeView {
    std::string title, size;
    std::vector<Row> rows;
};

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
        for (const auto* pin : out) {
            v.rows.push_back({nullptr, pin, core::PinLabel(p, *pin) + " " + shape(pin)});
            total += report.SizeOf(pin->id);
        }
        v.size = "[" + std::to_string(total) + "]";
    } else if (node.type == NodeType::EngineOutput) {
        v.size = "[" + std::to_string(p.engines.size()) + "]";
        v.rows.push_back({in.empty() ? nullptr : in.front(), nullptr, "in"});
        for (const auto& e : p.engines) v.rows.push_back({nullptr, nullptr, e.name + " [1]"});
    } else {
        const auto* from = in.empty() ? nullptr : in.front();
        for (size_t i = 0; i < std::max<size_t>(1, out.size()); ++i) {
            const auto* to = i < out.size() ? out[i] : nullptr;
            const std::string size = out.size() > 1 ? to->name + " " + shape(to) : shape(from) + " > " + shape(to);
            v.rows.push_back({i == 0 ? from : nullptr, to, size});
        }
    }
    return v;
}

void DrawNode(const core::GraphNode& node, const NodeView& v) {
    const NodeCategoryColors colors = GetNodeCategoryColors(CategoryOf(node.type));
    const ImVec2 title = MeasureText(TextVariant::Control, v.title), size = MeasureText(TextVariant::MonoChip, v.size);
    float w = title.x + size.x + kNodePad * 2 + 14;
    for (const auto& row : v.rows) w = std::max(w, MeasureText(TextVariant::MonoChip, row.text).x + (kNodePad + kDotSpace) * 2);
    w = std::ceil(std::max(110.0f, w));
    const float h = kHeaderHeight + 10 + kRowHeight * static_cast<float>(v.rows.size());

    ed_::BeginNode(node.id);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(at, ImVec2(at.x + w, at.y + kHeaderHeight), ToImU32(colors.header), 3.0f, ImDrawFlags_RoundCornersTop);
    const float ty = std::floor(at.y + (kHeaderHeight - title.y) * 0.5f);
    DrawTextShadowed(dl, TextVariant::Control, ImVec2(at.x + kNodePad, ty), ImVec4(1, 1, 1, 1), v.title, false);
    DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(at.x + w - kNodePad - size.x, std::floor(at.y + (kHeaderHeight - size.y) * 0.5f)),
                     ImVec4(1, 1, 1, 1), v.size, false);

    float y = at.y + kHeaderHeight + 5;
    for (const auto& row : v.rows) {
        const float mid = y + kRowHeight * 0.5f;
        const ImVec2 sz = MeasureText(TextVariant::MonoChip, row.text);
        const float x = row.out && !row.in ? at.x + w - kNodePad - kDotSpace - sz.x : at.x + kNodePad + (row.in ? kDotSpace : 0);
        DrawTextShadowed(dl, TextVariant::MonoChip, ImVec2(std::floor(x), std::floor(mid - sz.y * 0.5f)), tokens::TextPrimary, row.text, false);
        const auto dot = [&](const core::GraphPin* pin, float cx) {
            if (!pin) return;
            const ImVec2 a(cx - kRowHeight * 0.5f, y), b(cx + kRowHeight * 0.5f, y + kRowHeight);
            ed_::BeginPin(pin->id, pin->kind == PinKind::Input ? ed_::PinKind::Input : ed_::PinKind::Output);
            ed_::PinRect(a, b);
            ed_::PinPivotRect(ImVec2(cx, mid), ImVec2(cx, mid));
            ImGui::SetCursorScreenPos(ImVec2(cx - tokens::PinDotDiameter * 0.5f, mid - tokens::PinDotDiameter * 0.5f));
            BlueprintPinDot(colors.pin);
            ed_::EndPin();
        };
        dot(row.in, at.x + kNodePad + 3);
        dot(row.out, at.x + w - kNodePad - 3);
        y += kRowHeight;
    }
    ImGui::SetCursorScreenPos(at);
    ImGui::Dummy(ImVec2(w, h));
    ed_::EndNode();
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
    Toolbar();
    Canvas(ed);
    ed_::SetCurrentEditor(nullptr);
}

void BlueprintPanel::Toolbar() {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(at, ImVec2(at.x + w, at.y + kBarHeight), ToImU32(tokens::BgPanel));
    dl->AddLine(ImVec2(at.x, at.y + kBarHeight - 1), ImVec2(at.x + w, at.y + kBarHeight - 1), ToImU32(tokens::Border));

    const float button_h = MeasureText(TextVariant::Control, "F").y + 6;
    const float y = std::floor(at.y + (kBarHeight - button_h) * 0.5f);
    ImGui::SetCursorScreenPos(ImVec2(at.x + 10, y));
    for (const char* label : {"+ Add Node", "Auto-Layout", "Validate Graph", "Compile to PyTorch"}) {
        Button(label, {.size = ButtonSize::Sm, .disabled = true, .tooltip = "Arrives with the node editor"});
        ImGui::SameLine(0, 6);
    }

    const std::string percent = std::to_string(static_cast<int>(std::lround(zoom_ * 100))) + "%";
    const float label_w = MeasureText(TextVariant::MonoValue, "100%").x + 12;
    const float right_w = label_w + 24 * 2 + MeasureText(TextVariant::Control, "Fit").x + 16 + 12;
    ImGui::SetCursorScreenPos(ImVec2(at.x + w - right_w - 10, y));
    if (Button("-", {.size = ButtonSize::Sm, .width = 24, .tooltip = "Zoom out"})) wanted_zoom_ = zoom_ / 1.1f;
    const ImVec2 text = MeasureText(TextVariant::MonoValue, percent);
    const float label_x = at.x + w - right_w - 10 + 24;
    DrawTextShadowed(dl, TextVariant::MonoValue, ImVec2(std::floor(label_x + (label_w - text.x) * 0.5f), std::floor(at.y + (kBarHeight - text.y) * 0.5f)),
                     tokens::TextSecondary, percent, false);
    ImGui::SetCursorScreenPos(ImVec2(label_x + label_w, y));
    if (Button("+", {.size = ButtonSize::Sm, .width = 24, .tooltip = "Zoom in"})) wanted_zoom_ = zoom_ * 1.1f;
    ImGui::SameLine(0, 6);
    if (Button("Fit", {.size = ButtonSize::Sm, .tooltip = "Show every node"})) fit_in_ = 1;
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + kBarHeight));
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

void BlueprintPanel::Canvas(Editor& ed) {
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

    const auto report = core::CheckGraph(p);
    ed_::Begin("##blueprint", area);
    zoom_ = ed_::GetCurrentZoom();
    DrawGrid(a, b, zoom_);
    for (const auto& node : g.nodes) DrawNode(node, Describe(p, node, report));
    for (const auto& l : g.links) {
        const auto* from = core::FindPin(g, l.start_pin_id);
        const auto* node = from ? core::FindNode(g, from->node_id) : nullptr;
        if (node) ed_::Link(l.id, l.start_pin_id, l.end_pin_id, GetNodeCategoryColors(CategoryOf(node->type)).pin, 2.0f);
    }
    ed_::End();
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                         ImGui::IsMouseHoveringRect(a, b);
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) ed.graph_focus = true;
    ReportEdits(ed);

    if (g.nodes.empty()) {
        const char* hint = "Add a Robot in the 3D Viewport. Its sensors and engines appear here.";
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
    const ImVec2 out = ed_::CanvasToScreen(ImVec2(at.x + 30, at.y + kHeaderHeight * 0.5f));
    ed_::SetCurrentEditor(nullptr);
    return out;
}

// ---- Inspector ----

namespace {

// Everything the robot can offer, grouped by where it comes from. Ticked signals are pins on the node.
bool SignalPicker(core::ProjectData& p) {
    bool changed = false;
    std::vector<std::string> sources = {core::kRobotId};
    for (const auto& s : p.sensors) sources.push_back(s.id);
    for (const auto& part : p.parts) sources.push_back(part.id);
    for (const auto& e : p.engines) sources.push_back(e.id);

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 3));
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
        if (FolderTreeRow("##source", robot ? std::string("Goal") : core::EntityName(p, *ref), 0, color, on,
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

bool LayerDetails(core::GraphNode& node) {
    bool changed = false;
    const core::NodeSpec& spec = core::SpecOf(node.type);
    CardBox("##node", spec.name, [&] {
        changed |= PropertyString("title", "Name", &node.title);
        if (!spec.ops.empty()) {
            const auto it = std::find(spec.ops.begin(), spec.ops.end(), node.op);
            int index = it == spec.ops.end() ? 0 : static_cast<int>(it - spec.ops.begin());
            if (PropertySelect("op", spec.op_label, &index, spec.ops, 130)) {
                node.op = spec.ops[static_cast<size_t>(index)];
                changed = true;
            }
        }
        for (const auto& param : spec.params) {
            float value = core::ParamOf(node, param.key);
            bool edited = false;
            if (param.toggle) {
                bool on = value != 0;
                edited = PropertyToggle(param.key, param.label, &on);
                value = on ? 1.0f : 0.0f;
            } else if (param.fraction) {
                edited = PropertySliderFloat(param.key, param.label, &value, param.min, param.max);
            } else {
                int whole = static_cast<int>(value);
                edited = PropertySliderInt(param.key, param.label, &whole, static_cast<int>(param.min), static_cast<int>(param.max));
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
    if (nodes.size() > 1) return std::to_string(nodes.size()) + " nodes";
    const auto links = Present(g, ed.graph_links, false);
    return links.empty() ? "" : links.size() == 1 ? "Wire" : std::to_string(links.size()) + " wires";
}

void RenderNodeDetails(Editor& ed) {
    auto& p = ed.project;
    auto& g = p.blueprint;
    const auto nodes = Present(g, ed.graph_nodes, true);
    const auto links = Present(g, ed.graph_links, false);
    if (nodes.empty() && links.empty()) {
        Text(TextVariant::Label, TextTone::Secondary, "Click a node to see its settings.");
        return;
    }
    bool changed = false, can_delete = !links.empty();
    if (nodes.size() == 1) {
        core::GraphNode& node = *core::FindNode(g, nodes.front());
        ImGui::PushID(node.id);
        if (node.type == NodeType::RobotInput) {
            CardBox("##inputs", "What the network reads", [&] { changed = SignalPicker(p); });
        } else if (node.type == NodeType::EngineOutput) {
            CardBox("##outputs", "What the network controls", [&] {
                if (p.engines.empty()) Text(TextVariant::Label, TextTone::Secondary, "The robot has no engines yet.");
                for (size_t i = 0; i < p.engines.size(); ++i) {
                    PropertyValue(p.engines[i].name, "value " + std::to_string(i + 1), tokens::NodeEnginePin);
                }
            });
        } else {
            changed = LayerDetails(node);
            can_delete = true;
        }
        ImGui::PopID();
    } else if (nodes.size() > 1) {
        Text(TextVariant::Body, std::to_string(nodes.size()) + " nodes selected");
        can_delete = can_delete || std::any_of(nodes.begin(), nodes.end(), [&](int id) { return !core::IsRobotNode(core::FindNode(g, id)->type); });
    } else if (links.size() == 1) {
        const auto* link = core::FindLink(g, links.front());
        const auto* from = core::FindPin(g, link->start_pin_id);
        const auto* to = core::FindPin(g, link->end_pin_id);
        CardBox("##wire", "Wire", [&] {
            PropertyValue("From", from->source_id.empty() ? core::NodeTitle(*core::FindNode(g, from->node_id)) : core::PinLabel(p, *from));
            PropertyValue("To", core::NodeTitle(*core::FindNode(g, to->node_id)));
        });
    }
    if (changed) ed.Changed();
    if (can_delete && Button("Delete", {.variant = ButtonVariant::Danger, .size = ButtonSize::Sm})) DeleteGraphSelection(ed);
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
        ed.toast.Show("This node belongs to the robot and stays while there is one", 4.0f);
    }
}

}  // namespace autobot::studio
