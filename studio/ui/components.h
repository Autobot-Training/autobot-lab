#pragma once

#include "studio/ui/theme.h"
#include "studio/ui/tokens.h"
#include "studio/ui/typography.h"

#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace boron::studio::ui {

// ============================================================================
// 0. Brand Icon & Project Hub Cards (studio-ui-project.html lines 484-531, 1042-1047, 1102-1196)
// ============================================================================
void AppLogo(float size);

struct ProjectCardChip {
    std::string label;
    ChipTone tone = ChipTone::Neutral;
};

struct ProjectCardProps {
    std::string_view title;
    std::string_view description;
    std::string_view status_chip_text;
    ChipTone status_chip_tone = ChipTone::Neutral;
    std::span<const ProjectCardChip> meta_chips{};
    ProjectCardChip stamp{};  // in the bottom right corner, such as "Starter". Without a label there is none.
};

// One card for everything the hub lists: recent projects and starter templates. Always the same size.
inline constexpr ImVec2 kProjectCardSize{300.0f, 210.0f};
bool ProjectCard(const char* id, const ProjectCardProps& props);

// Items side by side that keep their size. One that no longer fits starts the next line, like `flex-wrap`
// on the web. For anything with a known width: call Next(width) right before drawing each item.
class WrapLayout {
public:
    explicit WrapLayout(float gap = tokens::SpaceLg);
    void Next(float width);

private:
    float gap_, left_, room_;
    float used_ = -1;  // of the current line, below 0 = nothing yet
};

// ============================================================================
// 1. Buttons & Viewport Tool Buttons (studio-ui-project.html lines 82-154, 588-601)
// ============================================================================
enum class ButtonVariant : uint8_t {
    Secondary = 0,  // .btn default dark (#232933)
    Primary,        // .btn-primary (#3B8EEA / UE4 blue bevel)
    Success,        // .btn-success (#1F7A56, border #2EC486)
    Warning,        // .btn-warning (#F0A830 / UE4 amber bevel, dark text)
    Danger,         // .btn-danger (#8F2C2C, border #E55353)
    ToggleOn,       // .btn-toggle-on (rgba(59,142,234,0.25), border #3B8EEA)
    Ghost,          // transparent chrome button (e.g. menu links, subtle tabs)
};

enum class ButtonSize : uint8_t {
    Md = 0,         // .btn (padding: 5px 10px)
    Sm,             // .btn-sm (padding: 3px 8px)
};

// Shortens long labels, such as names the user chose, with "...". The full text is then in the tooltip.
struct LabelLimit {
    size_t max_length = 0;             // in characters, 0 = any
    std::string_view keep_end = {};    // never cut off when the label ends with it, such as " Details"
};
std::string ShortLabel(std::string_view label, const LabelLimit& limit);

struct ButtonProps {
    ButtonVariant variant = ButtonVariant::Secondary;
    ButtonSize size = ButtonSize::Md;
    bool disabled = false;
    float width = 0.0f;         // 0 = hug text, <0 or >0 = explicit width
    float height = 0.0f;        // 0 = standard size height
    const char* tooltip = nullptr;
    LabelLimit limit = {};
};

bool Button(const char* label, const ButtonProps& props = {});
float ButtonWidth(const char* label, ButtonSize size = ButtonSize::Md);  // how wide it is by itself
bool PrimaryButton(const char* label, ButtonSize size = ButtonSize::Md, float width = 0.0f, bool disabled = false);
bool ToggleButton(const char* label, bool* active, ButtonSize size = ButtonSize::Md, bool disabled = false);
// `short_glyph` is a letter, or the name of an icon.
bool ToolButton(const char* id, const char* short_glyph, bool active, const char* tooltip = nullptr);
// Small buttons of the same width in rows. `active` is highlighted, -1 = none. Returns which one was clicked, or -1.
int ButtonGrid(const char* id, std::span<const char* const> labels, int columns, int active = -1);
// A title with an arrow that opens and closes what is below it. Closed at first; returns whether it is open.
bool Foldout(const char* id, std::string_view label);

// ============================================================================
// 2. Mode Pills, Segmented Filter Bars & GeomGroup Masks (lines 272-295, 480-483, 621-631)
// ============================================================================
enum class StudioMode : uint8_t {
    Edit = 0,
    Preview = 1,
    Train = 2,
};

