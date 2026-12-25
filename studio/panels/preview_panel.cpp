#include "studio/panels/preview_panel.h"

#include "core/graph.h"
#include "core/touch_rules.h"
#include "core/scene_ops.h"
#include "core/text.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <optional>
#include <vector>

namespace boron::studio {

using namespace ui;
using core::Say;
using core::Word;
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
    CardBox("##problems", session.Sim() ? Word("connect_brain.status.check") : Word("live.cannot_run"), [&] {
        for (size_t i = 0; i < session.Problems().size(); ++i) {
            const auto& problem = session.Problems()[i];
            ImGui::PushID(static_cast<int>(i));
            Notice(problem.blocks ? NoticeTone::Error : NoticeTone::Warning, problem.text);
            if (!problem.entity_id.empty() && Button(Word("live.show_in_edit"), {.size = ButtonSize::Sm})) {
                ed.Select(problem.entity_id);
                ed.mode = StudioMode::Edit;
                ed.view = WorkspaceView::Scene;
            }
            ImGui::PopID();
        }
    });
}

// The points so far, by reward setting. Settings at 0 are left out.
void ScoreCard(const core::ProjectData& p, const core::Judge& judge, bool goes_on) {
    if (p.parts.empty()) return;
    const auto points = [](float v, int decimals) {
        std::string text = Amount(v, "", decimals);
        text.pop_back();
        return v > 0 && text.find_first_of("123456789") != std::string::npos ? "+" + text : text;
    };
    CardBox("##score", Word("live.score"), [&] {
        const core::Points& sum = judge.Sum();
        const core::RewardSettings& r = p.rewards;
        const float total = sum.Total();
        PropertyValue(Word("live.total"), points(total, 1), total > 0 ? tokens::Success : total < 0 ? tokens::Danger : tokens::TextPrimary);
        const auto row = [&](const char* label, float weight, float value) { if (weight > 0) PropertyValue(label, points(value, 2)); };
        row(Word("setting.progress"), r.progress, sum.progress);
        row(Word("setting.goal_bonus"), r.goal_bonus, sum.goal);
        row(Word("setting.alive"), r.alive, sum.alive);
        row(Word("setting.crash"), r.crash_penalty, sum.crash);
        row(Word("setting.clearance"), core::AvoidsObjects(p) ? r.clearance : 0, sum.clearance);
        row(Word("setting.touch"), core::UsesTouchPenalty(p) ? r.touch_penalty : 0, sum.touch);
        row(Word("setting.attitude"), r.attitude_penalty, sum.attitude);
        row(Word("setting.effort"), r.effort_penalty, sum.effort);
        row(Word("setting.smoothness"), r.smoothness_penalty, sum.smoothness);
        row(Word("setting.time"), r.time_penalty, sum.time);
        if (!judge.Over()) {
            const float left = p.sim.max_episode_sec - static_cast<float>(judge.Decisions()) / static_cast<float>(std::max(1u, p.sim.brain_hz));
            PropertyValue(Word("live.time_left"), Amount(std::max(0.0f, left), "s", 1));
            return;
        }
        const core::EpisodeEnd end = judge.Event()->end;
        Notice(end == core::EpisodeEnd::Goal ? NoticeTone::Ok : core::IsCrash(end) ? NoticeTone::Error : NoticeTone::Warning,
               Say(goes_on ? "episode.next_starts" : "episode.over", {{"event", core::EventText(*judge.Event())}}));
    });
}

// One part, or the whole robot when `part` is empty. Its speed and height are then those of its first part.
// The colors are those of the arrows in the 3D view.
void AirCard(const core::ProjectData& p, const core::Simulation& sim, std::optional<size_t> part) {
    CardBox("##air", Word("live.air"), [&] {
        core::Vec3 lift = {0, 0, 0}, drag = {0, 0, 0};
        std::string stalled;
        for (size_t i = part.value_or(0); i < (part ? *part + 1 : p.parts.size()); ++i) {
            const core::AirForce air = sim.Air(i);
            lift = core::operator+(lift, air.lift);
            drag = core::operator+(drag, air.drag);
            if (air.stalled) stalled += (stalled.empty() ? "" : ", ") + p.parts[i].name;
        }
        PropertyValue(Word("field.wind"), Amount(core::Length(sim.Wind()), "m/s", 1));
        const bool wings = part ? p.parts[*part].aero.enabled : std::any_of(p.parts.begin(), p.parts.end(), [](const auto& e) { return e.aero.enabled; });
        if (part) {
            const core::AirForce air = sim.Air(*part);
            PropertyValue(Word("live.airspeed"), Amount(core::Length(air.flow), "m/s", 1));
            if (wings) PropertyValue(Word("signal.attack_angle"), Amount(air.attack * 57.29578f, "deg", 1));
        }
        if (wings) PropertyValue(Word("live.lift"), Amount(core::Length(lift), "N"), tokens::ForceVectors);
        PropertyValue(Word("live.drag"), Amount(core::Length(drag), "N"), tokens::NodeInputsPin);
        if (!stalled.empty()) Paragraph(TextVariant::Label, TextTone::Warning, Say("live.stalled", {{"parts", stalled}}));
    });
}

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
        PropertyValue(Word("field.speed"), Amount(now.speed, "m/s"));
        PropertyValue(Word("field.height"), Amount(now.height, "m"));
        if (part && now.spin) PropertyValue(Word("live.rolling"), Amount(*now.spin, "deg/s", 0));
        PropertyValue(Word("live.touching"), now.touching ? Word("common.yes") : Word("common.no"), now.touching ? tokens::Warning : tokens::TextPrimary);
        PropertyValue(Word("signal.contact_force"), Amount(now.contact_force, "N", 1));
        PropertyValue(Word("field.mass"), Amount(mass, "kg", 3));
    });
    AirCard(p, sim, part);
}

