#include "studio/panels/content_browser.h"

#include "core/scene_ops.h"
#include "core/text.h"
#include "studio/model_import.h"
#include "studio/view/mounts.h"

#include <map>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <span>
#include <utility>

namespace boron::studio {

namespace fs = std::filesystem;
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

constexpr const char* kRoot = "Content";
constexpr const char* kImported = "Content/Imported";

struct BuiltinAsset {
    const char* name;
    const char* type;       // the key of its text
    const char* folder;
    AssetIcon icon;
    ImVec4 color;
    EntityKind entity;
    int sub;
    const char* menu_name;  // the key of its text
};

template <typename E>
constexpr int Sub(E e) { return static_cast<int>(e); }

const std::array<BuiltinAsset, 17> kAssets = {{
    {"Cylinder_Proxy", "entity.environment", "Content/Environment", AssetIcon::Cylinder, tokens::Success, EntityKind::Obstacle, Sub(ProxyShape::Cylinder), "shape.cylinder"},
    {"Box_Proxy", "entity.environment", "Content/Environment", AssetIcon::Box, tokens::Success, EntityKind::Obstacle, Sub(ProxyShape::Box), "shape.box"},
    {"Rock_Proxy", "entity.environment", "Content/Environment", AssetIcon::Sphere, tokens::Success, EntityKind::Obstacle, Sub(ProxyShape::Sphere), "asset.rock"},
    {"Spawn_Point_A", "entity.trigger", "Content/Triggers", AssetIcon::Spawn, tokens::NodeInputsPin, EntityKind::Trigger, Sub(TriggerKind::SpawnPoint), "trigger.spawn"},
    {"Goal_Zone_B", "entity.trigger", "Content/Triggers", AssetIcon::Goal, tokens::Success, EntityKind::Trigger, Sub(TriggerKind::GoalZone), "trigger.goal"},
    {"Kill_Zone", "entity.trigger", "Content/Triggers", AssetIcon::Kill, tokens::Danger, EntityKind::Trigger, Sub(TriggerKind::KillZone), "trigger.kill"},
    {"Container", "entity.container", kRoot, AssetIcon::Container, tokens::TextPrimary, EntityKind::Container, 0, "entity.container"},
    {"Thruster_Engine", "entity.engine", "Content/Engines", AssetIcon::Thruster, tokens::NodeEnginePin, EntityKind::Engine, Sub(EngineKind::Thruster), "kind.thruster.name"},
    {"Hinge_Engine", "entity.engine", "Content/Engines", AssetIcon::Hinge, tokens::NodeEnginePin, EntityKind::Engine, Sub(EngineKind::Hinge), "kind.hinge.name"},
    {"Piston_Engine", "entity.engine", "Content/Engines", AssetIcon::Piston, tokens::NodeEnginePin, EntityKind::Engine, Sub(EngineKind::Piston), "kind.piston.name"},
    {"RayFan_LiDAR", "entity.sensor", "Content/Sensors", AssetIcon::RayFan, tokens::NodeInputsPin, EntityKind::Sensor, Sub(SensorKind::RayFan), "asset.ray_fan"},
    {"Cone_Sonar", "entity.sensor", "Content/Sensors", AssetIcon::Sonar, tokens::NodeInputsPin, EntityKind::Sensor, Sub(SensorKind::ConeSonar), "asset.sonar"},
    {"Doppler_Radar", "entity.sensor", "Content/Sensors", AssetIcon::Radar, tokens::NodeInputsPin, EntityKind::Sensor, Sub(SensorKind::DopplerRadar), "asset.radar"},
    {"Altimeter", "entity.sensor", "Content/Sensors", AssetIcon::Altimeter, tokens::NodeInputsPin, EntityKind::Sensor, Sub(SensorKind::Altimeter), "kind.altimeter.name"},
    {"Robot", "entity.robot", kRoot, AssetIcon::Robot, tokens::AccentHover, EntityKind::Robot, 0, "entity.robot"},
    {"Depth_Grid", "entity.sensor", "Content/Sensors", AssetIcon::DepthGrid, tokens::NodeInputsPin, EntityKind::Sensor, Sub(SensorKind::DepthGrid), "kind.depth_grid.name"},
    {"Object_Tracker", "entity.sensor", "Content/Sensors", AssetIcon::Tracker, tokens::NodeInputsPin, EntityKind::Sensor, Sub(SensorKind::ObjectTracker), "kind.tracker.name"},
}};

const std::array<const char*, 10>& Types() {
    static const std::array<const char*, 10> kTypes = {
        Word("content.all_types"), Word("field.mesh"), Word("entity.robot"), Word("entity.container"), Word("entity.engine"), Word("entity.sensor"),
        Word("entity.trigger"), Word("entity.environment"), Word("entity.blueprint"), Word("entity.checkpoint")};
    return kTypes;
}

const std::vector<ContentFolder>& FixedFolders() {
    static const std::vector<ContentFolder> kFolders = {
        {kRoot, tokens::TextSecondary},
        {kImported, tokens::Accent},
        {"Content/Engines", tokens::NodeEnginePin},
        {"Content/Sensors", tokens::NodeInputsPin},
        {"Content/Triggers", tokens::Success},
        {"Content/Environment", tokens::NodeActPin},
        {"Content/Blueprints", tokens::NodeCustomPin},
        {"Content/Checkpoints", tokens::Warning},
    };
    return kFolders;
}

bool Inside(const std::string& path, const std::string& folder) {
    return path == folder || (path.size() > folder.size() && path.starts_with(folder) && path[folder.size()] == '/');
}

// The paths stay the same in every language. Only the names of the fixed folders are texts; the others are the user's.
std::string FolderText(const std::string& path) {
    static const std::map<std::string, std::string_view> kNames = {
        {kRoot, "content.folder.root"}, {kImported, "content.folder.imported"}, {"Content/Engines", "entity.engines"}, {"Content/Sensors", "entity.sensors"},
        {"Content/Triggers", "entity.triggers"}, {"Content/Environment", "entity.environment"}, {"Content/Blueprints", "content.folder.blueprints"},
        {"Content/Checkpoints", "content.folder.checkpoints"}};
    const auto it = kNames.find(path);
    return it != kNames.end() ? Word(it->second) : path.substr(path.rfind('/') + 1);
}

std::string FolderPathText(const std::string& path) {
    std::string out;
    for (size_t slash = path.find('/');; slash = path.find('/', slash + 1)) {
        out += (out.empty() ? "" : "/") + FolderText(path.substr(0, slash));
        if (slash == std::string::npos) return out;
    }
}

std::string Lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::string SizeText(int64_t bytes) {
    char buf[32];
    if (bytes < 1024) std::snprintf(buf, sizeof(buf), "%d B", static_cast<int>(bytes));
    else if (bytes < 1024 * 1024) std::snprintf(buf, sizeof(buf), "%.0f KB", static_cast<double>(bytes) / 1024);
    else std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024 * 1024));
    return buf;
}

