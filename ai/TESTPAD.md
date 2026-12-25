# Testpad: `Boron`

Tests done by looking and clicking in the real app. Run them before starting a bigger feature, or whenever the user asks. The automatic tests (`ctest`) check the parts; this checks that the product works for a person.

* **Quick round:** the tests marked **Q**, about the main path from a new project to an exported brain.
* **Full round:** everything.
* **One area:** for example only `Import limits`.

**Who:** `C` = Claude can do it with `--play` (below). `U` = the user has to do it, because it needs a visible window, the system's own windows or a judgment about how it feels.

**When a feature is added or changed,** add or change its test here in the same commit.

## Before you start
1. Build, and run the automatic tests: `cmake --build build -j` and `ctest --test-dir build -j8`.
2. **Never use the user's projects, settings or running Boron.** Work in a new empty folder, called `T` below.
3. Make the test models (about 3 s, 760 MB at most): `python3 tools/make_test_models.py T/models`.
4. For the disk space tests, use a small disk of about 300 MB, never the computer's own one. A small USB stick works everywhere. On macOS a disk image does too:
   ```bash
   hdiutil create -size 300m -fs APFS -volname BoronTest T/small.dmg
   ```
   ```bash
   hdiutil attach -nobrowse T/small.dmg
   ```

### Clicking without a visible window
```bash
BORON_CONFIG_DIR=T/config ./build/boron_studio --play < steps.txt
```
Boron then does one step per line and answers `ok` or `error` with the reason. All steps are listed in `studio/play.h`:
```
click 118 769          # places are in points, from the top left corner
drag 527 446 620 446
type Test_Rover
key Ctrl+S             # Ctrl is Cmd on a Mac
pick T/models/good.stl # the answer to the next file or folder window
wait 2
shot T/picture.bmp     # look at it before clicking on
quit
```
* It only starts with `BORON_CONFIG_DIR` set. New projects then go into `T/config/projects`.
* Take a picture after every step that changes the screen, and look at it. Do not reuse places from an earlier run: they move when the window changes. On a Retina screen, halve the picture's pixels to get points. A click on the wrong place also answers `ok`, so only the picture tells whether it worked.
* To look between steps, keep it open with a named pipe instead of a file.

### Afterwards
* Stop every training you started, and only those.
* Take the test disk off (`hdiutil detach /Volumes/BoronTest`) and delete `T`.
* Fill in `Last runs` below. Write `not run` for what was skipped, never `passed`.

## 1. Projects
| # | Who | Do | Must happen |
| :--- | :--- | :--- | :--- |
| 1.1 Q | C | `+ New Project`, `Ground Rover Maze`, name it, check `Target:`, `Create Project` | The suggested name follows the template. Opens in Edit Mode with a rover in a walled maze, spawn point and goal |
| 1.2 Q | C | Move a wall, `Ctrl+S`, `File > Close Project`, open it again from `Recent Projects` | `File:` goes from `Unsaved changes` to `Saved`; the wall, the camera and the selection are as before |
| 1.3 | C | Change something, then close the project | Asks to save. `Cancel` stays, `Don't Save` leaves the file as it was |
| 1.4 | C | `File > Export .brn Package...`, then `Import .brn Package` on the Welcome screen | The imported project looks the same, models included |
| 1.5 | C | `Import Environment` and `Import Robot Rig` from another project | Only that half is replaced; one `Ctrl+Z` takes it back |
| 1.6 | C | Autosave every 30 s, change something, wait until the status bar says `copy from`, stop the test Boron by its process id, open the project again | `Unsaved Changes Found`; `Restore` brings the change back, `Discard` the saved state |

## 2. Hierarchy and Content Browser
| # | Who | Do | Must happen |
| :--- | :--- | :--- | :--- |
| 2.1 Q | C | Select a row, `Ctrl+D`, `F2` and a new name, `Delete`, then `Ctrl+Z` until all is back | Each action is one undo step, and nothing else changes |
| 2.2 | C | Ctrl-click and Shift-click rows, drag them into a `Container` | All go along, in order, and stay in the same place in the world |
| 2.3 | C | Hide a wall with the eye, open Preview | The wall is gone there too. Undo brings it back |
| 2.4 | C | Lock an object, click it in the 3D view | The click goes through it; the Hierarchy still selects it |
| 2.5 | C | Double-click a tile, then drag one into the 3D view | Added under the selected row; the dragged one lands where it was dropped |
| 2.6 | C | Drag an engine onto the `Environment` | Refused, with a tooltip that says why |
| 2.7 | C | Search in the Hierarchy and in the Content Browser, `Grid` / `List`, drag the top edge | Lists what matches; the height stays after reopening |

