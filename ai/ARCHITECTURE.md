# Master Build Specification: Motor-Agnostic Robotics Studio (`Boron`)

## 1. System Overview & Tech Stack
A standalone, cross-platform (**Linux, macOS, Windows**) native C++20 desktop application that pairs an **Android Studio-style Project Hub** and a **distilled UE4-style 3D Robotics & Blueprint Editor** with a **native C++ headless multi-threaded MuJoCo physics core** and a crash-isolated **Python/PyTorch neural network training worker**. Designed from the ground up to run and train smoothly at 60 FPS UI on mid-range and low-end CPU laptops (zero dedicated GPU required).

| Layer | Technology | Role |
| :--- | :--- | :--- |
| **Build & Language** | C++20, CMake (`FetchContent` + prebuilt MuJoCo) | Core physics engine wrapper, shared-memory IPC, and native 60 FPS Studio UI |
| **Physics Engine** | **Native C++ `libmujoco` (4.2 prebuilt binaries)** *(NOT Python `mujoco`)* | Headless rigid-body/articulated dynamics, heightfields, `mjSpec` in-memory compilation, `mjsSite` off-center force/wrench application, native C++ aero/wind callbacks, thread-safe CPU raycasting (`mj_multiRay` / `mj_ray` with surface normals), and lock-free multi-threaded `mjData` forking |
| **Window, Dialogs & 3D RHI** | **SDL3 + `SDL_GPU` (Metal on macOS, Vulkan on Linux & Windows)** + GLM | Unified modern GPU backend (`imgui_impl_sdl3` + `imgui_impl_sdlgpu3`), native OS file/folder pickers, dynamic transfer-buffer terrain sculpting, offscreen viewport render target & engineering HUD overlays |
| **3D Asset Loader** | `tinygltf` + own `.stl` and `.obj` readers | Imports `.glb`, `.gltf`, `.obj` and `.stl` models. A `.gltf` or `.obj` is converted on import (`studio/model_convert.h`) to one `.glb` in `assets/`, with its data, colors and textures inside, so projects and `.brn` packages never depend on loose files; retains triangle data for precision surface/edge snapping |
| **Studio UI & Design System** | Dear ImGui (`docking`), Reusable `studio/ui/` Component System, ImGuizmo, ImPlot | Token-driven UE4 Slate components matching the design files in `docs/design/`, 3D gizmos, 60 FPS plots |
| **Icons** | Tabler Icons (SVG, MIT) + NanoSVG | SVG files in `assets/icons/`, built into the program by CMake and drawn into the ImGui font atlas at startup |
| **Testing Suite** | `doctest` + Headless Dear ImGui UI Harness (`ctest`) | Fast C++20 unit tests (`core`, `serializer`) + deterministic headless UI token, layout, style-stack & click interaction tests |
| **NN Blueprint & Code UI** | `imgui-node-editor` 0.10.0 (pinned commit of its `develop` branch) + `ImGuiColorTextEdit` | UE4-style visual NN wiring (drag-from-Outliner part nodes, pin splitting, zoom/pan, group boxes, pulsing wires) + embedded Python code editor |
| **Serialization & Export** | `nlohmann/json` + raw binary (`.bin`) + `miniz` + `stb_image_write` | Self-contained 1-scene project folders, viewport `thumbnail.png`, `.brn`/`.zip` archives, MuJoCo `.mjz`/`.xml`, and standalone Brain bundles (`.py` + `.pt` + `.onnx` + `io_manifest.json`) |
| **Trainer** | Background program `boron_trainer` per project + shared folder; a Python worker with PyTorch (CPU-first) that learns | Keeps training when the studio closes or crashes. Runs many robots in parallel, records episodes by robot ID, and takes commands through files. See `ai/CONTEXT.md` section 4 |

