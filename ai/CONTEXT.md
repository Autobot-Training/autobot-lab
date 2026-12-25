# Project Context & Design Decisions: Motor-Agnostic Robotics Studio (`Boron`)

This document captures the complete architectural decision log, rejected alternatives, physics & RL formulations, IPC/threading mechanics, and implementation guardrails pairing with `ai/ARCHITECTURE.md`, `ai/UI_UX_SPEC.md`, and the authoritative HTML design files **`docs/design/boron_product_ui.html`** (screens) and **`docs/design/boron_component_library_design_system.html`** (tokens and components).

---

## License

Boron, Copyright (C) 2026 Ozan Honamlioglu, is free software under the **GNU General Public License, version 3 or (at your option) any later version** (`GPL-3.0-or-later`), without any warranty. The full text is in [`LICENSE`](../LICENSE).
* Projects, models and trained networks that users make belong to them. The GPL covers the app, not its output.
* Only add libraries whose license is compatible with GPLv3 (MIT, BSD, zlib and Apache 2.0 are), and keep their notices.

---

## 1. Product Vision, Lifecycle & Scope

The goal is a lightweight, cross-platform (**Linux, macOS, Windows**) native **C++20** desktop studio built with **Android Studio's project launcher ergonomics** and **Unreal Engine 4's viewport/Blueprint workflow**, stripped of all game-dev bloat and purpose-built for Reinforcement Learning (RL) robotics on mid-range and low-end laptops (**CPU-first**, zero high-end GPU required).

### End-to-End User Workflow
1. **Welcome Hub (Android Studio Style):** Launch into a clean Project Hub showing recent bot projects (with 3D thumbnails and rig summaries), Python/PyTorch readiness, and one-click **`+ New Bot Project`** or **`Open Folder / .brn`**. Creating a project immediately creates its self-contained directory on disk.
2. **Design World & Rig Precisely (Edit Mode):** Sculpt 3D terrain, drop props and A-to-B Trigger Volumes, import any number of 3D models (`.glb`, `.gltf`, `.obj`, `.stl`) as plain objects, add a `Robot` and drag objects under it to make them its parts, and snap on motor-agnostic **Engine** actuators, **Sensor** modules, and **Aero Surfaces** using triangle surface/edge snapping, **Planar/Radial Mirror Symmetry**, and live **CoM / Lift / Thrust vector overlays**.
3. **Wire Brain & Configure Compute (Blueprint + `⚙ Settings`):** Drag robot parts straight from the Scene Outliner onto the UE4-style Blueprint canvas, expose rich body-frame physical pins, wire layers (`RunningNorm`, `HistoryStack`, `Linear`, custom Python overrides), set **`Parallel Instances (N)`**, **`Physics Hz`**, and **`Brain Hz`** in the right-hand `⚙ Settings` tab, preview live, train in the background without dropping 60 FPS UI smoothness, and click **`Export Brain`** for standalone deployment.

### Scope Boundaries
* **In Scope (v0.1):** Android Studio-style Welcome Hub, distilled UE4-style 3D Studio Editor, precision symmetry rigging & CoM/Aero overlays, self-contained single-scene save/`.brn` packaging, native C++ multi-threaded MuJoCo physics core (`Physics Hz` / `Brain Hz` sub-stepping), Engine & Sensor suites, crash-isolated Python subprocess worker over Shared Memory IPC, UE4-style Blueprint with part drag-and-drop & one-way Python overrides, 2-Tier (C++ stack + custom Python) rewards, batched PyTorch PPO/SAC training, telemetry/scrubber UI, and standalone Brain export (`.py` + `.pt` + `.onnx` + `io_manifest.json`).
* **Out of Scope (Phase 2 — leave clean hooks, do not build in v0.1):**
  * Hardware-specific mid-layer translator mapping abstract policies to physical ESCs/servos/PWM or ROS 2 hardware drivers.
  * BYO-API Frontier LLM Supervisor (`llm_panel.h`) operating outside the real-time loop for zero-shot Tier-2 Python reward generation, post-run reflection, and curriculum scaling.
* **Default v0.1 Starter Archetype:** Simple RC plane (`.glb` model with 1 Nose/Tail Thruster + mirrored Aileron Hinges, Elevator Hinge, Rudder Hinge, and Wing Aero Surfaces) flying through sculpted terrain and cylinder tree proxies with wind, drag, and ray sensors active. Its flaps are servos, and the right aileron follows the left one.
* **Starters are ready to train:** `CreateNewProjectOnDisk` wires a blueprint (`WireBrain`) and chooses rewards and trainer settings. `tests/test_starters.cpp` checks the robots, the scene and the blueprint, but trains nothing.