bool ModePills(const char* id, StudioMode* active_mode);
bool FilterPills(const char* id, std::span<const std::string_view> labels, int* active_index, const LabelLimit& limit = {});
// Tabs on the top edge of a panel (.dock-tab-bar). Fills the width.
bool DockTabs(const char* id, std::span<const std::string_view> labels, int* active_index);
bool GeomGroupMaskRow(const char* id, uint32_t* mask_bits, int bit_count = 5, float total_width = 0.0f);

// ============================================================================
// 3. Semantic Chips, Readout Badges & Viewport HUD Pills (lines 296-306, 425-444, 564-575)
// ============================================================================
bool Chip(std::string_view label, ChipTone tone = ChipTone::Neutral, bool clickable = false);
ImVec2 ChipSize(std::string_view label);
void HwReadoutPill(std::string_view readout_text);
void HudPill(const char* id, const std::function<void()>& content);

// Controls side by side, each centered on the tallest one. Use it whenever a row mixes heights, such as
// buttons next to FilterPills.
void ControlRow(const char* id, std::initializer_list<std::function<void()>> controls, float gap = tokens::SpaceSm);

// ============================================================================
// 4. Panels, Card Boxes, Dashed Action Cards & Modals (lines 340-380, 507-519, 799-829)
// ============================================================================
void PanelHeader(
    std::string_view title,
    std::string_view right_mono_sub = "",
    std::optional<std::pair<std::string_view, ChipTone>> right_chip = std::nullopt);

void CardBox(
    const char* id,
    std::string_view uppercase_title,
    const std::function<void()>& body,
    const std::function<void()>& header_right = nullptr);

bool DashedActionCard(
    const char* id,
    ImVec2 size,
    std::string_view icon_text,
    const ImVec4& icon_color,
    std::string_view title,
    std::string_view subtitle);

void ModalCard(
    const char* modal_id,
    std::string_view title,
    bool* is_open,
    float width,
    const std::function<void()>& body,
    const std::function<void()>& footer = nullptr);

// A window that stays open while the user works in the rest of the studio. Dragged by its header, closed with
// x or Esc, always above the panels. The body fills it and scrolls by itself where it needs to.
// `raise` brings it to the front.
void FloatingWindow(const char* id, std::string_view title, bool* open, ImVec2 pos, ImVec2 size, bool raise, const std::function<void()>& body);

// Text that goes on in the next line where the panel ends.
void Paragraph(TextVariant variant, TextTone tone, std::string_view text);

// One line of at most `max_w` pixels, shortened with "..." and then with the full text as tooltip.
void ShortText(TextVariant variant, TextTone tone, std::string_view text, float max_w);

// Vertical space between two items. Pass a tokens::Space value.
void Gap(float height);

// The strip across the top of a panel or window: fill and bottom line, over the full width. Place the
// controls yourself with the returned area, then move the cursor to Below().
struct BarArea {
    ImVec2 min;
    float width = 0, height = 0;
    float Right() const noexcept { return min.x + width; }
    float CenterY(float item_height) const noexcept;  // top of an item centered in the bar
    ImVec2 Below() const noexcept { return ImVec2(min.x, min.y + height); }
};
BarArea DrawBar(float height, const ImVec4& fill = tokens::BgPanel);

// The logo at the left end of a top bar, with "v<version>" after it if one is given.
// Returns where it ends (x), so the caller can place the next control.
float AppBrand(const BarArea& bar, std::string_view version = {});