> **Companion Specifications & Authoritative Visual Reference:**
> * **`docs/design/boron_product_ui.html`** — **Authoritative product UI prototype**: every screen, menu, dialog and workflow.
> * **`docs/design/boron_component_library_design_system.html`** — **Authoritative component library**: design tokens, typography, UE4 Slate chrome and every reusable element. A build reference, not a page in the app. All Studio UI code MUST match both files via `studio/ui/`, except icons, which come from Tabler Icons.
> * See `ai/CONTEXT.md` for settled architectural decisions, rejected alternatives, physics/RL math, and implementation gotchas.
> * See `ai/UI_UX_SPEC.md` for the **design rules every screen must follow**, the detailed screen-by-screen mapping to the design files, reusable `studio/ui/` component architecture, precision rigging, and Blueprint pin catalog.

---

## 2. Project Directory Layout (Enforced Core / UI / Python Split)
`core/` must contain **zero** SDL3, `SDL_GPU`, Metal, Vulkan, or ImGui headers so the headless physics runner compiles standalone and links cleanly into both `studio` and the `py_bridge` Python extension module.

```text
/
├── CMakeLists.txt                # Targets: `boron_core`, `studio_ui`, `py_bridge` (planned), `boron_studio`, `boron_trainer`, `boron_tests`
├── docs/
│   └── design/
│       ├── boron_product_ui.html # Authoritative product UI: screens, menus, dialogs
│       └── boron_component_library_design_system.html # Authoritative design tokens & reusable elements
├── ai/
│   ├── ARCHITECTURE.md           # Master system & subsystem build specification (this file)
│   ├── CONTEXT.md                # Decision log, physics/RL formulas, IPC & threading design
│   ├── SAFETY.md                 # Limits and safeguards, and which of them are built
│   ├── TESTPAD.md                # Tests done by clicking through the real app, before bigger features
│   └── UI_UX_SPEC.md             # Screen-by-screen UI spec & `studio/ui/` component catalog mapped to docs/design/
├── core/                         # Pure C++20 + libmujoco (ZERO graphics/UI dependencies)
│   ├── scene_data.h              # Authoritative 1-scene structs (terrain, props, triggers, parts, aero, engines, sensors, blueprint, sim/train settings)
│   ├── scene_compiler.h          # Studio Scene -> MuJoCo mjSpec -> mjModel (mjsSite mounts, part CoM/inertia, geomgroup masks)
│   ├── air.h                     # Air density, gusts, lift and drag of wings, drag of everything else that moves
│   ├── placing.h                # Where engines and sensors point, putting them on a surface, and what an engine moves
│   ├── simulation.h              # One running copy of a scene: stepping, engine commands (saturation & lag), sensor readings via mj_multiRay
│   ├── way_map.h                 # WayMap: how far it is to the goal around fixed objects, for the Progress reward
│   ├── scoring.h                 # Judge: when an episode ends (goal, crash, time) and its points from the reward settings
│   ├── robot_pool.h              # Many robots of one scene at once, with IDs, episodes and recordings (threads: thread_pool.h, format: episode.h)
│   ├── training.h                # The background training: starting, finding, commanding and watching it, and its main loop
│   ├── brain.h                  # Trained brains of a project: find them, check whether they fit, let one decide
│   ├── text.h                   # What the app says: `Say()` and `Word()` read assets/text/en.json
│   ├── brain_connections.h      # Lets a brain drive another robot: what takes the place of what it learned with
│   ├── brain_export.h           # A trained brain as a folder that runs without Boron
│   ├── success_test.h           # 100 episodes with a brain, and how they ended
│   ├── touch_rules.h             # What touching the ground or an object does, for every part
│   ├── training_changes.h        # What changed since a training started, and whether its brain still fits
│   ├── progress.h                # Reads progress.csv while it grows, for the curves
│   ├── learner.h                 # Talks to trainer/learner.py over pipes, message by message
│   ├── training_check.h          # What speaks against a training on this computer: a list of small rules
│   ├── speed_test.h              # How fast this computer runs the user's scene, for several numbers of robots
│   ├── torch_code.h              # The blueprint as PyTorch code, and trying it in the user's Python
│   ├── python_env.h              # Finds the Pythons on the computer and says which can train
│   ├── own_python.h              # Boron's own Python with PyTorch: set up, find, remove
│   ├── process.h, device.h       # The only per-system code: running and detaching programs, file locks, priority; cores, memory, disk, battery
│   ├── disk_check.h              # Free disk space: is there room before writing, and the note when little is left
│   ├── project_files.h           # project.json + terrain.bin on disk (file_io.h: safe replacing)
│   └── py_bridge.cpp             # (planned) pybind11 module exposing zero-copy batched step(actions_batch) + state dict to Python
├── trainer/main.cpp              # `boron_trainer`: the background training program
├── trainer/learner.py            # The learning (PPO), built into the program and written into the training's folder
├── studio/                       # Native C++ Editor (SDL3 + SDL_GPU [Metal / Vulkan] + Dear ImGui)
│   ├── main.cpp                  # App shell (#menu-bar, mode pills, #workspace frames, #status-bar)
│   ├── play.h                    # `--play`: uses the app step by step with a hidden window, for ai/TESTPAD.md
│   ├── model_check.h             # Limits and warnings for imported 3D models
│   ├── watch.h                   # Plays the recordings of a training, several at once
│   ├── preview.h                 # Preview Mode's running copy: real-time clock, pause, slow motion, recorded values
│   ├── app_config.h              # Per-user persistent state (recent_projects.json, default projects dir, chosen Python)
│   ├── python_setup.h            # The Pythons found, the chosen one and its test; belongs to the computer, not a project
│   ├── ui/                       # Web-style Design System & Reusable Component Library (built BEFORE panel screens)
│   │   ├── tokens.h              # Exact #HEX color, spacing, radius, bevel & syntax tokens from docs/design/
│   │   ├── typography.h/.cpp     # Sans & Mono font scale, weights (400/500/600/700), shadowed text & key-value text helpers
│   │   ├── icons.h/.cpp          # Draws the Tabler SVG icons in `assets/icons/`
│   │   ├── theme.h/.cpp          # Applies tokens & UE4 Slate metrics to ImGuiStyle
│   │   └── components.h/.cpp     # Reusable widgets: UE4 Bevel Buttons, ModePills, FilterPills, Chips, CardBox, PanelHeader, PropertyRows, MaskRow, TreeRow, AssetTile, FolderTreeRow, Breadcrumbs, HorizontalSplitter, Modal, ScrubberTrack, Toast
│   ├── shaders/                  # Embedded header shaders (MSL for macOS Metal + SPIR-V bytecode for Linux/Win Vulkan)
│   ├── autosave.h                # Safety copy of unsaved changes, in Boron's own folder: two copies in turn, a lock per open project
│   ├── view/renderer.h           # SDL_GPU mesh, heightfield transfer-buffer updates, CoM/lift/thrust HUD, wind, flight trail, sensor rays/cones
│   ├── view/mounts.h            # Engines and sensors in the 3D view: size, surfaces under the mouse, what a sensor sees in Edit Mode, warnings
│   ├── view/viewport.h           # 3D camera, triangle surface/edge/vertex snapping, symmetry rigging, terrain brushes, ImGuizmo
│   ├── serializer.h              # Project folder I/O, thumbnail capture, binary heightfield, miniz .brn/.zip packaging
│   └── panels/                   # Composed strictly from `studio/ui/` reusable primitives
│       ├── welcome_panel.h       # Project Hub (`#screen-hub`): wrapping project cards, Local/Imported filter, dashed cards, Starter Templates
│       ├── hierarchy_panel.h     # `.hierarchy` scene tree: selecting several, search, drag, menus, eye and lock, warnings, and duplicate / paste / group on the selection
│       ├── scene_panels.h        # Edit Mode docks: `.inspector` property cards & GeomGroup mask, Settings (instances, Physics/Brain Hz, trainer, Reward Tuner)
│       ├── content_browser.h     # `#cb-dock`: folder tree, breadcrumbs, search, type filter, Grid/List of built-in and project assets
│       ├── model_panel.h         # `#import-modal`: how to add an imported model
│       ├── export_brain_panel.h  # `Export Brain`: which brain, safe powers, result
│       ├── export_panel.h        # `#export-modal`: project package, export & reuse
│       ├── blueprint_panel.h     # NN Blueprint center tab (`#view-blueprint` + `#code-modal`): category-colored nodes, group freeze, ImGuiColorTextEdit modal
│       ├── reward_panel.h        # `#reward-modal`: Tier-2 Custom Python Reward script editor & live term breakdown preview
│       ├── train_panel.h         # Train Mode, right: checks, start, pause, stop, go on, curves
│       ├── about_panel.h         # Help > About Boron
│       ├── connect_brain_panel.h # `Connect Brain`: matches engines and signals
│       ├── brain_panel.h         # Preview: who drives, which brain, and its success test
│       ├── touch_rules_panel.h   # Touch rules: the table in the Reward Tuner and the card of one part
│       ├── watch_view.h          # Train Mode, middle: 1 to 8 robots side by side
│       ├── running_trainings.h   # Project Hub: what trains in the background
│       └── llm_panel.h           # (Phase 2) BYO-API Frontier LLM Supervisor chat & reward reflection
├── tests/                        # C++20 `doctest` Unit + Headless Dear ImGui Component Test Suite (`ctest`)
│   ├── test_main.cpp             # doctest runner entrypoint
│   ├── ui_test_harness.h         # Headless ImGuiContext + synthetic mouse/click harness + style-stack leak assertions
│   ├── test_tokens.cpp           # Verifies every token matches the design #HEX values & contrast invariants
│   ├── test_ui_components.cpp    # Mounts & click-tests all reusable `studio/ui/` components headlessly
│   └── test_core_serializer.cpp  # Tests BuildInfo, slug sanitization, and project save/load round-trips
├── trainer/                      # Planned Python parts beside learner.py
│   ├── reward_runner.py          # Evaluates vectorized Tier-2 custom Python reward hook on batched state tensors
│   ├── brain.py                  # Lets a trained network decide, without learning (core/brain.h)
│   ├── export_brain.py           # Writes and checks an exported brain, with its own ONNX writer (core/brain_export.h)
│   └── run_brain.py              # Goes with every exported brain: runs it without Boron
├── tools/make_test_models.py     # Makes the 3D models for ai/TESTPAD.md: one for each import limit
└── assets/                       # Built-in starter RC plane (.glb) and procedural obstacle templates
    ├── brand/                    # The logo pack, and the app icons made from it (`tools/make_app_icons.py`)
    └── icons/                    # Tabler Icons in use (.svg) and their MIT licence