std::string DateText(int64_t when) {
    const auto parts = [](std::time_t t) {
        const std::tm* tm = std::localtime(&t);
        return tm ? *tm : std::tm{};
    };
    const std::time_t now = std::time(nullptr);
    const std::tm d = parts(static_cast<std::time_t>(when)), today = parts(now), yesterday = parts(now - 24 * 3600);
    const auto same_day = [&](const std::tm& o) { return d.tm_year == o.tm_year && d.tm_yday == o.tm_yday; };
    if (same_day(today)) return Word("content.today");
    if (same_day(yesterday)) return Word("time.yesterday");
    char buf[32];
    std::strftime(buf, sizeof(buf), d.tm_year == today.tm_year ? "%b %d" : "%b %d, %Y", &d);
    return buf;
}

void FillFileInfo(ContentItem& item, const fs::path& path) {
    std::error_code ec;
    if (const auto n = fs::file_size(path, ec); !ec) item.bytes = static_cast<int64_t>(n);
    item.size_text = SizeText(item.bytes);
    item.modified_text = "";
    if (const auto t = fs::last_write_time(path, ec); !ec) {
        using namespace std::chrono;
        // file_clock has its own epoch, so go through "how long ago".
        const auto ago = duration_cast<seconds>(fs::file_time_type::clock::now() - t);
        item.modified = duration_cast<seconds>(system_clock::now().time_since_epoch() - ago).count();
        item.modified_text = DateText(item.modified);
    }
}

const char* EmptyText(const std::string& folder, bool searching) {
    if (searching) return Word("content.nothing_matches");
    if (Inside(folder, kImported)) return Word("content.no_models");
    if (Inside(folder, "Content/Checkpoints")) return Word("content.no_checkpoints");
    return Word("content.empty");
}

