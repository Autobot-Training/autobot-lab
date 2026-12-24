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

}  // namespace

void RenderPreviewPanel(Editor& ed, PreviewSession& session) {
    ProblemsCard(ed, session);
    const core::Simulation* sim = session.Sim();
    if (!sim) return;
    const auto& p = ed.project;
    const auto ref = core::FindEntity(p, ed.selected);
    if (ref && ref->kind == EntityKind::Part) BodyCard(p, *sim, ref->index, core::EntityName(p, *ref));
    else if (!p.parts.empty()) BodyCard(p, *sim, std::nullopt, p.robot_name);
}

}  // namespace boron::studio