```

---

## 3. Complete Subsystem Breakdown (Top to Bottom)

### A. Project Hub, Project Model & Export (`#screen-hub`, `#export-modal`)
* **Project Hub (`#screen-hub`):**
  * Matches the product UI: persistent App Shell (menu bar + status bar), left `220px` `.hub-sidebar` (`Recent Projects`, `Starter Templates`, `Settings`, plus bottom `+ New Project`, `Open Folder...`, and `Import .brn Package` buttons), and `.hub-main` featuring search + `All | Local | Imported` `.filter-bar`, a wrapping `.proj-grid` of thumbnail `.proj-card`s (with `.chip` metadata and dashed `+ Create New Project` / `Import .brn Project` cards). `Starter Templates` is a page of its own with the same cards, stamped `Starter`.
  * Creating a new project immediately establishes its directory on disk so imported model copies and checkpoints always have an authoritative path from second zero.
* **Self-Contained Project Folder (`1 Project = 1 Scene`):**
  ```text
  my_forest_plane/
  ├── project.json        # Environment, triggers, robot rig (parts/aero/engines/sensors/symmetry), Blueprint, Reward & Sim settings
  ├── terrain.bin         # Raw 2D float heightfield sculpted by brushes
  ├── thumbnail.png       # Auto-captured 3D viewport preview shown in Welcome Hub
  ├── assets/             # Local copies of imported .glb and .stl robot & prop meshes (prevents broken paths)
  ├── checkpoints/        # Saved PyTorch .pt weights, RunningNorm stats & training logs
  └── exports/            # Optional standalone exported brains
  ```
