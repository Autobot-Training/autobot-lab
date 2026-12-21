# UI / UX & Interaction Specification: `Autobot Lab`

This document specifies the user interface, layout hierarchy, precision rigging tools, Blueprint canvas workflows, and Simulation/Training Settings tab for `Autobot Lab`. The guiding design philosophy is:
* **Startup:** **Android Studio** Welcome Hub ergonomics (instant recent projects, clean project creation on disk, environment health check).
* **Workspace:** **Unreal Engine 4** editor & Blueprint ergonomics, **distilled strictly to physical robotics and neural network training** (zero game-engine bloat—no material graphs, lightmap baking, animation montages, or cinematic timelines).

---

## 1. Application Lifecycle & Startup Welcome Hub (`welcome_panel.h`)

When the application launches without a CLI project path, it opens in **`Launcher Mode`** (compact centered window, e.g., `960 x 620`, resizable) before entering the full maximized **`Studio Mode`** dockspace.

```text
+-----------------------------------------------------------------------------+
|  AUTOBOT LAB      |   [ + New Bot Project ]    [ 📂 Open Folder / .rsim ]   |
|-------------------+---------------------------------------------------------|
|                   |  🔍 Search recent projects...                           |
|  ● Projects       |---------------------------------------------------------|
|  ○ Templates      |  [Thumb]  Forest_RC_Plane          4 Engines • 2 Sensors|
|  ○ Python & Env   |           ~/AutobotLab/Forest_RC_Plane      2 hours ago |
|                   |---------------------------------------------------------|
|                   |  [Thumb]  Quadcopter_Wind_Hover    4 Thrusters • Radar  |
|                   |           ~/AutobotLab/Quad_Hover            Yesterday  |
|                   |---------------------------------------------------------|
|                   |  [Thumb]  Quadruped_Slope_Walk     12 Hinges • RayFan   |
|                   |           ~/AutobotLab/Quadruped_Walk       3 days ago  |
|                   |                                           [Open] [⋯]    |
|-------------------+---------------------------------------------------------|
|  ● Python 3.12 + PyTorch (CPU) Ready  •  10 Logical Cores Detected    v0.1  |
+-----------------------------------------------------------------------------+
```

