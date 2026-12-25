#include "studio/panels/scene_panels.h"

#include "core/graph.h"
#include "core/placing.h"
#include "core/air.h"
#include "core/scene_ops.h"
#include "core/text.h"
#include "studio/panels/device_panel.h"
#include "studio/panels/hierarchy_panel.h"
#include "studio/panels/settings_help.h"
#include "studio/panels/touch_rules_panel.h"
#include "studio/view/mounts.h"

#include <cstdio>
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
using core::Say;
using core::Word;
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
        names.push_back(Word("field.none"));
        ids.emplace_back();
    }
    if (PropertySelect("parent", label, &idx, names, 150)) *out_parent = ids[static_cast<size_t>(idx)];
}

// Says what the position is relative to.
void InsideRow(const core::ProjectData& p, const std::string& id) {
    if (const auto parent = core::FindEntity(p, core::ParentOf(p, id))) PropertyValue(Word("field.inside"), core::EntityName(p, *parent));
}

const char* ExtentsLabel(const core::Transform& t) {
    return t.scale == core::Vec3{1, 1, 1} ? Word("field.half_extents_m") : Word("field.half_extents_scaled");
}

const char* CenterLabel(const core::Transform& t) {
    return t.scale == core::Vec3{1, 1, 1} ? Word("field.shape_center_m") : Word("field.shape_center_scaled");
}

std::array<const char*, 4> ShapeNames() { return {Word("shape.box"), Word("shape.sphere"), Word("shape.capsule"), Word("shape.cylinder")}; }