## 3. 3D view, engines and sensors
| # | Who | Do | Must happen |
| :--- | :--- | :--- | :--- |
| 3.1 Q | C | Click an object, `W`, `E`, `R`, drag the handles, `F` | Moves, turns and scales it; the camera glides to it |
| 3.2 Q | C | Click the icon of a sensor | Selected in the Hierarchy too; its rays and range show |
| 3.3 | C | Drag a sensor's icon over the robot, then with a mirrored one | Sticks to the surface and points outward; the partner goes to the other side |
| 3.4 | C | `Point Along`, `Turn`, `Tilt`, `Put on Surface` | The line in the 3D view follows |
| 3.5 | C | `Try It` on a hinge with limits | Moves only as far as the limits, and goes back after an edit |
| 3.6 | C | `Min Power` 0 and `Max Power` 50, drive it in Preview | Pushes only forward, half as strong |
| 3.7 | C | `Max Speed` on a wheel, full power in Preview | The robot stops getting faster at that speed |
| 3.8 | U | Orbit, pan, zoom and place parts by hand | Smooth, and nothing jumps |
| 3.9 Q | C | Add an `Object_Tracker` to the robot, choose a wall in `Follows`, open Preview and drive | A line goes to the wall; the Live panel shows its distance and direction, and both change |
| 3.10 | C | Add a `Depth_Grid`, `Columns` 16, `Rows` 12, open Preview in front of a wall or tree | Its frame shows in the 3D view; the Live panel shows a picture with the near things bright |
| 3.11 | C | A hinge with limits: `Brain Sets` `Angle` | `Min Power` and `Max Power` disappear, and a line explains it |
| 3.12 | C | Two engines: `Follows` the first, `Follows With` -100 %, open Preview, move the first | The second moves the other way, its own slider is grey, and the Blueprint counts one output |

## 4. Blueprint
| # | Who | Do | Must happen |
| :--- | :--- | :--- | :--- |
| 4.0 Q | C | Open the `Blueprint` of a new project from a starter | It is wired already, with no problems, and can be compiled |
| 4.1 Q | C | Delete the last `Linear` node. Drag from the dot at the right of the `State & Sensors` header to empty space, choose `Linear`, set `Outputs` to the number of engines, connect it to `Engine Outputs` | The problem count disappears |
| 4.2 | C | Set `Outputs` to another number | Red border and `!`; the Inspector says which number it needs. `Validate Graph` goes there |
| 4.3 Q | C | `Compile to PyTorch` | `The network works with PyTorch ...`, and the code is shown |
| 4.4 | C | Untick an engine in `Engine Outputs` | It gets `Fixed Power` and the size of the network's output changes |
| 4.5 | C | `Auto-Layout`, `Fit`, zoom, `Ctrl+Z` | Nodes line up; undo puts them back |

## 5. Preview
| # | Who | Do | Must happen |
| :--- | :--- | :--- | :--- |
| 5.1 Q | C | Open `Preview`, drag both motor sliders to 50 % | The robot stands on the ground, then drives without tipping over, until it hits a wall; score, sensors and speed change |
| 5.2 | C | `Pause`, `0.25x`, `Reset`, `Rays`, `Forces`, `Follow` | Each does what it says; `Reset` goes back to the start |
| 5.3 Q | C | Go `Train` → `Preview` → `Edit` → `Preview` | The ground is visible every time |
| 5.4 | C | `Aerial RC Flight`: thruster at full power, then move `Aileron_L`, `Elevator` and `Rudder` | It gets faster and the lift arrows grow; each flap goes to its angle and steers, and the right aileron goes the other way than the left one |
| 5.5 | C | Give a part no weight, open Preview | Stops and says which part; `Show in Edit Mode` goes there |

## 6. Training
Use a new rover project; its blueprint is ready. 20 to 30 seconds are enough: this checks that it runs, not that it drives well.

| # | Who | Do | Must happen |
| :--- | :--- | :--- | :--- |
| 6.1 | C | Delete the wire to `Engine Outputs`, open `Train` | `The blueprint is not finished`, and `Start Training` is greyed out |
| 6.2 Q | C | `Start Training`, wait 15 s | Episodes, curves and `Last Checkpoint` go up; the robots move in their views |
| 6.3 Q | C | `Pause`, wait, `Resume` | The time and episodes stand still, then go on. Both buttons stay in place |
| 6.4 | C | `Robots on Screen` 1, 2, 4, 8, choose another robot, `Best Lately`, `Hold`, `4x` | The views change, the training does not |
| 6.5 Q | C | While it trains: `File > Close Project`, then quit Boron and start it again | Still under `Trainings in the Background` with more episodes; `Watch` opens it |
| 6.6 Q | C | `Stop`, then `Go On` | Goes on from the last checkpoint, not from zero |
| 6.7 | C | Stop, change a mass, open `Train` | Lists the change; offers `Go On With Changes`, `Go On As Before` and `Start From Scratch` |
| 6.8 | C | Stop, add a sensor that the network reads, open `Train` | Says what does not fit; `Go On With Changes` is missing |
| 6.9 | C | Start trainings in two projects | Both are listed; the second one warns that they share the computer |
| 6.10 | U | Leave it for an hour or more on a scene that can be solved | The score rises, and the computer stays usable |