const char* OpenHint(ContentItem::Opens opens) {
    switch (opens) {
        case ContentItem::Opens::Place: return Word("content.hint.place");
        case ContentItem::Opens::Terrain: return Word("content.hint.terrain");
        case ContentItem::Opens::Blueprint: return Word("content.hint.blueprint");
        case ContentItem::Opens::Checkpoint: break;
    }
    return Word("content.hint.checkpoint");
}

// Why a built-in asset cannot be added right now, or nullptr.
const char* Blocked(const core::ProjectData& p, int builtin) {
    if (builtin < 0) return nullptr;
    const EntityKind kind = kAssets[static_cast<size_t>(builtin)].entity;
    if (kind == EntityKind::Robot && p.has_robot) return Word("content.blocked.robot");
    if (kind != EntityKind::Engine && kind != EntityKind::Sensor) return nullptr;
    if (!p.has_robot) return Word("content.blocked.no_robot");
    return p.parts.empty() ? Word("content.blocked.no_parts") : nullptr;
}

}  // namespace

AssetIcon EntityIcon(EntityKind kind, int sub) {
    if (kind == EntityKind::Obstacle && sub == Sub(ProxyShape::Capsule)) sub = Sub(ProxyShape::Cylinder);
    const auto it = std::find_if(kAssets.begin(), kAssets.end(), [&](const auto& a) { return a.entity == kind && a.sub == sub; });
    return it == kAssets.end() ? AssetIcon::Box : it->icon;
}

EntityKind AssetKind(const AssetDrop& asset) {
    const bool builtin = asset.kind >= 0 && asset.kind < static_cast<int>(kAssets.size());
    return builtin ? kAssets[static_cast<size_t>(asset.kind)].entity : EntityKind::Obstacle;
}

// Where a double-click puts it.
static std::string ParentFor(const Editor& ed, EntityKind kind) {
    if (kind == EntityKind::Robot) return {};
    // An engine goes on the object that was just added; everything else goes beside that object.
    const std::string& target = kind >= EntityKind::Engine ? ed.selected : ed.AddTarget(kind == EntityKind::Container);
    return core::ParentForNew(ed.project, kind, target);
}

void AddAsset(Editor& ed, const AssetDrop& asset) { PlaceAsset(ed, asset, {ParentFor(ed, AssetKind(asset)), {}, {}}); }

void AddMenuItems(Editor& ed) {
    const auto all = [&](EntityKind kind) {
        for (int i = 0; i < static_cast<int>(kAssets.size()); ++i) {
            const BuiltinAsset& a = kAssets[static_cast<size_t>(i)];
            if (a.entity == kind && MenuItem(Word(a.menu_name), {.disabled = Blocked(ed.project, i) != nullptr})) AddAsset(ed, {i, {}});
        }
    };
    SubMenu(Word("entity.object"), [&] { all(EntityKind::Obstacle); });
    all(EntityKind::Container);
    all(EntityKind::Robot);
    SubMenu(Word("entity.trigger"), [&] { all(EntityKind::Trigger); });
    // On something outside the robot they would end up elsewhere.
    const bool no_mounts = ed.project.parts.empty() || (core::FindEntity(ed.project, ed.selected) && !core::InRobot(ed.project, ed.selected));
    SubMenu(Word("entity.engine"), [&] { all(EntityKind::Engine); }, no_mounts);
    SubMenu(Word("entity.sensor"), [&] { all(EntityKind::Sensor); }, no_mounts);
}

void DropAssetInView(Editor& ed, const AssetDrop& asset, const core::Vec3& ground_pos) {
    const EntityKind kind = AssetKind(asset);
    std::string parent = ParentFor(ed, kind);
    if (kind < EntityKind::Engine) {
        const auto ref = core::FindEntity(ed.project, ed.AddTarget(kind == EntityKind::Container));
        if (!ref || (ref->kind != EntityKind::Robot && ref->kind != EntityKind::Container)) parent.clear();
    }
    PlaceAsset(ed, asset, {parent, {}, ground_pos});
}