const char* MotionUnit(const core::EngineMount& e) { return e.kind == core::EngineKind::Hinge ? "deg" : "m"; }
const char* ForceUnit(const core::EngineMount& e) { return e.kind == core::EngineKind::Hinge ? "Nm" : "N"; }

// Drive every engine by hand, or see what the brain does with them.
void MotorsCard(const core::ProjectData& p, core::Simulation& sim, bool brain) {
    if (p.engines.empty()) return;
    CardBox("##motors", Word("live.motors"), [&] {
        ImGui::BeginDisabled(brain);
        for (size_t i = 0; i < p.engines.size(); ++i) {
            const auto& e = p.engines[i];
            const core::EngineState now = sim.Engine(i);
            if (!now.works) {
                PropertyValue(e.name, Word("live.nothing_to_move"), tokens::TextDisabled);
                continue;
            }
            float command = brain ? std::round(now.command * 10) / 10 : now.command;
            const NumberProps range{.min = now.lowest, .max = now.highest, .slider_min = now.lowest, .slider_max = now.highest,
                                    .unit = now.control == core::EngineControl::Power ? "%" : MotionUnit(e)};
            const bool follows = core::LeaderOf(p, e) != nullptr;
            if (follows) ImGui::BeginDisabled();
            if (PropertyNumber(e.id.c_str(), e.name, &command, range)) sim.SetCommand(i, command);
            if (follows) ImGui::EndDisabled();
        }
        ImGui::EndDisabled();
        if (brain) return;
        Gap(tokens::SpaceXs);
        if (Button(Word("live.release_all"), {.size = ButtonSize::Sm})) sim.ReleaseEngines();
    });
}

void EngineCard(const core::EngineMount& e, const core::EngineState& now) {
    CardBox("##engine", e.name, [&] {
        PropertyValue(e.kind == core::EngineKind::Hinge ? Word("live.torque") : Word("live.force"), Amount(now.force, ForceUnit(e)));
        if (e.kind == core::EngineKind::Thruster) return;
        const std::string unit = MotionUnit(e);
        PropertyValue(Word("field.position"), Amount(now.position, unit.c_str(), e.kind == core::EngineKind::Hinge ? 1 : 3));
        if (core::IsWheel(e)) PropertyValue(Word("field.speed"), Amount(now.speed / 6, "rpm", 1));
        else PropertyValue(Word("field.speed"), Amount(now.speed, (unit + "/s").c_str(), e.kind == core::EngineKind::Hinge ? 1 : 3));
    });
}

bool SeesAnything(const core::SensorReading& now) {
    return std::any_of(now.rays.begin(), now.rays.end(), [](const auto& ray) { return ray.hit; });
}

void SensorsCard(const std::vector<core::SensorMount>& sensors, const core::Simulation& sim) {
    if (sensors.empty()) return;
    CardBox("##sensors", Word("entity.sensors"), [&] {
        for (size_t i = 0; i < sensors.size(); ++i) {
            const auto& now = sim.Sensor(i);
            const bool sees = SeesAnything(now);
            PropertyValue(sensors[i].name, sees ? Amount(now.nearest, "m") : Word("live.nothing_in_range"), sees ? tokens::TextPrimary : tokens::TextDisabled);
        }
    });
}

