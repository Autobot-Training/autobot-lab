#include "studio/panels/preview_panel.h"

#include "core/scene_ops.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

namespace boron::studio {

using namespace ui;
using core::EntityKind;

namespace {

std::string Amount(float value, const char* unit, int decimals = 2) {
    if (std::abs(value) < 0.5f * std::pow(10.0f, static_cast<float>(-decimals))) value = 0;  // never "-0.0"
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.*f %s", decimals, static_cast<double>(value), unit);
    return buf;
}

void ProblemsCard(Editor& ed, const PreviewSession& session) {
    if (session.Problems().empty()) return;
    CardBox("##problems", session.Sim() ? "Check This" : "Cannot Run", [&] {
        for (size_t i = 0; i < session.Problems().size(); ++i) {
            const auto& problem = session.Problems()[i];
            ImGui::PushID(static_cast<int>(i));
            ValidationBanner(false, problem.text);
            if (!problem.entity_id.empty() && Button("Show in Edit Mode", {.size = ButtonSize::Sm})) {
                ed.Select(problem.entity_id);
                ed.mode = StudioMode::Edit;
                ed.view = WorkspaceView::Scene;
            }
            ImGui::PopID();
        }
    });
}

// One part, or the whole robot when `part` is empty. Its speed and height are then those of its first part.
void BodyCard(const core::ProjectData& p, const core::Simulation& sim, std::optional<size_t> part, std::string_view title) {
    CardBox("##body", title, [&] {
        core::PartState now = sim.Part(part.value_or(0));
        float mass = p.parts[part.value_or(0)].mass;
        for (size_t i = 1; !part && i < p.parts.size(); ++i) {
            const core::PartState other = sim.Part(i);
            now.touching |= other.touching;
            now.contact_force += other.contact_force;
            mass += p.parts[i].mass;
        }
        PropertyValue("Speed", Amount(now.speed, "m/s"));
        PropertyValue("Height", Amount(now.height, "m"));
        PropertyValue("Touching", now.touching ? "Yes" : "No", now.touching ? tokens::Warning : tokens::TextPrimary);
        PropertyValue("Contact Force", Amount(now.contact_force, "N", 1));
        PropertyValue("Mass", Amount(mass, "kg", 3));
    });
}

const char* MotionUnit(const core::EngineMount& e) { return e.kind == core::EngineKind::Hinge ? "deg" : "m"; }
const char* ForceUnit(const core::EngineMount& e) { return e.kind == core::EngineKind::Hinge ? "Nm" : "N"; }

// Drive every engine by hand.
void MotorsCard(const core::ProjectData& p, core::Simulation& sim) {
    if (p.engines.empty()) return;
    CardBox("##motors", "Motors", [&] {
        for (size_t i = 0; i < p.engines.size(); ++i) {
            const auto& e = p.engines[i];
            const core::EngineState now = sim.Engine(i);
            if (!now.works) {
                PropertyValue(e.name, "Nothing to move", tokens::TextDisabled);
                continue;
            }
            float command = now.command;
            const NumberProps range{.min = now.lowest, .max = now.highest, .slider_min = now.lowest, .slider_max = now.highest,
                                    .unit = now.control == core::EngineControl::Power ? "%" : MotionUnit(e)};
            if (PropertyNumber(e.id.c_str(), e.name, &command, range)) sim.SetCommand(i, command);
        }
        Gap(tokens::SpaceXs);
        if (Button("Release All", {.size = ButtonSize::Sm})) sim.ReleaseEngines();
    });
}

void EngineCard(const core::EngineMount& e, const core::EngineState& now) {
    CardBox("##engine", e.name, [&] {
        PropertyValue(e.kind == core::EngineKind::Hinge ? "Torque" : "Force", Amount(now.force, ForceUnit(e)));
        if (e.kind == core::EngineKind::Thruster) return;
        const std::string unit = MotionUnit(e);
        PropertyValue("Position", Amount(now.position, unit.c_str(), e.kind == core::EngineKind::Hinge ? 1 : 3));
        PropertyValue("Speed", Amount(now.speed, (unit + "/s").c_str(), e.kind == core::EngineKind::Hinge ? 1 : 3));
    });
}

void HistoryCard(const PreviewSession& session, const char* title, LinePlotProps props) {
    props.capacity = PreviewSession::kHistory;
    CardBox("##history", title, [&] { LinePlot("##plot", session.History(), props); });
}

}  // namespace

void RenderPreviewPanel(Editor& ed, PreviewSession& session) {
    ProblemsCard(ed, session);
    core::Simulation* sim = session.Sim();
    if (!sim) return;
    const auto& p = ed.project;
    const auto ref = core::FindEntity(p, ed.selected);
    MotorsCard(p, *sim);
    if (ref && ref->kind == EntityKind::Engine) {
        const auto& e = p.engines[ref->index];
        session.Watch(p, e.id);
        EngineCard(e, sim->Engine(ref->index));
        HistoryCard(session, e.kind == core::EngineKind::Hinge ? "Torque, Last 5 s" : "Force, Last 5 s",
                    {.lowest = -e.max_force, .highest = e.max_force, .unit = ForceUnit(e), .color = tokens::NodeEnginePin});
    } else if (!p.parts.empty()) {
        const bool part = ref && ref->kind == EntityKind::Part;
        session.Watch(p, p.parts[part ? ref->index : 0].id);
        BodyCard(p, *sim, part ? std::optional(ref->index) : std::nullopt, part ? core::EntityName(p, *ref) : p.robot_name);
        HistoryCard(session, "Speed, Last 5 s", {.unit = "m/s"});
    }
}

}  // namespace boron::studio
