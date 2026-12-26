# Keyboard shortcuts and gestures

Shortcuts apply when their action is available. The Outliner, Material Editor,
Python editor and Prman IPR have focus-specific controls. The key names
below follow Stageviz's Qt shortcut definitions. On macOS, Qt maps the
standard Ctrl shortcuts to Command. Viewport orbit and zoom gestures also
accept the Meta modifier.

## Files and layers

| Shortcut | Action |
| --- | --- |
| Ctrl+N | New stage |
| Ctrl+O | Open |
| Ctrl+R | Reload |
| Ctrl+W | Close stage |
| Ctrl+Q | Exit |
| L | Layer Editor |
| Ctrl+S | Save layer |
| Ctrl+Shift+S | Save layer as |
| Ctrl+Alt+S | Save layer copy as |
| Ctrl+M | Merge into stage |
| Ctrl+Shift+M | Merge flattened |
| Ctrl+E | Export stage |
| Ctrl+Shift+E | Export selected |
| Ctrl+Alt+E | Export visible |
| Ctrl+Alt+I | Export image |
| Ctrl+C | Copy viewport image |
| Alt+A / Alt+P | Set All or Payload load policy |

## Stage editing and selection

| Shortcut | Action |
| --- | --- |
| Ctrl+Shift+N | Create an Xform |
| Ctrl+D | Duplicate selected prims using Copy |
| Delete | Delete selected prims |
| Ctrl+Z / Ctrl+Shift+Z | Undo / redo |
| Ctrl+A / Ctrl+Shift+I | Select all / invert selection |
| Alt+Up | Select parent |
| H / Shift+H | Hide selected / hide recursively |
| I | Isolate |
| Y / Z | Set stage up axis to Y / Z |
| Alt+L / Alt+U / Alt+N | Load payloads / unload payloads / load neighbors |
| Alt+C / Alt+V / Alt+Shift+C | Capture visible paths / select captured paths / clear the capture |
| Shift+1 through Shift+9 | Choose one of the first nine values with a shortcut in the current selection's Variant menu |

In the Outliner, **Tab** starts renaming, **Up/Down** moves selection and
**Shift+Up/Down** extends it. **Shift-click** selects a range and
**Ctrl/Meta-click** toggles rows in the selection.

## Main viewport and display

| Shortcut | Action |
| --- | --- |
| A / F / V | Frame all / frame selected / reset view |
| Q / W / E / R | Select / Move / Rotate / Scale |
| S in the viewport tools | Toggle Sample |
| Esc in the viewport tools | Return to Select from Move, Rotate, Scale, Pivot, or Sample |
| G | Toggle grid |
| `+` (or `=`) / `-` | Step exposure up / down through the EV presets |
| Shift + `+` / Shift + `-` | Step gamma up / down through the gamma presets |
| 1 / 2 / 3 / 4 | Low / Medium / High / Very high complexity |
| Alt+S / Alt+W | Shaded / wireframe |
| D / Shift+D / Alt+D | Toggle dome light / toggle dome background / use default HDRI |
| Ctrl+L | Load HDRI |
| Shift+L | Toggle scene lights |
| O | Toggle ambient occlusion |
| Shift+S | Toggle scene shaders |
| Alt+1 / Alt+2 / Alt+3 / Alt+4 / Alt+5 | Scene / Clay / Chrome / Glossy / Reflection material display |
| Space | Toggle side panels |
| Ctrl+Space / Shift+Space / Alt+Space | Toggle Stage statistics / GPU performance / Camera axis |
| M / P / Shift+P / Backtick | Toggle Material Editor / Python / Progress / Console |

Double-click a floating Material Editor, Prman IPR, Progress, Python or
Console title bar to maximize or restore the window.

| Gesture | Action |
| --- | --- |
| Alt+left-drag | Orbit around the current pivot |
| Middle-drag | Pan |
| Wheel or Alt+right-drag | Zoom |
| Left-click or left-drag with Sample active | Sample viewport color in the tools panel |
| Click the viewport sample swatch | Copy the coordinates, linear RGBA, and 8-bit display RGB |
| Right-click with Sample active | Exit Sample |
| Alt+left-double-click | Center the view on the picked surface and set the orbit pivot |
| Alt+Shift+left-double-click | Set the active USD camera's depth-of-field focus distance |
| Drag to sweep / Shift+drag to sweep | Select a region / extend the selection |
| Shift held at the start of a Move-handle drag | Copy the selection as you drag |
| Press and release Shift during a transform drag | Toggle snapping. The default increments are one scene unit for Move, one degree for Rotate and one unit for Scale. Copy dragging uses free movement. |
| Trackpad scroll / Shift+trackpad scroll | Pan / zoom |
| Trackpad pinch on macOS | Zoom |
| Right-click | Open the viewport context menu |

## Material Editor

| Shortcut or gesture | Action |
| --- | --- |
| A / F / R in the graph | Frame all nodes / frame selected nodes / rebuild the graph |
| Delete or Backspace in the graph | Delete selected editable nodes |
| Middle-drag / wheel in the graph | Pan / zoom |
| Trackpad scroll / Shift+trackpad scroll in the graph | Pan / zoom |
| Shift+wheel over swatches | Resize swatches |
| Ctrl+A in the browser | Select all materials in the current browser view |
| Tab in the browser | Rename the selected material |
| Ctrl/Meta-click or Shift-click in the browser | Toggle material selection or extend it as a range |
| Double-click a material swatch | Reveal the network pane and open or focus the material graph |
| Left-drag a material swatch | Reveal the network pane and drag the material. Drop onto the network pane to open its graph |

The graph and swatch browser also support trackpad pinch on macOS.

## Python, Console and dialogs

| Shortcut or gesture | Action |
| --- | --- |
| Ctrl+Return in Python | Run the script |
| Ctrl+F in Python or Console | Focus the search field |
| Return / Shift+Return in the search field | Find next / previous |
| Escape in the search field | Return focus to the Python editor or Console log |
| F3 / Shift+F3 in Console | Find next / previous |
| Ctrl+A / Ctrl+C in a Python or Console log | Select or copy log text |
| Y / N in a Stageviz Yes/No prompt | Choose Yes / No |
| Left-drag a numeric field | Scrub its value |
| Shift while scrubbing a numeric field | Scrub at one tenth speed |
| Ctrl while scrubbing a numeric field | Snap to whole numbers |
| Double-click a numeric field | Enter a value directly |

## Prman IPR

| Shortcut or gesture | Action |
| --- | --- |
| A with focus in the image viewer | Fit the image |
| Wheel | Zoom at the pointer |
| Middle-drag | Pan at any zoom level, including Fit |
| Left-drag | Zoom to the drawn rectangle |
| Left-drag in Pick mode / right-click | Sample pixels / exit Pick mode |