bool TransformRows(core::Transform& t, bool with_scale = true) {
    bool c = PropertyVec3("pos", Word("field.position_m"), t.pos.data());
    c |= PropertyVec3("rot", Word("field.rotation_deg"), t.rot_deg.data(), 0.5f, "%.1f");
    if (with_scale && PropertyVec3("scl", Word("field.scale"), t.scale.data())) {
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
    CardBox("##container", Word("entity.container"), [&] {
        c |= PropertyString("name", Word("field.name"), &box.name);
        InsideRow(p, box.id);
        c |= TransformRows(box.transform, false);
        PropertyValue(Word("field.items"), std::to_string(core::ChildrenOf(p, box.id).size()));
        Text(TextVariant::Label, TextTone::Disabled, Word("inspector.container_moves"));
    });
    return c;
}

bool TriggerDetails(const core::ProjectData& p, core::TriggerVolume& t) {
    bool c = false;
    CardBox("##trig", Word("card.trigger"), [&] {
        c |= PropertyString("name", Word("field.name"), &t.name);
        c |= EnumSelect("kind", Word("field.kind"), &t.kind, std::array{Word("trigger.spawn"), Word("trigger.goal"), Word("trigger.kill")});
        InsideRow(p, t.id);
        c |= PropertyVec3("pos", Word("field.position_m"), t.pos.data(), 0.05f);
        c |= ExtentRows(Word("field.half_extents_m"), t.half_extents);
        if (t.kind == TriggerKind::SpawnPoint) {
            c |= PropertyNumber("yaw", Word("field.yaw_jitter"), &t.yaw_jitter_deg, {.max = 180, .slider_max = 180, .unit = "deg"});
            c |= PropertyNumber("spd", Word("field.start_speed"), &t.initial_speed, {.max = 500, .unit = "m/s"});
        }
    });
    return c;
}

// A material to start from, and the exact number.
bool GripRows(float& grip) {
    const std::array<const char*, 6> kNames = {Word("surface.rubber"), Word("surface.wood"), Word("surface.metal"), Word("surface.plastic"), Word("surface.ice"), Word("surface.custom")};
    static constexpr std::array<float, 5> kGrips = {core::kRubberGrip, 0.5f, 0.4f, 0.3f, core::kIceGrip};
    const auto at = std::find(kGrips.begin(), kGrips.end(), grip);
    int surface = static_cast<int>(at - kGrips.begin());
    // "Custom" is only listed while the number is not one of the materials.
    bool c = PropertySelect("surf", Word("field.surface"), &surface, std::span(kNames).first(at == kGrips.end() ? kNames.size() : kGrips.size()), 130);
    if (c && surface < static_cast<int>(kGrips.size())) grip = kGrips[static_cast<size_t>(surface)];
    c |= PropertyNumber("grip", Word("field.grip"), &grip, {.max = core::kMaxGrip, .slider_max = 1.5});
    return c;
}

bool ObstacleDetails(const core::ProjectData& p, core::Obstacle& o) {
    bool c = false;
    CardBox("##obs", Word("entity.object"), [&] {
        c |= PropertyString("name", Word("field.name"), &o.name);
        InsideRow(p, o.id);
        c |= TransformRows(o.transform);
        if (!o.glb_relpath.empty()) PropertyValue(Word("field.mesh"), std::filesystem::path(o.glb_relpath).filename().string());
    });
    CardBox("##obsphys", Word("card.collision"), [&] {
        c |= EnumSelect("shape", Word("field.shape"), &o.shape, ShapeNames());
        c |= ExtentRows(ExtentsLabel(o.transform), o.half_extents);
        c |= PropertyVec3("pc", CenterLabel(o.transform), o.proxy_center.data());
        c |= PropertyNumber("mass", Word("field.mass"), &o.mass, {.max = 100000, .unit = "kg"});
        c |= GripRows(o.grip);
        Text(TextVariant::Label, TextTone::Disabled, o.mass > 0 ? Word("inspector.object_moves") : Word("inspector.object_fixed"));
    });
    return c;
}

bool PartDetails(const core::ProjectData& p, core::RobotPart& part, std::string* new_parent) {
    bool c = false;
    CardBox("##part", Word("entity.part"), [&] {
        c |= PropertyString("name", Word("field.name"), &part.name);
        ParentSelect(Word("field.parent"), p, part.id, new_parent);
        c |= TransformRows(part.transform);
        if (!part.glb_relpath.empty()) PropertyValue(Word("field.mesh"), std::filesystem::path(part.glb_relpath).filename().string());
    });
    CardBox("##partphys", Word("card.mass"), [&] {
        c |= PropertyNumber("mass", Word("field.mass"), &part.mass, {.min = 0.0001, .max = 10000, .unit = "kg"});
        c |= GripRows(part.grip);
        c |= EnumSelect("roll", Word("field.rolls"), &part.roll, std::array{Word("common.no"), Word("roll.x"), Word("roll.y"), Word("roll.z"), Word("roll.free")}, 150);
        if (part.roll != core::RollKind::None) {
            c |= PropertyNumber("rfr", Word("field.bearing_friction"), &part.roll_friction, {.max = 1000, .unit = "Nm"});
            const bool round = part.shape == ProxyShape::Cylinder || part.shape == ProxyShape::Capsule;
            if (core::TurnedByHinge(p, part)) Text(TextVariant::Label, TextTone::Warning, Word("inspector.hinge_turns"));
            else if (round && part.roll != core::RollKind::Z) Text(TextVariant::Label, TextTone::Warning, Word("inspector.wheel_axis"));
        }
        c |= EnumSelect("shape", Word("field.shape"), &part.shape, ShapeNames());
        c |= ExtentRows(ExtentsLabel(part.transform), part.half_extents);
        c |= PropertyVec3("pc", CenterLabel(part.transform), part.proxy_center.data());
    });
    c |= TouchRulesCard(p, part);
    CardBox("##aero", Word("card.aero"), [&] {
        auto& a = part.aero;
        if (PropertyToggle("on", Word("field.lift_on"), &a.enabled)) {
            c = true;
            // Turned on for the first time: the size and directions of its shape are a good start.
            if (a.enabled && a == core::AeroSurface{.enabled = true}) {
                a = core::WingOfShape(part);
                a.enabled = true;
            }
        }
        if (!a.enabled) {
            c |= PropertyNumber("adrag", Word("field.air_drag"), &part.air_drag, {.max = 3});
            Text(TextVariant::Label, TextTone::Disabled, Word("inspector.air_drag"));
            return;
        }
        c |= PropertyNumber("area", Word("field.area"), &a.area, {.min = 0.0001, .max = 1000, .unit = "m2"});
        c |= PropertyNumber("cl0", Word("field.lift_at_0"), &a.cl0, {.min = -3, .max = 3, .slider_min = -1, .slider_max = 1});
        c |= PropertyNumber("cla", Word("field.lift_slope"), &a.cl_alpha, {.max = 20, .slider_max = 7, .unit = "/rad"});
        c |= PropertyNumber("cd0", Word("field.drag_base"), &a.cd0, {.max = 3, .slider_max = 0.3});
        c |= PropertyNumber("st", Word("field.stall_angle"), &a.stall_deg, {.min = 1, .max = 90, .slider_min = 5, .slider_max = 30, .unit = "deg"});
        c |= PropertyVec3("ctr", Word("field.aero_center_m"), a.center.data());
        c |= PropertyVec3("chd", Word("field.chord_direction"), a.chord_dir.data());
        c |= PropertyVec3("nrm", Word("field.lift_direction"), a.normal_dir.data());
        if (!core::HasWingDirections(a)) Text(TextVariant::Label, TextTone::Warning, Word("inspector.wing_directions"));
    });
    return c;
}

// Where an engine or sensor points: buttons for the usual directions, and angles for any other.
// `exact` draws the direction as the project stores it, which is seen from the part.
bool PointingRows(Editor& ed, const std::string& id, const std::function<bool()>& exact) {
    auto& p = ed.project;
    bool c = false;
    Gap(4);
    Text(TextVariant::Control, TextTone::Primary, Word("mount.from_robot"));
    Text(TextVariant::Label, TextTone::Secondary, Word("field.point_along"));
    const std::array kNames = {Word("mount.forward"), Word("mount.left"), Word("mount.up"), Word("mount.back"), Word("mount.right"), Word("mount.down")};
    const auto now = core::DirectionOf(p, id);
    if (const int to = ButtonGrid("along", kNames, 3, now ? static_cast<int>(*now) : -1); to >= 0) {
        core::PointAlong(p, id, core::VectorOf(static_cast<core::Direction>(to)));
        c = true;
    }
    if (Button(Word("mount.turn_around"), {.size = ButtonSize::Sm, .width = -1, .tooltip = Word("mount.turn_around_tip")})) {
        core::TurnAround(p, id);
        c = true;
    }
    core::TurnTilt angles = core::AnglesOf(p, id);
    bool turned = PropertyNumber("turn", Word("field.turn"), &angles.turn, {.min = -180, .max = 180, .slider_min = -180, .slider_max = 180, .unit = "deg"});
    turned |= PropertyNumber("tilt", Word("field.tilt"), &angles.tilt, {.min = -90, .max = 90, .slider_min = -90, .slider_max = 90, .unit = "deg"});
    if (turned) core::SetAngles(p, id, angles);
    c |= turned;
    if (Foldout("exact", Word("mount.from_part"))) c |= exact();
    return c;
}

// Below the place of an engine or sensor. A hinge or piston belongs where its part turns or slides, not on the surface.
bool PlacingNotes(Editor& ed, const std::string& id, bool surface, ModelCache* models) {
    bool c = false;
    if (const auto it = ed.mount_problems.find(id); it != ed.mount_problems.end()) Paragraph(TextVariant::Label, TextTone::Warning, it->second);
    Paragraph(TextVariant::Label, TextTone::Disabled, Word("mount.drag_hint"));
    if (surface && Button(Word("mount.put_on_surface"), {.size = ButtonSize::Sm, .width = -1, .tooltip = Word("mount.put_on_surface_tip")})) c = PutOnSurface(ed.project, id, models);
    return c;
}

// Lets an engine copy the command of another one, like the two fingers of a gripper.
void FollowRows(const core::ProjectData& p, core::EngineMount& e, bool& changed) {
    // One that others follow cannot follow itself.
    if (std::any_of(p.engines.begin(), p.engines.end(), [&](const auto& o) { return o.follows_id == e.id && o.id != e.id; })) return;
    std::vector<const char*> names = {Word("field.none")};
    std::vector<std::string> ids = {""};
    for (const auto& o : p.engines) {
        if (o.id == e.id || !o.follows_id.empty()) continue;
        names.push_back(o.name.c_str());
        ids.push_back(o.id);
    }
    if (ids.size() == 1 && e.follows_id.empty()) return;
    const auto at = std::find(ids.begin(), ids.end(), e.follows_id);
    int idx = at == ids.end() ? 0 : static_cast<int>(at - ids.begin());
    if (PropertySelect("follows", Word("field.follows"), &idx, names, 150)) {
        e.follows_id = ids[static_cast<size_t>(idx)];
        changed = true;
    }
    if (e.follows_id.empty()) return;
    changed |= PropertyNumber("share", Word("field.follow_share"), &e.follow_share, {.min = -100, .max = 100, .slider_min = -100, .slider_max = 100, .unit = "%"});
    Paragraph(TextVariant::Label, TextTone::Disabled, Word("inspector.follows"));
}

bool EngineDetails(Editor& ed, core::EngineMount& e, std::string* new_parent, ModelCache* models) {
    const auto& p = ed.project;
    bool c = false;
    CardBox("##eng", Word("entity.engine"), [&] {
        c |= PropertyString("name", Word("field.name"), &e.name);
        if (EnumSelect("kind", Word("field.kind"), &e.kind, std::array{Word("kind.thruster.name"), Word("kind.hinge.name"), Word("kind.piston.name")})) {
            e.hold = 0;  // its unit is different now
            core::SetUsualPowerLimits(e);
            c = true;
        }
        ParentSelect(e.kind == EngineKind::Thruster ? Word("field.pushes") : Word("field.moves"), p, e.id, new_parent);
        const bool hinge = e.kind == EngineKind::Hinge;
        c |= PropertyNumber("fmax", hinge ? Word("field.max_torque") : Word("field.max_force"), &e.max_force, {.min = 0.001, .max = hinge ? 10000.0 : 100000.0, .unit = hinge ? "Nm" : "N"});
        FollowRows(p, e, c);
        if (e.kind != EngineKind::Thruster && e.range_min < e.range_max) {
            int sets = e.to_position;
            if (PropertySelect("sets", Word("field.brain_sets"), &sets, std::array{Word("engine_sets.power"), hinge ? Word("engine_sets.angle") : Word("engine_sets.position")}, 130)) {
                e.to_position = sets != 0;
                c = true;
            }
            if (e.to_position) Paragraph(TextVariant::Label, TextTone::Disabled, hinge ? Word("inspector.goes_to_angle") : Word("inspector.goes_to_position"));
        }
        const bool power = !core::GoesToPosition(e);
        const auto [low_power, high_power] = core::PowerLimits(e);
        if (power) c |= PropertyNumber("pmin", Word("field.min_power"), &e.power_min, {.min = -100, .max = high_power - 1, .slider_min = -100, .slider_max = 100, .unit = "%"});
        if (power) c |= PropertyNumber("pmax", Word("field.max_power"), &e.power_max, {.min = low_power + 1, .max = 100, .slider_min = -100, .slider_max = 100, .unit = "%"});
        if (power && e.kind != EngineKind::Thruster && (e.kind == EngineKind::Piston || e.range_min < e.range_max) && (low_power >= 0 || high_power <= 0)) {
            Paragraph(TextVariant::Label, TextTone::Warning, Word("inspector.one_way"));
        }
        if (core::IsWheel(e)) {
            c |= PropertyNumber("vmax", Word("field.max_speed"), &e.max_speed, {.min = 0, .max = 100000, .unit = "rpm"});
            const auto* wheel = core::OwningPart(p, e.id);
            const bool round = wheel && (wheel->shape == core::ProxyShape::Cylinder || wheel->shape == core::ProxyShape::Sphere);
            if (e.max_speed <= 0) Text(TextVariant::Label, TextTone::Disabled, Word("inspector.speed_none"));
            else if (round) {
                char speed[32];
                std::snprintf(speed, sizeof(speed), "%.3g", static_cast<double>(e.max_speed * wheel->half_extents[0] * std::abs(wheel->transform.scale[0])) * 2 * 3.14159265 / 60);
                Text(TextVariant::Label, TextTone::Disabled, Say("inspector.speed_on_ground", {{"speed", speed}}));
            }
        }
        c |= PropertyNumber("lag", Word("field.response_lag"), &e.lag_alpha, {.min = 0.001, .max = 5, .slider_min = 0.001, .slider_max = 0.5, .unit = "s"});
        if (e.kind != EngineKind::Thruster) {
            const double most = hinge ? 360 : 100, usual = hinge ? 180 : 0;  // a piston has no slider
            const char* unit = hinge ? "deg" : "m";
            c |= PropertyNumber("rmin", hinge ? Word("field.lowest_angle") : Word("field.shortest"), &e.range_min, {.min = -most, .max = 0, .slider_min = -usual, .unit = unit});
            c |= PropertyNumber("rmax", hinge ? Word("field.highest_angle") : Word("field.longest"), &e.range_max, {.max = most, .slider_max = usual, .unit = unit});
            c |= PropertyNumber("dmp", Word("field.damping"), &e.damping, {.max = 1000, .slider_max = 2});
            c |= PropertyNumber("fric", Word("field.friction"), &e.friction, {.max = hinge ? 10000.0 : 100000.0, .unit = hinge ? "Nm" : "N"});
            if (e.friction >= e.max_force) Text(TextVariant::Label, TextTone::Warning, Word("inspector.friction_wins"));
            if (e.range_min >= e.range_max) Text(TextVariant::Label, TextTone::Disabled, Word("inspector.no_limit"));
            const auto* part = core::OwningPart(p, e.id);
            // What it moves takes along everything below, so something must stay behind.
            const bool alone = part && std::none_of(p.parts.begin(), p.parts.end(), [&](const auto& other) {
                for (std::string at = other.id; !at.empty(); at = core::ParentOf(p, at)) if (at == part->id) return false;
                return true;
            });
            if (alone) Text(TextVariant::Label, TextTone::Warning, Word("inspector.engine_alone"));
        }
        if (e.kind != EngineKind::Thruster) {
            const bool limited = e.range_min < e.range_max;
            const double low = limited ? e.range_min : hinge ? -180 : -1, high = limited ? e.range_max : hinge ? 180 : 1;
            float tried = ed.Tried();
            if (PropertyNumber("try", Word("field.try_it"), &tried, {.min = low, .max = high, .slider_min = low, .slider_max = high, .unit = hinge ? "deg" : "m"})) ed.Try(tried);
            Paragraph(TextVariant::Label, TextTone::Disabled, Word("mount.try_hint"));
        }
        c |= PropertyVec3("pos", Word("field.mount_position_m"), e.pos.data());
        c |= PlacingNotes(ed, e.id, e.kind == EngineKind::Thruster, models);
        c |= PointingRows(ed, e.id, [&] { return PropertyVec3("axis", Word("field.axis"), e.axis.data()); });
    });
    return c;
}

// What an ObjectTracker follows: any object or trigger of the scene.
void TargetRows(const core::ProjectData& p, core::SensorMount& s, bool& changed) {
    std::vector<const char*> names = {Word("field.none")};
    std::vector<std::string> ids = {""};
    const auto add = [&](const auto& items) {
        for (const auto& e : items) {
            names.push_back(e.name.c_str());
            ids.push_back(e.id);
        }
    };
    add(p.obstacles);
    add(p.triggers);
    const auto at = std::find(ids.begin(), ids.end(), s.target_id);
    int idx = at == ids.end() ? 0 : static_cast<int>(at - ids.begin());
    if (PropertySelect("target", Word("field.follows"), &idx, names, 150)) {
        s.target_id = ids[static_cast<size_t>(idx)];
        changed = true;
    }
    if (!core::TargetOf(p, s)) Text(TextVariant::Label, TextTone::Warning, Word("inspector.no_target"));
}

bool SensorDetails(Editor& ed, core::SensorMount& s, std::string* new_parent, ModelCache* models) {
    const auto& p = ed.project;
    bool c = false;
    CardBox("##sens", Word("entity.sensor"), [&] {
        c |= PropertyString("name", Word("field.name"), &s.name);
        if (EnumSelect("kind", Word("field.kind"), &s.kind, std::array{Word("sensor_kind.ray_fan"), Word("sensor_kind.sonar"), Word("sensor_kind.radar"), Word("sensor_kind.altimeter"),
                                                                         Word("sensor_kind.depth_grid"), Word("sensor_kind.tracker")})) {
            core::SetUsualSensor(p, s);
            c = true;
        }
        if (s.kind == SensorKind::ObjectTracker) TargetRows(p, s, c);
        ParentSelect(Word("field.mounted_on"), p, s.id, new_parent);
        c |= PropertyNumber("rng", Word("field.max_range"), &s.max_range, {.min = std::max(0.01, static_cast<double>(s.min_range)), .max = 2000, .unit = "m"});
        c |= PropertyNumber("bz", Word("field.blind_zone"), &s.min_range, {.max = s.max_range, .unit = "m"});
        c |= PropertyNumber("ns", Word("field.noise_std"), &s.noise_std, {.max = 10, .slider_max = 0.5});
        c |= PropertyNumber("dr", Word("field.dropout"), &s.dropout, {.slider_max = 1});
        c |= PropertyNumber("hz", Word("field.update_rate"), &s.update_hz, {.min = 1, .max = 1000, .unit = "Hz"});
        if (s.kind == SensorKind::DepthGrid) {
            const auto [columns, rows] = core::GridOf(s);
            uint32_t across = columns, down = rows;
            if (PropertyNumber("cols", Word("field.columns"), &across, {.min = 1, .max = core::kMaxGridSide})) s.num_rays = across, c = true;
            if (PropertyNumber("rows", Word("field.rows"), &down, {.min = 1, .max = core::kMaxGridSide})) s.rows = down, c = true;
            if (std::max(columns, rows) > kEditGridSide && ed.mode == StudioMode::Edit) {
                Paragraph(TextVariant::Label, TextTone::Disabled, Say("mount.fewer_rays", {{"shown", std::min(columns, kEditGridSide) * std::min(rows, kEditGridSide)}, {"count", columns * rows}}));
            }
            c |= PropertyNumber("fov", Word("field.field_of_view"), &s.fov_deg, {.min = 1, .max = 360, .slider_min = 1, .slider_max = 180, .unit = "deg"});
            c |= PropertyNumber("fovup", Word("field.field_of_view_up"), &s.fov_up_deg, {.min = 1, .max = 180, .slider_min = 1, .slider_max = 180, .unit = "deg"});
        } else if (s.kind == SensorKind::ObjectTracker) {
            c |= PropertyNumber("fov", Word("field.field_of_view"), &s.fov_deg, {.min = 1, .max = 360, .slider_min = 1, .slider_max = 360, .unit = "deg"});
            Paragraph(TextVariant::Label, TextTone::Disabled, Word("inspector.tracker"));
        } else if (s.kind != SensorKind::Altimeter) {
            c |= PropertyNumber("rays", Word("field.rays"), &s.num_rays, {.min = 1, .max = 1024});
            if (s.num_rays > kEditRays && ed.mode == StudioMode::Edit) Paragraph(TextVariant::Label, TextTone::Disabled, Say("mount.fewer_rays", {{"shown", kEditRays}, {"count", s.num_rays}}));
            c |= PropertyNumber("fov", Word("field.field_of_view"), &s.fov_deg, {.min = 1, .max = 360, .slider_min = 1, .slider_max = 360, .unit = "deg"});
        }
        if (s.kind != SensorKind::ObjectTracker) {
            Gap(2);
            Text(TextVariant::Label, TextTone::Secondary, Word("field.group_mask"));
            c |= GeomGroupMaskRow("mask", &s.geomgroup_mask);
            Text(TextVariant::Label, TextTone::Disabled, Word("inspector.group_mask"));
        }
        c |= PropertyVec3("pos", Word("field.mount_position_m"), s.pos.data());
        c |= PlacingNotes(ed, s.id, true, models);
        c |= PointingRows(ed, s.id, [&] { return PropertyVec3("rot", Word("field.rotation_deg"), s.rot_deg.data(), 0.5f, "%.1f"); });
    });
    return c;
}

void TerrainCard(const Editor& ed) {
    CardBox("##terrain", Word("entity.terrain"), [&] {
        const auto& p = ed.project;
        PropertyValue(Word("field.grid"), std::to_string(p.terrain_width) + " x " + std::to_string(p.terrain_height));
        Text(TextVariant::Label, TextTone::Disabled, Word("inspector.sculpting"));
    });
}

void EnvironmentCard(Editor& ed) {
    CardBox("##env", Word("card.environment"), [&] {
        auto& s = ed.project.sim;
        bool c = PropertyNumber("grav", Word("field.gravity"), &s.gravity[2], {.min = -100, .max = 0, .slider_min = -25, .unit = "m/s2"});
        c |= PropertyVec3("wind", Word("field.wind_ms"), s.base_wind.data(), 0.1f, "%.1f");
        c |= PropertyNumber("gust", Word("field.gusts"), &s.wind_gust_amplitude, {.max = 60, .slider_max = 15, .unit = "m/s"});
        c |= PropertyNumber("temp", Word("field.temperature"), &s.ambient_temp_celsius, {.min = -100, .max = 100, .slider_min = -15, .slider_max = 45, .unit = "C"});
        if (c) ed.Changed();
    });
}

bool RobotDetails(core::ProjectData& p) {
    bool c = false;
    CardBox("##robot", Word("entity.robot"), [&] {
        c |= PropertyString("name", Word("field.name"), &p.robot_name);
        c |= TransformRows(p.robot_pose, false);
        const core::RobotTotals totals = core::TotalsOf(p);
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.3f kg", totals.mass);
        PropertyValue(Word("field.total_mass"), buf);
        PropertyValue(Word("entity.parts"), std::to_string(totals.parts));
        PropertyValue(Word("entity.engines"), std::to_string(totals.engines));
        PropertyValue(Word("entity.sensors"), std::to_string(totals.sensors));
        if (p.parts.empty()) Text(TextVariant::Label, TextTone::Warning, Word("inspector.robot_empty"));
        else Text(TextVariant::Label, TextTone::Disabled, Word("inspector.robot_start"));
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
    CardBox("##several", Say("inspector.several", {{"count", ids.size()}}), [&] {
        const std::array<const char*, 7> kNames = {Word("entity.containers"), Word("entity.triggers"), Word("entity.objects"), Word("entity.robot"), Word("inspector.robot_parts"), Word("entity.engines"), Word("entity.sensors")};
        std::array<int, kNames.size()> counts{};
        for (const auto& id : ids) ++counts[static_cast<size_t>(core::FindEntity(ed.project, id)->kind)];
        for (size_t i = 0; i < counts.size(); ++i) if (counts[i]) PropertyValue(kNames[i], std::to_string(counts[i]));
        Paragraph(TextVariant::Label, TextTone::Disabled, Word("inspector.several_hint"));
    });
    const bool copy = CanCopySelected(ed);
    const char* why = copy ? nullptr : Word("inspector.one_robot");
    if (Button(Word("common.duplicate"), {.size = ButtonSize::Sm, .disabled = !copy, .tooltip = why})) DuplicateSelected(ed);
    ImGui::SameLine();
    if (Button(Word("common.group"), {.size = ButtonSize::Sm, .disabled = !copy, .tooltip = why})) GroupSelected(ed);
    ImGui::SameLine();
    if (Button(Word("common.delete"), {.variant = ButtonVariant::Danger, .size = ButtonSize::Sm})) DeleteSelected(ed);
}

}  // namespace

void RenderDetailsPanel(Editor& ed, ModelCache* models) {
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
        case EntityKind::Engine: changed = EngineDetails(ed, p.engines[ref->index], &new_parent, models); break;
        case EntityKind::Sensor: changed = SensorDetails(ed, p.sensors[ref->index], &new_parent, models); break;
    }
    if (!new_parent.empty()) changed = core::MoveEntity(p, ed.selected, new_parent) || changed;
    if (changed) EntityEdited(ed);
    if (Button(Word("common.delete"), {.variant = ButtonVariant::Danger, .size = ButtonSize::Sm})) DeleteSelected(ed);
    ImGui::PopID();
}

void RenderSettingsPanel(Editor& ed, DevicePanel& device) {
    auto& p = ed.project;
    bool c = false;
    CardBox("##compute", Word("card.compute"), [&] {
        const int cores = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
        c |= PropertyNumber("n", Word("setting.instances"), &p.sim.parallel_instances, {.min = 1, .max = 256, .slider_min = 1, .slider_max = std::min(256.0, cores * 4.0)});
        c |= PropertyToggle("prio", Word("setting.keep_smooth"), &p.sim.ui_friendly_priority);
        // Each of the two limits the other, so typing one never changes the other.
        c |= PropertyNumber("phz", Word("setting.physics_rate"), &p.sim.physics_hz, {.min = std::max(50.0, static_cast<double>(p.sim.brain_hz)), .max = 10000, .unit = "Hz"});
        c |= PropertyNumber("bhz", Word("setting.brain_rate"), &p.sim.brain_hz, {.min = 1, .max = static_cast<double>(p.sim.physics_hz), .unit = "Hz"});
        PropertyValue(Word("setting.steps_per_action"), std::to_string(p.sim.physics_hz / std::max(1u, p.sim.brain_hz)));
        c |= PropertyNumber("ep", Word("setting.max_episode"), &p.sim.max_episode_sec, {.min = 1, .max = 3600, .unit = "s"});
    });
    device.Render(ed);
    CardBox("##ppo", Word("card.trainer"), [&] {
        auto& t = p.trainer;
        int algo = t.algo == "SAC";
        if (PropertySelect("algo", Word("setting.algorithm"), &algo, std::array{"PPO", "SAC"}, 90)) {
            t.algo = algo ? "SAC" : "PPO";
            c = true;
        }
        int opt = t.optimizer == "AdamW";
        if (PropertySelect("opt", Word("setting.optimizer"), &opt, std::array{"Adam", "AdamW"}, 90)) {
            t.optimizer = opt ? "AdamW" : "Adam";
            c = true;
        }
        c |= PropertyNumber("bs", Word("setting.batch_size"), &t.batch_size, {.min = std::max(32.0, static_cast<double>(t.mini_batch)), .max = 1000000});
        c |= PropertyNumber("mb", Word("setting.mini_batch"), &t.mini_batch, {.min = 16, .max = static_cast<double>(t.batch_size)});
        c |= PropertyNumber("epc", Word("setting.epochs"), &t.epochs, {.min = 1, .max = 100, .slider_min = 1, .slider_max = 10});
        c |= PropertyNumber("lr", Word("setting.learn_rate"), &t.learning_rate, {.min = 1e-7, .max = 1, .scientific = true});
        c |= PropertyNumber("gam", Word("setting.gamma"), &t.gamma, {.max = 0.9999, .slider_min = 0.8, .slider_max = 0.999});
        c |= PropertyNumber("ent", Word("setting.entropy"), &t.entropy_coef, {.max = 1, .scientific = true});
    });
    CardBox("##rew", Word("card.rewards"), [&] {
        auto& r = p.rewards;
        c |= PropertyNumber("prog", Word("setting.progress"), &r.progress, {.max = 500, .slider_max = 5});
        c |= PropertyToggle("around", Word("setting.progress_around"), &r.progress_around);
        c |= PropertyNumber("goal", Word("setting.goal_bonus"), &r.goal_bonus, {.max = 20000, .slider_max = 200});
        c |= PropertyNumber("alive", Word("setting.alive"), &r.alive, {.max = 100, .slider_max = 1});
        c |= PropertyNumber("crash", Word("setting.crash"), &r.crash_penalty, {.max = 10000, .slider_max = 100});
        c |= PropertyNumber("clr", Word("setting.clearance"), &r.clearance, {.max = 100, .slider_max = 1});
        c |= PropertyNumber("att", Word("setting.attitude"), &r.attitude_penalty, {.max = 100, .slider_max = 1});
        c |= PropertyNumber("eff", Word("setting.effort"), &r.effort_penalty, {.max = 20, .slider_max = 0.2});
        c |= PropertyNumber("smo", Word("setting.smoothness"), &r.smoothness_penalty, {.max = 20, .slider_max = 0.2});
        c |= PropertyNumber("tim", Word("setting.time"), &r.time_penalty, {.max = 10, .slider_max = 0.1});
        c |= PropertyNumber("tch", Word("setting.touch"), &r.touch_penalty, {.max = 1000, .slider_max = 20});
        PropertyValue(Word("card.touch_rules"), SettingValuesOf(p).at(Word("card.touch_rules")));
        c |= TouchRulesTable(p);
    });
    if (c) ed.Changed();
}

}  // namespace boron::studio