void PlaceAsset(Editor& ed, const AssetDrop& asset, const AssetPlace& place) {
    auto& p = ed.project;
    if (asset.kind == -1) {
        ed.pending_model = asset.glb;
        ed.pending_place = place;
        return;
    }
    if (asset.kind < 0 || asset.kind >= static_cast<int>(kAssets.size())) return;
    const BuiltinAsset& a = kAssets[static_cast<size_t>(asset.kind)];
    if (const char* why = Blocked(p, asset.kind)) {
        ed.toast.Show(why, 5.0f);
        return;
    }
    if (!core::CanHold(p, a.entity, place.parent)) return;
    const core::Vec3 at = ed.StartPoint(place);
    std::string id;
    switch (a.entity) {
        case EntityKind::Robot: ed.Select(core::AddRobot(p, at)); break;
        case EntityKind::Container:
            id = core::AddContainer(p, "");
            core::SetEntityFrame(p, id, {core::Rigid{}.rot, at});
            ed.Place(id, place);
            break;
        case EntityKind::Obstacle:
            id = core::AddObstacle(p, static_cast<ProxyShape>(a.sub), at);
            ed.Place(id, place);
            break;
        case EntityKind::Trigger:
            id = core::AddTrigger(p, static_cast<TriggerKind>(a.sub), at + core::Vec3{0, 0, 1});
            core::MoveEntity(p, id, place.parent, place.before);
            break;
        case EntityKind::Part: return;
        case EntityKind::Engine:
        case EntityKind::Sensor:
            id = a.entity == EntityKind::Engine ? core::AddEngine(p, static_cast<EngineKind>(a.sub), place.parent)
                                                : core::AddSensor(p, static_cast<SensorKind>(a.sub), place.parent);
            if (a.entity == EntityKind::Sensor) StartOnSurface(p, id);  // in the middle of the part it would only see that
            if (!place.before.empty()) core::MoveEntity(p, id, place.parent, place.before);
            break;
    }
    if (!id.empty()) {
        // After an engine, the next object still goes where the objects were going.
        const bool mount = a.entity >= EntityKind::Engine;
        ed.SelectAdded(id, mount ? std::string(ed.AddTarget()) : place.parent, a.entity == EntityKind::Container);
    }
    ed.Changed();
}

ContentBrowser::ContentBrowser() { Refresh({}); }

