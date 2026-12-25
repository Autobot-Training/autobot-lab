#include "studio/panels/scene_panels.h"

#include "core/air.h"
#include "core/scene_ops.h"
#include "studio/panels/device_panel.h"
#include "studio/panels/hierarchy_panel.h"
#include "studio/panels/settings_help.h"
#include "studio/panels/touch_rules_panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <thread>

namespace boron::studio {

using namespace ui;
using core::EngineKind;
using core::EntityKind;
using core::ProxyShape;
using core::SensorKind;
using core::TriggerKind;
using core::operator+;

namespace {

template <typename E, size_t N>
bool EnumSelect(const char* id, const char* label, E* value, const std::array<const char*, N>& names, float width = 130) {
    int idx = static_cast<int>(*value);
    if (!PropertySelect(id, label, &idx, names, width)) return false;
    *value = static_cast<E>(idx);
    return true;
}

// Lists everything in the robot that `id` can move to. The choice goes to `out_parent`.
void ParentSelect(const char* label, const core::ProjectData& p, const std::string& id, std::string* out_parent) {
    std::vector<const char*> names;
    std::vector<std::string> ids;
    const auto add = [&](const auto& items) {
        for (const auto& e : items) {
            if (core::InRobot(p, e.id) && core::CanMove(p, id, e.id)) {
                names.push_back(e.name.c_str());
                ids.push_back(e.id);
            }
        }
    };
    if (core::CanMove(p, id, core::kRobotId)) {
        names.push_back(p.robot_name.c_str());
        ids.emplace_back(core::kRobotId);
    }
    add(p.parts);
    add(p.containers);
    const auto at = std::find(ids.begin(), ids.end(), core::ParentOf(p, id));
    int idx = static_cast<int>(at - ids.begin());
    if (at == ids.end()) {  // not attached to anything yet
        names.push_back("(none)");
        ids.emplace_back();
    }
    if (PropertySelect("parent", label, &idx, names, 150)) *out_parent = ids[static_cast<size_t>(idx)];
}

// Says what the position is relative to.
void InsideRow(const core::ProjectData& p, const std::string& id) {
    if (const auto parent = core::FindEntity(p, core::ParentOf(p, id))) PropertyValue("Inside", core::EntityName(p, *parent));
}

const char* ExtentsLabel(const core::Transform& t) {
    return t.scale == core::Vec3{1, 1, 1} ? "Half Extents (m)" : "Half Extents (before scale)";
}

const char* CenterLabel(const core::Transform& t) {
    return t.scale == core::Vec3{1, 1, 1} ? "Shape Center (m)" : "Shape Center (before scale)";
}

constexpr std::array<const char*, 4> kShapeNames = {"Box", "Sphere", "Capsule", "Cylinder"};

bool TransformRows(core::Transform& t, bool with_scale = true) {
    bool c = PropertyVec3("pos", "Position (m)", t.pos.data());
    c |= PropertyVec3("rot", "Rotation (deg)", t.rot_deg.data(), 0.5f, "%.1f");
    if (with_scale && PropertyVec3("scl", "Scale", t.scale.data())) {
        for (float& s : t.scale) s = std::copysign(std::max(std::abs(s), 0.001f), s);  // negative = mirrored
        c = true;
    }
    return c;
}

bool ExtentRows(const char* label, core::Vec3& half) {
    if (!PropertyVec3("ext", label, half.data())) return false;
    for (float& h : half) h = std::max(h, 0.001f);
    return true;
}

bool ContainerDetails(const core::ProjectData& p, core::Container& box) {
    bool c = false;
    CardBox("##container", "Container", [&] {
        c |= PropertyString("name", "Name", &box.name);
        InsideRow(p, box.id);
        c |= TransformRows(box.transform, false);
        PropertyValue("Items", std::to_string(core::ChildrenOf(p, box.id).size()));
        Text(TextVariant::Label, TextTone::Disabled, "Everything inside moves with it");
    });
    return c;
}

bool TriggerDetails(const core::ProjectData& p, core::TriggerVolume& t) {
    bool c = false;
    CardBox("##trig", "Trigger Volume", [&] {
        c |= PropertyString("name", "Name", &t.name);
        c |= EnumSelect("kind", "Kind", &t.kind, std::array{"Spawn Point", "Goal Zone", "Kill Zone"});
        InsideRow(p, t.id);
        c |= PropertyVec3("pos", "Position (m)", t.pos.data(), 0.05f);
        c |= ExtentRows("Half Extents (m)", t.half_extents);
        if (t.kind == TriggerKind::SpawnPoint) {
            c |= PropertyNumber("yaw", "Yaw Jitter", &t.yaw_jitter_deg, {.max = 180, .slider_max = 180, .unit = "deg"});
            c |= PropertyNumber("spd", "Start Speed", &t.initial_speed, {.max = 500, .unit = "m/s"});
        }
    });
    return c;
}

// A material to start from, and the exact number.
bool GripRows(float& grip) {
    static constexpr std::array<const char*, 6> kNames = {"Rubber", "Wood", "Metal", "Plastic", "Ice", "Custom"};
    static constexpr std::array<float, 5> kGrips = {core::kRubberGrip, 0.5f, 0.4f, 0.3f, core::kIceGrip};
    const auto at = std::find(kGrips.begin(), kGrips.end(), grip);
    int surface = static_cast<int>(at - kGrips.begin());
    // "Custom" is only listed while the number is not one of the materials.
    bool c = PropertySelect("surf", "Surface", &surface, std::span(kNames).first(at == kGrips.end() ? kNames.size() : kGrips.size()), 130);
    if (c && surface < static_cast<int>(kGrips.size())) grip = kGrips[static_cast<size_t>(surface)];
    c |= PropertyNumber("grip", "Grip", &grip, {.max = core::kMaxGrip, .slider_max = 1.5});
    return c;
}

bool ObstacleDetails(const core::ProjectData& p, core::Obstacle& o) {
    bool c = false;
    CardBox("##obs", "3D Object", [&] {
        c |= PropertyString("name", "Name", &o.name);
        InsideRow(p, o.id);
        c |= TransformRows(o.transform);
        if (!o.glb_relpath.empty()) PropertyValue("Mesh", std::filesystem::path(o.glb_relpath).filename().string());
    });
    CardBox("##obsphys", "Collision Proxy", [&] {
        c |= EnumSelect("shape", "Shape", &o.shape, kShapeNames);
        c |= ExtentRows(ExtentsLabel(o.transform), o.half_extents);
        c |= PropertyVec3("pc", CenterLabel(o.transform), o.proxy_center.data());
        c |= PropertyNumber("mass", "Mass", &o.mass, {.max = 100000, .unit = "kg"});
        c |= GripRows(o.grip);
        Text(TextVariant::Label, TextTone::Disabled, o.mass > 0 ? "Moves and falls" : "0 kg = fixed in place");
    });
    return c;
}

bool PartDetails(const core::ProjectData& p, core::RobotPart& part, std::string* new_parent) {
    bool c = false;
    CardBox("##part", "Part", [&] {
        c |= PropertyString("name", "Name", &part.name);
        ParentSelect("Parent", p, part.id, new_parent);
        c |= TransformRows(part.transform);
        if (!part.glb_relpath.empty()) PropertyValue("Mesh", std::filesystem::path(part.glb_relpath).filename().string());
    });
    CardBox("##partphys", "Mass & Collision", [&] {
        c |= PropertyNumber("mass", "Mass", &part.mass, {.min = 0.0001, .max = 10000, .unit = "kg"});
        c |= GripRows(part.grip);
        c |= EnumSelect("roll", "Rolls", &part.roll, std::array{"No", "Around X", "Around Y", "Around Z", "Every Direction"}, 150);
        if (part.roll != core::RollKind::None) {
            c |= PropertyNumber("rfr", "Bearing Friction", &part.roll_friction, {.max = 1000, .unit = "Nm"});
            const bool round = part.shape == ProxyShape::Cylinder || part.shape == ProxyShape::Capsule;
            if (core::TurnedByHinge(p, part)) Text(TextVariant::Label, TextTone::Warning, "Its hinge already turns it");
            else if (round && part.roll != core::RollKind::Z) Text(TextVariant::Label, TextTone::Warning, "A wheel shape rolls around its Z axis");
        }
        c |= EnumSelect("shape", "Shape", &part.shape, kShapeNames);
        c |= ExtentRows(ExtentsLabel(part.transform), part.half_extents);
        c |= PropertyVec3("pc", CenterLabel(part.transform), part.proxy_center.data());
    });
    c |= TouchRulesCard(p, part);
    CardBox("##aero", "Aero Surface", [&] {
        auto& a = part.aero;
        if (PropertyToggle("on", "Generates Lift", &a.enabled)) {
            c = true;
            // Turned on for the first time: the size and directions of its shape are a good start.
            if (a.enabled && a == core::AeroSurface{.enabled = true}) {
                a = core::WingOfShape(part);
                a.enabled = true;
            }
        }
        if (!a.enabled) {
            c |= PropertyNumber("adrag", "Air Drag", &part.air_drag, {.max = 3});
            Text(TextVariant::Label, TextTone::Disabled, "1 = as its shape, less = streamlined");
            return;
        }
        c |= PropertyNumber("area", "Area", &a.area, {.min = 0.0001, .max = 1000, .unit = "m2"});
        c |= PropertyNumber("cl0", "CL at 0 deg", &a.cl0, {.min = -3, .max = 3, .slider_min = -1, .slider_max = 1});
        c |= PropertyNumber("cla", "CL Slope", &a.cl_alpha, {.max = 20, .slider_max = 7, .unit = "/rad"});
        c |= PropertyNumber("cd0", "CD Base", &a.cd0, {.max = 3, .slider_max = 0.3});
        c |= PropertyNumber("st", "Stall Angle", &a.stall_deg, {.min = 1, .max = 90, .slider_min = 5, .slider_max = 30, .unit = "deg"});
        c |= PropertyVec3("ctr", "Aero Center (m)", a.center.data());
        c |= PropertyVec3("chd", "Chord Direction", a.chord_dir.data());
        c |= PropertyVec3("nrm", "Lift Direction", a.normal_dir.data());
        if (!core::HasWingDirections(a)) Text(TextVariant::Label, TextTone::Warning, "The two directions must differ");
    });
    return c;
}

bool EngineDetails(const core::ProjectData& p, core::EngineMount& e, std::string* new_parent) {
    bool c = false;
    CardBox("##eng", "Engine", [&] {
        c |= PropertyString("name", "Name", &e.name);
        if (EnumSelect("kind", "Kind", &e.kind, std::array{"Thruster", "Hinge", "Piston"})) {
            e.hold = 0;  // its unit is different now
            c = true;
        }
        ParentSelect(e.kind == EngineKind::Thruster ? "Pushes" : "Moves", p, e.id, new_parent);
        const bool hinge = e.kind == EngineKind::Hinge;
        c |= PropertyNumber("fmax", hinge ? "Max Torque" : "Max Force", &e.max_force, {.min = 0.001, .max = hinge ? 10000.0 : 100000.0, .unit = hinge ? "Nm" : "N"});
        c |= PropertyNumber("lag", "Response Lag", &e.lag_alpha, {.min = 0.001, .max = 5, .slider_min = 0.001, .slider_max = 0.5, .unit = "s"});
        if (e.kind != EngineKind::Thruster) {
            const double most = hinge ? 360 : 100, usual = hinge ? 180 : 0;  // a piston has no slider
            const char* unit = hinge ? "deg" : "m";
            c |= PropertyNumber("rmin", "Min", &e.range_min, {.min = -most, .max = 0, .slider_min = -usual, .unit = unit});
            c |= PropertyNumber("rmax", "Max", &e.range_max, {.max = most, .slider_max = usual, .unit = unit});
            c |= PropertyNumber("dmp", "Damping", &e.damping, {.max = 1000, .slider_max = 2});
            c |= PropertyNumber("fric", "Friction", &e.friction, {.max = hinge ? 10000.0 : 100000.0, .unit = hinge ? "Nm" : "N"});
            if (e.friction >= e.max_force) Text(TextVariant::Label, TextTone::Warning, "Friction is stronger than the engine");
            if (e.range_min >= e.range_max) Text(TextVariant::Label, TextTone::Disabled, "Min = Max: no limit");
            const auto* part = core::OwningPart(p, e.id);
            // What it moves takes along everything below, so something must stay behind.
            const bool alone = part && std::none_of(p.parts.begin(), p.parts.end(), [&](const auto& other) {
                for (std::string at = other.id; !at.empty(); at = core::ParentOf(p, at)) if (at == part->id) return false;
                return true;
            });
            if (alone) Text(TextVariant::Label, TextTone::Warning, "Needs a second object in the robot to move against");
        }
        c |= PropertyVec3("pos", "Mount Position (m)", e.pos.data());
        if (PropertyVec3("axis", "Axis", e.axis.data())) c = true;
    });
    return c;
}

bool SensorDetails(const core::ProjectData& p, core::SensorMount& s, std::string* new_parent) {
    bool c = false;
    CardBox("##sens", "Sensor", [&] {
        c |= PropertyString("name", "Name", &s.name);
        c |= EnumSelect("kind", "Kind", &s.kind, std::array{"RayFan", "ConeSonar", "DopplerRadar", "Altimeter"});
        ParentSelect("Mounted On", p, s.id, new_parent);
        c |= PropertyNumber("rng", "Max Range", &s.max_range, {.min = std::max(0.01, static_cast<double>(s.min_range)), .max = 2000, .unit = "m"});
        c |= PropertyNumber("bz", "Blind Zone", &s.min_range, {.max = s.max_range, .unit = "m"});
        c |= PropertyNumber("ns", "Noise Std", &s.noise_std, {.max = 10, .slider_max = 0.5});
        c |= PropertyNumber("dr", "Dropout", &s.dropout, {.slider_max = 1});
        c |= PropertyNumber("hz", "Update Rate", &s.update_hz, {.min = 1, .max = 1000, .unit = "Hz"});
        if (s.kind != SensorKind::Altimeter) {
            c |= PropertyNumber("rays", "Rays", &s.num_rays, {.min = 1, .max = 1024});
            c |= PropertyNumber("fov", "Field of View", &s.fov_deg, {.min = 1, .max = 360, .slider_min = 1, .slider_max = 360, .unit = "deg"});
        }
        Gap(2);
        Text(TextVariant::Label, TextTone::Secondary, "GeomGroup Mask");
        c |= GeomGroupMaskRow("mask", &s.geomgroup_mask);
        Text(TextVariant::Label, TextTone::Disabled, "0 terrain, 1 obstacles, 2 robot");
        c |= PropertyVec3("pos", "Mount Position (m)", s.pos.data());
        c |= PropertyVec3("rot", "Rotation (deg)", s.rot_deg.data(), 0.5f, "%.1f");
    });
    return c;
}

void TerrainCard(const Editor& ed) {
    CardBox("##terrain", "Terrain", [&] {
        const auto& p = ed.project;
        PropertyValue("Grid", std::to_string(p.terrain_width) + " x " + std::to_string(p.terrain_height));
        Text(TextVariant::Label, TextTone::Disabled, "Sculpting arrives in Step 12");
    });
}

void EnvironmentCard(Editor& ed) {
    CardBox("##env", "Environment Fields", [&] {
        auto& s = ed.project.sim;
        bool c = PropertyNumber("grav", "Gravity", &s.gravity[2], {.min = -100, .max = 0, .slider_min = -25, .unit = "m/s2"});
        c |= PropertyVec3("wind", "Wind (m/s)", s.base_wind.data(), 0.1f, "%.1f");
        c |= PropertyNumber("gust", "Gusts", &s.wind_gust_amplitude, {.max = 60, .slider_max = 15, .unit = "m/s"});
        c |= PropertyNumber("temp", "Temp", &s.ambient_temp_celsius, {.min = -100, .max = 100, .slider_min = -15, .slider_max = 45, .unit = "C"});
        if (c) ed.Changed();
    });
}

bool RobotDetails(core::ProjectData& p) {
    bool c = false;
    CardBox("##robot", "Robot", [&] {
        c |= PropertyString("name", "Name", &p.robot_name);
        c |= TransformRows(p.robot_pose, false);
        float mass = 0;
        for (const auto& part : p.parts) mass += part.mass;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.3f kg", mass);
        PropertyValue("Total Mass", buf);
        PropertyValue("Parts", std::to_string(p.parts.size()));
        PropertyValue("Engines", std::to_string(p.engines.size()));
        PropertyValue("Sensors", std::to_string(p.sensors.size()));
        if (p.parts.empty()) Text(TextVariant::Label, TextTone::Warning, "Drag 3D objects onto it in the Hierarchy");
        else Text(TextVariant::Label, TextTone::Disabled, "Training starts at the spawn point");
    });
    return c;
}

}  // namespace

void EntityEdited(Editor& ed) {
    const auto tops = core::TopLevelOf(ed.project, ed.Selection());
    for (const auto& id : tops) {
        // With both sides selected, each was edited itself.
        const std::string partner = core::PartnerOf(ed.project, id);
        if (std::none_of(tops.begin(), tops.end(), [&](const auto& top) { return core::IsWithin(ed.project, partner, top); })) {
            core::SyncPartner(ed.project, id, ed.mirror_axis < 0 ? 1 : ed.mirror_axis);
        }
    }
    ed.Changed();
}

namespace {

// What several selected things are, and what can be done to all of them.
void SeveralDetails(Editor& ed, const std::vector<std::string>& ids) {
    CardBox("##several", std::to_string(ids.size()) + " Selected", [&] {
        static constexpr std::array<const char*, 7> kNames = {"Containers", "Triggers", "3D Objects", "Robot", "Robot Parts", "Engines", "Sensors"};
        std::array<int, kNames.size()> counts{};
        for (const auto& id : ids) ++counts[static_cast<size_t>(core::FindEntity(ed.project, id)->kind)];
        for (size_t i = 0; i < counts.size(); ++i) if (counts[i]) PropertyValue(kNames[i], std::to_string(counts[i]));
        Paragraph(TextVariant::Label, TextTone::Disabled, "Move, rotate and scale them together in the 3D view. Select one to change its settings.");
    });
    const bool copy = CanCopySelected(ed);
    const char* why = copy ? nullptr : "A scene holds one Robot";
    if (Button("Duplicate", {.size = ButtonSize::Sm, .disabled = !copy, .tooltip = why})) DuplicateSelected(ed);
    ImGui::SameLine();
    if (Button("Group in Container", {.size = ButtonSize::Sm, .disabled = !copy, .tooltip = why})) GroupSelected(ed);
    ImGui::SameLine();
    if (Button("Delete", {.variant = ButtonVariant::Danger, .size = ButtonSize::Sm})) DeleteSelected(ed);
}

}  // namespace

void RenderDetailsPanel(Editor& ed) {
    auto& p = ed.project;
    if (const auto ids = ed.Selection(); ids.size() > 1) {
        SeveralDetails(ed, ids);
        return;
    }
    const auto ref = core::FindEntity(p, ed.selected);
    if (!ref) {
        if (ed.selected == kSelectTerrain) TerrainCard(ed);
        EnvironmentCard(ed);
        return;
    }

    ImGui::PushID(ed.selected.c_str());
    bool changed = false;
    std::string new_parent;  // applied once the panel is done reading the entity
    switch (ref->kind) {
        case EntityKind::Container: changed = ContainerDetails(p, p.containers[ref->index]); break;
        case EntityKind::Trigger: changed = TriggerDetails(p, p.triggers[ref->index]); break;
        case EntityKind::Obstacle: changed = ObstacleDetails(p, p.obstacles[ref->index]); break;
        case EntityKind::Robot: changed = RobotDetails(p); break;
        case EntityKind::Part: changed = PartDetails(p, p.parts[ref->index], &new_parent); break;
        case EntityKind::Engine: changed = EngineDetails(p, p.engines[ref->index], &new_parent); break;
        case EntityKind::Sensor: changed = SensorDetails(p, p.sensors[ref->index], &new_parent); break;
    }
    if (!new_parent.empty()) changed = core::MoveEntity(p, ed.selected, new_parent) || changed;
    if (changed) EntityEdited(ed);
    if (Button("Delete", {.variant = ButtonVariant::Danger, .size = ButtonSize::Sm})) DeleteSelected(ed);
    ImGui::PopID();
}

void RenderSettingsPanel(Editor& ed, DevicePanel& device) {
    auto& p = ed.project;
    bool c = false;
    CardBox("##compute", "Compute", [&] {
        const int cores = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
        c |= PropertyNumber("n", "Instances", &p.sim.parallel_instances, {.min = 1, .max = 256, .slider_min = 1, .slider_max = std::min(256.0, cores * 4.0)});
        c |= PropertyToggle("prio", "Keep UI Smooth", &p.sim.ui_friendly_priority);
        // Each of the two limits the other, so typing one never changes the other.
        c |= PropertyNumber("phz", "Physics Rate", &p.sim.physics_hz, {.min = std::max(50.0, static_cast<double>(p.sim.brain_hz)), .max = 10000, .unit = "Hz"});
        c |= PropertyNumber("bhz", "Brain Rate", &p.sim.brain_hz, {.min = 1, .max = static_cast<double>(p.sim.physics_hz), .unit = "Hz"});
        PropertyValue("Steps per Action", std::to_string(p.sim.physics_hz / std::max(1u, p.sim.brain_hz)));
        c |= PropertyNumber("ep", "Max Episode", &p.sim.max_episode_sec, {.min = 1, .max = 3600, .unit = "s"});
    });
    device.Render(ed);
    CardBox("##ppo", "Trainer", [&] {
        auto& t = p.trainer;
        int algo = t.algo == "SAC";
        if (PropertySelect("algo", "Algorithm", &algo, std::array{"PPO", "SAC"}, 90)) {
            t.algo = algo ? "SAC" : "PPO";
            c = true;
        }
        int opt = t.optimizer == "AdamW";
        if (PropertySelect("opt", "Optimizer", &opt, std::array{"Adam", "AdamW"}, 90)) {
            t.optimizer = opt ? "AdamW" : "Adam";
            c = true;
        }
        c |= PropertyNumber("bs", "Batch Size", &t.batch_size, {.min = std::max(32.0, static_cast<double>(t.mini_batch)), .max = 1000000});
        c |= PropertyNumber("mb", "Mini-Batch", &t.mini_batch, {.min = 16, .max = static_cast<double>(t.batch_size)});
        c |= PropertyNumber("epc", "Epochs", &t.epochs, {.min = 1, .max = 100, .slider_min = 1, .slider_max = 10});
        c |= PropertyNumber("lr", "Learn Rate", &t.learning_rate, {.min = 1e-7, .max = 1, .scientific = true});
        c |= PropertyNumber("gam", "Gamma", &t.gamma, {.max = 0.9999, .slider_min = 0.8, .slider_max = 0.999});
        c |= PropertyNumber("ent", "Entropy", &t.entropy_coef, {.max = 1, .scientific = true});
    });
    CardBox("##rew", "Reward Tuner", [&] {
        auto& r = p.rewards;
        c |= PropertyNumber("prog", "Progress", &r.progress, {.max = 500, .slider_max = 5});
        c |= PropertyNumber("goal", "Goal Bonus", &r.goal_bonus, {.max = 20000, .slider_max = 200});
        c |= PropertyNumber("alive", "Alive", &r.alive, {.max = 100, .slider_max = 1});
        c |= PropertyNumber("crash", "Crash Pen", &r.crash_penalty, {.max = 10000, .slider_max = 100});
        c |= PropertyNumber("clr", "Clearance", &r.clearance, {.max = 100, .slider_max = 1});
        c |= PropertyNumber("att", "Attitude Pen", &r.attitude_penalty, {.max = 100, .slider_max = 1});
        c |= PropertyNumber("eff", "Effort Pen", &r.effort_penalty, {.max = 20, .slider_max = 0.2});
        c |= PropertyNumber("smo", "Smoothness", &r.smoothness_penalty, {.max = 20, .slider_max = 0.2});
        c |= PropertyNumber("tim", "Time Pen", &r.time_penalty, {.max = 10, .slider_max = 0.1});
        c |= PropertyNumber("tch", "Touch Pen", &r.touch_penalty, {.max = 1000, .slider_max = 20});
        PropertyValue("Touch Rules", SettingValuesOf(p).at("Touch Rules"));
        c |= TouchRulesTable(p);
    });
    if (c) ed.Changed();
}

}  // namespace boron::studio
