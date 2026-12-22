# UI / UX & Design System Specification: `Autobot Lab`

> **Authoritative Visual Reference (`docs/design/studio-ui-project.html`):**
> The single-file interactive prototype **[`docs/design/studio-ui-project.html`](../docs/design/studio-ui-project.html)** is the **source of truth** for visual chrome, exact `#HEX` color tokens, typography weights/sizes, UE4 Slate button bevels, reusable UI components, and all 7 screen layouts.
> **Engineering Rule:** No screen/window panel may scatter raw colors, ad-hoc font pushes, or one-off widget styling. All UI screens MUST be composed strictly out of the tested reusable design system in `studio/ui/` (`tokens.h`, `typography.h`, `theme.h`, `components.h`).

> **Design files were split:** `docs/design/autobot_lab_product_ui.html` is the product's screens and `docs/design/autobot_lab_component_library_design_system.html` is the component library. Line numbers and `studio-ui-project.html` references below are from the earlier single file, except where a new file is named.

---

## 1. Master Section Map to `docs/design/studio-ui-project.html`

| Subsystem / Screen | HTML Reference Lines | Key CSS / DOM Selectors | C++ Implementation Target |
| :--- | :--- | :--- | :--- |
| **CSS Design Tokens (`:root`)** | `lines 8–59`, `2312–2389` | `:root`, `TOKENS` array, `#frame-tokens` | `studio/ui/tokens.h` (`tests/test_tokens.cpp`) |
| **UE4 Slate Buttons & Bevel Chrome** | `lines 82–154`, `1631–1647` | `.btn`, `.btn-primary/success/warning/danger/toggle-on`, `body.ue4-bevel`, `.tool-btn` | `studio/ui/components.h` (`ui::Button`, `ui::ToolButton`) |
| **App Shell (`#menu-bar` & `#status-bar`)** | `lines 233–338`, `1036–1068`, `1659–1671` | `#app-shell`, `#menu-bar`, `.mode-pills`, `.hw-readout`, `#status-bar` | `studio/ui/components.h` (`ui::ModePills`, `ui::HwReadoutPill`, `ui::StatusBar`) + `studio/main.cpp` |
| **Panels, Cards, Rows, Inputs & Chips** | `lines 339–444` | `.panel`, `.panel-hdr`, `.card-box`, `.card-title`, `.row`, `.lbl`, `.val`, `.input`, `.chip-*` | `studio/ui/components.h` (`ui::PanelHeader`, `ui::CardBox`, `ui::PropertySlider*`, `ui::Chip`) |
| **Frame 1: Project Hub** | `lines 445–531`, `1073–1198` | `#frame-hub`, `.hub-sidebar`, `.hub-nav`, `.filter-bar`, `.proj-grid`, `.proj-card`, `.proj-dashed`, `.tpl-grid` | `studio/panels/welcome_panel.h` |
| **Frame 2: Edit Mode** | `lines 532–632`, `1200–1297` | `#frame-edit`, `.hierarchy`, `.tree-row`, `.vp-hud`, `.float-tools`, `.asset-strip`, `.inspector`, `.mask-row` | `studio/panels/hierarchy_panel.h`, `viewport.h`, `inspector_panel.h` |
| **Frame 3: Preview Mode** | `lines 633–634`, `1299–1365` | `#frame-preview`, `.mini-bp`, `#plot-preview`, `#radar-preview` | `studio/viewport.h`, `inspector_panel.h` |
| **Frame 4: Blueprint & Code Modal** | `lines 635–728`, `905–988`, `1367–1464`, `1673–1702` | `#frame-blueprint`, `.bp-bar`, `.bp-canvas`, `.bp-group`, `.bp-node`, `.pin-row`, `#code-modal`, `.banner-err/.banner-ok` | `studio/panels/blueprint_panel.h` |
| **Frame 5: Train Mode & Scrubber** | `lines 729–790`, `1466–1555`, `2278–2310` | `#frame-train`, `.train-banner`, `.train-left`, `.headless-cover`, `.scrubber`, `.scrub-track`, `.train-right` | `studio/panels/training_panel.h`, `settings_panel.h` |
| **Frame 6: Package, Export & Reuse** | `lines 791–862`, `1557–1615` | `#frame-export`, `.modal-card`, `.tree-box`, `.exp-grid`, `.reuse-item` | `studio/serializer.h`, `brain_exporter.py` |
| **Frame 7: Design Tokens & Gallery** | `lines 863–904`, `1617–1655`, `2312–2389` | `#frame-tokens`, `.swatch-grid`, `.btn-gallery`, `#toast` (`lines 990–1008`) | `studio/ui/tokens.h`, `studio/ui/components.h` |