void ContentBrowser::Refresh(const core::ProjectData& p) {
    folders_ = FixedFolders();
    items_.clear();
    for (size_t i = 0; i < kAssets.size(); ++i) {
        const BuiltinAsset& a = kAssets[i];
        ContentItem item{.name = a.name, .type = Word(a.type), .folder = a.folder, .icon = a.icon, .color = a.color};
        item.builtin = static_cast<int>(i);
        items_.push_back(std::move(item));
    }
    if (!p.project_dir.empty()) {
        const fs::path root(p.project_dir);
        const auto add_file = [&](const std::string& rel, const char* type, std::string folder, AssetIcon icon,
                                  const ImVec4& color, ContentItem::Opens opens) {
            ContentItem item{.name = fs::path(rel).filename().string(), .type = type, .folder = std::move(folder), .icon = icon, .color = color, .opens = opens};
            item.file = rel;
            FillFileInfo(item, root / rel);
            items_.push_back(std::move(item));
        };
        for (const std::string& rel : ListModels(p.project_dir)) {  // "assets/props/tree.glb"
            // Folders inside assets/ show up as folders under Imported.
            std::string folder = kImported;
            for (const fs::path& part : fs::path(rel).parent_path().lexically_relative("assets")) {
                if (part == ".") continue;
                folder += "/" + part.string();
                if (!Find(folder)) folders_.push_back({folder, tokens::Accent});
            }
            add_file(rel, Word("field.mesh"), folder, AssetIcon::Mesh, tokens::Accent, ContentItem::Opens::Place);
        }
        std::error_code ec;
        for (fs::recursive_directory_iterator it(root / "checkpoints", ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code fec;
            if (it->is_regular_file(fec) && it->path().extension() == ".pt") {
                add_file(it->path().lexically_relative(root).generic_string(), Word("entity.checkpoint"), "Content/Checkpoints",
                         AssetIcon::Checkpoint, tokens::Warning, ContentItem::Opens::Checkpoint);
                items_.back().name = it->path().lexically_relative(root / "checkpoints").generic_string();
            }
        }
        add_file("terrain.bin", Word("entity.environment"), "Content/Environment", AssetIcon::Terrain, tokens::Success, ContentItem::Opens::Terrain);
        items_.back().name = "Terrain_Heightfield";
        add_file("project.json", Word("entity.blueprint"), "Content/Blueprints", AssetIcon::Blueprint, tokens::NodeCustomPin, ContentItem::Opens::Blueprint);
        items_.back().name = "Policy_Blueprint";
        items_.back().bytes = 0;
        items_.back().size_text = Say("count.nodes", {{"count", p.blueprint.nodes.size()}});
    }
    if (!Find(folder_)) Show(kRoot);  // its folder was removed on disk
}

const ContentFolder* ContentBrowser::Find(const std::string& path) const {
    const auto it = std::find_if(folders_.begin(), folders_.end(), [&](const auto& f) { return f.path == path; });
    return it == folders_.end() ? nullptr : &*it;
}

int ContentBrowser::CountIn(const std::string& folder) const {
    return static_cast<int>(std::count_if(items_.begin(), items_.end(), [&](const auto& i) { return Inside(i.folder, folder); }));
}

void ContentBrowser::Show(const std::string& folder) {
    if (folder != folder_) selected_.clear();
    folder_ = folder;
    if (folder != kRoot) recursive = false;
    // Make sure the tree shows it.
    std::erase_if(collapsed_, [&](const std::string& c) { return c != folder && Inside(folder, c); });
}

void ContentBrowser::Open(const std::string& folder) {
    if (!Find(folder)) return;
    if (history_[history_at_] != folder) {
        history_.resize(history_at_ + 1);
        history_.push_back(folder);
        history_at_ = history_.size() - 1;
    }
    Show(folder);
}

void ContentBrowser::Back() {
    while (history_at_ > 0) {
        if (Find(history_[--history_at_])) return Show(history_[history_at_]);
    }
}

void ContentBrowser::Forward() {
    while (history_at_ + 1 < history_.size()) {
        if (Find(history_[++history_at_])) return Show(history_[history_at_]);
    }
}

void ContentBrowser::Up() {
    if (const ContentFolder* f = Find(folder_); f && !f->Parent().empty()) Open(f->Parent());
}

void ContentBrowser::Reveal(std::string_view file) {
    const auto it = std::find_if(items_.begin(), items_.end(), [&](const auto& i) { return i.file == file; });
    if (it == items_.end()) return;
    const std::string folder = it->folder, key = it->Key();
    SetSearch("");
    type_ = 0;
    Open(folder);
    selected_ = key;
}

void ContentBrowser::SetSearch(std::string_view text) {
    const size_t n = std::min(text.size(), sizeof(search_) - 1);
    std::memcpy(search_, text.data(), n);
    search_[n] = '\0';
}

void ContentBrowser::SetTypeFilter(std::string_view type) {
    type_ = 0;
    for (size_t i = 1; i < Types().size(); ++i) {
        if (type == Types()[i]) type_ = static_cast<int>(i);
    }
}

std::vector<ContentFolder> ContentBrowser::VisibleFolders() const {
    std::vector<ContentFolder> out;
    if (type_ != 0) return out;
    const std::string q = Lower(search_);
    for (const auto& f : folders_) {
        const bool here = q.empty() ? f.Parent() == folder_ : f.path != folder_ && Inside(f.path, folder_);
        if (here && Lower(f.Name()).find(q) != std::string::npos) out.push_back(f);
    }
    return out;
}

std::vector<ContentItem> ContentBrowser::VisibleItems() const {
    const std::string q = Lower(search_);
    const bool deep = recursive || !q.empty() || type_ != 0;
    std::vector<ContentItem> out;
    for (const auto& i : items_) {
        if (!(deep ? Inside(i.folder, folder_) : i.folder == folder_)) continue;
        if (type_ != 0 && i.type != Types()[static_cast<size_t>(type_)]) continue;
        if (Lower(i.name).find(q) == std::string::npos && Lower(i.type).find(q) == std::string::npos) continue;
        out.push_back(i);
    }
    const auto before = [&](const ContentItem& a, const ContentItem& b) {
        switch (sort_by_) {
            case SortBy::Type: if (a.type != b.type) return a.type < b.type; break;
            case SortBy::Folder: if (a.folder != b.folder) return a.folder < b.folder; break;
            case SortBy::Size: if (a.bytes != b.bytes) return a.bytes < b.bytes; break;
            case SortBy::Modified: if (a.modified != b.modified) return a.modified < b.modified; break;
            case SortBy::Name: break;
        }
        const std::string la = Lower(a.name), lb = Lower(b.name);
        return la != lb ? la < lb : a.Key() < b.Key();
    };
    std::sort(out.begin(), out.end(), [&](const auto& a, const auto& b) { return ascending_ ? before(a, b) : before(b, a); });
    return out;
}

void ContentBrowser::ItemInput(Editor& ed, const ContentItem& item) {
    // On press, not release: the release that ends a double-click must not take the keys back.
    if (ImGui::IsItemClicked()) {
        selected_ = item.Key();
        key_focus_ = true;
    }
    AssetDrop drop;
    drop.kind = item.builtin;
    const bool placeable = item.opens == ContentItem::Opens::Place && item.file.size() < sizeof(drop.glb);
    if (placeable) std::memcpy(drop.glb, item.file.c_str(), item.file.size() + 1);

    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        selected_ = item.Key();
        switch (item.opens) {
            case ContentItem::Opens::Place:
                if (placeable) AddAsset(ed, drop);
                break;
            case ContentItem::Opens::Terrain: ed.Select(kSelectTerrain); break;
            case ContentItem::Opens::Blueprint: ed.view = WorkspaceView::Blueprint; break;
            case ContentItem::Opens::Checkpoint: ed.toast.Show(OpenHint(item.opens)); break;
        }
        key_focus_ = false;  // what was added is the scene selection now
    }
    const char* blocked = Blocked(ed.project, item.builtin);
    if (placeable && !blocked && ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload(kAssetPayload, &drop, sizeof(drop));
        ImGui::TextUnformatted(item.name.c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginItemTooltip()) {
        ImGui::TextUnformatted(item.name.c_str());
        if (placeable && !blocked) {
            const std::string parent = ParentFor(ed, AssetKind(drop));
            const auto ref = core::FindEntity(ed.project, parent);
            ImGui::TextUnformatted((ref ? Say("content.add_under", {{"name", core::EntityName(ed.project, *ref)}}) : Say("content.add_to_scene")).c_str());
        }
        ImGui::TextUnformatted(blocked ? blocked : OpenHint(item.opens));
        ImGui::EndTooltip();
    }
}

void ContentBrowser::FolderInput(const ContentFolder& folder) {
    if (ImGui::IsItemClicked()) {
        selected_ = folder.path;
        key_focus_ = true;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) open_next_ = folder.path;
}

void ContentBrowser::RenderHeader(Editor& ed, const std::function<void()>& on_import) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    PanelHeader(Word("view.content"), "");
    const ImVec2 end = ImGui::GetCursorScreenPos();
    const float h = MeasureText(TextVariant::Control, "A").y + 6;
    const float y = std::floor(p.y + (tokens::PanelHeaderHeight - h) * 0.5f);

    ImGui::SetCursorScreenPos(ImVec2(p.x + 9 + MeasureText(TextVariant::Control, Word("view.content")).x + 8, y));
    if (Button(Word("content.import"), {.variant = ButtonVariant::Primary, .size = ButtonSize::Sm, .tooltip = Word("content.import_tip")}) && on_import) on_import();
    ImGui::SameLine(0, tokens::SpaceSm);
    if (Button(Word("content.save_all"), {.size = ButtonSize::Sm})) ed.Save();

    const float grid_w = MeasureText(TextVariant::Control, Word("content.grid")).x + 16, list_w = MeasureText(TextVariant::Control, Word("content.list")).x + 16;
    const auto variant = [](bool on) { return on ? ButtonVariant::Primary : ButtonVariant::Secondary; };
    ImGui::SetCursorScreenPos(ImVec2(p.x + w - grid_w - list_w - 12, y));
    if (Button(Word("content.grid"), {.variant = variant(!list_view), .size = ButtonSize::Sm})) list_view = false;
    ImGui::SameLine(0, tokens::SpaceXs);
    if (Button(Word("content.list"), {.variant = variant(list_view), .size = ButtonSize::Sm})) list_view = true;
    ImGui::SetCursorScreenPos(end);
}