## 7. The trained brain
| # | Who | Do | Must happen |
| :--- | :--- | :--- | :--- |
| 7.1 Q | C | Preview, `Who Drives`: `Brain` | It drives by itself; the motor sliders move and cannot be dragged |
| 7.2 | C | `Start Test` | 100 episodes, then how often it reached the goal and how the others ended |
| 7.3 | C | Delete one wheel engine and add another, choose `Brain` again | Says that it does not fit; `Connect Brain` opens and connects it |
| 7.4 Q | C | `File > Export Brain...`, `Export Brain` | `PyTorch` is `Checked`, `ONNX` is `Checked` or `Not checked`; the folder has the files |

## 8. Import limits
With the files from `tools/make_test_models.py`, using `+ Import...`. To see the warnings, double-click the imported tile.

| # | Who | File | Must happen |
| :--- | :--- | :--- | :--- |
| 8.1 Q | C | `good.stl` | Imported and added without a warning |
| 8.2 | C | `too_large.glb` | Refused: 501 MB, at most 500 MB. Nothing is copied into the project |
| 8.3 Q | C | `too_many_triangles.stl` | Refused: 5,000,001 triangles, at most 5,000,000 |
| 8.4 | C | `many_triangles.stl` | Warns: 1,200,000 triangles. `Add` still works |
| 8.5 | C | `many_pieces.obj`, tick `Keep pieces separate` | Warns: 250 pieces. `Join Into One` unticks it and the warning goes |
| 8.6 | C | `tiny.stl` | Warns that it is 2 mm large. Gone after choosing `Metres` |
| 8.7 | C | `large_picture.obj` | Says that the picture is shown smaller; the file itself stays 5000 px |

## 9. Disk space check
With a project on the small test disk. Fill the disk with a file (`dd if=/dev/zero of=/Volumes/BoronTest/filler bs=1m count=...`), and delete that file to free it again.

| # | Who | Free | Do | Must happen |
| :--- | :--- | :--- | :--- | :--- |
| 9.1 Q | C | About 250 MB | Import `good.stl` | Works, and says how little is free |
| 9.2 Q | C | Nothing | Change something, `Ctrl+S` | Says that the disk is full. `Unsaved changes` stays, `project.json` is untouched, no `.tmp` file is left. After freeing space, `Ctrl+S` works |
| 9.3 | C | Less than needed | Export a `.brn` of a project with a large model | `It needs ..., but only ... is free`, and no file is left |
| 9.4 | C | Less than needed | Import that `.brn` onto the disk | Refused before anything is unpacked |
| 9.5 | C | Below 200 MB | Open `Train` | Refused: `Free some before training` |
| 9.6 | C | 200 MB to 2 GB | Open `Train`, then `Export Brain` | Both warn, and both work |

## 10. Look and feel
| # | Who | Do | Must happen |
| :--- | :--- | :--- | :--- |
| 10.1 | C | Pictures of every screen at 1280 × 800 and 1920 × 1080 | No cut-off or overlapping text |
| 10.2 | C | Compare with `docs/design/boron_product_ui.html` | The same, apart from the known differences in `ai/UI_UX_SPEC.md` |
| 10.3 | C | Press `Esc` in a dialog, also with a list open or a field being edited | Closes the list or ends the editing first, then the dialog |
| 10.4 | U | The system's own windows: open a folder, pick a file, drop a file on the window | They open, and the choice arrives |

## Known and left as they are
* Rover projects made before 2026-12-26 keep their strong motors (`Max Torque` 12) and can tip over. New ones have 1.5.

## Last runs
Newest first. Keep the last ten.

| Date | System | Round | Result |
| :--- | :--- | :--- | :--- |
| 2026-12-26 | macOS 27 | 1.1 (both starters), 3.9 to 3.11, 4.0, 5.1, 5.4 | Passed. 3.10 with the usual 8 x 8 grid, 3.11 by looking at the servos of the plane, 4.0 without compiling, 5.4 without power and only the ailerons (power and the other flaps in the automatic tests). Nothing was trained |
| 2026-12-25 | macOS 27 | 1.1, 5.1, 6.3, 6.6, 8.1, 10.3 | Passed, after the fixes for what the run below found. 10.3 with an open list; a field being edited only in the automatic tests |
| 2026-12-25 | macOS 27 | Quick, 8, 9 | Passed, with 3.1 only for moving (`E` and `R` not run). Also passed: 6.1, 6.7 (with a moved tree). 8 and 9 all passed. Everything else: not run |