---

## 2. Design Tokens Specification (`studio/ui/tokens.h`)

Matches `docs/design/studio-ui-project.html` (`lines 8–59` and Frame 7 `TOKENS` table `lines 2313–2336`) verbatim:

### A. Color Palette
* **UI Chrome (`lines 9–20`, `2314–2319`):**
  * `BgProto`: `#0D1014` | `BgVoid` (Void / Base): `#13161B` | `BgPanel` (Panel Surface): `#1B1F27`
  * `BgViewport` (Viewport Clear): `#202630` | `BgElevated` (Elevated Frame): `#232933` | `BgHover` (Hover Fill): `#2F3744`
  * `Border` (Hairline): `#323A47` | `BorderHover`: `#465062` | `GridMinor`: `#262C36` | `GridMajor`: `#384150`
  * `TextPrimary`: `#E6EAF0` | `TextSecondary`: `#8E98A8` | `TextDisabled`: `#586272`
* **Modes & Status (`lines 22–27`, `2320–2323`):**
  * `Accent` (Primary / Edit Mode): `#3B8EEA` | `AccentHover`: `#55A2F6` | `AccentPressed`: `#2872C6`
  * `Success` (Preview Mode / Positive Reward): `#2EC486`
  * `Warning` (Train Mode / Live Watch): `#F0A830`
  * `Danger` (Error / Crash / Kill Zone): `#E55353`
* **Blueprint Node Categories (`lines 35–46`, `2324–2328`):**
  * *Inputs:* Header `#1F7A8C`, Pin `#38B6CC`
  * *Core Layers:* Header `#2E5FA8`, Pin `#5C93E8`
  * *Activations:* Header `#2D7D5B`, Pin `#52C290`
  * *Custom Python:* Header `#7A4BB8`, Pin `#B082F0`
  * *Engine Outputs:* Header `#B85A2B`, Pin `#EB824B`
  * *Groups:* Trainable fill `rgba(59, 142, 234, 0.08)` (`1px solid #3B8EEA`), Frozen fill `rgba(92, 118, 141, 0.14)` (`1px dashed #5C768D`, frozen node header `#46596B`)
* **Viewport Overlays & Telemetry (`lines 29–33`, `2329–2331`):**
  * `ForceVectors`: `#F5B942` | `WindStreak`: `rgba(138, 200, 255, 0.40)` | `SensorRay`: `rgba(56, 182, 204, 0.35)` | `ValueLoss`: `#A675E8` | `RadarRecede`: `#65B4F0`
* **Code Editor Syntax (`lines 48–55`, `930–931`, `2332–2335`):**
  * `CodeGutter`: `#101318` | `CodeCurrentLine`: `#1E242E` | `CodeKeywords`: `#C792EA` | `CodeBuiltins`: `#5CCFE6`
  * `CodeStrings`: `#7BD88F` | `CodeNumbers`: `#F78C6C` | `CodeComments`: `#677385` | `CodeErrorFill`: `rgba(229, 83, 83, 0.25)`

### B. Typography Scale & Weights (`studio/ui/typography.h`, `lines 56–75`)
* **Font Stacks:**
  * Sans (`--font-sans`): `"Segoe UI"`, `Inter`, `-apple-system` / `SFNS`, fallback system sans.
  * Mono (`--font-mono`): `"JetBrains Mono"`, `"Cascadia Code"`, `Menlo`, `Consolas`, fallback mono.
