#include "core/scene_ops.h"

#include "core/graph.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace boron::core {

namespace {

template <typename Vec>
auto FindIn(Vec& items, std::string_view id) {
    return std::find_if(items.begin(), items.end(), [&](const auto& e) { return e.id == id; });
}

// Calls fn(kind, vector) for every entity list.
template <typename P, typename Fn>
void ForEachList(P& p, Fn&& fn) {
    fn(EntityKind::Container, p.containers);
    fn(EntityKind::Trigger, p.triggers);
    fn(EntityKind::Obstacle, p.obstacles);
    fn(EntityKind::Part, p.parts);
    fn(EntityKind::Engine, p.engines);
    fn(EntityKind::Sensor, p.sensors);
}

template <typename E>
auto& ParentRef(E& e) {
    if constexpr (requires { e.part_id; }) return e.part_id;
    else return e.parent_id;
}

// Something that can have children.
struct Node {
    const Transform* transform = nullptr;
    const std::string* parent = nullptr;
    const RobotPart* part = nullptr;
};

Node FindNode(const ProjectData& p, std::string_view id) {
    if (id.empty()) return {};
    if (const auto it = FindIn(p.parts, id); it != p.parts.end()) return {&it->transform, &it->parent_id, &*it};
    if (const auto it = FindIn(p.containers, id); it != p.containers.end()) return {&it->transform, &it->parent_id, nullptr};
    if (const auto it = FindIn(p.obstacles, id); it != p.obstacles.end()) return {&it->transform, &it->parent_id, nullptr};
    static const std::string kTop;
    if (id == kRobotId && p.has_robot) return {&p.robot_pose, &kTop, nullptr};
    return {};
}

size_t NodeCount(const ProjectData& p) { return p.parts.size() + p.containers.size() + p.obstacles.size() + 1; }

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

// Pose of something that can have children, in the world or relative to `base` above it.
Rigid FrameOf(const ProjectData& p, std::string_view id, std::string_view base = {}) {
    Rigid pose;
    std::string at(id);
    for (size_t depth = 0; at != base && depth <= NodeCount(p); ++depth) {
        const Node node = FindNode(p, at);
        if (!node.transform) break;
        pose = RigidFrom(*node.transform) * pose;
        at = *node.parent;
    }
    return pose;
}

// Mirrors a pose given in `from_part` space into `to_part` space.
Rigid MirrorPose(const ProjectData& p, const Rigid& local, std::string_view from, std::string_view to, int axis) {
    const Rigid mirrored = Reflect(FrameOf(p, from, kRobotId) * local, axis);
    const Rigid target = FrameOf(p, to, kRobotId);
    return {Transposed(target.rot) * mirrored.rot, target.ApplyInverse(mirrored.pos)};
}

void CopyMirrored(const ProjectData& p, const RobotPart& src, RobotPart& dst, int axis) {
    const RobotPart old = dst;
    dst = src;
    dst.id = old.id;
    dst.name = old.name;
    dst.symmetry_partner_id = old.symmetry_partner_id;
    dst.order = old.order;
    dst.hidden = old.hidden;  // each side has its own, to try the robot without it
    dst.parent_id = PartnerOrSelf(p, src.parent_id);
    if (IsWithin(p, dst.parent_id, old.id)) dst.parent_id = old.parent_id;  // would hang below itself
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
    const int order = dst.order;
    const bool in_network = dst.in_network, hidden = dst.hidden;  // each side has its own, to try the robot with one side only
    const float hold = dst.hold, safe_power = dst.safe_power, follow_share = dst.follow_share;
    const std::string follows = dst.follows_id;
    dst = src;
    dst.in_network = in_network;
    dst.hidden = hidden;
    dst.hold = hold;
    dst.safe_power = safe_power;
    dst.follows_id = follows;
    dst.follow_share = follow_share;
    dst.id = id;
    dst.name = name;
    dst.symmetry_partner_id = partner;
    dst.order = order;
    dst.part_id = PartnerOrSelf(p, src.part_id);
    dst.pos = MirrorPose(p, {{}, src.pos}, src.part_id, dst.part_id, axis).pos;
    const Vec3 dir = Reflect(FrameOf(p, src.part_id, kRobotId).rot * src.axis, axis);
    // Hinge axes are pseudovectors: negate so equal commands move both sides symmetrically.
    dst.axis = Transposed(FrameOf(p, dst.part_id, kRobotId).rot) * (src.kind == EngineKind::Hinge ? dir * -1.0f : dir);
}

void CopyMirrored(const ProjectData& p, const SensorMount& src, SensorMount& dst, int axis) {
    const std::string id = dst.id, name = dst.name, partner = dst.symmetry_partner_id;
    const int order = dst.order;
    const bool hidden = dst.hidden;
    dst = src;
    dst.hidden = hidden;
    dst.id = id;
    dst.name = name;
    dst.symmetry_partner_id = partner;
    dst.order = order;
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
    twin.order = items[index].order;  // listed right after its source
    twin.hidden = items[index].hidden;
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

// The part a new engine or sensor goes on: `near` when it is on or in one, else a part below it,
// else the robot's first part.
std::string MountParent(const ProjectData& p, const std::string& near) {
    if (OwningPart(p, near)) return near;
    for (const auto& part : p.parts) if (IsWithin(p, part.id, near)) return part.id;
    return p.parts.empty() ? std::string() : p.parts.front().id;
}

// Drops partner links and blueprint pins that refer to any of `gone`.
void ForgetIds(ProjectData& p, const std::set<std::string, std::less<>>& gone) {
    const auto unlink = [&](auto& items) {
        for (auto& e : items) if (gone.contains(e.symmetry_partner_id)) e.symmetry_partner_id.clear();
    };
    unlink(p.parts);
    unlink(p.engines);
    unlink(p.sensors);
    for (auto& e : p.engines) if (gone.contains(e.follows_id)) e.follows_id.clear();
    for (auto& s : p.sensors) if (gone.contains(s.target_id)) s.target_id.clear();

    ForgetSources(p, gone);
}

constexpr float kFirstPartMass = 1.0f, kPartMass = 0.1f;  // kg, for objects that had none

RobotPart PartFrom(const Obstacle& o) {
    RobotPart part;
    part.id = o.id;
    part.name = o.name;
    part.parent_id = o.parent_id;
    part.glb_relpath = o.glb_relpath;
    part.glb_node = o.glb_node;
    part.transform = o.transform;
    part.shape = o.shape;
    part.half_extents = o.half_extents;
    part.proxy_center = o.proxy_center;
    part.mass = o.mass;
    part.grip = o.grip;
    part.order = o.order;
    part.hidden = o.hidden;
    return part;
}

// As fixed scenery: a mass would make it fall over.
Obstacle ObstacleFrom(const RobotPart& part) {
    Obstacle o;
    o.id = part.id;
    o.name = part.name;
    o.parent_id = part.parent_id;
    o.glb_relpath = part.glb_relpath;
    o.glb_node = part.glb_node;
    o.transform = part.transform;
    o.shape = part.shape;
    o.half_extents = part.half_extents;
    o.proxy_center = part.proxy_center;
    o.order = part.order;
    o.hidden = part.hidden;
    o.grip = part.grip;
    return o;
}

// Converts every object at or below `id` for its new side of the hierarchy.
// `first`: the robot has no part yet, so the first object becomes its body.
void ConvertObjects(ProjectData& p, const std::string& id, bool to_robot, bool first) {
    std::set<std::string, std::less<>> ids;
    const auto collect = [&](const auto& items) {
        for (const auto& e : items) if (IsWithin(p, e.id, id)) ids.insert(e.id);
    };
    if (to_robot) {
        collect(p.obstacles);
        for (const auto& o : p.obstacles) {
            if (!ids.contains(o.id)) continue;
            p.parts.push_back(PartFrom(o));
            if (o.mass <= 0) p.parts.back().mass = first ? kFirstPartMass : kPartMass;
            first = false;
        }
        std::erase_if(p.obstacles, [&](const auto& o) { return ids.contains(o.id); });
        return;
    }
    for (const auto& mount : MountsWithin(p, id)) RemoveEntity(p, mount);
    collect(p.parts);
    for (const auto& part : p.parts) if (ids.contains(part.id)) p.obstacles.push_back(ObstacleFrom(part));
    std::erase_if(p.parts, [&](const auto& part) { return ids.contains(part.id); });
    ForgetIds(p, ids);
}

bool NameTaken(const ProjectData& p, std::string_view name) {
    bool hit = false;
    ForEachList(p, [&](EntityKind, const auto& items) {
        hit = hit || std::any_of(items.begin(), items.end(), [&](const auto& e) { return e.name == name; });
    });
    return hit;
}

// "Wheel" gives "Wheel_2" and "Wheel_2" gives "Wheel_3". A free name stays.
std::string CopyName(const ProjectData& p, const std::string& name) {
    if (!NameTaken(p, name)) return name;
    std::string base = name;
    int n = 2;
    const size_t digits = name.find_last_not_of("0123456789") + 1, count = name.size() - digits;
    if (digits > 1 && name[digits - 1] == '_' && count > 0 && count <= 6) {
        base = name.substr(0, digits - 1);
        n = std::max(2, std::stoi(name.substr(digits)) + 1);
    }
    std::string out;
    do out = base + "_" + std::to_string(n++); while (NameTaken(p, out));
    return out;
}

// Puts `id` under `parent`, among its children in this order.
void SetSiblings(ProjectData& p, std::string_view id, const std::string& parent, const std::vector<std::string>& siblings) {
    ForEachList(p, [&](EntityKind, auto& items) {
        for (auto& e : items) {
            if (e.id == id) ParentRef(e) = parent;
            const auto at = std::find(siblings.begin(), siblings.end(), e.id);
            if (at != siblings.end()) e.order = static_cast<int>(at - siblings.begin());
        }
    });
}

std::vector<std::string> SiblingsWith(const ProjectData& p, const std::string& id, std::string_view parent, std::string_view before) {
    auto siblings = ChildrenOf(p, parent);
    std::erase(siblings, id);
    siblings.insert(std::find(siblings.begin(), siblings.end(), before), id);
    return siblings;
}

// The sibling below `id`, or empty.
std::string NextSibling(const ProjectData& p, const std::string& id) {
    const auto siblings = ChildrenOf(p, ParentOf(p, id));
    const auto at = std::find(siblings.begin(), siblings.end(), id);
    return at == siblings.end() || at + 1 == siblings.end() ? std::string() : *(at + 1);
}

// Adds the ids in `wanted` at and below `parent` to `out`.
void Collect(const ProjectData& p, const std::string& parent, const std::set<std::string, std::less<>>& wanted, bool top_only,
             std::vector<std::string>& out) {
    for (const auto& id : ChildrenOf(p, parent)) {
        const bool hit = wanted.contains(id);
        if (hit) out.push_back(id);
        if (!hit || !top_only) Collect(p, id, wanted, top_only, out);
    }
}

std::vector<std::string> Ordered(const ProjectData& p, std::span<const std::string> ids, bool top_only) {
    const std::set<std::string, std::less<>> wanted(ids.begin(), ids.end());
    std::vector<std::string> out;
    if (wanted.empty()) return out;
    Collect(p, "", wanted, top_only, out);
    if (!p.has_robot) return out;
    const bool robot = wanted.contains(std::string_view(kRobotId));
    if (robot) out.emplace_back(kRobotId);
    if (!robot || !top_only) Collect(p, kRobotId, wanted, top_only, out);
    return out;
}

struct PastePlace {
    std::string parent, before;
};

// Adds copies of the clip, one place for each of its tops. The places must be able to hold them.
std::vector<std::string> Insert(ProjectData& p, const SceneClip& clip, const std::vector<PastePlace>& places) {
    ProjectData items = clip.items;
    bool empty_robot = p.parts.empty();
    std::map<std::string, std::string, std::less<>> new_id;
    for (size_t i = 0; i < clip.tops.size(); ++i) {
        const auto& top = clip.tops[i];
        const bool to_robot = InRobot(p, places[i].parent);
        const bool has_shape = BoundsOf(items, top.id).has_value();
        ConvertObjects(items, top.id, to_robot, to_robot && empty_robot);
        // Like MoveEntity: an empty robot comes to its first object.
        if (to_robot && empty_robot && has_shape) {
            if (places[i].parent != top.parent) p.robot_pose.pos = top.world.pos;
            empty_robot = false;
        }
    }

    const auto add = [&](auto& from, auto& to, const char* prefix) {
        for (auto& e : from) {
            const std::string old = e.id;
            e.id = new_id[old] = MakeUniqueId(p, prefix);
            e.name = CopyName(p, e.name);
            to.push_back(std::move(e));
        }
    };
    add(items.containers, p.containers, "container");
    add(items.triggers, p.triggers, "trigger");
    add(items.obstacles, p.obstacles, "obs");
    add(items.parts, p.parts, "part");
    add(items.engines, p.engines, "eng");
    add(items.sensors, p.sensors, "sens");

    std::set<std::string, std::less<>> added;
    for (const auto& [from, to] : new_id) added.insert(to);
    const auto renamed = [&](const std::string& id) {
        const auto it = new_id.find(id);
        return it == new_id.end() ? std::string() : it->second;
    };
    ForEachList(p, [&](EntityKind, auto& list) {
        for (auto& e : list) {
            if (!added.contains(e.id)) continue;
            ParentRef(e) = renamed(ParentRef(e));
            if constexpr (requires { e.symmetry_partner_id; }) e.symmetry_partner_id = renamed(e.symmetry_partner_id);
            // The copy of what it follows, else the same thing as before.
            const auto follow = [&](std::string& id) {
                if (new_id.contains(id)) id = renamed(id);
                else if (!FindEntity(p, id)) id.clear();
            };
            if constexpr (requires { e.target_id; }) follow(e.target_id);
            if constexpr (requires { e.follows_id; }) follow(e.follows_id);
        }
    });

    std::vector<std::string> out;
    for (size_t i = 0; i < clip.tops.size(); ++i) {
        const auto& [parent, before] = places[i];
        const std::string id = renamed(clip.tops[i].id);
        SetSiblings(p, id, parent, SiblingsWith(p, id, parent, before));
        // In the same parent the pose is already right, to the last digit.
        if (parent != clip.tops[i].parent && FindEntity(p, id)->kind < EntityKind::Engine) SetEntityFrame(p, id, clip.tops[i].world);
        out.push_back(id);
    }
    for (const auto& [sensor, key] : clip.signals) {
        if (const auto id = renamed(sensor); !id.empty()) AddSignal(p, id, key);
    }
    return out;
}

}  // namespace

// True when `id` is `ancestor` or below it.
bool IsWithin(const ProjectData& p, std::string_view id, std::string_view ancestor) {
    std::string at(id);
    for (size_t i = 0; !at.empty() && i <= NodeCount(p) + 1; ++i) {
        if (at == ancestor) return true;
        at = ParentOf(p, at);
    }
    return false;
}

std::optional<EntityRef> FindEntity(const ProjectData& p, std::string_view id) {
    std::optional<EntityRef> found;
    if (id.empty()) return found;
    ForEachList(p, [&](EntityKind kind, const auto& items) {
        const auto it = FindIn(items, id);
        if (!found && it != items.end()) found = EntityRef{kind, static_cast<size_t>(it - items.begin())};
    });
    if (!found && p.has_robot && id == kRobotId) found = EntityRef{EntityKind::Robot, 0};
    return found;
}

const std::string& EntityName(const ProjectData& p, EntityRef ref) {
    switch (ref.kind) {
        case EntityKind::Container: return p.containers[ref.index].name;
        case EntityKind::Trigger: return p.triggers[ref.index].name;
        case EntityKind::Obstacle: return p.obstacles[ref.index].name;
        case EntityKind::Robot: return p.robot_name;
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
    std::string name(base);
    for (int n = 2; NameTaken(p, name); ++n) name = std::string(base) + "_" + std::to_string(n);
    return name;
}

Rigid PartInRoot(const ProjectData& p, const RobotPart& part) {
    return FrameOf(p, part.parent_id, kRobotId) * RigidFrom(part.transform);
}

bool TurnedByHinge(const ProjectData& p, const RobotPart& part) {
    return std::any_of(p.engines.begin(), p.engines.end(),
                       [&](const auto& e) { return e.kind == EngineKind::Hinge && OwningPart(p, e.id) == &part; });
}

Rigid SpawnPose(const ProjectData& p) {
    const Mat3 built = MatFromEulerDeg(p.robot_pose.rot_deg);
    for (const auto& t : p.triggers) {
        if (t.kind == TriggerKind::SpawnPoint) return {built, FrameOf(p, t.parent_id).Apply(t.pos)};
    }
    return {built, {0, 0, 1}};
}

float TerrainHeightAt(const ProjectData& p, float x, float y) {
    const int w = static_cast<int>(p.terrain_width), h = static_cast<int>(p.terrain_height);
    if (w < 2 || h < 2 || p.terrain_heights.size() != static_cast<size_t>(w) * static_cast<size_t>(h)) return 0;
    const float gx = std::clamp(x / p.terrain_cell_size + 0.5f * static_cast<float>(w - 1), 0.0f, static_cast<float>(w - 1));
    const float gy = std::clamp(y / p.terrain_cell_size + 0.5f * static_cast<float>(h - 1), 0.0f, static_cast<float>(h - 1));
    const int ix = std::min(static_cast<int>(gx), w - 2), iy = std::min(static_cast<int>(gy), h - 2);
    const float fx = gx - static_cast<float>(ix), fy = gy - static_cast<float>(iy);
    const float* row = p.terrain_heights.data() + static_cast<size_t>(iy) * static_cast<size_t>(w) + ix;
    return std::lerp(std::lerp(row[0], row[1], fx), std::lerp(row[w], row[w + 1], fx), fy);
}

std::optional<Rigid> EntityFrame(const ProjectData& p, std::string_view id) {
    const auto ref = FindEntity(p, id);
    if (!ref) return std::nullopt;
    const Rigid parent = FrameOf(p, ParentOf(p, id));
    switch (ref->kind) {
        case EntityKind::Container: return parent * RigidFrom(p.containers[ref->index].transform);
        case EntityKind::Trigger: return Rigid{Rigid{}.rot, parent.Apply(p.triggers[ref->index].pos)};
        case EntityKind::Obstacle: return parent * RigidFrom(p.obstacles[ref->index].transform);
        case EntityKind::Robot: return RigidFrom(p.robot_pose);
        case EntityKind::Part: return parent * RigidFrom(p.parts[ref->index].transform);
        case EntityKind::Engine: return parent * Rigid{BasisFromX(p.engines[ref->index].axis), p.engines[ref->index].pos};
        case EntityKind::Sensor: break;
    }
    const auto& s = p.sensors[ref->index];
    return parent * Rigid{MatFromEulerDeg(s.rot_deg), s.pos};
}

void SetEntityFrame(ProjectData& p, std::string_view id, const Rigid& world) {
    const auto ref = FindEntity(p, id);
    if (!ref) return;
    const Rigid local = Inverse(FrameOf(p, ParentOf(p, id))) * world;
    const auto place = [&](Transform& t) {
        t.pos = local.pos;
        t.rot_deg = EulerDegFromMat(local.rot);
    };
    switch (ref->kind) {
        case EntityKind::Container: place(p.containers[ref->index].transform); break;
        case EntityKind::Trigger: p.triggers[ref->index].pos = local.pos; break;
        case EntityKind::Obstacle: place(p.obstacles[ref->index].transform); break;
        case EntityKind::Robot: place(p.robot_pose); break;
        case EntityKind::Part: place(p.parts[ref->index].transform); break;
        case EntityKind::Engine:
            p.engines[ref->index].pos = local.pos;
            p.engines[ref->index].axis = local.rot * Vec3{1, 0, 0};
            break;
        case EntityKind::Sensor:
            p.sensors[ref->index].pos = local.pos;
            p.sensors[ref->index].rot_deg = EulerDegFromMat(local.rot);
            break;
    }
}

std::string TrimName(std::string_view name) {
    const auto first = name.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    return std::string(name.substr(first, name.find_last_not_of(" \t\r\n") - first + 1));
}

bool RenameEntity(ProjectData& p, std::string_view id, std::string_view name) {
    const std::string clean = TrimName(name);
    bool changed = false;
    if (clean.empty()) return false;
    if (id == kRobotId) {
        if (!p.has_robot || p.robot_name == clean) return false;
        p.robot_name = clean;
        return true;
    }
    ForEachList(p, [&](EntityKind, auto& items) {
        if (const auto it = FindIn(items, id); it != items.end() && it->name != clean) {
            it->name = clean;
            changed = true;
        }
    });
    return changed;
}

std::string ParentOf(const ProjectData& p, std::string_view id) {
    std::string parent;
    if (id.empty()) return parent;
    ForEachList(p, [&](EntityKind, const auto& items) {
        if (const auto it = FindIn(items, id); it != items.end()) parent = ParentRef(*it);
    });
    return parent;
}

bool InRobot(const ProjectData& p, std::string_view id) {
    return p.has_robot && IsWithin(p, id, kRobotId);
}

std::vector<std::string> ChildrenOf(const ProjectData& p, std::string_view parent_id) {
    std::vector<std::pair<int, std::string>> found;
    ForEachList(p, [&](EntityKind, const auto& items) {
        for (const auto& e : items) if (ParentRef(e) == parent_id) found.emplace_back(e.order, e.id);
    });
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::string> out;
    for (auto& [order, id] : found) out.push_back(std::move(id));
    return out;
}

std::vector<std::string> MountsWithin(const ProjectData& p, std::string_view id) {
    std::vector<std::string> out;
    for (const auto& e : p.engines) if (IsWithin(p, e.id, id)) out.push_back(e.id);
    for (const auto& s : p.sensors) if (IsWithin(p, s.id, id)) out.push_back(s.id);
    return out;
}

const RobotPart* OwningPart(const ProjectData& p, std::string_view id, Rigid* offset) {
    if (offset) *offset = {};
    const auto ref = FindEntity(p, id);
    std::string at = ref && ref->kind > EntityKind::Part ? ParentOf(p, id) : std::string(id);
    for (size_t i = 0; i <= NodeCount(p); ++i) {
        const Node node = FindNode(p, at);
        if (!node.transform || node.part) return node.part;
        if (offset) *offset = RigidFrom(*node.transform) * *offset;
        at = *node.parent;
    }
    return nullptr;
}

bool CanHold(const ProjectData& p, EntityKind kind, std::string_view parent) {
    if (kind == EntityKind::Robot) return parent.empty();
    if (kind >= EntityKind::Engine) return OwningPart(p, parent) != nullptr;
    if (parent.empty()) return true;
    if (kind == EntityKind::Trigger) return !InRobot(p, parent) && FindIn(p.containers, parent) != p.containers.end();
    return FindNode(p, parent).transform != nullptr;
}

std::string ParentForNew(const ProjectData& p, EntityKind kind, std::string_view selected) {
    std::string at = FindNode(p, selected).transform ? std::string(selected) : ParentOf(p, selected);
    if (kind >= EntityKind::Engine) return MountParent(p, at);
    while (!at.empty() && !CanHold(p, kind, at)) at = ParentOf(p, at);
    return at;
}

bool CanMove(const ProjectData& p, std::string_view id, std::string_view new_parent) {
    const auto ref = FindEntity(p, id);
    if (!ref || ref->kind == EntityKind::Robot) return false;
    if ((!new_parent.empty() && !FindNode(p, new_parent).transform) || IsWithin(p, new_parent, id)) return false;
    const bool to_robot = InRobot(p, new_parent);
    if (ref->kind == EntityKind::Trigger) {
        return new_parent.empty() || (!to_robot && FindIn(p.containers, new_parent) != p.containers.end());
    }
    if (ref->kind >= EntityKind::Engine) return OwningPart(p, new_parent) != nullptr;
    if (!to_robot) return true;
    // A container cannot bring triggers along, nor leave the engines in it without an object.
    for (const auto& t : p.triggers) if (IsWithin(p, t.id, id)) return false;
    if (OwningPart(p, new_parent)) return true;
    const auto mounts = MountsWithin(p, id);
    return std::all_of(mounts.begin(), mounts.end(), [&](const auto& m) {
        const RobotPart* part = OwningPart(p, m);
        return part && IsWithin(p, part->id, id);
    });
}

bool MoveEntity(ProjectData& p, std::string_view id_view, std::string_view new_parent_view, std::string_view before) {
    const std::string id(id_view), new_parent(new_parent_view);  // the views may point into `p`
    if (!CanMove(p, id, new_parent) || before == id) return false;
    const auto old_siblings = ChildrenOf(p, new_parent);
    const auto siblings = SiblingsWith(p, id, new_parent, before);
    const bool same_parent = ParentOf(p, id) == new_parent;
    if (same_parent && siblings == old_siblings) return false;

    const auto world = EntityFrame(p, id);
    const bool first = p.parts.empty() && InRobot(p, new_parent) && !InRobot(p, id) && BoundsOf(p, id);
    if (first) p.robot_pose.pos = world->pos;
    if (const bool to_robot = InRobot(p, new_parent); to_robot != InRobot(p, id)) ConvertObjects(p, id, to_robot, p.parts.empty());
    SetSiblings(p, id, new_parent, siblings);
    if (!same_parent && world) SetEntityFrame(p, id, *world);
    return true;
}

void DropInRobot(ProjectData& p, std::string_view id_view, std::string_view parent_view, std::string_view before) {
    const std::string id(id_view), parent(parent_view);
    const Transform robot = p.robot_pose;
    const auto at = EntityFrame(p, parent);
    const bool first = p.parts.empty();
    if (!at || !MoveEntity(p, id, parent, before)) return;
    p.robot_pose = robot;
    SetEntityFrame(p, id, *at);
    if (const auto box = BoundsOf(p, id); first && box) p.robot_pose.pos[2] += at->pos[2] - box->lo[2];
}

std::optional<Box> BoundsOf(const ProjectData& p, std::string_view id) {
    std::vector<Rigid> parts, obstacles;
    for (const auto& part : p.parts) parts.push_back(*EntityFrame(p, part.id));
    for (const auto& o : p.obstacles) obstacles.push_back(*EntityFrame(p, o.id));
    return BoundsOf(p, id, parts, obstacles);
}

std::optional<Box> BoundsOf(const ProjectData& p, std::string_view id, std::span<const Rigid> parts, std::span<const Rigid> obstacles) {
    std::optional<Box> out;
    const auto add = [&](const auto& items, std::span<const Rigid> frames) {
        for (size_t item = 0; item < items.size(); ++item) {
            const auto& e = items[item];
            if (!IsWithin(p, e.id, id)) continue;
            const Rigid& frame = frames[item];
            Vec3 half = e.half_extents;
            if (e.shape == ProxyShape::Capsule) half[2] += half[0];
            for (int corner = 0; corner < 8; ++corner) {
                Vec3 v;
                for (size_t i = 0; i < 3; ++i) v[i] = (e.proxy_center[i] + (corner >> i & 1 ? half[i] : -half[i])) * e.transform.scale[i];
                v = frame.Apply(v);
                if (!out) out = Box{v, v};
                for (size_t i = 0; i < 3; ++i) {
                    out->lo[i] = std::min(out->lo[i], v[i]);
                    out->hi[i] = std::max(out->hi[i], v[i]);
                }
            }
        }
    };
    add(p.obstacles, obstacles);
    add(p.parts, parts);
    return out;
}

void ReplaceId(ProjectData& p, std::string_view from_view, std::string_view to_view) {
    const std::string from(from_view), to(to_view);
    const auto swap = [&](std::string& id) { if (id == from) id = to; };
    ForEachList(p, [&](EntityKind, auto& items) {
        for (auto& e : items) {
            swap(e.id);
            swap(ParentRef(e));
            if constexpr (requires { e.symmetry_partner_id; }) swap(e.symmetry_partner_id);
            if constexpr (requires { e.target_id; }) swap(e.target_id);
            if constexpr (requires { e.follows_id; }) swap(e.follows_id);
        }
    });
    for (auto& pin : p.blueprint.pins) swap(pin.source_id);
}

void RepairHierarchy(ProjectData& p) {
    if (!p.parts.empty() || !p.engines.empty() || !p.sensors.empty()) p.has_robot = true;
    // A parent chain longer than the number of nodes never ends.
    const auto endless = [&](std::string at) {
        for (size_t i = 0; i <= NodeCount(p); ++i) {
            const Node node = FindNode(p, at);
            if (!node.transform) return false;
            at = *node.parent;
        }
        return true;
    };
    const auto fix_nodes = [&](auto& items, const char* top) {
        for (auto& e : items) {
            if (!FindNode(p, e.parent_id).transform || endless(e.id)) e.parent_id = top;
        }
    };
    fix_nodes(p.parts, kRobotId);
    fix_nodes(p.containers, "");
    fix_nodes(p.obstacles, "");
    for (auto& part : p.parts) if (!InRobot(p, part.id)) part.parent_id = kRobotId;
    for (auto& o : p.obstacles) if (InRobot(p, o.id)) o.parent_id.clear();
    for (auto& t : p.triggers) {
        if (InRobot(p, t.parent_id) || FindIn(p.containers, t.parent_id) == p.containers.end()) t.parent_id.clear();
    }
    if (p.parts.empty() && (!p.engines.empty() || !p.sensors.empty())) {
        RobotPart body;
        body.id = MakeUniqueId(p, "part");
        body.name = MakeUniqueName(p, "Chassis");
        body.parent_id = kRobotId;
        p.parts.push_back(body);
    }
    const auto fix_mounts = [&](auto& items) {
        for (auto& e : items) if (!OwningPart(p, e.part_id)) e.part_id = p.parts.front().id;
    };
    fix_mounts(p.engines);
    fix_mounts(p.sensors);
}

int NextOrder(const ProjectData& p) {
    int top = 0;
    ForEachList(p, [&](EntityKind, const auto& items) {
        for (const auto& e : items) top = std::max(top, e.order);
    });
    return top + 1;
}

std::string AddContainer(ProjectData& p, std::string_view parent_id) {
    Container c;
    c.id = MakeUniqueId(p, "container");
    c.name = MakeUniqueName(p, "Container");
    if (FindNode(p, parent_id).transform) c.parent_id = parent_id;
    c.order = NextOrder(p);
    p.containers.push_back(c);
    return c.id;
}

std::string AddTrigger(ProjectData& p, TriggerKind kind, const Vec3& pos) {
    static constexpr const char* kNames[] = {"Spawn_Point", "Goal_Zone", "Kill_Zone"};
    TriggerVolume t;
    t.id = MakeUniqueId(p, "trigger");
    t.name = MakeUniqueName(p, kNames[static_cast<size_t>(kind)]);
    t.kind = kind;
    t.pos = pos;
    if (kind != TriggerKind::SpawnPoint) t.half_extents = {2, 2, 2};
    t.order = NextOrder(p);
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
    o.order = NextOrder(p);
    p.obstacles.push_back(o);
    return o.id;
}

std::string AddRobot(ProjectData& p, const Vec3& pos) {
    if (p.has_robot) return {};
    p.robot_name = MakeUniqueName(p, "Robot");
    p.robot_pose = {};
    p.robot_pose.pos = pos;
    p.has_robot = true;
    SyncRobotNodes(p);
    return kRobotId;
}

std::string AddEngine(ProjectData& p, EngineKind kind, std::string_view part_id) {
    static constexpr const char* kNames[] = {"Thruster", "Hinge", "Piston"};
    if (!OwningPart(p, part_id)) return {};
    EngineMount e;
    e.part_id = part_id;
    e.id = MakeUniqueId(p, "eng");
    e.name = MakeUniqueName(p, kNames[static_cast<size_t>(kind)]);
    e.kind = kind;
    SetUsualPowerLimits(e);
    if (kind == EngineKind::Thruster) e.axis = {0, 0, 1};
    if (kind == EngineKind::Hinge) e.axis = {0, 1, 0};
    if (kind == EngineKind::Piston) {
        e.axis = {0, 0, 1};
        e.range_min = -0.1f;
        e.range_max = 0.1f;
    }
    if (kind != EngineKind::Thruster) e.friction = UsualFriction(e.max_force);
    e.order = NextOrder(p);
    p.engines.push_back(e);
    return e.id;
}

void SetUsualSensor(const ProjectData& p, SensorMount& s) {
    if (s.kind == SensorKind::DepthGrid) {
        s.num_rays = s.rows = 8;
        s.fov_deg = 60;
        s.fov_up_deg = 45;
        s.max_range = 10;
        s.min_range = std::min(s.min_range, s.max_range);
        s.update_hz = 30;
    }
    if (s.kind == SensorKind::ObjectTracker) {
        s.num_rays = 1;
        s.fov_deg = 360;
        // What the robot can move is the most likely thing to follow.
        const auto moves = std::find_if(p.obstacles.begin(), p.obstacles.end(), [&](const auto& o) { return o.mass > 0 && !IsHidden(p, o.id); });
        if (moves != p.obstacles.end()) s.target_id = moves->id;
    }
}

std::string AddSensor(ProjectData& p, SensorKind kind, std::string_view part_id) {
    static constexpr const char* kNames[] = {"RayFan", "ConeSonar", "Doppler_Radar", "Altimeter", "Depth_Grid", "Object_Tracker"};
    if (!OwningPart(p, part_id)) return {};
    SensorMount s;
    s.part_id = part_id;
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
    SetUsualSensor(p, s);
    s.order = NextOrder(p);
    p.sensors.push_back(s);
    AddDefaultSignals(p, s.id);
    return s.id;
}

bool RemoveEntity(ProjectData& p, std::string_view id) {
    if (!FindEntity(p, id)) return false;

    std::set<std::string, std::less<>> gone = {std::string(id)};
    for (bool grew = true; grew;) {
        grew = false;
        ForEachList(p, [&](EntityKind, const auto& items) {
            for (const auto& e : items) {
                if (gone.contains(ParentRef(e))) grew = gone.insert(e.id).second || grew;
            }
        });
    }

    ForEachList(p, [&](EntityKind, auto& items) {
        std::erase_if(items, [&](const auto& e) { return gone.contains(e.id); });
    });
    if (gone.contains(kRobotId)) p.has_robot = false;
    ForgetIds(p, gone);
    return true;
}

std::string MirrorEntity(ProjectData& p, std::string_view id, int axis) {
    const auto ref = FindEntity(p, id);
    if (!ref || axis < 0 || axis > 2) return {};
    switch (ref->kind) {
        case EntityKind::Part: return MirrorIn(p, p.parts, ref->index, "part", axis);
        case EntityKind::Engine: return MirrorIn(p, p.engines, ref->index, "eng", axis);
        case EntityKind::Sensor: {
            const std::string twin = MirrorIn(p, p.sensors, ref->index, "sens", axis);
            AddDefaultSignals(p, twin);
            return twin;
        }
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

std::string PartnerOf(const ProjectData& p, std::string_view id) {
    std::string partner;
    ForEachList(p, [&](EntityKind, const auto& items) {
        if constexpr (requires { items.front().symmetry_partner_id; }) {
            if (const auto it = FindIn(items, id); it != items.end()) partner = it->symmetry_partner_id;
        }
    });
    return partner;
}

// ---- Hidden things ----

bool HidesItself(const ProjectData& p, std::string_view id) {
    bool hidden = false;
    ForEachList(p, [&](EntityKind, const auto& items) {
        if (const auto it = FindIn(items, id); it != items.end()) hidden = it->hidden;
    });
    return hidden;
}

bool IsHidden(const ProjectData& p, std::string_view id) {
    std::string at(id);
    for (size_t depth = 0; !at.empty() && depth <= NodeCount(p); ++depth, at = ParentOf(p, at)) if (HidesItself(p, at)) return true;
    return false;
}

bool SetHidden(ProjectData& p, std::span<const std::string> ids, bool hidden) {
    bool changed = false;
    ForEachList(p, [&](EntityKind, auto& items) {
        for (auto& e : items) {
            if (e.hidden == hidden || std::find(ids.begin(), ids.end(), e.id) == ids.end()) continue;
            e.hidden = hidden;
            changed = true;
        }
    });
    return changed;
}

bool AnyHidden(const ProjectData& p) {
    bool any = false;
    ForEachList(p, [&](EntityKind, const auto& items) {
        any = any || std::any_of(items.begin(), items.end(), [](const auto& e) { return e.hidden; });
    });
    return any;
}

RobotTotals TotalsOf(const ProjectData& p) {
    const bool any = AnyHidden(p);
    const auto counts = [&](const auto& e) { return !any || !IsHidden(p, e.id); };
    RobotTotals out;
    for (const auto& part : p.parts) {
        if (!counts(part)) continue;
        ++out.parts;
        out.mass += part.mass;
    }
    out.engines = static_cast<size_t>(std::count_if(p.engines.begin(), p.engines.end(), counts));
    out.sensors = static_cast<size_t>(std::count_if(p.sensors.begin(), p.sensors.end(), counts));
    return out;
}

ProjectData WithoutHidden(const ProjectData& p) {
    std::vector<std::string> gone;
    ForEachList(p, [&](EntityKind, const auto& items) {
        for (const auto& e : items) if (e.hidden) gone.push_back(e.id);
    });
    ProjectData out = p;
    for (const auto& id : gone) RemoveEntity(out, id);
    return out;
}

// ---- Several at once ----

std::vector<std::string> InDisplayOrder(const ProjectData& p, std::span<const std::string> ids) { return Ordered(p, ids, false); }
std::vector<std::string> TopLevelOf(const ProjectData& p, std::span<const std::string> ids) { return Ordered(p, ids, true); }

bool CanMoveAll(const ProjectData& p, std::span<const std::string> ids, std::string_view new_parent) {
    const auto tops = TopLevelOf(p, ids);
    return !tops.empty() && std::all_of(tops.begin(), tops.end(), [&](const auto& id) { return CanMove(p, id, new_parent); });
}

bool MoveEntities(ProjectData& p, std::span<const std::string> ids, std::string_view parent_view, std::string_view before_view) {
    const std::string parent(parent_view);
    std::string before(before_view);
    const auto tops = TopLevelOf(p, ids);
    if (!CanMoveAll(p, tops, parent)) return false;
    // They go above a sibling that stays.
    while (std::find(tops.begin(), tops.end(), before) != tops.end()) before = NextSibling(p, before);

    const ProjectData old = p;
    bool changed = false;
    for (const auto& id : tops) {
        if (!CanMove(p, id, parent)) {
            p = old;
            return false;
        }
        changed = MoveEntity(p, id, parent, before) || changed;
    }
    // An empty robot came to its first object, and took along what had moved into it before.
    for (const auto& id : tops) if (ParentOf(old, id) != parent) SetEntityFrame(p, id, *EntityFrame(old, id));
    return changed;
}

bool RemoveEntities(ProjectData& p, std::span<const std::string> ids) {
    bool removed = false;
    for (const auto& id : TopLevelOf(p, ids)) removed = RemoveEntity(p, id) || removed;
    return removed;
}

SceneClip CopyEntities(const ProjectData& p, std::span<const std::string> ids) {
    SceneClip clip;
    const auto tops = TopLevelOf(p, ids);
    if (std::find(tops.begin(), tops.end(), kRobotId) != tops.end()) return clip;
    for (const auto& id : tops) clip.tops.push_back({id, ParentOf(p, id), *EntityFrame(p, id)});
    const auto copy = [&](const auto& from, auto& to) {
        for (const auto& e : from) {
            const auto top = std::find_if(tops.begin(), tops.end(), [&](const auto& id) { return IsWithin(p, e.id, id); });
            if (top == tops.end()) continue;
            to.push_back(e);
            if (e.id == *top) ParentRef(to.back()).clear();
        }
    };
    copy(p.containers, clip.items.containers);
    copy(p.triggers, clip.items.triggers);
    copy(p.obstacles, clip.items.obstacles);
    copy(p.parts, clip.items.parts);
    copy(p.engines, clip.items.engines);
    copy(p.sensors, clip.items.sensors);
    for (const auto& pin : p.blueprint.pins) {
        if (FindIn(clip.items.sensors, pin.source_id) != clip.items.sensors.end()) clip.signals.emplace_back(pin.source_id, pin.feature);
    }
    return clip;
}

bool CanPaste(const ProjectData& p, const SceneClip& clip, std::string_view parent) {
    if (clip.Empty() || (!parent.empty() && !FindNode(p, parent).transform)) return false;
    const bool to_robot = InRobot(p, parent), on_part = OwningPart(p, parent) != nullptr;
    return std::all_of(clip.tops.begin(), clip.tops.end(), [&](const auto& top) {
        const EntityKind kind = FindEntity(clip.items, top.id)->kind;
        if (!CanHold(p, kind, parent)) return false;
        if (!to_robot || kind >= EntityKind::Engine) return true;
        for (const auto& t : clip.items.triggers) if (IsWithin(clip.items, t.id, top.id)) return false;
        if (on_part) return true;
        const auto mounts = MountsWithin(clip.items, top.id);
        return std::all_of(mounts.begin(), mounts.end(), [&](const auto& m) { return OwningPart(clip.items, m) != nullptr; });
    });
}

std::vector<std::string> PasteEntities(ProjectData& p, const SceneClip& clip, std::string_view parent, std::string_view before) {
    if (!CanPaste(p, clip, parent)) return {};
    return Insert(p, clip, std::vector<PastePlace>(clip.tops.size(), {std::string(parent), std::string(before)}));
}

std::vector<std::string> DuplicateEntities(ProjectData& p, std::span<const std::string> ids) {
    const SceneClip clip = CopyEntities(p, ids);
    std::vector<PastePlace> places;
    for (const auto& top : clip.tops) places.push_back({top.parent, NextSibling(p, top.id)});
    return Insert(p, clip, places);
}

std::string GroupEntities(ProjectData& p, std::span<const std::string> ids) {
    const auto tops = TopLevelOf(p, ids);
    if (tops.empty() || std::find(tops.begin(), tops.end(), kRobotId) != tops.end()) return {};
    const bool in_robot = InRobot(p, tops.front());
    const auto* part = OwningPart(p, ParentOf(p, tops.front()));
    std::string parent = ParentOf(p, tops.front());
    for (const auto& id : tops) {
        const std::string above = ParentOf(p, id);
        if (InRobot(p, id) != in_robot || (in_robot && OwningPart(p, above) != part)) return {};
        while (!parent.empty() && !IsWithin(p, above, parent)) parent = ParentOf(p, parent);
    }
    std::string first = tops.front();
    while (ParentOf(p, first) != parent) first = ParentOf(p, first);

    // It stands in the middle of what it holds, so it also turns around that.
    std::optional<Box> box;
    for (const auto& id : tops) {
        const Vec3 pos = EntityFrame(p, id)->pos;
        const Box b = BoundsOf(p, id).value_or(Box{pos, pos});
        if (!box) box = b;
        for (size_t i = 0; i < 3; ++i) {
            box->lo[i] = std::min(box->lo[i], b.lo[i]);
            box->hi[i] = std::max(box->hi[i], b.hi[i]);
        }
    }
    const ProjectData old = p;
    const std::string group = AddContainer(p, parent);
    SetSiblings(p, group, parent, SiblingsWith(p, group, parent, first));
    SetEntityFrame(p, group, {FrameOf(p, parent).rot, (box->lo + box->hi) * 0.5f});
    if (MoveEntities(p, tops, group)) return group;
    p = old;
    return {};
}

std::optional<std::vector<std::string>> UngroupEntities(ProjectData& p, std::span<const std::string> ids) {
    const ProjectData old = p;
    std::optional<std::vector<std::string>> freed;
    for (const auto& id : TopLevelOf(p, ids)) {
        if (FindEntity(p, id)->kind != EntityKind::Container) continue;
        const auto inside = ChildrenOf(p, id);
        if (!inside.empty() && !MoveEntities(p, inside, ParentOf(p, id), id)) {
            p = old;
            return std::nullopt;
        }
        RemoveEntity(p, id);
        if (!freed) freed.emplace();
        freed->insert(freed->end(), inside.begin(), inside.end());
    }
    return freed;
}

}  // namespace boron::core