### Welcome Hub Requirements
1. **`+ New Bot Project` Modal:**
   * **Project Name** (validates folder-safe slug) & **Parent Directory** (defaults to `~/AutobotLab/`, persisted in `app_config.h`).
   * **Starting Template:**
     * *Blank Terrain + Import `.glb`* (opens native OS file picker via `SDL_ShowOpenFileDialog` for the user's `.glb` immediately after creating the project folder).
     * *Empty Arena* (flat heightfield + Spawn A + Goal B).
     * *Starter RC Plane Course* (pre-rigged RC plane with 1 Thruster, 3 Hinges, wing Aero Surfaces, RayFan sensor, sculpted valley, and starter Blueprint so new users can hit **Preview / Train** in seconds).
   * Immediately initializes `<project_dir>/project.json`, `terrain.bin`, `assets/`, and `checkpoints/` on disk.
2. **`Open Folder / .rsim`:**
   * Uses `SDL3` native OS folder/file dialogs (`SDL_ShowOpenFolderDialog` / `SDL_ShowOpenFileDialog`) to accept either an existing project folder (`project.json`) or a single-file `.rsim` archive (prompts extraction target folder and opens it).
3. **Recent Projects List (`recent_projects.json`):**
   * Stored in OS user app-data (`~/Library/Application Support/AutobotLab/` on macOS, `~/.config/autobot-lab/` on Linux, `%APPDATA%/AutobotLab/` on Windows).
   * Displays auto-saved `thumbnail.png` (`256x144` `SDL_GPU` offscreen viewport texture readback on Save), project name, bot `.glb` & component summary (`Engines / Sensors`), path, relative timestamp, and hover actions: *Open*, *Reveal in Finder/Explorer*, *Remove from List* (plus a muted *"Missing"* badge with *Locate* if moved on disk).
   * **First-Launch Empty State:** Shows large visual cards for **Create Your First Bot** and **Try Starter RC Plane**.
4. **`Python & Env` Tab + Status Footer:**
   * Auto-discovers Python + `torch` + `onnx` (checking local `.venv`, `CONDA_PREFIX`, or user-configured interpreter path) and displays detected CPU core count. Allows browsing to a custom Python executable if needed.
5. **Round-Trip Switching:**
   * Inside Studio Mode, `File -> Close Project` (or `Switch Project...`) cleanly stops any active Preview/Training worker, prompts to save dirty edits, and returns to the Welcome Hub.

---

## 2. Distilled UE4-Style Studio Workspace Layout

Once a project opens, the window transitions to a Dear ImGui `DockSpace` styled with a crisp dark engine palette (slate grays `#181A1F` / `#21252B`, muted borders, high-contrast semantic accents).

```text
+---------------------------------------------------------------------------------------------------+
| [File▾] [Save] [Import .glb] [Export .rsim] [🧠 Export Brain] || [Edit] [▶ Preview] [⚡ Train] [👁 Live Watch] || 500/50 Hz | 8 Inst | 46k sps | 60 FPS |
+---------------------+-------------------------------------------------------+---------------------+
|   Scene Outliner    |  [ 3D Physics Viewport ]  [ Brain Blueprint ] [Reward]| [Details] [⚙ Settings] |
|---------------------|-------------------------------------------------------|---------------------|
| 🔍 Filter scene...  |  [W][E][R] [Local/World] [Snap▾] [Mirror: X▾] [HUD▾]  |                     |
| ▾ 🌍 Environment    |                                                       |  Context Inspector  |
|   • Heightfield     |                                                       |  for selected item  |
|   • Wind & Air      |                                                       |         OR          |
|   • PineTree_01..24 |            Interactive 3D Robotics Scene              |  Global Simulation, |
| ▾ 🏁 Course         |           (or UE4 Node Blueprint Canvas)              |  Instances, Timing  |
|   • Spawn_A         |                                                       |  & Trainer Settings |
|   • Goal_B          |                                                       |                     |
|   • KillBox_Floor   |                                                       |                     |
| ▾ 🤖 Robot Rig      +-------------------------------------------------------+                     |
|   ▾ Fuselage (.glb) |  [ + Component Shelf ]   [ 📈 Live Telemetry & Radar ]   [ ⏮ Scrubber ]     |
|     • NoseRadar     |  Drag-drop: Hinge | Piston | Thruster || RayFan | Sonar | Radar | Altimeter |
|     ▾ Wing_L        |             Aero Surface || Spawn A | Goal B | Kill Zone | Tree / Box Prop  |
|       • Thruster_L  +-----------------------------------------------------------------------------+
|       • Aileron_L   |
|     ▾ Wing_R (⇄)    |
|       • Thruster_R  |
|       • Aileron_R   |
+---------------------+
```

### Key Workspace Rules
* **Top Command Bar (Fixed):**
  * **Left:** File menu (`New`, `Open`, `Close Project`, `Import Environment from...`, `Import Robot from...`, `Export MuJoCo XML`), `Save`, `Import .glb`, `Export .rsim`, and primary **`🧠 Export Brain`** button.
  * **Center Mode Switcher:** Mutually exclusive **`Edit`** | **`▶ Preview`** | **`⚡ Train`** segmented pill, plus **`👁 Live Watch`** toggle (active during `Train`), `Pause`, and `Reset Episode`.
  * **Right Telemetry Pill:** Always-visible readout of `Physics / Brain Hz`, active `Instances`, training throughput (`steps/sec`), and foreground `UI FPS`.
* **Right Dock — UE4 Sibling Tabs (`[ Details ]` & `[ ⚙ Settings ]`):**
  * Never bury simulation or instance counts in modal preferences dialogs. **`Details`** inspects the currently selected Outliner object or Blueprint node; **`⚙ Settings`** configures scene-wide compute instances, timing rates, world physics, and RL training parameters right beside it.

---

## 3. Precision Rigging & Viewport Tooling (`viewport.h`, `inspector_panel.h`)

Rigging physical forces and sensors onto a 3D model must feel effortless, visual, and millimeter-accurate.

### A. Precision Snapping & Gizmos
* **Transform Shortcuts:** `W` (Translate), `E` (Rotate), `R` (Scale — disabled on physics joints where non-uniform scale breaks inertia), `Q` (Select), `Space` or toolbar button to toggle **Local vs. World** gizmo orientation.
* **Triangle-Accurate Attachment Snapping (`[Snap▾]`):**
  * **Surface + Normal Snap:** Raycasts against the `.glb` visual triangles so dragging a `Thruster` or `Sensor` onto a curved fuselage or wing edge seats it flush on the surface aligned with the local normal (or chord axis).
  * **Vertex / Edge-Midpoint / BBox-Center Snap:** Ideal for seating a `Hinge` engine directly along the straight seam between a wing and an aileron/flap, or centering a thruster on a nacelle face.
  * **Grid & Angle Quantization:** Toggleable position step (`1 mm`, `1 cm`, `10 cm`) and rotation step (`5°`, `15°`, `45°`, `90°`), plus exact `0.001 m` and `0.1°` numeric spinboxes in `Details` (with `Shift`-drag fine adjustment).

### B. Symmetry / Mirror Placement (`[Mirror▾]`)
* **Modes:** `Off`, **`Mirror X` (Left/Right Sagittal — default)**, `Mirror Y`, `Mirror Z`, or **`Radial-N` (`N = 2..8` around root vertical axis for multirotors/hexapods)**.
* **Visual Symmetry Guide:** Renders a faint translucent symmetry plane (or radial spokes) through the robot's root origin when Mirror Mode is active.
* **Behavior:**
  1. Dropping or moving `Thruster_L` on the left wingtip at `(-1.250, 0.080, -0.020)` with `(pitch = +2.0°, yaw = +3.0°)` automatically creates/updates `Thruster_R` at `(+1.250, 0.080, -0.020)` with `(pitch = +2.0°, yaw = -3.0°)`.
  2. Outliner marks mirrored partners with a **`(⇄)`** link badge.
  3. **Linked Specs, Independent Control:** Editing `Max Force (N)`, `Response Lag α (s)`, or sensor `Max Range` updates both partners in lockstep; clicking *"Unlink Symmetry"* breaks the link if an asymmetric rig is desired.

### C. Engineering HUD Overlays (`[HUD▾]`)
Toggleable 3D visualizers visible in `Edit`, `Preview`, and `Live Watch`:
1. **Center of Mass (`CoM`):** High-contrast yellow/black checkered sphere dynamically recomputed whenever part masses or positions change.
2. **Thrust Line-of-Action Rays:** Dashed orange rays extending through each Thruster's `mjsSite` axis, with a visual perpendicular moment-arm tick to `CoM` so engineers immediately spot unwanted pitch/yaw coupling before running physics.
3. **Aerodynamic Center & Lift/Drag Vectors:** Blue lift arrows and amber drag arrows on parts tagged with an **Aero Surface** modifier.
4. **Joint Axis & Deflection Arcs:** Protractor arc showing `[min_angle, max_angle]` and positive torque direction on every `Hinge` (and travel bar on every `Piston`).
5. **Collision Proxies:** Wireframe green capsules/boxes/cylinders showing what MuJoCo actually collides and raycasts against.
6. **Sensor Cones & Live Hits:** Translucent cyan FOV fans/cones in `Edit Mode`; distance-colored (`red = close` $\rightarrow$ `green = clear`) ray segments and hit dots in `Preview` and `Live Watch`.
7. **Wind Streaks & Reward Flight Trail:** Drifting wind particles + robot trajectory ribbon colored dynamically from green (positive step reward) to red (punishment).

---

## 4. UE4-Style Brain Blueprint Canvas (`blueprint_panel.h`)

### A. Drag-from-Outliner Part Nodes & Physical Feature Catalog
Users can either right-click on the canvas (`Add Node...`) **or drag any entity from the Scene Outliner directly onto the Blueprint canvas** to spawn a component node.

Clicking **`+ Add Feature Pin`** on a robot part node lets the engineer expose any combination of physical-world features (computed in local/body coordinates by default so policies generalize across world positions and headings):

| Category | Exposed Pin Name | Shape | Physical Meaning |
| :--- | :--- | :--- | :--- |
| **Body Kinematics & IMU** | `Local Linear Vel` | `[3]` | Velocity $(v_x, v_y, v_z)$ in the part's local frame (`m/s`) |
| | `Angular Vel (Gyro)` | `[3]` | Local roll, pitch, yaw angular rates $(\omega_x, \omega_y, \omega_z)$ (`rad/s`) |
| | `Local Accel (IMU)` | `[3]` | Proper linear acceleration in part frame (`m/s²`) |
| | `Gravity Dir (Local)` | `[3]` | Unit world-down vector projected into part frame (tilt/attitude without Euler gimbal lock) |
| | `Altitude (AGL / World)` | `[2]` | `[World Z, Clearance above terrain below]` (`m`) |
| **Aerodynamics & Wind** | `Local Airflow` | `[3]` | Relative air velocity $\mathbf{v}_{\text{surf}} - \mathbf{v}_{\text{wind}}$ in part frame (`m/s`) |
| | `Angle of Attack (α)` | `[1]` | Local wing angle of attack (`rad`) |
| | `Sideslip (β)` | `[1]` | Local lateral airflow angle (`rad`) |
| | `Dynamic Pressure (q)` | `[1]` | $\frac{1}{2}\rho \|\mathbf{v}_{\text{rel}}\|^2$ (`Pa`) — indicates control-surface authority |
| **Joints & Actuators** | `Joint Pos / Angle` | `[1]` | Current hinge angle (`rad`) or piston extension (`m`) |
| | `Joint Velocity` | `[1]` | Current hinge/piston rate (`rad/s` or `m/s`) |
| | `Actuator Current Force` | `[1]` | Actual lagged output $f / F_{\max} \in [-1, 1]$ (critical when lag $\alpha > 0$) |
| **Contacts** | `In Contact` | `[1]` | `1.0` if part is touching terrain/obstacle, else `0.0` |
| | `Contact Normal Force` | `[1]` | Total contact force magnitude on this part (`N`) |
| **Navigation (Goal B)** | `Goal Dir (Local)` | `[3]` | Unit direction vector toward Goal Zone B in robot root frame |
| | `Goal Distance` | `[1]` | Euclidean distance to Goal Zone B (`m`) |
| **Sensors ("Just Sensor")** | `RayFan Distances` | `[nray]` | Normalized hit distances `[0..1]` (`1.0` = clear) |
| | `Sonar Closest Echo` | `[1]` | Minimum normalized cluster distance `[0..1]` |
| | `Doppler Radar` | `[nray, 2]` | Flattened or `[nray, 2]` `(norm_range, radial_closing_vel)` |
| | `Altimeter Distance` | `[1]` | Normalized downward laser/ultrasonic range `[0..1]` |

### B. Pin Ergonomics, Visual Language & Nodes
* **Color-Coded Pin Types:**
  * Scalar `[1]` (`float`): **Mint Green**
  * 3D Vector `[3]` (`vec3`): **Gold / Amber**
  * Sensor Array `[nray]` / `[nray, 2]`: **Cyan**
  * Hidden Layer Tensor `[N]`: **Electric Blue**
  * Custom Override Node Header: **Vibrant Purple** with `CUSTOM PY` badge
* **Right-Click `Split Pin` / `Recombine Pin` (UE4 Pattern):**
  * Right-clicking any `[3]` vector pin splits it inline into three `[1]` scalar pins (`X`, `Y`, `Z`); right-clicking a split child recombines them.
  * Symmetrical actuators (`Thruster_L`, `Thruster_R`) can appear as individual `[1]` output nodes or a grouped `Wing Thrusters [2]` node.
* **Live Wire Feedback & Shape Inference:**
  * Every link badge displays the inferred tensor shape (e.g., `[64]`). Invalid dimension links turn **bright red** with a hover tooltip explaining the mismatch (`Expected [64], got [48]`).
  * During `Preview` and `Live Watch`, active wires render animated flow dots/glow scaled by mean activation magnitude, and output actuator bars show live `[-1, +1]` saturation meters right on the node!
* **Node Palette (Right-Click Canvas Search Menu):**
  * *Inputs:* Any Scene Part / Sensor / Trigger.
  * *Pre-Processing & Memory:* **`RunningNorm`** (recommended default after input `Concat`), **`HistoryStack (k=2..16)`**, `Clamp`, `Scale`.
  * *Neural Layers:* `Linear (Dense)`, `LayerNorm`, `Dropout`, `GRU`, `LSTM`.
  * *Activations & Math:* `Tanh`, `SiLU`, `ReLU`, `GELU`, `Sigmoid`, `Concat`, `Split`, `Add` (residual skip connections!), `Multiply`.
  * *Organization:* **Group Box** (comment header + color tint + **`Freeze Weights` padlock toggle**).
  * *Outputs:* Rigged **"Just Engine"** actuator targets (default `Tanh`-bounded `[-1, 1]` mapped to `[-F_max, F_max]`).
* **Double-Click Embedded Python Editor (`ImGuiColorTextEdit`):**
  * Standard node $\rightarrow$ read-only generated PyTorch code preview + **`Unlock / Convert to Custom (One-Way)`** button.
  * Custom node $\rightarrow$ editable Python `forward(self, x)` snippet + **`Apply & Validate`** button (runs `shape_validator.py` via worker daemon and highlights any error line inline in red).

---

## 5. The `[ ⚙ Settings ]` Tab & Export Modal (`settings_panel.h`)

Docked alongside `Details` on the right panel so engineers can tune compute budget, timing rates, physics globals, and training hyperparameters in one place:

### Section 1: Compute & Background Instances
* **`Parallel Instances (N)` Slider:** Range `1 .. 64` (with typed input override), showing hardware hint: *"Detected 10 logical cores — Recommended: 8 instances to keep UI at 60 FPS"*.
* **`Live Watch Mode` Summary:** Dynamically explains thread split (e.g., *"Live Watch ON: 7 max-speed headless instances + 1 real-time 60 FPS viewport instance"*).
* **`Worker Thread Priority`:** Segmented toggle: **`UI-Friendly (Recommended)`** (runs physics/RL worker threads at below-normal OS priority) vs. **`Max Compute`**.

### Section 2: Simulation & Brain Timing
* **`Physics Rate (Hz)`:** Slider + quick presets (`100`, `250`, `500` default, `1000 Hz`) displaying exact timestep (`dt = 2.00 ms`).
* **`Brain / Policy Rate (Hz)`:** Slider + quick presets (`10`, `25`, `50` default, `100 Hz`), automatically clamped to `<= Physics Rate` and displaying **`Action Repeat: 10 physics sub-steps per NN inference`**.
* **`Max Episode Duration (sec)`:** Default `30.0 s`.

### Section 3: Environment Physics
* **Gravity Vector (`m/s²`):** `X, Y, Z` inputs + presets (`Earth -9.81`, `Moon -1.62`, `Mars -3.72`, `Zero-G`).
* **Wind & Turbulence:** Base 3D wind vector (`m/s`), Gust Amplitude (`m/s`), Gust Frequency (`Hz`), plus per-fork wind randomization range.
* **Atmosphere:** Sea-level Temperature (`°C` / `K`) and Lapse Rate (auto-displays computed air density $\rho$ in `kg/m³`).

### Section 4: RL Trainer & Two-Tier Rewards
* **Algorithm:** `PPO` (default on-policy rollout) | `SAC` (off-policy replay buffer).
* **Learning Rate** & **Auto-Checkpoint Interval (batches)**.
* **Tier-1 Modular Reward Stack:** Checkboxes + weight sliders for:
  * `Goal Progress Shaping` & `Goal Reached Bonus`
  * `Alive Bonus / Pace Penalty`
  * `Attitude & Spin Stability`
  * `Actuator Effort & Smoothness`
  * `Crash / Kill-Zone Penalty`
* **`Edit Custom Python Reward...` Button:** Focuses the `[Reward]` center tab (`ImGuiColorTextEdit`) to enable/edit Tier-2 custom vectorized PyTorch reward logic.
* **Collapsible `Advanced RL Hyperparameters`:** `Rollout Steps per Instance`, `Mini-Batch Size`, `Update Epochs`, `PPO Clip ε`, `Discount γ`, `GAE λ`, `Entropy Bonus`.

### `🧠 Export Brain` Modal
Triggered from the top toolbar once a model has initialized or trained:
* Selects checkpoint (`Latest Weights`, `Best Mean Reward Checkpoint`, or specific saved `.pt`).
* Checkboxes for output targets: **PyTorch Standalone (`policy.py` + `weights.pt`)**, **Portable ONNX (`policy.onnx`)**, and **Hardware/IO Manifest (`io_manifest.json`)**.
* Writes directly to `<project_dir>/exports/<timestamp_or_name>/` (or custom folder / `.zip`) and offers a **`Reveal Export Folder`** button.