* **Standard Text Variants:**
  * `Body` (`12px`, weight `400`, sans) — default UI body copy.
  * `Control` (`11px`, weight `600` default `--btn-weight`, sans, `0 1px 0 rgba(0,0,0,0.45)` text shadow on dark buttons) — buttons, mode pills, panel headers (`.panel-hdr`).
  * `Label` (`11px`, weight `400`, sans, `TextSecondary`) — inspector property `.lbl`, subtitles.
  * `TreeItem` (`11.5px`, weight `400`, sans) — hierarchy `.tree-row` and toast copy.
  * `CardTitle` (`10px`, weight `700`, sans, uppercase, `+0.55px` letter-spacing, `TextSecondary`) — `.card-title`, `.tok-sec h3`, `.asset-item .a-type`.
  * `HeadingSm` (`12.5px`, weight `600`–`700`, sans) — `.proj-name`, `.modal-hdr`, `.app-title`.
  * `HeadingLg` (`16px`, weight `700`, sans) — `.hub-title`, top-level section headers.
  * `MonoChip` (`10px`, weight `600`, mono) — `.chip`, `.pin-row`, `.wt-btn`.
  * `MonoValue` (`10.5px`–`11px`, weight `400`, mono) — `.val`, `.input`, `#status-bar`, `.hw-readout`, `.scrub-readout`.
  * `MonoCode` (`12px`, weight `400`, mono, `1.55` line height) — `#code-modal` Python editor.

### C. UE4 Slate Chrome & Geometry Metrics (`lines 82–154`, `242–825`)
* **Radii:** `2px` (slider track/thumb, `.t-dot`), `3px` (`.btn`, `.input`, `.chip`, `.card-box`, `.hud-pill`), `4px` (`.mode-pills`, `.proj-card`, `.float-tools`, `.bp-node`), `5px` (`.modal-card`), `6px` (`.bp-group`).
* **UE4 Bevel Mode (`ue4_bevel = true` by default, `lines 122–153`):**
  * Top-to-bottom subtle sheen (`rgba(255,255,255,0.08)` $\rightarrow$ `rgba(0,0,0,0.14)`), `1px` top inner highlight (`rgba(255,255,255,0.10)`), `1px` active downward press shift (`translateY(1px)`), primary blue vertical gradient (`#4B9BF2` $\rightarrow$ `#2F7BD3`, border `#205B9E`), warning/train amber gradient (`#F6B94E` $\rightarrow$ `#D9921D`, border `#A46B0F`, dark `#13161B` text with no shadow).
* **Canonical Bar & Panel Dimensions:**
  * `#menu-bar`: `36px` H | `#status-bar`: `24px` H | `.panel-hdr`: `27px` H | `.modal-hdr`: `35px` H | `.train-banner`: `30px` H | `.bp-bar`: `36px` H
  * `.hub-sidebar`: `220px` W | `.hierarchy`: `225px` W | `.inspector`: `290px` W | `.train-left`: `258px` W | `.train-right`: `292px` W
  * `.cb-dock`: `220px` H (`.cb-tree`: `168px` W, `.cb-tile`: `112+ x 90`) | `.mini-bp`: `148px` H | `.scrubber`: `142px` H (`.scrub-track`: `24px` H) | `.tool-btn`: `28x26`.

---

## 3. Reusable Web-Style UI Component Library (`studio/ui/components.h`)

All Studio views assemble exclusively from these tested building blocks:

1. **Buttons & Tool Controls:**
   * `ui::Button(label, ButtonOptions)` — Variants: `Secondary` (default dark), `Primary` (blue), `Success` (green), `Warning` (amber), `Danger` (red), `ToggleOn` (translucent accent), `Ghost`; sizes: `Md` (`5px 10px`), `Sm` (`3px 8px`), `FullWidth`; respects `disabled` (`0.45` opacity) and `ue4_bevel`.
   * `ui::ToolButton(id, glyph, active, tooltip)` — `28x26` floating viewport tool button (`lines 588–600`).
2. **Mode Switchers, Filter Bars & Bitmasks:**
   * `ui::ModePills(&active_mode)` — Center `#menu-bar` segmented `EDIT` / `PREVIEW` / `TRAIN` pill (`lines 272–295`).
   * `ui::FilterPills(id, labels, &selected_idx)` — Segmented `.filter-bar` (`All | Local | Imported`, `lines 480–482`).
   * `ui::GeomGroupMaskRow(id, &mask_bits, bit_count)` — 5-button `.mask-row` (`0..4`) with teal `.on` state (`lines 621–631, 1268–1274`).