* **Export & Reuse Formats:**
  1. **Single-File Studio Package (`.brn` / `.zip` via `miniz`):** Bundles the project folder into one portable archive for sharing or backup.
  2. **Standalone Trained Brain Export (`Export Brain`, `core/brain_export.h`):** Writes a new folder in `exports/`, which appears only once the exported files have decided like the original:
     * `policy.py` & `weights.pt` — The network as a `torch.nn.Module` that needs only PyTorch, and its weights with the frozen `RunningNorm` values.
     * `policy.onnx` — The same for lightweight C++/embedded/Raspberry Pi inference. `trainer/export_brain.py` writes the format itself (opset 17), because PyTorch would need extra packages for it. It is compared with the original when the Python has `onnxruntime` or `onnx`; otherwise the app says "Not checked".
     * `run_brain.py`, `test_values.json`, `README.md` — An example that runs the brain, limits its answers and falls back to the safe powers, some decisions to check it with, and the safety reminder.
     * `io_manifest.json` — Every input in order (name, count, unit, meaning, sensor range), decisions per second, memory sizes, and every engine in order with its largest force, limits, lag and safe power. Engines outside the network are listed with their fixed value.
  3. **Modular Reuse & Native MuJoCo Export:** `project.json` cleanly separates the **Environment** block from the **Robot Rig** block for cross-project import, and `mjSpec` encoders provide one-click `.mjz` / `.xml` export.