// ---- Menus. Fill all of them with MenuItem and ImGui::Separator. ----
struct MenuItemProps {
    const char* shortcut = nullptr;
    bool selected = false;
    bool disabled = false;
};
bool MenuItem(const char* label, const MenuItemProps& props = {});
// An entry that opens a menu of its own beside it.
void SubMenu(const char* label, const std::function<void()>& items, bool disabled = false);
// Contents of a popup opened with ImGui::OpenPopup(id).
void MenuPopup(const char* id, const std::function<void()>& items);
// Right-click menu of the item drawn just before.
void ContextMenu(const char* id, const std::function<void()>& items);
// A list to pick from, with a search field that is ready for typing. Use it inside MenuPopup. Up, Down
// and Enter work too. Returns the index of the picked item and closes the menu, or -1.
struct SearchMenuItem {
    std::string_view label;
    std::string_view group;               // items of a group stand together under its name
    std::string_view hint;                // what it does, also searched
};
struct SearchMenuState {
    char text[64] = "";
    int highlighted = 0;
};
int SearchMenu(const char* placeholder, std::span<const SearchMenuItem> items, SearchMenuState* state);
// Text next to the mouse, such as why something cannot be dropped here.
void Tooltip(const char* text);
// A small window with live contents below the item drawn just before, while the mouse is on that item or on the
// window. Unlike a tooltip it can hold buttons. Clicking the item closes it until the mouse comes back.
// `right` is the window's right edge.
void HoverCard(const char* id, float right, float width, const std::function<void()>& body);
// A button in the menu bar with its menu below. While one menu is open, hovering another switches to it,
// unless `can_switch` is false.
void MenuBarMenu(const char* label, const std::function<void()>& items, bool can_switch = true);

// ============================================================================
// 5. Inspector Property Rows & Form Inputs (lines 381-423, 1262-1294, 1482-1498)
// ============================================================================
// A number the user can type, with a slider next to it when `slider_min` < `slider_max`. The slider covers
// the usual values; typing allows everything from `min` to `max`. The value changes while typing and never
// leaves the limits. Only numbers can be typed or pasted.
struct NumberProps {
    double min = 0, max = 1;
    double slider_min = 0, slider_max = 0;
    std::string_view unit = {};           // shown in the field, and accepted after a pasted number
    bool scientific = false;              // also type numbers like 3e-4
};
bool PropertyNumber(const char* id, std::string_view label, float* value, const NumberProps& props);
bool PropertyNumber(const char* id, std::string_view label, int* value, const NumberProps& props);
bool PropertyNumber(const char* id, std::string_view label, uint32_t* value, const NumberProps& props);

// "0.25", "0,25", "3e-4" or "0.25 kg" when the unit is kg. Nothing for text that is not clearly one number.
std::optional<double> ParseNumber(std::string_view text, std::string_view unit = {});
// As short as possible, without an exponent: 0.0003, 20, 1.5.
std::string FormatNumber(double value);
// 5314 -> "5,314"
std::string GroupedNumber(int64_t n);

bool PropertyInputText(
    const char* id,
    std::string_view label,
    char* buffer,
    size_t buffer_size,
    float input_width = 80.0f);

bool PropertySelect(
    const char* id,
    std::string_view label,
    int* current_index,
    std::span<const char* const> options,
    float select_width = 96.0f);

// A small choice without a label, for tables. The chosen option is written in its own color.
struct ColorOption {
    std::string_view text;
    ImVec4 color;
    std::string_view chosen_text = {};  // shown instead of `text` once it is chosen
    bool faint = false;                 // chosen by us, not by the user
};
bool ColorSelect(const char* id, int* current_index, std::span<const ColorOption> options, float width);

// What takes the place of something else: its name and `detail`, an arrow, a list to choose from, and how well that
// fits, with the reason below the list, or in a tooltip of the status when it can wait. Rows of one list line up. The first option stands for no choice.
struct MatchRowProps {
    std::string_view name, detail;
    std::string_view status;
    std::string_view reason = {};
    std::string_view tip = {};
    ImVec4 color = tokens::Success;       // of the status and the reason
};
bool MatchRow(const char* id, const MatchRowProps& props, int* current_index, std::span<const std::string> options);
// Column titles above such rows.
void MatchHeader(std::string_view name, std::string_view choice);

void PropertyValue(
    std::string_view label,
    std::string_view mono_value,
    const ImVec4& value_color = tokens::TextPrimary);

// Puts a question mark behind the label of every PropertyNumber, Select, Value and Toggle in `rows` that
// `has` knows. `lit` is the label whose mark stays highlighted. Returns the label whose mark was clicked, or "".
struct RowHelp {
    std::function<bool(std::string_view label)> has;
    std::string_view lit = {};
};
std::string WithRowHelp(const RowHelp& help, const std::function<void()>& rows);

// Three drag fields under the label; double-click a field to type an exact value.
bool PropertyVec3(const char* id, std::string_view label, float* xyz, float speed = 0.01f, const char* fmt = "%.3f");

bool PropertyString(const char* id, std::string_view label, std::string* value, float input_width = 150.0f);