void ContentBrowser::RenderTree(const std::string& parent, int depth) {
    for (const auto& f : folders_) {
        if (f.Parent() != parent) continue;
        const bool has_children = std::any_of(folders_.begin(), folders_.end(), [&](const auto& c) { return c.Parent() == f.path; });
        const auto closed = std::find(collapsed_.begin(), collapsed_.end(), f.path);
        const bool open = closed == collapsed_.end();
        const FolderArrow arrow = !has_children ? FolderArrow::None : open ? FolderArrow::Open : FolderArrow::Closed;
        bool toggled = false;
        if (FolderTreeRow(f.path.c_str(), FolderText(f.path), depth, f.color, CountIn(f.path), arrow, f.path == folder_, &toggled)) {
            open_next_ = f.path;
        }
        if (toggled) {
            if (open) collapsed_.push_back(f.path);
            else collapsed_.erase(closed);
        }
        if (has_children && open) RenderTree(f.path, depth + 1);
    }
}

void ContentBrowser::RenderToolbar() {
    constexpr float kH = 24.0f, kGap = 5.0f;
    const BarArea bar = DrawBar(tokens::ContentToolbarHeight);
    ImGui::SetCursorScreenPos(ImVec2(bar.min.x + tokens::SpaceMd, bar.CenterY(kH)));
    const auto nav = [&](const char* glyph, bool enabled, const char* tip) {
        const bool hit = Button(glyph, {.disabled = !enabled, .width = kH, .height = kH, .tooltip = tip});
        ImGui::SameLine(0, kGap);
        return hit;
    };
    if (nav("<", history_at_ > 0, Word("content.back"))) Back();
    if (nav(">", history_at_ + 1 < history_.size(), Word("content.forward"))) Forward();
    if (nav("^", folder_ != kRoot, Word("content.up"))) Up();

    // On a narrow window the path keeps only its last part, then search and filter shrink.
    std::vector<std::string> parts, paths;
    for (size_t at = 0; at != std::string::npos;) {
        const size_t slash = folder_.find('/', at);
        paths.push_back(folder_.substr(0, slash));
        parts.push_back(FolderText(paths.back()));
        at = slash == std::string::npos ? slash : slash + 1;
    }
    float path_w = 14;
    for (const auto& s : parts) path_w += MeasureText(TextVariant::MonoValue, s).x + 16;
    const float rec_w = MeasureText(TextVariant::Control, Word("content.recursive")).x + 16;
    const float right = bar.Right() - tokens::SpaceMd;
    const bool narrow = ImGui::GetCursorScreenPos().x + path_w + rec_w + 250 + kGap * 3 > right;
    const size_t shown = narrow ? 1 : parts.size();
    const int crumb = Breadcrumbs("##crumbs", std::span(parts).last(shown), kH);
    if (crumb >= 0) Open(paths[parts.size() - shown + static_cast<size_t>(crumb)]);
    ImGui::SameLine(0, kGap);
    if (Button(Word("content.recursive"), {.variant = recursive ? ButtonVariant::Primary : ButtonVariant::Secondary, .size = ButtonSize::Sm,
                             .height = kH, .tooltip = Word("content.recursive_tip")})) {
        recursive = !recursive;
    }
    ImGui::SameLine(0, kGap);

    const float left = ImGui::GetCursorScreenPos().x;
    const float room = right - left - kGap;
    const float filter_w = narrow ? std::clamp(room * 0.5f, 50.0f, 112.0f) : 112.0f;
    const float search_w = std::clamp(room - filter_w, 50.0f, 136.0f);
    ImGui::SetCursorScreenPos(ImVec2(std::max(left, right - filter_w - kGap - search_w), bar.CenterY(ImGui::GetFrameHeight())));
    SearchInput("##search", Word("content.search"), search_, sizeof(search_), search_w);
    ImGui::SameLine(0, kGap);
    ImGui::PushFont(ResolveFont(TextVariant::MonoValue));
    ImGui::SetNextItemWidth(filter_w);
    ImGui::Combo("##type", &type_, Types().data(), static_cast<int>(Types().size()), static_cast<int>(Types().size()));
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(bar.Below());
}