void SensorCard(const core::SensorMount& s, const core::SensorReading& now) {
    using core::SensorKind;
    const auto hits = std::count_if(now.rays.begin(), now.rays.end(), [](const auto& ray) { return ray.hit; });
    CardBox("##sensor", s.name, [&] {
        PropertyValue(s.kind == SensorKind::Altimeter ? Word("field.height") : Word("live.nearest"), hits ? Amount(now.nearest, "m") : Word("live.nothing_in_range"));
        if (s.kind == SensorKind::Altimeter || s.kind == SensorKind::ConeSonar) return;
        if (s.kind == SensorKind::ObjectTracker) {
            if (!hits) return;
            const auto degrees = [](float radians) { return radians * 180 / std::numbers::pi_v<float>; };
            const float side = degrees(std::atan2(now.toward[1], now.toward[0])), up = degrees(std::asin(std::clamp(now.toward[2], -1.0f, 1.0f)));
            PropertyValue(side < 0 ? Word("mount.right") : Word("mount.left"), Amount(std::abs(side), "deg", 1));
            PropertyValue(up < 0 ? Word("mount.down") : Word("mount.up"), Amount(std::abs(up), "deg", 1));
            return;
        }
        PropertyValue(Word("live.rays_hit"), Say("common.of", {{"now", hits}, {"all", now.rays.size()}}));
        const bool radar = s.kind == SensorKind::DopplerRadar;
        if (radar) {
            float fastest = 0;
            for (const auto& ray : now.rays) if (std::abs(ray.closing) > std::abs(fastest)) fastest = ray.closing;
            PropertyValue(fastest < 0 ? Word("live.fastest_away") : Word("live.fastest_closer"), Amount(std::abs(fastest), "m/s"));
        }
        if (s.kind == SensorKind::DepthGrid) {
            std::vector<float> values;
            for (const auto& ray : now.rays) values.push_back(ray.hit ? ray.distance / s.max_range : 1.0f);
            Gap(tokens::SpaceXs);
            DepthImage("##depth", values, core::GridOf(s)[0], Amount(s.max_range, "m", 0));
            return;
        }
        std::vector<ScopePoint> points;
        const auto dirs = core::SensorRays(s);
        for (size_t i = 0; i < std::min(dirs.size(), now.rays.size()); ++i) {
            const auto& ray = now.rays[i];
            const ImVec4 color = !radar || std::abs(ray.closing) < 0.1f ? tokens::NodeInputsPin : ray.closing > 0 ? tokens::Danger : tokens::AccentHover;
            points.push_back({std::atan2(dirs[i][1], dirs[i][0]), ray.distance / s.max_range, color, ray.hit});
        }
        Gap(tokens::SpaceXs);
        PolarScope("##scope", points, Amount(s.max_range, "m", 0));
        if (radar) Text(TextVariant::Label, TextTone::Disabled, Word("live.radar_colors"));
    });
}

void HistoryCard(const PreviewSession& session, const char* title, LinePlotProps props) {
    props.capacity = PreviewSession::kHistory;
    CardBox("##history", title, [&] { LinePlot("##plot", session.History(), props); });
}

}  // namespace

void RenderPreviewPanel(Editor& ed, PreviewSession& session, const std::function<void()>& driver) {
    ProblemsCard(ed, session);
    if (!session.Sim()) return;
    if (driver) driver();
    core::Simulation* sim = session.Sim();  // after `driver`, which may replace it
    const auto& p = session.Project();
    const auto ref = core::FindEntity(p, ed.selected);  // nothing for hidden ones
    ScoreCard(p, session.Score(), session.BrainDrives());
    MotorsCard(p, *sim, session.BrainDrives());
    SensorsCard(p.sensors, *sim);
    if (ref && ref->kind == EntityKind::Engine) {
        const auto& e = p.engines[ref->index];
        session.Watch(e.id);
        EngineCard(e, sim->Engine(ref->index));
        HistoryCard(session, e.kind == core::EngineKind::Hinge ? Word("live.torque_history") : Word("live.force_history"),
                    {.lowest = -e.max_force, .highest = e.max_force, .unit = ForceUnit(e), .color = tokens::NodeEnginePin});
    } else if (ref && ref->kind == EntityKind::Sensor) {
        const auto& s = p.sensors[ref->index];
        session.Watch(s.id);
        SensorCard(s, sim->Sensor(ref->index));
        HistoryCard(session, s.kind == core::SensorKind::Altimeter ? Word("live.height_history") : Word("live.nearest_history"),
                    {.unit = "m", .color = tokens::NodeInputsPin});
    } else if (!p.parts.empty()) {
        const bool part = ref && ref->kind == EntityKind::Part;
        session.Watch(p.parts[part ? ref->index : 0].id);
        BodyCard(p, *sim, part ? std::optional(ref->index) : std::nullopt, part ? core::EntityName(p, *ref) : p.robot_name);
        HistoryCard(session, Word("live.speed_history"), {.unit = "m/s"});
    } else {
        Text(TextVariant::Label, TextTone::Disabled, Word("live.empty"));
    }
}

}  // namespace boron::studio