bool PropertyToggle(const char* id, std::string_view label, bool* value, const char* tooltip = nullptr);

// Text field without a label, for names and paths. A negative width leaves that much room on the right.
bool TextField(const char* id, const char* placeholder, char* buffer, size_t buffer_size, float width);

// Text to read and copy, such as code. Scrolls in both directions.
void CodeView(const char* id, const std::string& text, float height);

// One of several things to choose from, with a radio dot: title and value on the first line, `detail` below,
// a chip on the right. Returns true when it is clicked.
struct ChoiceRowProps {
    std::string_view title, value, detail, chip;
    ChipTone tone = ChipTone::Neutral;
    bool selected = false, disabled = false;
    const char* tooltip = nullptr;
};
bool ChoiceRow(const char* id, const ChoiceRowProps& props);

// Something with buttons: title and chip on the first line, `detail` below, `actions` on the right.
struct ActionRowProps {
    std::string_view title, detail, chip;
    ChipTone tone = ChipTone::Neutral;
};
void ActionRow(const char* id, const ActionRowProps& props, const std::function<void()>& actions);

bool SearchInput(
    const char* id,
    const char* placeholder,
    char* buffer,
    size_t buffer_size,
    float width = 185.0f);

// ============================================================================
// 6. Navigation, Hierarchy, Assets, Blueprint Chrome, Scrubber & Status/Toast
// ============================================================================
bool HubNavItem(const char* id, std::string_view label, bool active);

// Text field for renaming something in place. Set `*focus` to start typing with everything selected.
// Returns true once editing ends; Esc puts the original text back first.
bool InlineRename(const char* id, std::string* value, bool* focus, float width);

enum class FolderArrow : uint8_t { None, Closed, Open };

// One of the buttons at the right end of a hierarchy row. Off shows while the mouse is over the row, On always.
// Fixed looks on but cannot be clicked, for example because it comes from the row above.
enum class RowSwitch : uint8_t { None, Off, On, Fixed };

struct TreeRowProps {
    std::string_view label;
    int depth = 0;
    std::string_view icon;                // a name from assets/icons
    ImVec4 color = tokens::TextPrimary;   // of the icon
    bool selected = false;
    bool faded = false;
    FolderArrow arrow = FolderArrow::None;
    // Lines to the rows above. Bit n: the line below the icon of level n goes on past this row.
    uint64_t lines = 0;
    std::string_view warning;             // shows a warning icon, and this when the mouse is on it
    RowSwitch hidden = RowSwitch::None;   // the eye
    RowSwitch locked = RowSwitch::None;
    std::string_view hidden_tip, locked_tip;
};
enum class TreeRowClick : uint8_t { None, Row, Arrow, Hidden, Locked };

TreeRowClick HierarchyTreeRow(const char* id, const TreeRowProps& props);
float HierarchyLabelOffset(int indent_level);  // from the left edge of the row

// Line icons for the Content Browser and the Hierarchy (cbIconSvg in boron_product_ui.html).
enum class AssetIcon : uint8_t {
    Folder, Mesh, Thruster, Hinge, Piston, RayFan, Sonar, Radar, Altimeter, DepthGrid, Tracker,
    Spawn, Goal, Kill, Terrain, Cylinder, Sphere, Box, Blueprint, Checkpoint, Container, World, Robot,
};
// The file in assets/icons that stands for an asset type.
std::string_view AssetIconName(AssetIcon icon) noexcept;

// Thumbnail, colour stripe, name and type. Long names are shortened with "...". `dimmed` is for
// assets that cannot be added right now.
bool AssetTile(
    const char* id,
    AssetIcon icon,
    const ImVec4& color,
    std::string_view name,
    std::string_view type,
    bool selected = false,
    ImVec2 size = ImVec2(tokens::AssetTileMinWidth, tokens::AssetTileHeight),
    bool dimmed = false);

// One row of the folder tree. A click on the arrow sets `*arrow_clicked` instead of returning true.
bool FolderTreeRow(
    const char* id,
    std::string_view label,
    int depth,
    const ImVec4& color,
    int count,
    FolderArrow arrow,
    bool selected,
    bool* arrow_clicked = nullptr);

// Path pill. Returns the index of the clicked part, or -1.
int Breadcrumbs(const char* id, std::span<const std::string> parts, float height);