void ContentBrowser::RenderGrid(Editor& ed) {
    constexpr float kGap = 7.0f;
    const auto folders = VisibleFolders();
    const auto items = VisibleItems();
    const float w = ImGui::GetContentRegionAvail().x;
    const int columns = std::max(1, static_cast<int>((w + kGap) / (tokens::AssetTileMinWidth + kGap)));
    const ImVec2 size(std::floor((w - kGap * static_cast<float>(columns - 1)) / static_cast<float>(columns)), tokens::AssetTileHeight);
    int n = 0;
    const auto next = [&] {
        if (n++ % columns != 0) ImGui::SameLine(0, kGap);
    };
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(kGap, kGap));
    for (const auto& f : folders) {
        next();
        const std::string label = Say("content.folder_count", {{"count", CountIn(f.path)}});
        AssetTile(f.path.c_str(), AssetIcon::Folder, f.color, FolderText(f.path), label, selected_ == f.path, size);
        FolderInput(f);
    }
    for (const auto& i : items) {
        next();
        const std::string key = i.Key();
        AssetTile(key.c_str(), i.icon, i.color, i.name, i.type, selected_ == key, size, Blocked(ed.project, i.builtin) != nullptr);
        ItemInput(ed, i);
    }
    ImGui::PopStyleVar();
}