* **Asset Split (Visual vs. Collision) & Trigger Volumes:**
  * Static props render `.glb` and `.stl` meshes via `SDL_GPU` (Metal / Vulkan) while using lightweight primitive collision proxies (cylinder, capsule, box) in MuJoCo.
  * **Trigger Volumes** (`Spawn Point A` with randomization bounds, `Goal Zone B` emitting local-frame target vectors & `reached_goal`, and `Kill / Fail Zones`) live on a dedicated `geomgroup` invisible to physical collisions and obstacle raycasts.

### B. Distilled UE4-Style 3D Studio, Precision Rigging & Settings (`view/viewport.h`, `view/renderer.h`, `scene_panels.h`, `content_browser.h`)
* **App State Machine:** `Launcher` $\rightarrow$ **`Edit Mode`** (MuJoCo off, 60 FPS authoring) | **`Preview Mode`** (1 real-time `mjData` fork at 60 FPS) | **`Train Mode`** ($N$ background worker forks via subprocess + optional **watching** 1 to 8 robots by ID, replayed at normal speed).
* **Precision Component Attachment & Symmetry Rigging:**
  * **Exact Point-of-Application Physics:** Fixed components (**Thrusters**, **Sensors**, **Aero Surfaces**) attach to any point on single-mesh or multi-node `.glb` models via MuJoCo **`mjsSite`** mounts, so off-center wingtip thrusters naturally generate exact moment-arm torques $\boldsymbol{\tau} = (\mathbf{r}_{\text{site}} - \mathbf{r}_{\text{CoM}}) \times \mathbf{F}$ around the computed multi-part Center of Mass. Articulated **Hinge** and **Piston** engines bind to child `.glb` sub-meshes with visual axis and deflection-limit gizmos.
  * **Surface, Edge & Vertex Snapping:** Mouse picking raycasts against model triangles to snap attachments to surface normals, vertices, edge midpoints (e.g., wing-aileron hinge seams), or bounding-box centers, paired with `0.001 m` / `0.1°` numeric Inspector fields and grid/angle snapping (`5° / 15° / 45° / 90°`).
  * **Planar & Radial Symmetry Mode:** Toggleable **`Mirror X / Y / Z`** or **`Radial-N`** placement automatically creates and updates mirrored counterparts (e.g., `WingThruster_L` $\leftrightarrow$ `WingThruster_R`) with mirrored position/orientation and synced hardware specs (`F_max`, `alpha`), while exposing independent control pins to the Blueprint.
  * **Aero Surface Tagging:** Any part/wing can toggle an **Aero Surface** modifier (planform area, chord/span directions, lift/drag coefficients) evaluated in `air.h`.
  * **Engineering HUD Overlays:** Live **CoM sphere**, **Aerodynamic Center / Lift vectors**, **Thrust line-of-action rays**, translucent **Sensor FOV cones/rays**, **Collision Proxies**, **Wind Streaks**, and reward-colored **Flight Trails**.
