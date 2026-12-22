#include "core/scene_ops.h"

#include <algorithm>
#include <set>

namespace autobot::core {

namespace {

template <typename Vec>
auto FindIn(Vec& items, std::string_view id) {
    return std::find_if(items.begin(), items.end(), [&](const auto& e) { return e.id == id; });
}

// Calls fn(kind, vector) for every entity list.
template <typename P, typename Fn>
void ForEachList(P& p, Fn&& fn) {
    fn(EntityKind::Trigger, p.triggers);
    fn(EntityKind::Obstacle, p.obstacles);
    fn(EntityKind::Part, p.parts);
    fn(EntityKind::Engine, p.engines);
    fn(EntityKind::Sensor, p.sensors);
}

Vec3 Reflect(Vec3 v, int axis) {
    v[static_cast<size_t>(axis)] *= -1.0f;
    return v;
}

// S * R * S keeps a proper rotation while mirroring the frame it describes.
Mat3 Reflect(Mat3 m, int axis) {
    const auto a = static_cast<size_t>(axis);
    for (size_t i = 0; i < 3; ++i) {
        for (size_t j = 0; j < 3; ++j) {
            if ((i == a) != (j == a)) m[i][j] *= -1.0f;
        }
    }
    return m;
}

Rigid Reflect(const Rigid& r, int axis) { return {Reflect(r.rot, axis), Reflect(r.pos, axis)}; }

// The part a mirrored child should attach to: the partner when there is one, else the part itself.
std::string PartnerOrSelf(const ProjectData& p, const std::string& part_id) {
    const RobotPart* part = FindPart(p, part_id);
    return part && !part->symmetry_partner_id.empty() ? part->symmetry_partner_id : part_id;
}

Rigid FrameOf(const ProjectData& p, std::string_view part_id) {
    const RobotPart* part = FindPart(p, part_id);
    return part ? PartInRoot(p, *part) : Rigid{};
}

// Mirrors a pose given in `from_part` space into `to_part` space.
Rigid MirrorPose(const ProjectData& p, const Rigid& local, std::string_view from, std::string_view to, int axis) {
    const Rigid mirrored = Reflect(FrameOf(p, from) * local, axis);
    const Rigid target = FrameOf(p, to);
    return {Transposed(target.rot) * mirrored.rot, target.ApplyInverse(mirrored.pos)};
}

void CopyMirrored(const ProjectData& p, const RobotPart& src, RobotPart& dst, int axis) {
    const std::string id = dst.id, name = dst.name, partner = dst.symmetry_partner_id;
    dst = src;
    dst.id = id;
    dst.name = name;
    dst.symmetry_partner_id = partner;
    dst.parent_id = PartnerOrSelf(p, src.parent_id);
    const Rigid pose = MirrorPose(p, RigidFrom(src.transform), src.parent_id, dst.parent_id, axis);
    dst.transform.pos = pose.pos;
    dst.transform.rot_deg = EulerDegFromMat(pose.rot);
    // A negative scale mirrors the mesh, and the collision centre with it.
    if (src.glb_relpath.empty()) dst.proxy_center = Reflect(src.proxy_center, axis);
    else dst.transform.scale = Reflect(src.transform.scale, axis);
    dst.aero.center = Reflect(src.aero.center, axis);
    dst.aero.chord_dir = Reflect(src.aero.chord_dir, axis);
    dst.aero.normal_dir = Reflect(src.aero.normal_dir, axis);
    // A normal that flipped sign describes the same surface; keep positive lift on the same side.
    if (Dot(dst.aero.normal_dir, src.aero.normal_dir) < 0) dst.aero.normal_dir = dst.aero.normal_dir * -1.0f;
}

void CopyMirrored(const ProjectData& p, const EngineMount& src, EngineMount& dst, int axis) {
    const std::string id = dst.id, name = dst.name, partner = dst.symmetry_partner_id;
    dst = src;
    dst.id = id;
    dst.name = name;
    dst.symmetry_partner_id = partner;
    dst.part_id = PartnerOrSelf(p, src.part_id);
    dst.pos = MirrorPose(p, {{}, src.pos}, src.part_id, dst.part_id, axis).pos;
    const Vec3 dir = Reflect(FrameOf(p, src.part_id).rot * src.axis, axis);
    // Hinge axes are pseudovectors: negate so equal commands move both sides symmetrically.
    dst.axis = Transposed(FrameOf(p, dst.part_id).rot) * (src.kind == EngineKind::Hinge ? dir * -1.0f : dir);
}

void CopyMirrored(const ProjectData& p, const SensorMount& src, SensorMount& dst, int axis) {
    const std::string id = dst.id, name = dst.name, partner = dst.symmetry_partner_id;
    dst = src;
    dst.id = id;
    dst.name = name;
    dst.symmetry_partner_id = partner;
    dst.part_id = PartnerOrSelf(p, src.part_id);
    const Rigid pose = MirrorPose(p, {MatFromEulerDeg(src.rot_deg), src.pos}, src.part_id, dst.part_id, axis);
    dst.pos = pose.pos;
    dst.rot_deg = EulerDegFromMat(pose.rot);
}

std::string MirroredName(const std::string& name) {
    const size_t n = name.size();
    if (n >= 2 && name.compare(n - 2, 2, "_L") == 0) return name.substr(0, n - 2) + "_R";
    if (n >= 2 && name.compare(n - 2, 2, "_R") == 0) return name.substr(0, n - 2) + "_L";
    return name + "_Mirror";
}

template <typename T>
std::string MirrorIn(ProjectData& p, std::vector<T>& items, size_t index, std::string_view prefix, int axis) {
    if (!items[index].symmetry_partner_id.empty()) return {};
    T twin;
    twin.id = MakeUniqueId(p, prefix);
    twin.name = MakeUniqueName(p, MirroredName(items[index].name));
    twin.symmetry_partner_id = items[index].id;
    CopyMirrored(p, items[index], twin, axis);
    items[index].symmetry_partner_id = twin.id;
    items.push_back(twin);
    return twin.id;
}

template <typename T>
void SyncIn(const ProjectData& p, std::vector<T>& items, size_t index, int axis) {
    const auto twin = FindIn(items, items[index].symmetry_partner_id);
    if (twin != items.end()) CopyMirrored(p, items[index], *twin, axis);
}

std::string EnsurePart(ProjectData& p, std::string_view part_id) {
    if (FindPart(p, part_id)) return std::string(part_id);
    return p.parts.empty() ? AddPart(p, "") : p.parts.front().id;
}

}  // namespace

std::optional<EntityRef> FindEntity(const ProjectData& p, std::string_view id) {
    std::optional<EntityRef> found;
    if (id.empty()) return found;
    ForEachList(p, [&](EntityKind kind, const auto& items) {
        const auto it = FindIn(items, id);
        if (!found && it != items.end()) found = EntityRef{kind, static_cast<size_t>(it - items.begin())};
    });
    return found;
}

const std::string& EntityName(const ProjectData& p, EntityRef ref) {
    switch (ref.kind) {
        case EntityKind::Trigger: return p.triggers[ref.index].name;
        case EntityKind::Obstacle: return p.obstacles[ref.index].name;
        case EntityKind::Part: return p.parts[ref.index].name;
        case EntityKind::Engine: return p.engines[ref.index].name;
        case EntityKind::Sensor: break;
    }
    return p.sensors[ref.index].name;
}

RobotPart* FindPart(ProjectData& p, std::string_view id) {
    const auto it = FindIn(p.parts, id);
    return it == p.parts.end() ? nullptr : &*it;
}

const RobotPart* FindPart(const ProjectData& p, std::string_view id) {
    const auto it = FindIn(p.parts, id);
    return it == p.parts.end() ? nullptr : &*it;
}

std::string MakeUniqueId(const ProjectData& p, std::string_view prefix) {
    for (int n = 1;; ++n) {
        std::string id = std::string(prefix) + "_" + std::to_string(n);
        if (!FindEntity(p, id)) return id;
    }
}

std::string MakeUniqueName(const ProjectData& p, std::string_view base) {
    const auto taken = [&](const std::string& name) {
        bool hit = false;
        ForEachList(p, [&](EntityKind, const auto& items) {
            hit = hit || std::any_of(items.begin(), items.end(), [&](const auto& e) { return e.name == name; });
        });
        return hit;
    };
    std::string name(base);
    for (int n = 2; taken(name); ++n) name = std::string(base) + "_" + std::to_string(n);
    return name;
}

Rigid PartInRoot(const ProjectData& p, const RobotPart& part) {
    Rigid pose = RigidFrom(part.transform);
    const RobotPart* parent = FindPart(p, part.parent_id);
    for (size_t depth = 0; parent && depth < p.parts.size(); ++depth) {
        pose = RigidFrom(parent->transform) * pose;
        parent = FindPart(p, parent->parent_id);
    }
    return pose;
}

Rigid RobotRootPose(const ProjectData& p) {
    for (const auto& t : p.triggers) {
        if (t.kind == TriggerKind::SpawnPoint) return {{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}, t.pos};
    }
    return {{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}, {0, 0, 1}};
}

namespace {

Rigid Inverse(const Rigid& r) {
    const Mat3 t = Transposed(r.rot);
    return {t, t * (r.pos * -1.0f)};
}

// A rotation whose +X is `x`.
Mat3 BasisFromX(const Vec3& x) {
    const Vec3 a = Normalized(x, {1, 0, 0});
    const Vec3 b = Normalized(Cross(std::abs(a[2]) < 0.9f ? Vec3{0, 0, 1} : Vec3{0, 1, 0}, a));
    const Vec3 c = Cross(a, b);
    return {{{a[0], b[0], c[0]}, {a[1], b[1], c[1]}, {a[2], b[2], c[2]}}};
}

}  // namespace

std::optional<Rigid> EntityFrame(const ProjectData& p, std::string_view id) {
    const auto ref = FindEntity(p, id);
    if (!ref) return std::nullopt;
    const Rigid root = RobotRootPose(p);
    switch (ref->kind) {
        case EntityKind::Trigger: return Rigid{Rigid{}.rot, p.triggers[ref->index].pos};
        case EntityKind::Obstacle: return RigidFrom(p.obstacles[ref->index].transform);
        case EntityKind::Part: return root * PartInRoot(p, p.parts[ref->index]);
        case EntityKind::Engine: {
            const auto& e = p.engines[ref->index];
            return root * FrameOf(p, e.part_id) * Rigid{BasisFromX(e.axis), e.pos};
        }
        case EntityKind::Sensor: break;
    }
    const auto& s = p.sensors[ref->index];
    return root * FrameOf(p, s.part_id) * Rigid{MatFromEulerDeg(s.rot_deg), s.pos};
}

void SetEntityFrame(ProjectData& p, std::string_view id, const Rigid& world) {
    const auto ref = FindEntity(p, id);
    if (!ref) return;
    const auto in_part = [&](std::string_view part_id) { return Inverse(RobotRootPose(p) * FrameOf(p, part_id)) * world; };
    switch (ref->kind) {
        case EntityKind::Trigger: p.triggers[ref->index].pos = world.pos; break;
        case EntityKind::Obstacle: {
            auto& t = p.obstacles[ref->index].transform;
            t.pos = world.pos;
            t.rot_deg = EulerDegFromMat(world.rot);
            break;
        }
        case EntityKind::Part: {
            auto& part = p.parts[ref->index];
            const Rigid local = in_part(part.parent_id);
            part.transform.pos = local.pos;
            part.transform.rot_deg = EulerDegFromMat(local.rot);
            break;
        }
        case EntityKind::Engine: {
            auto& e = p.engines[ref->index];
            const Rigid local = in_part(e.part_id);
            e.pos = local.pos;
            e.axis = local.rot * Vec3{1, 0, 0};
            break;
        }
        case EntityKind::Sensor: {
            auto& s = p.sensors[ref->index];
            const Rigid local = in_part(s.part_id);
            s.pos = local.pos;
            s.rot_deg = EulerDegFromMat(local.rot);
            break;
        }
    }
}

std::string AddTrigger(ProjectData& p, TriggerKind kind, const Vec3& pos) {
    static constexpr const char* kNames[] = {"Spawn_Point", "Goal_Zone", "Kill_Zone"};
    TriggerVolume t;
    t.id = MakeUniqueId(p, "trigger");
    t.name = MakeUniqueName(p, kNames[static_cast<size_t>(kind)]);
    t.kind = kind;
    t.pos = pos;
    if (kind != TriggerKind::SpawnPoint) t.half_extents = {2, 2, 2};
    p.triggers.push_back(t);
    return t.id;
}

std::string AddObstacle(ProjectData& p, ProxyShape shape, const Vec3& ground_pos) {
    static constexpr const char* kNames[] = {"Box", "Sphere", "Capsule", "Tree"};
    Obstacle o;
    o.id = MakeUniqueId(p, "obs");
    o.name = MakeUniqueName(p, kNames[static_cast<size_t>(shape)]);
    o.shape = shape;
    if (shape == ProxyShape::Box) o.half_extents = {1, 1, 1};
    if (shape == ProxyShape::Sphere) o.half_extents = {1, 1, 1};
    if (shape == ProxyShape::Capsule) o.half_extents = {0.4f, 0.4f, 1.5f};
    const float lift = shape == ProxyShape::Capsule ? o.half_extents[2] + o.half_extents[0] : o.half_extents[2];
    o.transform.pos = {ground_pos[0], ground_pos[1], ground_pos[2] + lift};
    p.obstacles.push_back(o);
    return o.id;
}

std::string AddPart(ProjectData& p, std::string_view parent_id) {
    RobotPart part;
    part.id = MakeUniqueId(p, "part");
    part.name = MakeUniqueName(p, p.parts.empty() ? "Chassis" : "Part");
    if (FindPart(p, parent_id)) {
        part.parent_id = parent_id;
    } else if (!p.parts.empty()) {
        part.parent_id = p.parts.front().id;
    }
    if (!part.parent_id.empty()) {
        part.half_extents = {0.1f, 0.1f, 0.1f};
        part.transform.pos = {0, 0, 0.35f};
        part.mass = 0.2f;
    }
    p.parts.push_back(part);
    return part.id;
}

std::string AddEngine(ProjectData& p, EngineKind kind, std::string_view part_id) {
    static constexpr const char* kNames[] = {"Thruster", "Hinge", "Piston"};
    EngineMount e;
    e.part_id = EnsurePart(p, part_id);
    e.id = MakeUniqueId(p, "eng");
    e.name = MakeUniqueName(p, kNames[static_cast<size_t>(kind)]);
    e.kind = kind;
    if (kind == EngineKind::Thruster) e.axis = {0, 0, 1};
    if (kind == EngineKind::Hinge) e.axis = {0, 1, 0};
    if (kind == EngineKind::Piston) {
        e.axis = {0, 0, 1};
        e.range_min = -0.1f;
        e.range_max = 0.1f;
    }
    p.engines.push_back(e);
    return e.id;
}

std::string AddSensor(ProjectData& p, SensorKind kind, std::string_view part_id) {
    static constexpr const char* kNames[] = {"RayFan", "ConeSonar", "Doppler_Radar", "Altimeter"};
    SensorMount s;
    s.part_id = EnsurePart(p, part_id);
    s.id = MakeUniqueId(p, "sens");
    s.name = MakeUniqueName(p, kNames[static_cast<size_t>(kind)]);
    s.kind = kind;
    if (kind == SensorKind::ConeSonar) {
        s.fov_deg = 30;
        s.max_range = 10;
    }
    if (kind == SensorKind::DopplerRadar) {
        s.num_rays = 8;
        s.fov_deg = 60;
        s.min_range = 0.6f;
        s.max_range = 35;
    }
    if (kind == SensorKind::Altimeter) {
        s.num_rays = 1;
        s.rot_deg = {0, 90, 0};  // straight down
    }
    p.sensors.push_back(s);
    return s.id;
}

bool RemoveEntity(ProjectData& p, std::string_view id) {
    const auto ref = FindEntity(p, id);
    if (!ref) return false;

    std::set<std::string, std::less<>> gone = {std::string(id)};
    if (ref->kind == EntityKind::Part) {
        for (bool grew = true; grew;) {
            grew = false;
            for (const auto& part : p.parts) {
                if (gone.contains(part.parent_id)) grew = gone.insert(part.id).second || grew;
            }
        }
        for (const auto& e : p.engines) if (gone.contains(e.part_id)) gone.insert(e.id);
        for (const auto& s : p.sensors) if (gone.contains(s.part_id)) gone.insert(s.id);
    }

    ForEachList(p, [&](EntityKind, auto& items) {
        std::erase_if(items, [&](const auto& e) { return gone.contains(e.id); });
    });
    const auto unlink = [&](auto& items) {
        for (auto& e : items) if (gone.contains(e.symmetry_partner_id)) e.symmetry_partner_id.clear();
    };
    unlink(p.parts);
    unlink(p.engines);
    unlink(p.sensors);

    auto& g = p.blueprint;
    std::set<int> nodes, pins;
    for (const auto& n : g.nodes) if (gone.contains(n.source_entity_id)) nodes.insert(n.id);
    for (const auto& pin : g.pins) if (nodes.contains(pin.node_id)) pins.insert(pin.id);
    std::erase_if(g.nodes, [&](const auto& n) { return nodes.contains(n.id); });
    std::erase_if(g.pins, [&](const auto& pin) { return pins.contains(pin.id); });
    std::erase_if(g.links, [&](const auto& l) { return pins.contains(l.start_pin_id) || pins.contains(l.end_pin_id); });
    return true;
}

std::string MirrorEntity(ProjectData& p, std::string_view id, int axis) {
    const auto ref = FindEntity(p, id);
    if (!ref || axis < 0 || axis > 2) return {};
    switch (ref->kind) {
        case EntityKind::Part:
            // Mirroring the root would create a second robot.
            if (p.parts[ref->index].parent_id.empty()) return {};
            return MirrorIn(p, p.parts, ref->index, "part", axis);
        case EntityKind::Engine: return MirrorIn(p, p.engines, ref->index, "eng", axis);
        case EntityKind::Sensor: return MirrorIn(p, p.sensors, ref->index, "sens", axis);
        default: return {};
    }
}

void SyncPartner(ProjectData& p, std::string_view id, int axis) {
    const auto ref = FindEntity(p, id);
    if (!ref || axis < 0 || axis > 2) return;
    if (ref->kind == EntityKind::Part) SyncIn(p, p.parts, ref->index, axis);
    if (ref->kind == EntityKind::Engine) SyncIn(p, p.engines, ref->index, axis);
    if (ref->kind == EntityKind::Sensor) SyncIn(p, p.sensors, ref->index, axis);
}

}  // namespace autobot::core