3. **Chips & Readout Pills:**
   * `ui::Chip(text, ChipTone)` — `Neutral`, `Blue`, `Teal`, `Green`, `Amber`, `Red`, `Purple`, `Orange` (`lines 425–443`).
   * `ui::HwReadoutPill(text)` & `ui::HudPill(id, children_fn)` — Top-right `#hw-readout` (`lines 296–306`) and floating viewport `.hud-pill` (`lines 564–575`).
4. **Panels, Cards, Dashed Action Tiles & Modals:**
   * `ui::PanelHeader(title, right_subtitle, right_chip)` — `27px` `.panel-hdr` (`lines 347–360`).
   * `ui::CardBox(id, uppercase_title, children_fn)` — `#13161B` `.card-box` with `10px` uppercase `.card-title` (`lines 363–380`).
   * `ui::DashedCard(id, size, icon, icon_col, title, subtitle)` — `.proj-dashed` dashed border card (`lines 507–518, 1178–1188`).
   * `ui::ModalCard(id, title, &open, width, body_fn, footer_fn)` — `.modal-card` (`lines 799–829, 1559–1614, 1674–1702`).
5. **Inspector Property Rows & Inputs:**
   * `ui::PropertySliderFloat` / `ui::PropertySliderInt` — 3-column `.row` (`.lbl` + slim `4px` slider with `11x11` accent thumb + right-aligned mono `.val`, `lines 381–423`).
   * `ui::PropertyInputText`, `ui::PropertySelect`, `ui::PropertyValue` — Mono `.input`/`select`/read-only `.row` controls (`lines 392–404, 1482–1488`).
6. **Navigation, Hierarchy, Assets, Blueprint & Scrubber Primitives:**
   * `ui::HubNavItem(label, active)` — `.hub-nav` with `3px` left accent bar (`lines 455–473`).
   * `ui::TreeRow(id, label, indent_level, dot_color, selected)` — `.tree-row` with `8x8` colored `.t-dot` and `2px` active left bar (`lines 537–552`).
   * `ui::AssetTile(id, icon, color, name, type, selected)`, `ui::FolderTreeRow(...)`, `ui::Breadcrumbs(...)` — `.cb-tile`, `.cb-tree-item`, `.cb-crumbs` (`autobot_lab_product_ui.html`, "CONTENT BROWSER").
   * `ui::BlueprintPinDot(pin_color, is_error)` & `ui::ValidationBanner(is_ok, message)` — `9x9` `.pin-dot` (`line 714`) and `.banner-err` / `.banner-ok` (`lines 969–988`).
   * `ui::TrainLockBanner(...)`, `ui::ScrubberTrack(...)`, `ui::StatusBar(...)`, and `ui::ToastOverlay(...)` (`lines 323–337, 731–789, 990–1008`).

---

## 4. Screen Workflows, Precision Rigging & Blueprint Feature Catalog

### A. Seven Canonical Screens (`docs/design/studio-ui-project.html`)
1. **Frame 1 — Project Hub (`lines 1073–1198`):** 3-column recent project thumbnail cards (`All | Local | Imported` filter + search), dashed `+ Create New Project from Template` and `Import .alab Project` tiles, and 3-column `Starter Templates` (`Aerial RC Flight`, `Ground Rover Maze`, `Blank 1-Scene Project`).
2. **Frame 2 — Edit Mode (`lines 1200–1297`):** Left `Hierarchy` (`Environment`, `Terrain`, `Spawn Point A`, `Goal Zone B`, `Kill Zone`, `Obstacles/Trees`, `Robot` parts/actuators/sensors), center 3D Viewport with top `.vp-hud` + left vertical `.float-tools` (`Move`, `Rotate`, `Scale`, `Raise`, `Lower`, `Smooth`, `Place Tree`, `Trigger Volume`) + bottom `Content Browser` (folder tree, breadcrumbs, search, type filter, Grid/List; double-click or drag to add; `studio/panels/content_browser.h`), and right `Inspector` (context properties + `GeomGroup Mask` + `Terrain Brush` + `Environment Fields`).
   * **Precision Rigging Extensions:** Triangle surface/edge/vertex snapping, Planar/Radial **Mirror Symmetry** (`Wing_L` $\leftrightarrow$ `Wing_R`), and toggleable CoM / Thrust Line-of-Action / Aero Lift HUD overlays.
