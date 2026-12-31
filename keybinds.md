# Onora Keybinds

All editor shortcuts are disabled while text input is active or while Play mode is running unless noted.

| Area | Key / Input | Behaviour |
|---|---|---|
| General | `Ctrl+K` | Open/toggle the command palette (edit mode only). |
| General | `G` | Toggle the viewport ground grid on/off. |
| General | `Ctrl+1` | Switch to the **Level** layout preset. |
| General | `Ctrl+2` | Switch to the **Material** layout preset. |
| General | `Ctrl+3` | Switch to the **Lighting** layout preset. |
| General | `Ctrl+4` | Switch to the **Clean** layout preset. |
| General | `Ctrl+S` | Save the active scene. If the scene is not a JSON scene or has no path, opens Save As. |
| General | `Ctrl+Shift+S` | Force Save Scene As. |
| General | `Ctrl+Z` | Undo. |
| General | `Ctrl+Shift+Z` | Redo. |
| General | `Ctrl+Y` | Redo. |
| General | `Ctrl+D` | Duplicate the selected entity/entities. Offset is `0.5 m` normally, or the greybox grid value while a greybox tool is active. |
| General | `Ctrl+R` | Reload the active scene from disk, clearing selection and undo history. |
| General | `Delete` / `Backspace` | Delete the selected entity/entities or selected light. |
| General | `F` | Focus the viewport camera on the selected entity/light. |
| General | `F5` | Reload the game module. |
| General | `Esc` | Cancel the current greybox/opening/box-select/resize drag; otherwise exit the active greybox tool. In Play mode, mapped to the game `Quit` action (stops Play mode with the current input config). |
| Tools | `Q` | Select tool. Also exits greybox/opening placement. |
| Tools | `W` | Move tool. Also exits greybox/opening placement. |
| Tools | `E` | Rotate tool. Also exits greybox/opening placement. |
| Tools | `R` | Scale tool. Also exits greybox/opening placement. |
| Greybox | `B` | Activate the greybox **Box** tool. |
| Greybox | `Shift+B` | Cycle greybox tools: `None → Box → Floor → Stairs → Ramp → Door Opening → Window Opening → None`. |
| Greybox | Left click + drag on ground/surface | Create a Box, Floor, Stairs, or Ramp using the active greybox shape. Release commits one undo step. |
| Greybox | Left click + drag on a greybox wall face | Mark a door/window opening rectangle (Door Opening or Window Opening tool). Release splits the wall into solid pieces and places an opening marker. |
| Greybox | Left click without drag on a wall face | Place a default opening: Door `1.0 × 2.1 m` from the floor, or Window `1.2 × 1.2 m` centered at the click height. |
| Greybox | Right click / `Esc` while dragging | Cancel the current greybox or opening drag without creating anything. |
| Selection | Left click | Select the entity or light under the cursor. |
| Selection | `Shift` + left click | Add/toggle an entity in the multi-selection in the viewport or hierarchy. |
| Selection | `Q` + left drag | Box-select mesh entities whose projected bounds intersect the marquee. |
| Selection | Left drag from empty space (any tool) | Start a box selection. |
| Selection | `Shift` + box-select drag | Add intersecting entities to the current selection. |
| Selection | Small box-select drag | Treated as a click-select/toggle at the cursor. |
| Transform | Gizmo drag | Move, rotate, or scale the selected entity; with multi-selection, transforms the whole selection as a group around the primary selection. |
| Transform | `Ctrl` or `Snap` toggle | Enable gizmo snapping (translate `0.25 m`, rotate `15°`, scale `0.25`). |
| Transform | `[` | Rotate selection yaw `-15°`. Multi-selection orbits positions around the selection center. |
| Transform | `]` | Rotate selection yaw `+15°`. |
| Transform | `Shift+[` | Rotate selection yaw `-90°`. |
| Transform | `Shift+]` | Rotate selection yaw `+90°`. |
| Resize | Drag white face handle | Resize a single selected mesh along its local axis; the opposite face stays fixed. Hidden during Rotate tool and multi-selection. |
| Resize | `Ctrl` / `Snap` toggle | Snap resizing to the greybox grid. |
| Resize | `Shift` (while resizing) | Ignore nearby geometry snap suggestions; grid snap still applies if enabled. |
| Resize | `Alt` (while resizing) | Override all snapping for free resize. |
| Resize | `Esc` / right click while resizing | Cancel resize and restore the original transform/size. |
| Viewport camera | Right mouse drag | Look around (yaw/pitch). |
| Viewport camera | Mouse wheel over viewport | Adjust fly-camera speed (`0.5`–`25.0`). |
| Viewport camera | `W` / `S` | Fly forward/back while the viewport is hovered. |
| Viewport camera | `A` / `D` | Fly left/right. |
| Viewport camera | `E` / `Q` | Fly up/down. |
| Viewport camera | `Left Shift` | Hold for `2.5×` fly-camera speed boost. |
| Viewport interaction | Right click while opening/greybox/resize dragging | Cancel the active drag. |
| Viewport interaction | Drag a material asset onto the viewport | Assign that material to the entity under the cursor. |
| Command palette | `Up` / `Down` | Move selection through filtered commands/entities/assets. |
| Command palette | `Enter` | Run the selected item. |
| Command palette | `Esc` | Close the command palette. |
| Material editor canvas | `Left click` while holding `1` | Spawn `Constant` at the cursor. |
| Material editor canvas | `Left click` while holding `2` | Spawn `Constant2Vector`. |
| Material editor canvas | `Left click` while holding `3` | Spawn `Constant3Vector`. |
| Material editor canvas | `Left click` while holding `4` | Spawn `Constant4Vector`. |
| Material editor canvas | `Left click` while holding `S` | Spawn `ScalarParameter`. |
| Material editor canvas | `Left click` while holding `V` | Spawn `VectorParameter`. |
| Material editor canvas | `Left click` while holding `T` | Spawn `TextureSample`. |
| Material editor canvas | `Left click` while holding `U` | Spawn `TextureCoordinate`. |
| Material editor canvas | `Left click` while holding `M` | Spawn `Multiply`. |
| Material editor canvas | `Left click` while holding `A` | Spawn `Add`. |
| Material editor canvas | `Left click` while holding `D` | Spawn `Divide` (when `Ctrl` is not held). |
| Material editor canvas | `Left click` while holding `L` | Spawn `Lerp`. |
| Material editor canvas | `Left click` while holding `O` | Spawn `OneMinus`. |
| Material editor canvas | `Left click` while holding `E` | Spawn `Power`. |
| Material editor canvas | `Left click` while holding `P` | Spawn `Panner`. |
| Material editor canvas | `F` | Frame selected nodes, or frame all content if nothing is selected. |
| Material editor canvas | `Q` | Align selected nodes horizontally (same Y). |
| Material editor canvas | `P` | Toggle preview for the selected node (not available on the main output node). |
| Material editor canvas | `Ctrl+D` | Duplicate the selected node (not available on the main output node). |
| Material editor canvas | `Tab` | Open the node palette at the mouse position. |
| Material editor preview | Left drag | Orbit the preview camera. |
| Material editor preview | `L` + left drag | Move the preview key light instead of orbiting. |
| Material editor preview | Mouse wheel | Zoom the preview camera. |
| Material editor preview | Double-click | Reset preview orbit/light/zoom defaults. |
| Play mode (input config) | `W` / `S` / `A` / `D` | `MoveForward` / `MoveRight` axes. |
| Play mode (input config) | `Q` / `E` | `MoveUp` axis. |
| Play mode (input config) | `Space` | `Jump` action. |
| Play mode (input config) | `Left Shift` | `Sprint` action. |
| Play mode (input config) | Right mouse | `Look` action. |
| Play mode (input config) | Left mouse | `Fire` action. |
| Play mode (input config) | `Tab` | `ToggleCursor` action. |
| Play mode (input config) | `P` | `Pause` action. |
| Play mode (input config) | `R` | `Reset` action. |
| Play mode (input config) | `Esc` | `Quit` action; stops Play mode in the editor. |
| Launcher | `Ctrl+1` | Switch to the Projects tab. |
| Launcher | `Ctrl+2` | Switch to the Fab tab. |
| Launcher | `Ctrl+3` | Switch to the Engine tab. |
| Launcher | `Ctrl+4` | Switch to the Settings tab. |
| Launcher | `Ctrl+5` | Switch to the Asset Library tab. |
| Launcher | `Ctrl+R` | Refresh the current tab. |
| Launcher | `F5` | Refresh the current tab. |

## Notes

- Play-mode bindings come from `assets/input.json`; editing that file changes which keys trigger game actions.
- Editor fly-camera keys only apply while the viewport is hovered and the editor is not in Play mode.
- Snapping priority during resize: nearby geometry snap first, then grid snap if enabled, unless `Shift`/`Alt` overrides; `Alt` disables both geometry and grid snapping.