* **Content Browser (`content_browser.h`):** Folder-based asset panel docked under the 3D view. Built-in engines, sensors, triggers, parts and collision proxies are grouped by folder beside the project's own models and checkpoints. Double-click or drag to add. See `ai/UI_UX_SPEC.md`.
* **Right-Dock Sibling Tabs (`[ <Name> Details ]` & `[ Project Settings ]`):**
  * `<Name> Details` inspects the currently selected entity and is named after it.
  * `Project Settings` is the same whatever is selected. It provides direct, zero-popup control over:
    * **Parallel Instances ($N$):** Slider defaulting to `max(1, Logical_CPU_Cores - 2)` + **Worker Thread Priority** (`UI-Friendly Below-Normal` default vs. `Max Throughput`) so foreground 60 FPS UI never stutters on low/mid-end laptops.
    * **Simulation & Brain Timing:** **`Physics Rate (Hz)`** (default `500 Hz`, `dt = 2 ms`) and **`Brain / Control Rate (Hz)`** (default `50 Hz` $\rightarrow$ `10x` physics sub-steps per policy step), plus `Max Episode Duration (sec)`.
    * **World Physics Globals:** Gravity vector/presets, wind + gust turbulence, ambient temperature / air-density gradient.
    * **Trainer & Tier-1 Reward Sliders:** PPO/SAC selector, learning rate, checkpoint frequency, modular reward weights, and a collapsible *Advanced RL Hyperparameters* drawer.

### C. Native C++ Physics Core, Timing Decimation & Crash-Isolated IPC (`core/*`, `trainer/learner.py`)
* **Shared `mjModel` + $N$ Forked `mjData` Workers:** Compiles `mjSpec` once into 1 read-only `mjModel` and forks $N$ lightweight `mjData` buffers across a C++ thread pool (`d->userdata` points to per-fork state: lagged actuator states, RNG seed, wind gust phase, latched sub-step flags, and decimated sensor caches).
* **Physics-Hz vs. Brain-Hz Sub-Stepping:** Inside `parallel_runner.step(actions_batch)`, each worker thread steps MuJoCo $K = \text{round}(f_{\text{physics}} / f_{\text{brain}})$ times in native C++ without touching Python, continuously integrating first-order actuator lag ($\dot{f} = (f_{\text{cmd}} - f)/\alpha$), wind/temperature air density ($\rho = P / (R_{\text{specific}} T)$), and per-part analytical lift/drag, while latching transient ground/obstacle crashes or Goal Zone entries that happen on intermediate sub-steps.
* **Engine Actuators:** **Hinge** (rotational torque), **Piston** (linear force), and **Thruster** (`mjsSite` directional force wrench), each limited to its `Min Power` and `Max Power` (% of `F_max`) and with lag time constant $\alpha$.
* **Sensor Raycast Suite (`mj_multiRay` / `mj_ray`):** **Ray Fan / Ring** (`[nray]`), **Cone / Echo Sonar** (`[1]` min cluster echo), **Doppler Radar** (`[nray, 2]` range + radial closing velocity $\dot{r}$ with optional surface-normal grazing filter), **Point Distance / Altimeter** (`[1]`) and **Depth Grid** (`[rows, columns]`, at most 32 x 32), all supporting `min_range` blind zone, `max_range` cutoff, Gaussian noise, dropout probability, `geomgroup` filtering, and `update_hz` decimation.
* **Object Tracker** (`[4]`): direction and distance to one chosen object or trigger. It uses no rays, so nothing blocks its view, like a marker tracker.
* **Background Training Program:**
  * On macOS the build makes `build/Boron.app` with the studio, the trainer and `uv` in it; `build/boron_studio` is a script that starts it. The app still needs the build folder, because MuJoCo is not in it yet (a task for the installer).
  * `studio` starts `boron_trainer`, which keeps running without it. `boron_trainer` starts the Python worker, and the two take turns: the worker decides for all robots, then the physics moves them.
  * Python ends with `boron_trainer`: its input closes, however that program ends.
  * The studio and the training share a folder: status and recordings one way, commands and the watched robot IDs the other way (`core/training.h`).
  * If user-written custom Python inside a Blueprint node or custom reward throws an exception, hangs, or segfaults, **the Studio UI stays 100% alive** and displays the traceback cleanly.