// Drag bar on the top edge of a bottom panel. Dragging up grows `*height`; a double-click restores
// `default_height`. Done is returned once per change, when the mouse is released.
enum class SplitterEvent : uint8_t { None, Dragging, Done };
SplitterEvent HorizontalSplitter(const char* id, float width, float* height, float min_height, float max_height, float default_height);

// A line of values over time, newest on the right, over the full width. The scale grows to fit and always
// includes `lowest` and `highest`. `capacity` is how many values fill the width.
struct LinePlotProps {
    float lowest = 0, highest = 1;
    size_t capacity = 250;
    std::string_view unit = {};
    ImVec4 color = tokens::Success;
    float height = tokens::PlotHeight;
};
void LinePlot(const char* id, std::span<const float> values, const LinePlotProps& props);

// A sensor's surroundings from above, centered in the available width. Ahead is up.
struct ScopePoint {
    float angle = 0;      // rad, positive to the left
    float distance = 1;   // 0 = here, 1 = the edge
    ImVec4 color = tokens::NodeInputsPin;
    bool hit = true;      // false draws only a faint ray
};
void PolarScope(const char* id, std::span<const ScopePoint> points, std::string_view range_label, float size = tokens::ScopeSize);

// What a DepthGrid sees, as a picture over the available width: near is bright, far is dark, nothing in range is empty.
// `values` are shares of the range, row by row from the top, each from the right to the left.
void DepthImage(const char* id, std::span<const float> values, size_t columns, std::string_view range_label);

void BlueprintPinDot(const ImVec4& pin_color, bool is_error = false);

// A network node: coloured header with a title and size, and one row per pin or line of text.
struct BlueprintNodeRow {
    std::string text;
    bool input = false, output = false;  // pin dots on the left and right edge
    bool problem = false;                // red text and dots
};
struct BlueprintNodeProps {
    std::string_view title;
    std::string_view size;                // right side of the header, such as "[64]"
    NodeCategory category = NodeCategory::CoreLayers;
    std::span<const BlueprintNodeRow> rows;
    bool header_output = false;           // pin dot at the right end of the header
    bool problem = false;                 // "!" mark on the corner and a red border
    bool frame = true;                    // false when the canvas draws the body and border
};
// `on_pin` is called for every pin with the rectangle that should react to the mouse. The header's pin
// has the row kNodeHeaderRow.
inline constexpr size_t kNodeHeaderRow = static_cast<size_t>(-1);
void BlueprintNode(const BlueprintNodeProps& props,
                   const std::function<void(size_t row, bool input, ImVec2 min, ImVec2 max)>& on_pin = nullptr);
enum class NoticeTone : uint8_t { Ok, Warning, Error };
// How much of something is done, 0 to 1. Fills the width.
void ProgressBar(float share);
// A message that stays until its reason is gone. Long ones wrap.
void Notice(NoticeTone tone, std::string_view message);
// The same with a way out: the whole box can be clicked, and `action` below the message says what that does.
bool NoticeButton(const char* id, NoticeTone tone, std::string_view message, std::string_view action);
void TrainLockBanner(std::string_view message, const std::function<void()>& right_actions = nullptr);

// Multi-stop reward gradient timeline track with draggable needle (lines 760-780, 1524-1526)
bool ScrubberTrack(
    const char* id,
    int* current_step,
    int max_steps,
    bool crash_mode = false);

// How far a recording has played, as a thin line over the full width. Click or drag it to go elsewhere.
bool PlaybackBar(const char* id, double* seconds, double total);

// Columns and rows for `count` equal views in `area`, so that each is as large as possible and none is left empty.
std::pair<size_t, size_t> GridFor(size_t count, ImVec2 area);

struct StatusBarRightItem {
    std::string_view key;
    std::string_view value;
    ImVec4 value_color = tokens::TextPrimary;
};

void StatusBar(
    std::span<const std::pair<std::string_view, std::string_view>> left_items,
    std::span<const StatusBarRightItem> right_items);

class ToastManager {
public:
    void Show(std::string message, float duration_sec = 2.2f);
    void Render(float dt_sec);
    bool IsVisible() const noexcept { return remaining_sec_ > 0.0f && !message_.empty(); }
    const std::string& CurrentMessage() const noexcept { return message_; }

private:
    std::string message_;
    float remaining_sec_ = 0.0f;
};

}  // namespace boron::studio::ui
