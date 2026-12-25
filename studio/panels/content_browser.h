#pragma once

#include "core/scene_ops.h"
#include "studio/editor.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace boron::studio {

struct AssetDrop {
    int kind = 0;           // index into the built-in asset list, or -1 for a project model
    char glb[512] = {};     // path relative to the project, when kind == -1
};
inline constexpr const char* kAssetPayload = "BORON_ASSET";

// Adds an asset under what is selected in the hierarchy. For a double-click.
void AddAsset(Editor& ed, const AssetDrop& asset);
// The same for every built-in asset, as entries of a menu.
void AddMenuItems(Editor& ed);
// Adds an asset dropped at a point in the 3D view. It joins the robot or a container when that is what
// is selected, else it goes to the environment.
void DropAssetInView(Editor& ed, const AssetDrop& asset, const core::Vec3& ground_pos);
// Adds an asset at an exact place. Models first ask for their units. The place must be able to hold it.
void PlaceAsset(Editor& ed, const AssetDrop& asset, const AssetPlace& place);
// The icon of an entity of this kind. `sub` is its shape or its own kind, as a number.
ui::AssetIcon EntityIcon(core::EntityKind kind, int sub = 0);
core::EntityKind AssetKind(const AssetDrop& asset);

struct ContentFolder {
    std::string path;  // "Content/Sensors"
    ImVec4 color;

    std::string Name() const { return path.substr(path.rfind('/') + 1); }
    std::string Parent() const { return path.find('/') == std::string::npos ? "" : path.substr(0, path.rfind('/')); }
};

struct ContentItem {
    enum class Opens : uint8_t { Place, Terrain, Blueprint, Checkpoint };

    std::string name;
    std::string type;
    std::string folder;
    ui::AssetIcon icon;
    ImVec4 color;
    Opens opens = Opens::Place;
    int builtin = -1;        // index into the built-in asset list, or -1
    std::string file;        // project-relative path, empty for built-ins
    std::string size_text = "Default";
    std::string modified_text = "Built-in";
    int64_t bytes = 0;
    int64_t modified = 0;    // seconds since 1970, 0 for built-ins

    std::string Key() const { return folder + "/" + name; }
};

// The folder-based asset panel under the 3D view (`#cb-dock` in boron_product_ui.html).
class ContentBrowser {
public:
    enum class SortBy : int { Name, Type, Folder, Size, Modified };

    ContentBrowser();

    // Re-reads the project's own files. Built-in assets are always listed.
    void Refresh(const core::ProjectData& p);

    void Render(Editor& ed, const std::function<void()>& on_import);

    void Open(const std::string& folder);
    void Back();
    void Forward();
    void Up();
    // Opens the folder holding a project file and selects it.
    void Reveal(std::string_view file);

    const std::string& Folder() const noexcept { return folder_; }
    const std::string& Selected() const noexcept { return selected_; }
    const std::vector<ContentFolder>& Folders() const noexcept { return folders_; }
    int CountIn(const std::string& folder) const;

    // What the content area shows, after folder, search, type filter and sorting. Searching or
    // filtering also looks inside subfolders.
    std::vector<ContentFolder> VisibleFolders() const;
    std::vector<ContentItem> VisibleItems() const;

    void SetSearch(std::string_view text);
    void SetTypeFilter(std::string_view type);  // "" = all
    void SetSort(SortBy by, bool ascending) { sort_by_ = by; ascending_ = ascending; }

    // True while a tile here is what the user last clicked, so Delete must not reach the scene.
    bool HasKeyFocus() const noexcept { return key_focus_; }

    bool recursive = false;
    bool list_view = false;

private:
    void Show(const std::string& folder);
    void RenderHeader(Editor& ed, const std::function<void()>& on_import);
    void RenderTree(const std::string& parent, int depth);
    void RenderToolbar();
    void RenderGrid(Editor& ed);
    void RenderList(Editor& ed);
    void ItemInput(Editor& ed, const ContentItem& item);
    void FolderInput(const ContentFolder& folder);
    const ContentFolder* Find(const std::string& path) const;

    std::vector<ContentFolder> folders_;
    std::vector<ContentItem> items_;
    std::vector<std::string> history_ = {"Content"};
    size_t history_at_ = 0;
    std::vector<std::string> collapsed_;
    std::string folder_ = "Content";
    std::string selected_;
    std::string open_next_;  // folder to open once this frame's items are drawn
    char search_[96] = {};
    int type_ = 0;
    SortBy sort_by_ = SortBy::Name;
    bool ascending_ = true;
    bool key_focus_ = false;
    double next_refresh_ = 0;
};

}  // namespace boron::studio