### D. UE4-Style Visual NN Blueprint & One-Way Code Override (`blueprint_panel.h`, `torch_code.h`)
* **Drag-from-Outliner Part Nodes & Pin Splitting:**
  * Dragging any part, sensor or engine of the robot from the Scene Outliner onto the Blueprint canvas creates a clean component node. Objects outside the robot have no nodes; the goal appears as a direction and distance measured from the robot.
  * Users choose which features feed the network; nothing is required.
  * Clicking **`+ Add Feature Pin`** exposes physical signals in local/body coordinates: body-frame linear velocity, gyro angular velocity, local acceleration, local gravity direction (IMU), altitude, local airflow vector, Angle of Attack ($\alpha$), sideslip ($\beta$), dynamic pressure, joint angle/velocity, current lagged actuator force, contact flag/magnitude, local-frame Goal vector/distance, and sensor tensors.
  * Right-clicking vector or mirrored pins supports UE4-style **`Split Pin`** (`[3]` $\leftrightarrow$ `x, y, z`) and **`Combine / Split Symmetry Pins`** (`Thrusters [2]` $\leftrightarrow$ `Thruster_L [1]`, `Thruster_R [1]`).
* **Robotics-First Built-In Layers:**
  * **`RunningNorm`** (online Welford mean/variance observation normalizer frozen on export) and **`HistoryStack(k)`** (concatenates last $k$ frames for lightweight CPU temporal memory) alongside `Linear`, `LayerNorm`, `Dropout`, `GRU/LSTM`, activations (`ReLU`, `Tanh`, `SiLU`, `GELU`, `Sigmoid`, `Clamp`), tensor ops (`Concat`, `Split`, `Add`, `Multiply`), and **Group Boxes** with per-group **`Freeze Weights`**.
* **Auto-Shape Inference, Live Wire Pulsing & One-Way Custom Python:**
  * Tensor shapes propagate left-to-right instantly (mismatches turn red). During Preview and Live Watch, wires pulse gently to indicate signal flow and saturation.
  * Double-clicking any node opens `ImGuiColorTextEdit` with a read-only PyTorch preview and an irreversible **`Unlock / Convert to Custom`** override; clicking **Apply** validates shapes in the chosen Python, outside the studio's process and highlights exact error lines.