### How This Differs from ROS 2 & MoveIt 2
| Dimension | ROS 2 | MoveIt 2 | Boron (This Studio) |
| :--- | :--- | :--- | :--- |
| **Primary Job** | Hardware messaging middleware (`DDS`, drivers, `ros2_control`) | Classical geometric path planning & IK (OMPL, CHOMP, PILZ) | Interactive 3D physics authoring + parallel RL brain training |
| **Control Paradigm** | Arbitrary user nodes | Classical search/optimization planners | Learned Neural Networks (PyTorch PPO/SAC via UE4-style Blueprints) |
| **Best Robot Types** | Deployed physical hardware | Industrial/collaborative robotic arms | Dynamic, unstable, custom bots (planes, drones, walkers, rovers) |
| **Setup Overhead** | Heavy (Linux-centric, URDF/YAML/launch files) | Requires URDF + SRDF + setup assistant | Zero XML—import a 3D model, snap & mirror engines/sensors, wire & **Train** |
| **Deployment Link** | Downstream runtime target | Separate classical layer | Upstream brain studio exporting portable `.py` / `.onnx` policies |

---

## 2. Locked Tech Stack & Settled Architectural Decisions (Do Not Revert)

| Area | Chosen Solution | Rejected Alternative | Why We Chose This |
| :--- | :--- | :--- | :--- |
| **App Architecture** | Standalone native C++20 app linking `libmujoco` directly | MuJoCo Studio viewer architecture | Full control over Welcome Hub, UE4-style dock layout, precision rigging gizmos, and `.brn` packaging. |
| **Physics Engine** | **Native C++ `libmujoco` (4.2 official prebuilt binaries)** | Python `mujoco` package; or building `libmujoco` from source | Native C++ stepping and C++ thread pools eliminate Python GIL & per-substep overhead. Official prebuilt binaries (`mjSpec` + `mj_multiRay` normals landed in MuJoCo 3.2+) cut initial CMake configure/build time from minutes to seconds. |
| **Training Process Model** | **Its own program (`boron_trainer`) per project, sharing a folder with the studio** | Embedded Python (`pybind11::embed`) inside `studio`; a child process that ends with the studio | Training takes hours, so closing or crashing the studio must not end it, and several projects can train at once. The studio only reads and writes small files in the training's folder, which works the same on macOS, Windows and Linux. Python will run on the training's side, so user code that throws, hangs or crashes never touches the studio. |
| **Windowing & 3D Viewport Renderer** | **`SDL3` + `SDL_GPU` (Native Metal on macOS, Native Vulkan on Linux & Windows) + GLM** | Legacy OpenGL 4.1; Google Filament; or maintaining separate raw Metal + raw Vulkan codebases | Compiles cleanly via CMake `FetchContent` with zero external LunarG Vulkan SDK install required; runs first-class **Metal** on macOS (avoiding Apple's deprecated OpenGL 4.1 translation layer) and **Vulkan** on Linux/Windows (with automatic D3D12 fallback on older budget Windows laptops lacking Vulkan drivers). Supported officially by upstream Dear ImGui (`imgui_impl_sdl3` + `imgui_impl_sdlgpu3`), includes native OS file/folder dialogs (`SDL_ShowOpenFileDialog` / `SDL_ShowOpenFolderDialog`), and needs only ~3 small shaders embedded as MSL + SPIR-V C++ headers. |
| **3D Model Loader** | **`tinygltf`** for `.glb`/`.gltf`, own readers for `.stl` and `.obj` (retaining CPU triangle buffers for editor picking) | Assimp | Lightweight header-only glTF 2.0 loader preserving parent-child part trees while keeping CPU-side vertex/index arrays available for exact triangle surface, vertex, and edge-midpoint rigging snaps. |
| **Core UI, Gizmos & Plots** | **Dear ImGui (`docking`) + `studio/ui/` Design System + ImGuizmo + ImPlot** | Raw ad-hoc ImGui calls in panels; Qt / Electron / WebView | Reusable web-style C++ UI primitives (`studio/ui/tokens.h`, `typography.h`, `components.h`) enforce 100% fidelity to the design files in `docs/design/`—including UE4 Slate bevels, font weights, and semantic chips—while running in <50 MB RAM at 60 FPS. |
| **Icons** | **Tabler Icons** SVGs read by **NanoSVG** | Icons drawn by hand in C++; icon fonts | One large, consistent MIT set; an icon is changed by swapping a file, and the SVGs stay sharp on any screen |
| **C++ & UI Testing** | **`doctest` + Headless Dear ImGui Component Harness (`ctest`)** | Untested UI code or brittle OS window screenshot tests | Single-header C++20 `doctest` compiles in <0.3s and tests both `core`/`serializer` logic and `studio/ui/` widgets headlessly (verifying exact `#HEX` token fidelity, widget bounding boxes, `ImDrawList` emission, synthetic mouse clicks, and zero ImGui style/ID stack leaks). |
| **Node Graph & Code UI** | **`imgui-node-editor` 0.10.0 (pinned `develop` commit) + `ImGuiColorTextEdit`** | `imnodes` / external editor | Built-in zoom/pan, group boxes, custom pin rendering, pulsing active bezier wires, and instant in-app syntax-highlighted Python overrides. |
| **Blueprint Input UX** | **UE4 Drag-from-Outliner Part Nodes + Selective Feature Pins + Pin Splitting** | Giant flat list of global state variables | Keeps complex robots clean: users drag a specific wing/sensor/engine onto the canvas, click `+ Add Feature Pin` for body-frame physical signals, and right-click to split/combine vector or symmetry pins. |
| **Code $\leftrightarrow$ UI Sync** | **One-Way Custom Override** | Two-way Python-to-slider AST parsing | Parsing arbitrary user Python back into sliders is brittle. Once unlocked, custom Python is the permanent source of truth. |
| **Reward Architecture** | **Two-Tier: Native C++ Modular Stack + Optional Vectorized Python Hook** | Hardcoded task reward OR Python-only sub-step callbacks | Gives beginners instant zero-code slider rewards at native C++ speed while giving robotics engineers (and Phase 2 LLMs) arbitrary PyTorch reward math evaluated once per `Brain Hz` batch step. |
| **Startup & Packaging** | **Android Studio Welcome Hub + `1 Project = 1 Scene` Folder + `.brn` (`miniz`)** | Booting into an unsaved blank scene; multi-scene projects | Establishing the project folder upfront eliminates temp-path asset bugs; `recent_projects.json` + `thumbnail.png` makes switching bots effortless. |
| **Trained Policy Output** | **Standalone Brain Bundle (`policy.py`, `weights.pt`, `policy.onnx`, `io_manifest.json`)** | Studio-locked checkpoint files | Engineers can immediately run trained policies in external Python scripts or lightweight C++/ONNX embedded runtimes with frozen `RunningNorm` stats and documented actuator limits. |

---

## 3. Precision Rigging, Off-Center Wrench Physics & Aero Mechanics

### Exact Attachment Point Mechanics (`mjsSite` + Multi-Part CoM)
When an engineer attaches a **Thruster** near a wingtip, physics must reflect the exact lever arm:
1. **Part Mass & Center of Mass:** Each rigged `.glb` part receives an auto-fitted collision proxy (oriented box, capsule, or cylinder) with configurable mass/density. MuJoCo computes the exact composite Center of Mass ($\mathbf{r}_{\text{CoM}}$) and inertia tensor—which we also preview live in Edit Mode as a yellow/black **CoM HUD sphere**.
2. **Site-Mounted Thrusters:** Every Thruster compiles to an `mjsSite` fixed at the exact local attachment point $\mathbf{r}_{\text{site}}$ and local thrust axis $\hat{\mathbf{u}}_{\text{site}}$ on its owning body, driven by a MuJoCo site-transmission actuator (`gear = [0, 0, 1, 0, 0, 0]` along site $+Z$ or local axis). MuJoCo natively applies both linear force $\mathbf{F} = f \hat{\mathbf{u}}_{\text{site}}$ and exact off-center torque:
   $$\boldsymbol{\tau} = (\mathbf{r}_{\text{site}} - \mathbf{r}_{\text{CoM}}) \times \mathbf{F}$$
   Asymmetric thrust or wingtip mounting therefore produces immediate, physically accurate yaw/roll/pitch moments.
3. **Single-Mesh vs. Multi-Node `.glb` Models:**
   * **Thrusters**, **Sensors**, and **Aero Surfaces** require only an `mjsSite` frame—so they attach anywhere on *either* a single static mesh (e.g., a one-piece quadcopter frame) or a child sub-mesh.
   * **Hinge** and **Piston** engines create articulated MuJoCo joints (`mjJNT_HINGE`, `mjJNT_SLIDE`) between a parent body and a child `.glb` sub-mesh node at the snapped hinge pivot/seam.

4. **How a scene becomes physics (`core/scene_compiler.h`):**
   * Hidden things (`hidden` on an entity, and everything inside it) do not exist here. `WithoutHidden()` in `core/scene_ops.h` returns the project without them; everything that checks, simulates, trains, compares or exports a project applies it. Indices of a simulation, a recording or a compiled scene are those of that project, so pair them with `Scene().project`, `PreviewSession::Project()` or `WatchSession::Project()`, never with the open project.
   * The robot starts at the spawn point, raised if it would be in the ground. Parts are held together unless a hinge or piston moves one. If every part had its own hinge or piston, the first part stays fixed so the others have something to push against.
   * Robot parts that overlap at the start never collide with each other; all others do.
   * An object with mass moves freely. One without is fixed to the nearest object with mass above it in the hierarchy, or else to the world.
   * Flat terrain is a box, any other a height field. Triggers are in the model but nothing collides with them.
   * `grip` of a part or object is its sliding friction. On the terrain the object's own grip counts; between two objects the lower one does. MuJoCo would take the higher one, so the compiler sets contact priorities. A caster that is fixed to the body needs a low grip, or it drags.
   * `RobotPart::roll` lets a part turn without an engine, around its own X, Y or Z axis (a free wheel; a cylinder's axle is Z) or in every direction (a ball caster), through the middle of its shape. Everything below it in the hierarchy turns with it. It never becomes a network output. A hinge on the same part replaces it; a piston works together with it.
   * A hinge or piston also carries a small weight of its own (`max_force / 2000`), so that a strong motor on a tiny flap stays stable.
   * The network commands every engine by force (-100 to 100%). Moved by hand in Preview, hinges and pistons with limits go to a position instead.

### Symmetry / Mirror Placement Math
* Given a robot symmetry plane (default root local `X = 0` sagittal plane with normal $\hat{\mathbf{n}} = (1, 0, 0)$, or $K$-way radial symmetry around root $+Z$):
  * **Planar reflection** mirrors attachment position $\mathbf{p}' = \mathbf{p} - 2(\mathbf{p}\cdot\hat{\mathbf{n}})\hat{\mathbf{n}}$ and reflects the local thrust/sensor forward & lateral axes across the plane so toe-in/dihedral angles mirror symmetrically.
  * Mirrored pairs hold a `symmetry_partner_id`: editing physical limits (`F_max`, lag `alpha`, aero coefficients, sensor range/FOV) on either side syncs both automatically, while Blueprint codegen exposes independent `_L` and `_R` pins (or a combinable `[2]` pin).

### Wind, Lift and Drag (`core/air.h`)
Simple formulas instead of CFD. `Simulation::ApplyAir()` adds the forces between the two halves of every physics step (`mj_step1` / `mj_step2`), in `xfrc_applied`. No global MuJoCo callback, so any number of scenes and threads can run.
* **Air density** from the temperature and the height: $\rho = \frac{P(h)}{R \cdot T}$, 1.2 kg/m³ at 20 °C.
* **Wind** is the steady wind plus gusts: four sine waves per axis, from 9 s to 0.6 s long, mostly level. They never add up to more than `Gusts`. The episode's seed picks them, so every training episode has other gusts and the same seed always repeats them, on every system.
* **Airflow** at the aero center of a wing includes its turning: $\mathbf{v}_{\text{rel}} = \mathbf{v}_{\text{surf}} - \mathbf{v}_{\text{wind}}, \quad q = \frac{1}{2}\rho \|\mathbf{v}_{\text{rel}}\|^2$
* **A wing** (`Generates Lift`) has lift $L = q S C_L(\alpha)$ across the air and drag $D = q S C_D(\alpha)$ along it. Air along its length makes neither.
  * Below the stall angle: $C_L = C_{L0} + C_{L\alpha}\,\alpha$ and $C_D = C_{D0} + 0.066\,C_L^2$.
  * Beyond it, both turn smoothly into a flat plate: $\sin 2\alpha$ and $C_{D0} + 2\sin^2\alpha$. This also holds for flying backwards.
* **Everything else that moves** has the drag of its collision shape (robot parts times `air_drag`, 1 at first) and is slowed when it spins. Fixed objects are not pushed.
* **Not in it:** wings do not disturb the air for each other, there is no ground effect, and objects give no shelter from the wind.
* The force on something very light is cut before it could turn the movement around within one step, so extreme settings stay stable.
* The brain's airflow signals are exactly these values, wind and density included.

### Engine & Sensor Hardware Guardrails
* **Engine (`Hinge`, `Piston`, `Thruster`):** Enforces its power limits, at most `[-F_max, F_max]`, and first-order lag integrated at `Physics Hz`:
  $$\dot{f} = \frac{f_{\text{desired}} - f}{\alpha}$$
  Exposes current lagged state $f$ as an optional Blueprint input pin so policies can compensate for spool-up/servo transit delay.
* **Power limits:** `EngineMount::power_min` and `power_max` (% of `max_force`) are part of the physics, not a penalty: a command outside of them gives the nearest allowed power. They count in training, in Preview and in exported brains (`power_range` in `io_manifest.json`). Read them with `PowerLimits()`. New thrusters start at 0 to 100, because most cannot push backward; hinges and pistons at -100 to 100. Projects saved before the setting existed load with -100 to 100. They limit power, not speed, and do not count while a hinge or piston is told a position (driven by hand with limits, or outside the network).
* **Top speed of wheels:** `EngineMount::max_speed` (rpm, 0 = no limit) counts for hinges without limits that the network or a person drives by power. Read it with `TopSpeed()`. Over the last 2% the force fades to nothing; when something else turns the wheel faster, such as a hill, the motor holds it back with up to `max_force`. It is built from two more MuJoCo actuators per wheel, so there can be more actuators than engines. The engine's reported force is what is left after that.
* **Resistance of hinges and pistons:** `damping` grows with speed and sets the top speed. `friction` (N·m or N) is always there, also when the engine is off: the engine must overcome it before anything moves, and a free wheel comes to rest. New engines get 2% of `max_force`; projects saved before the setting existed load with 0.
* **Engines outside the network:** `EngineMount::in_network = false` takes an engine out of the network; it stays on the robot. The physics then applies `HoldValue()`: a thruster pushes with that share of `max_force` (%), and a hinge or piston is **held at that position** (degrees or metres) with up to `max_force`. Zero force would not hold a hinge, so it gets a position controller.
* **Safe power:** `EngineMount::safe_power` (% of `max_force`, 0 at first) is only for exported brains: what the engine gives when a sensor fails. It stays inside the power limits, but 0 (off) is always allowed. It changes neither the simulation nor the training.
* **Servos:** `EngineMount::to_position` turns the network's -1 to 1 into a place between the limits of a hinge or piston instead of power; 0 is as built. It counts only with limits, so read it with `GoesToPosition()`, and convert with `PositionFor()` / `CommandFor()`. The controller is the one that holds engines outside the network. In an export such an engine has `"sets": "position"`, and it stays where it is when a sensor fails.
* **Linked engines:** `EngineMount::follows_id` makes an engine copy the command of another one, times `follow_share` (%, below 0 = the other way). It is not one of the network's outputs. Read it with `LeaderOf()`: no chains, and none while the other one is hidden. `Simulation::SetCommand()` and `SetAction()` pass the command on.
* **Depth Grid:** `num_rays` is its columns and `rows` its rows, read with `GridOf()`. Row by row from the top one down, each from the right to the left. No color picture: rendering one per robot is too slow without a strong graphics card.
* **Object Tracker:** `SensorMount::target_id` is an object or trigger, read with `TargetOf()`. It gives the direction seen from the sensor and the distance (share of `max_range`), or 0, 0, 0, 1 while the target is out of range or outside of its field of view. A tracker without a target is a problem in the blueprint.
* **Sensor (`RayFan`, `ConeSonar`, `DopplerRadar`, `Altimeter`, `DepthGrid`):** Uses native `mj_multiRay(..., normal, ...)` (MuJoCo 4.2) with `bodyexclude`, `geomgroup` bitmask (ignoring Trigger Volumes), `min_range` blind zone, `max_range` cutoff, Gaussian noise, random dropout, and `update_hz` decimation.

---

## 4. Timing Decimation, CPU Budget & Shared Memory IPC

### Physics Hz vs. Brain Hz Sub-Stepping
Real flight/robot controllers run inner physics continuously while neural policies infer at 20–100 Hz. Exposing both in `⚙ Settings` gives massive speedups on low-end CPUs:
* Default **`Physics Rate`** = `500 Hz` (`dt = 0.002 s`), **`Brain Rate`** = `50 Hz` $\rightarrow$ **`action_repeat = 10`**.
* For each `runner.step(actions_batch)` call:
  1. C++ worker threads step their `mjData` fork `10` times in tight native code (updating lag, wind, aero, contacts, and latching any mid-substep crash or Goal Zone entry).
  2. Raycast sensors execute only on due `update_hz` ticks (e.g., once at the end of the 10 sub-steps).
  3. Observations, Tier-1 C++ rewards, termination/truncation flags, and rich state tensors write directly into contiguous `[N, ...]` buffers.

### Foreground 60 FPS UI Protection (`Parallel Instances N`)
* `⚙ Settings` auto-detects `L = std::thread::hardware_concurrency()` and defaults **`Parallel Instances (N)`** to `max(1, L - 2)`.
* Worker threads default to **Below-Normal OS Thread Priority** (`setpriority` / `QoS_CLASS_UTILITY` on macOS / `THREAD_PRIORITY_BELOW_NORMAL` on Windows) so the foreground `SDL3` + `SDL_GPU` + ImGui UI thread always wins scheduling quanta and stays locked at 60 FPS even during heavy rollouts.
* **Watching** never slows the training down: any robot can be recorded by its ID, and the studio replays its latest whole episode at normal speed.

### Background training (`core/training.h`)
* `boron_trainer <folder>` runs one training. The studio starts it with `StartTraining()`, detached, and finds all trainings again with `FindTrainings()`.
* One folder per project, named after a hash of the project's path, so a project trains only once at a time. It holds a copy of the project, so later edits do not reach the training.
* **Files:** `options.json` and `status.json` (written every second), `command.json` (run, pause, stop), `watch.json` (IDs to record), `robot_<id>.episode` (latest recording; also `robot_best` and `robot_worst`). Every file is replaced in one go, so nobody reads half of it.
* **Alive or not:** the program holds `lock` through the operating system, which lets go however the program ends. An unfinished training without its lock was interrupted.
* **Watching** has to be repeated within 10 seconds, so a crashed studio does not leave recordings running. A recording is replaced only after it could be watched to its end at 4x.
* **A deleted folder** ends its training, because nobody could see or stop it any more.
* **Best and worst** are found per 100 episodes of all robots together. Every robot is recorded only while someone watches them. With many robots or parts a recording has fewer pictures per second, so all together stay around 512 MB.
* **The studio** shows the scene from the training's folder, not the open project, which may have changed. One `SceneRenderer` draws all views, so meshes are on the graphics card once.
* `RobotPool` runs the robots: one shared scene, one `Simulation` each, IDs from 1. Results are the same on any number of threads.
* Engines wander at random until the network drives them.
* What differs between the systems is only in `core/process.cpp` and `core/device.cpp`. The Windows and Linux parts have not been built or run yet.

### Learning (`trainer/learner.py`, `core/learner.h`)
* PPO with the blueprint as the policy. A second, fixed network (the critic) guesses the points still to come; it is only needed while learning and is not part of the brain.
* What the network perceives comes from `Simulation::Observe()`, in the order of the blueprint's pins. Units are listed there.
* A time limit is not an end: the critic's guess stands in for the points that would have followed. A crash or a goal is one.
* `RunningNorm` changes only after an update, so decisions can be repeated while learning from them. A new network first looks around for one batch without learning.
* Networks with `GRU` or `LSTM` learn from 16 decisions in a row, all others from single ones.
* `Dropout` stays off while PPO learns. Tried with it on, robots explored more and more and got worse.
* The worker times one thread against several at the start and takes the faster. Small networks are often faster on one.
* Checkpoints go into the project, `checkpoints/<date and time>/`: the newest 10, `best.pt` and `progress.csv`. A training that starts from nothing gets a new folder.
* **Going on** (`core/training_changes.h`): the project is compared with the training's copy.
  * Another network does not fit the old brain. Then only the training's copy can go on, or a new brain starts. Names do not count.
  * To drive in Preview, for the success test and for exports, a brain can be **connected** instead (`core/brain_connections.h`). It then runs with the network it was trained with, whatever the open blueprint says. The connections are kept in `checkpoints/<date and time>/connections.json`, for all brains of that training. When they lead nowhere any more, the plain comparison decides again.
  * Blocked: another kind of engine or sensor, another number of values, something missing (no made-up readings), one engine used twice. Everything else is a warning.
  * Ids can be used again after something was deleted, so an engine must also have the same kind to count as the same.
  * Other robot parts, rewards, scene or learning settings are allowed and listed for the user.
  * Unless only learning settings changed, `TrainingOptions::rules` goes up. The learner sees that the checkpoint has other rules, renames `best.pt` to `best_until_<update>.pt`, starts the best score anew and measures the size of rewards again.
* SAC is in the settings but not built; `CheckTraining()` refuses it.

### Device check (`core/training_check.h`)
* `ReadDevice()` reads cores, memory, disk and battery. `SpeedTester` measures the user's own scene with 1 to 128 robots, physics only.
* **Best number of robots:** the point from which four times as many add less than 40 % speed. Never a fixed number, and never taken from our computers.
* `CheckTraining()` runs a list of small rules. Each returns nothing, a warning or an error. A new rule is one function. `StartTraining()` refuses on errors, so the studio cannot get around them.

---

## 5. UE4-Style Blueprint Data Model & Codegen

### Decoupled Graph Schema (`scene_data.h` / `project.json`)
Independent of `imgui-node-editor` headers. The rules live in `core/graph.h` and are tested without a UI:
* **`GraphNode`:** `id`, `type` (`RobotInput`, `RunningNorm`, `HistoryStack`, `Linear`, `LayerNorm`, `Dropout`, `GRU`, `LSTM`, `Activation`, `MathOp`, `Concat`, `Split`, `CustomCode`, `EngineOutput`), `title`, `params`, `op`, `editor_pos`, `code_body`, `is_custom_override`.
* **`GraphPin`:** `id`, `node_id`, `name`, `kind` (`Input`/`Output`), `split_parent_id`, and on `RobotInput` the `source_id` and `feature` it reads. So one node reads from many sources, and labels follow the robot's names.
* **`GraphLink`:** `id`, `start_pin_id`, `end_pin_id`.
* **Robot nodes:** `RobotInput` ("State & Sensors") and `EngineOutput` ("Engine Outputs") exist exactly while there is a robot. Sensors are read by default; the user switches every other signal on or off. `RobotInput` also has an `all` pin (no `source_id` or `feature`) that carries every chosen signal as one list, in pin order. `EngineOutput` takes one wire with one value per engine the network controls (`NetworkEngines()`), in the order of `ProjectData::engines`.
* **Wires:** output to input, no loops. `Concat` and `MathOp` inputs take any number of wires in the order they were added; other inputs take one, and a new wire replaces it.
* **Sizes** are never stored. `CheckGraph()` works them out and reports problems. Layers read their input as one flat list, so `[8, 2]` counts as 16. At most 65,536 values per pin.
* **Robot changes:** deleting an entity removes only its own pins and wires. A signal a part no longer offers keeps its pin and is reported, so no wire disappears silently.
* **Opening a project:** `RepairGraph()` fixes bad ids, missing or extra pins, broken wires and loops.
* **`GraphGroup`:** `id`, `label`, `bounds`, `color`, `frozen` (sets `requires_grad = False` on enclosed modules during training).

### Built-In `RunningNorm` & `HistoryStack(k)`
* **`RunningNorm`:** Maintains Welford running `mean` and `var` buffers (`register_buffer`) updated during rollout collection and frozen automatically during `Export Brain` so mixed physical units (`m`, `m/s`, `rad/s`, `Pa`) never destabilize gradients.
* **`HistoryStack(k)`:** Maintains a per-fork `[N, k, D]` ring buffer flattened to `[N, k * D]`, giving feed-forward MLPs short-term velocity/acceleration/wind-gust memory on low-end CPUs without recurrent BPTT cost.

---

### Blueprint to PyTorch (`core/torch_code.h`)
* The studio itself writes the code, in C++, so it can be read and copied without any Python. It needs nothing but PyTorch: one class `Policy` with `start(robots)` and `forward(obs, memory) -> (actions, memory)`, one row per robot.
* `obs` holds every signal chosen on `State & Sensors`, in pin order, whether it is connected or not. `actions` has one value per engine of the network; -1 to 1 is the whole range of an engine, and the simulation cuts off the rest.
* `HistoryStack`, `GRU` and `LSTM` keep nothing themselves. What they remember goes in and out as `memory`, so a robot that starts over only needs its rows set to 0.
* `RunningNorm` changes only in `update()`, from what passed through while `watching`. Between a decision and learning from it the scales stay the same.
* Layers are named after their node (`linear_12`), so weights still fit after other nodes were added.
* Names of the user or of an imported project go into the code only as escaped strings.

### Python and PyTorch (`core/python_env.h`)
* One Python per computer, chosen in the Project Hub's Settings. The best one is used until the user chooses. It is never saved in a project.
* Boron **only reads** the user's Pythons and never installs anything into them.
* **Boron's own copy (`core/own_python.h`)** is a complete Python in Boron's folder, not a virtual environment, so it needs no other Python and nothing is entered into the search path or the registry. `uv` (shipped next to the programs) sets it up after the user agreed. Exact versions and SHA-256 fingerprints are in `assets/python/`, one list per system. Not available on Intel Macs, for which PyTorch no longer exists.
* To move to new versions: make the lists again (command in `CMakeLists.txt`), raise `kOwnPythonSetup`, and run the tests with `BORON_TEST_DOWNLOAD=1`.
* Python 3.10 or newer with PyTorch 2. Tested so far: PyTorch **2.13**. Other 2.x versions work but are marked `Not Tested`; add a version to `kTestedTorch` only after the tests ran with it.
* A chosen Python that disappears is reported, never replaced silently.
* Python runs with a time limit, without a window, and never loads modules from the folder the studio was started in.

## 6. Two-Tier Reward & Batched RL Mechanics (`rl_loop.py`, `reward_runner.py`)

### Tier-1 C++ Stack + Tier-2 Vectorized Python Hook
1. **Tier 1 (`core/scoring.h`, done):** `Judge` follows one episode and gives points per decision of the brain, from the numbers in the Reward Tuner:
   * **Progress** per metre closer to the middle of the nearest goal, taken back when it moves away. With `progress_around` (`Around Objects`) it is measured along the way around fixed objects and kill zones instead of straight, up to the edge of the goal zone (`WayMap`: a map from above, made once per simulation scene, with cells of 0.25 m or more; it knows no ways over or under things and no objects that move). Without a way from the spawn point it stays straight. The network does not see the way, only the points do. **Goal Bonus** and **Crash Pen** once.
   * Per decision: **Alive**, **Time Pen**, **Clearance** (rises to its full value as an object comes nearer than one robot length), **Attitude Pen** (leaning, 1 = upside down, plus spinning, 1 = 10 rad/s), **Effort Pen** (sum of squared power shares) and **Smoothness** (sum of squared changes of the commanded share).
   * Because they count per decision, a higher Brain Rate makes the per-decision ones weigh more.
   * Preview and training use the same `Judge`, so the score in Preview is the one training sees.
2. **Tier 2 (`trainer/reward_runner.py`):** If enabled, passes batched `[N, ...]` PyTorch views of the post-step state dictionary, `actions`, and `base_reward` into the user's `custom_reward(state, actions, base_reward)` function once per `Brain Hz` tick. Validated on **Apply** with dummy `[2, ...]` tensors so shape or key typos are caught immediately in the editor.

### Termination vs. Time-Limit Truncation
* **What ends an episode** (`EpisodeEnd`): touching the goal, a crash, or `Max Episode`. Crashes are: touching a kill zone, a part touching the ground or an object while its touch rule is `Crash`, falling off the terrain, unstable physics. They are looked for after every physics step.
* **Touch rules** (`core/touch_rules.h`): every part has one for the ground and one for objects: `Allowed`, `LosePoints` or `Crash`. `Automatic` is a guess that never looks at names: whatever moves against the body (wheels, rolling balls, legs, and what is attached to them) may touch the ground, the body and what is fixed to it may not, and nothing may touch objects.
  * It is often wrong for planes (flaps) and drones (landing legs), so the user decides. Files only hold what the user chose.
  * `LosePoints` costs the **Touch Pen** per second and part, measured in every physics step. **Clearance** leaves out parts that may touch objects.
* **Starts** are spread over the spawn point's box and turned by up to its `Yaw Jitter`, never inside an object. The seed is made from robot and episode, so every run is the same. Preview starts in the middle; with a brain, its next episodes start elsewhere.
* **Trained brains outside training** (`core/brain.h`): Preview and the success test (`core/success_test.h`, 100 robots with one episode each) run the network with `trainer/brain.py`, in the same Python and from the same generated code as training. The network is written again from `checkpoints/<run>/trained/`, a copy of the project; code inside a checkpoint is never run, because a project may come from someone else.
* `RobotPool::Results()` says for each robot whether its episode ended and how. `TimeUp` is a truncation, everything else a real end.
* In GAE / SAC targets, `truncated` steps bootstrap $V(s_{\text{terminal\_obs}})$ before auto-resetting the fork, preventing artificial value boundary bias on survival tasks.

### Actor-Critic PPO Core Loss
Users wire only the **Actor** in the Blueprint (`obs -> action_mean` in `[-1, 1]`, paired with learnable log-std $\log \sigma$); `rl_loop.py` auto-constructs the Critic $V(s)$ sharing normalized inputs:
$$\mathcal{L} = -\mathbb{E}\Big[\min\big(\rho_t(\theta) A_t,\; \text{clip}(\rho_t(\theta), 1-\epsilon, 1+\epsilon) A_t\big)\Big] + c_v \text{MSE}(V_\phi(s_t), R_t) - c_e \mathcal{H}(\pi_\theta(\cdot \mid s_t))$$

---

## 7. Critical Implementation Gotchas
1. **Cross-Platform `SDL_GPU` Shaders (Metal MSL + Vulkan SPIR-V):** Our 3D robotics viewport only needs ~3 lightweight graphics pipelines (lit heightfield/mesh, unlit 3D debug lines & translucent cones, ground grid). Embed precompiled **MSL** source strings (for macOS Metal) and **SPIR-V** bytecode arrays (for Linux/Windows Vulkan, plus optional DXIL bytecode if Windows D3D12 fallback is triggered) directly in `studio/shaders/` C++ headers so runtime startup requires zero external shader compiler tools (`glslang`/`dxc`/`shaderc`). Also note Metal/Vulkan clip-space NDC (`Z in [0, 1]`, top-left texture UV origin) when configuring `glm::perspectiveZO` (`GLM_FORCE_DEPTH_ZERO_TO_ONE`).
2. **No MuJoCo Global Callbacks:** `mjcb_passive` and `mjcb_control` are shared by all scenes and threads of the program. Forces that MuJoCo does not know are written to `xfrc_applied` of the own `mjData` before each step instead (see `Simulation::ApplyAir()`).
3. **Fork Compatibility for ImGui Ecosystem:** Pin `SDL3`, `imgui` (`docking`, using built-in `imgui_impl_sdl3` + `imgui_impl_sdlgpu3`), `ImGuizmo`, `implot`, `imgui-node-editor` (pinned `develop` commit; 0.9.x opens dropdowns in the wrong place and cannot set the zoom), and `ImGuiColorTextEdit` to tested tags/commits in CMake `FetchContent`. Note that `ImGuizmo`, `ImPlot`, `imgui-node-editor`, and `ImGuiColorTextEdit` emit pure `ImDrawList` geometry and are 100% graphics-API agnostic across Metal and Vulkan.
4. **Enforce Headless `core` Target in CMake:** Build `core` as its own CMake target with **only** `libmujoco` and C++20 STL headers linked—if anyone accidentally `#include`s an `SDL3`, Metal, Vulkan, or ImGui header inside `core/`, the build must fail immediately.
5. **A training outlives the studio on purpose.** Never tie `boron_trainer` to its parent. Python workers it starts later must end with it, not with the studio.