void ContentBrowser::RenderList(Editor& ed) {
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, tokens::BgPanel);
    ImGui::PushStyleColor(ImGuiCol_TableBorderLight, tokens::CodeCurrentLine);
    ImGui::PushStyleColor(ImGuiCol_Header, tokens::TreeSelectedBg);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, tokens::BgHover);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, tokens::BgHover);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(tokens::SpaceMd, tokens::SpaceXs));
    ImGui::PushFont(ResolveFont(TextVariant::MonoValue));
    if (ImGui::BeginTable("##list", 5, ImGuiTableFlags_ScrollY | ImGuiTableFlags_Sortable | ImGuiTableFlags_BordersInnerH |
                                           ImGuiTableFlags_Resizable | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn(Word("field.name"), ImGuiTableColumnFlags_DefaultSort, 2.2f);
        ImGui::TableSetupColumn(Word("content.type"), 0, 1.0f);
        ImGui::TableSetupColumn(Word("field.folder"), 0, 1.7f);
        ImGui::TableSetupColumn(Word("content.size"), 0, 0.9f);
        ImGui::TableSetupColumn(Word("content.modified"), 0, 1.0f);
        if (ImGuiTableSortSpecs* s = ImGui::TableGetSortSpecs(); s && s->SpecsDirty && s->SpecsCount > 0) {
            SetSort(static_cast<SortBy>(s->Specs[0].ColumnIndex), s->Specs[0].SortDirection != ImGuiSortDirection_Descending);
            s->SpecsDirty = false;
        }
        ImGui::TableHeadersRow();

        const auto row = [&](const std::string& key, const ImVec4& color, const std::string& name, bool dimmed = false) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::Selectable(("##" + key).c_str(), selected_ == key,
                              ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick);
            const float mid = std::floor(at.y + ImGui::GetTextLineHeight() * 0.5f);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(ImVec2(at.x, mid - 4), ImVec2(at.x + 8, mid + 4), ToImU32(dimmed ? tokens::TextDisabled : color), 1.0f);
            dl->AddText(ImVec2(at.x + 14, at.y), ToImU32(dimmed ? tokens::TextDisabled : tokens::TextPrimary), name.c_str());
        };
        const auto cell = [](const std::string& text) {
            ImGui::TableNextColumn();
            ImGui::PushStyleColor(ImGuiCol_Text, tokens::TextSecondary);
            ImGui::TextUnformatted(text.c_str());
            ImGui::PopStyleColor();
        };
        for (const auto& f : VisibleFolders()) {
            row(f.path, f.color, FolderText(f.path));
            FolderInput(f);
            cell(Word("field.folder"));
            cell(f.Parent().empty() ? "" : FolderPathText(f.Parent()));
            const int count = CountIn(f.path);
            cell(Say("count.items", {{"count", count}}));
            cell("");
        }
        for (const auto& i : VisibleItems()) {
            row(i.Key(), i.color, i.name, Blocked(ed.project, i.builtin) != nullptr);
            ItemInput(ed, i);
            cell(i.type);
            cell(FolderPathText(i.folder));
            cell(i.size_text);
            cell(i.modified_text);
        }
        ImGui::EndTable();
    }
    ImGui::PopFont();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(5);
}

void ContentBrowser::Render(Editor& ed, const std::function<void()>& on_import) {
    if (ImGui::GetTime() >= next_refresh_) {  // picks up files added or removed outside the app
        next_refresh_ = ImGui::GetTime() + 2.0;
        Refresh(ed.project);
    }
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) key_focus_ = false;

    RenderHeader(ed, on_import);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(tokens::SpaceXs, tokens::SpaceXs));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgInset);
    ImGui::BeginChild("##tree", ImVec2(tokens::ContentTreeWidth, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    RenderTree("", 0);
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();

    ImGui::SameLine(0, 1);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgVoid);
    ImGui::BeginChild("##right", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    RenderToolbar();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(tokens::SpaceMd, tokens::SpaceMd));
    // Keyed by folder and view, so each one starts scrolled to the top.
    ImGui::BeginChild((folder_ + (list_view ? "##list" : "##grid")).c_str(), ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    if (VisibleFolders().empty() && VisibleItems().empty()) {
        Text(TextVariant::Label, TextTone::Secondary, EmptyText(folder_, search_[0] != '\0' || type_ != 0));
    } else if (list_view) {
        RenderList(ed);
    } else {
        RenderGrid(ed);
    }
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::PopStyleColor();

    if (!open_next_.empty()) Open(std::exchange(open_next_, {}));
}

}  // namespace boron::studio