### E. Two-Tier Reward System, RL Loop & Telemetry (`scoring.h`, `reward_panel.h`, `reward_runner.py`, `rl_loop.py`, `training_panel.h`)
* **Tier 1 — Native C++ Modular Reward Stack:** Zero-code toggleable terms in `⚙ Settings` running at native C++ speed: **Goal Progress Shaping** ($\Delta d$, straight or around objects) + **Goal Reached Bonus**, **Alive / Pace Term**, **Attitude / Spin Stability Penalty**, **Actuator Effort & Action-Smoothness Penalty** ($\|a_t\|^2$, $\|a_t - a_{t-1}\|^2$), and **Crash / Kill-Zone Penalty**.
* **Tier 2 — Vectorized Custom Python Reward Hook:** Optional `ImGuiColorTextEdit` script defining `custom_reward(state: dict[str, Tensor], actions: Tensor, base_reward: Tensor) -> Tensor`, evaluated once per `Brain Hz` step across `[N, ...]` tensors, validated on Apply, and serving as the exact hook Phase 2's LLM Supervisor writes into.
* **Telemetry & Visual Debugging:** curves of score, goals, exploration and value loss; **watching** 1 to 8 robots side by side, by ID or as the best and worst of the last 100 episodes, as replays of whole episodes. Planned: action saturation histograms and a floating **2D Polar Radar Scope**.

### F. Frontier LLM Supervisor (Phase 2 — `llm_panel.h`)
* Operates outside the real-time loop via user BYO-API keys to write Tier-2 Python rewards from natural language, reflect on post-run crash/reward telemetry, and orchestrate progressive curriculum ramps.

---

## 4. Recommended Build Order (Milestones)
1. **Milestone 1 (Foundation, Design System & Component Test Suite):** CMake C++20 multi-target setup (`boron_core`, `studio_ui`, `py_bridge`, `boron_studio`, `boron_tests`) linking `SDL3` (`SDL_GPU`: Metal on macOS, Vulkan on Linux/Windows), Dear ImGui (`docking`), `nlohmann/json`, and `doctest`; **complete `studio/ui/` Design Tokens, Typography & Reusable UE4 Slate Component Library** matching the component library, verified by headless C++ UI unit & interaction tests (`ctest`) **before** building screen windows; followed by linking prebuilt `libmujoco`, `GLM`, `tinygltf`, `miniz`, `ImGuizmo`, `ImPlot`, `imgui-node-editor`, `ImGuiColorTextEdit`, `pybind11`, and composing the Project Hub (`#screen-hub`).
2. **Milestone 2 (3D Studio, Precision Symmetry Rigging, Save/Export & Preview):** Heightfield sculpting + obstacle props + trigger volumes + `.glb` and `.stl` import with triangle surface/edge/vertex snapping + planar/radial **Mirror Symmetry** + CoM/Lift/Thrust HUD overlays + `Details` & `⚙ Settings` sibling tabs + `.brn` save/load + `mjSpec` (`mjsSite`) compiler + 60 FPS **Preview Mode**.
3. **Milestone 3 (Native C++ Physics Core, Timing Decimation & Subprocess SHM Bridge):** Engine actuators (saturation + lag $\alpha$) + Sensor `mj_multiRay` suite + wind/temperature/per-surface aero lift & drag callbacks + Tier-1 C++ reward stack + multi-threaded `mjData` `parallel_runner` (`Parallel Instances N`, `Physics Hz` / `Brain Hz` sub-stepping, worker thread priority) + `py_bridge` + crash-isolated Python `worker_daemon.py` over Shared Memory IPC.
4. **Milestone 4 (UE4 NN Blueprint, Tier-2 Custom Rewards, Trainer & Brain Export):** Drag-from-Outliner part nodes + selective physical feature pins + `Split / Combine Pin` + `RunningNorm` & `HistoryStack(k)` + auto-shape inference + one-way custom code override & dummy-tensor validator + Tier-2 custom Python reward tab + batched PyTorch PPO/SAC loop + live `ImPlot` curves + **`Export Standalone Brain`** (`.py`, `.pt`, `.onnx`, `io_manifest.json`).
5. **Milestone 5 (Watching Polish, Scrubber & Phase 2 Hooks):** Watching a grid of robots with pulsing Blueprint wires, flight trails, force/wind overlays, 2D Polar Radar scope, cross-project Robot/Environment import, and clean hooks for the Phase 2 BYO-API LLM Supervisor panel.