3. **Frame 3 — Preview Mode (`lines 1299–1365`):** Real-time 1-fork `500 Hz` MuJoCo physics preview (`Pause` / `Reset`), bottom clickable `Blueprint Preview` strip, and live Inspector `ImPlot` telemetry + `2D Polar Radar Scope`.
4. **Frame 4 — Blueprint & Code (`lines 1367–1464`, `#code-modal` `lines 1673–1702`):** `+ Add Node`, `Auto-Layout`, `Validate Graph`, `Compile to PyTorch`, validation status chip (`Graph Valid` / `N Shape Errors`), zoom controls (`- / 100% / + / Fit`), `24px`/`120px` dual grid, trainable/frozen Group Boxes (`Navigation Core [TRAINABLE]`, `Wing Stabilizer [FROZEN]`), category-colored nodes (`Inputs`, `Core Layers`, `Activations`, `Custom`, `Engine Outputs`), red shape-mismatch wire badges (`[64] vs [128]`), and double-click one-way Python `#code-modal` with inline error-line highlighting.
5. **Frame 5 — Train Mode (`lines 1466–1555`):** Top amber lock banner (`Scene Editing Locked During Training · N Forks (N-1 Headless + 1 Live Watch) | 500 Hz` with `Pause`, `Stop`, `Live Watch: ON/OFF`), left `Reward & RL Settings` (Instance count, Physics/Brain Hz, PPO/SAC hyperparameters, Reward Tuner sliders, `Open Reward Script`), center viewport (with `Headless Mode Active` cover when Live Watch is off) + bottom `Trajectory Scrubber` (`Best Episode` vs. `Worst Crash` gradient track, `Step- / Play / Step+ / Loop`, frame telemetry readout), and right `Telemetry` (`Mean Reward & Episode Length`, `Action Distribution & Losses`, `2D Polar Radar Scope`).
6. **Frame 6 — Package, Export & Reuse (`lines 1557–1615`):** Self-contained folder tree summary, portable `.alab` & MuJoCo `.mjz` export, standalone Brain export (`.py` + `.pt` + `.onnx` + `io_manifest.json`), and cross-project `Import Environment` / `Import Robot Rig`.
7. **Frame 7 — Design Tokens & Gallery (`lines 1617–1655`):** Built-in live reference gallery of UE4 Slate buttons, bevel/weight toggles, and clickable `#HEX` color swatches.

### B. Physical Feature Pin Catalog (Left Side of Blueprint)
Dragging a robot part, sensor, or trigger onto the Blueprint canvas exposes body-frame physical pins:
* **Kinematics & IMU:** `Local Linear Vel [3]`, `Angular Vel (Gyro) [3]`, `Local Accel (IMU) [3]`, `Gravity Dir (Local) [3]`, `Altitude [2]`.
* **Aerodynamics:** `Local Airflow [3]`, `Angle of Attack (α) [1]`, `Sideslip (β) [1]`, `Dynamic Pressure (q) [1]`.
* **Joints, Actuators & Contacts:** `Joint Pos [1]`, `Joint Vel [1]`, `Actuator Current Force [1]`, `In Contact [1]`, `Contact Normal Force [1]`.
* **Navigation & Sensors:** `Goal Dir (Local) [3]`, `Goal Dist [1]`, `RayFan [nray]`, `Sonar [1]`, `Doppler Radar [nray, 2]`, `Altimeter [1]`.
* **Built-In Robotics Layers:** `RunningNorm` (online observation normalizer), `HistoryStack(k)` (frame-stack memory), `Linear`, `LayerNorm`, `Dropout`, `GRU/LSTM`, `Tanh`, `SiLU`, `ReLU`, `GELU`, `Sigmoid`, `Concat`, `Split`, `Add`, `Multiply`, and `Custom` one-way Python modules.
