# Safety Rule Book: `Boron`

Limits and safeguards that protect the user's computer, work and robots.

**Status words:** `Done` = in the app today. `Change` = exists, but should become the rule below. `Planned` = not built.
Numbers for planned rules are starting points for low-end machines, not measurements. Adjust them after testing.

## How limits behave
* **Warn** when something is only slow. **Block** only when it could crash the app, lose work or run unsafe code.
* Every message states the limit, the actual value and how to fix it.

## 1. Imported 3D files
| Rule | Limit | Status |
| :--- | :--- | :--- |
| File size | Warn above 100 MB, block above 500 MB | Change (blocks above 1 GB) |
| Triangles per model | Warn above 1 million, block above 5 million | Change (STL and OBJ block above about 16 million) |
| Texture size | Shrink to 4096 px and tell the user | Change (skipped above 8192 px) |
| Separate pieces per model | Warn above 200, offer to join them | Planned |
| Real-world size | Warn below 1 cm or above 1 km (usually wrong units) | Planned |
| Damaged geometry | Reject invalid numbers and out-of-range data | Done |

## 2. Projects and packages
| Rule | Limit | Status |
| :--- | :--- | :--- |
| Unpacking `.brn` | At most 4 GB and 20,000 files, with checked file paths | Done |
| Saving and exporting | Write to a temporary file first, then replace | Done |
| Newer project versions | Refuse with a clear message | Done |
| Older project versions | Keep a backup before converting | Planned |
| Total project size | Warn above 2 GB | Planned |
| Disk space | Check before importing, saving or exporting | Planned |
| Autosave | Safety copy of unsaved changes every minute (30 s, 5 min or off in Settings), offered after a crash | Done |

## 3. Scene and robot
| Rule | Limit | Status |
| :--- | :--- | :--- |
| Objects in a scene | Warn above 1,000 | Planned |
| Engines and sensors | Warn above 64 of either | Planned |
| Part mass | Block zero or negative; warn when one part is over 10,000 times lighter than another (unstable physics) | Done |

## 4. Simulation and training
| Rule | Limit | Status |
| :--- | :--- | :--- |
| Parallel instances | At most 256 in a project | Done |
| Parallel instances | Warn above the number that a speed test found best, or above the processor's threads when not tested | Done |
| Other trainings running | Warn that each one can get slower | Done |
| Trainings of one project | One at a time | Done |
| Training priority | Below the studio and other programs | Done |
| Memory | Estimate before training; warn above the free memory, refuse above all memory (robots only; `Compile to PyTorch` checks the network by itself) | Done |
| Disk space for training | Warn below 2 GB, refuse below 200 MB | Done |
| Invalid values (NaN, infinity) | Reset that run or pause training, and say why | Done in Preview; training restarts that robot and counts it |
| Checkpoints | Keep the best and the latest 10; pause if less than 200 MB of disk space is free | Done |
| Broken network | Stop and say so when learning only gives endless values; earlier checkpoints stay | Done |
| Heat and battery | Warn on battery; keep two processor threads free for the app | Done |

## 5. Custom Python code
**These must be in place before custom code can run.** Planned unless marked.
* Never run code from an imported project automatically. Show it and ask first: it could access the user's files.
* Stop stuck code after a time limit without closing the app.
* **Done:** names from a project cannot become code in a generated network, and Python runs outside the studio with a time limit.
* **Done:** trained models are loaded as weights only, because some PyTorch files can run hidden code.
* **Done:** the network's code always comes from Boron itself, never from a checkpoint in the project.

## 6. Real robots (exported brains)
* **Done:** the engine limits are exported with the brain (`io_manifest.json`), and `run_brain.py` caps its outputs to them. `max_power` lowers the cap for first tests.
* **Done:** on a missing or invalid value, `run_brain.py` gives the safe power chosen per engine. Zero is not always safe: a drone would fall.
* **Done:** the export dialog, `README.md` and `run_brain.py` remind the user to test with low power and an emergency stop first.
* **Done:** an exported brain appears only after its PyTorch files decided like the original. The ONNX file is marked `Not checked` when nothing on the computer can run it.
* `policy.onnx` alone has none of these limits; `README.md` says so.
* Planned: noticing a sensor that is stuck on one value, or readings that come too late.

## 7. Privacy
Rules to keep; not yet audited.
* Projects stay on the computer unless the user chooses to share them.
* **Done** for exported brains: no folder paths or user names (tested). They do contain the names that the user gave to the project, parts, engines and sensors.
* Other exports leave out personal folder paths and user names.

## Build first
1. Import limits (section 1)
2. Disk space check
