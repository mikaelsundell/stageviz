# Independent Hydra rendering

Stageviz provides an independent Hydra preview API. It follows the active
viewport camera and renders the live composed USD stage, including unsaved
geometry and light edits. The editing viewport uses Storm.

**Create → Camera** adds a perspective USD camera named `Camera`
at the stage origin with a 36 × 24 mm filmback and a 50 mm lens. New cameras
start with depth of field off (`fStop = 0`). Exposure starts at the USD
defaults of f/1 and 1 second. The 180° motion shutter is set independently
using the stage frame rate. The camera has a fixed,
axis-aligned orientation and a pickable wireframe body and lens. Change
the camera's **projection** property to switch to orthographic. Y-up uses the
USD identity orientation.
Z-up rotates it 90 degrees around X.
Right-click a camera in the Outliner and choose
**Look through** to follow its authored transform and lens at the current
frame. **View → Head-up display** has separate **Camera name** and
**Camera settings** toggles for the bottom-center readout.
The lens and filmback row shows filmback size, focal length, depth-of-field
f-stop, motion shutter angle, and focus distance. The exposure row shows the exposure f-stop,
shutter speed, ISO, exposure compensation in EV, and sensor responsivity
(**Sensor**). **Camera settings** toggles both rows for scene cameras. The exposure
row dims when **Use camera settings** is off.
The free **Default** camera
shows only its name, with **Camera settings** disabled. The HUD converts
filmback size from tenths of a scene unit to millimeters using the stage's
`metersPerUnit`. **Display → Camera**
presets and navigation edits affect the active camera and can be undone for a
USD camera. Scene camera navigation starts with an orbit pivot at the stage
origin. **F** frames the selection. Alt-double-click centers the view on a
picked surface and sets the orbit target. Alt+Shift-double-click sets the
active USD camera's depth-of-field focus distance to that surface without
moving the camera or its orbit target.

Clear the selection to edit stage units, the up axis, the time-code rate,
and the start and end time codes in the Property Editor. These edits are
undoable. Changing `metersPerUnit` updates the stage's unit metadata and leaves
existing geometry and camera values as authored.

RenderMan IPR applies the scene camera's depth of field. A short focus
distance can blur the entire subject while it stays sharp in Storm. Set focus
on the subject with Alt+Shift-double-click in the viewport, or use **Disable
depth of field** in IPR Settings to check the framing without blur.
**Display → Reset view** moves the active camera to the default stage-aligned
view. When looking through a USD camera, the move can be undone.
**Display → Camera → Default** restores the free view.
New cameras use the configured near and far clipping distances. In an empty
stage, the viewport extends its display range to include the editor grid.
For orthographic scene cameras, the viewport fits the depth range to the scene
and grid to improve precision while respecting the authored clipping limits on
scene geometry.
Use **Display → Camera → Aspect ratio** to draw a centered framing guide over
the current image. **Auto** uses the authored aperture ratio for a USD
camera and fills the viewport for the **Default** camera. The submenu's **Letterbox**
action shades the area outside the frame. The viewport draws the full scene
on both sides of the framing guide.

## Prman IPR

1. Install RenderMan Pro Server and configure a valid license.
2. On Windows, build Stageviz with `build_app.bat Release` or
   `build_app.bat release-debug` with the RenderMan 28.0 or 27.3 SDK present.
   The integrated build can package both delegates. At launch, Auto selects
   28.0 when available and falls back to 27.3.
   The [normal and standalone build instructions](../support/prman/README.md)
   cover building against Stageviz's OpenUSD 25.11 installation.
   For a full OpenUSD build, enable `PXR_BUILD_PRMAN_PLUGIN` and set
   `RENDERMAN_LOCATION` to the SDK installation. RenderMan 27.3 uses
   Display API v4, which adds a trailing `const pxrcore::ParamList&` parameter
   to `DisplayHydra::Rebind`.
3. For a standalone build, set `STAGEVIZ_PLUGIN_PATH` to the installed
   delegate's `plugin/usd` directory. The integrated build is discovered
   directly from the app's plugin directory.
4. Drag [prmanipr.py](../support/prman/prmanipr.py) onto the Python
   shelf and activate the new item. Stageviz finds the installation matching
   the delegate's SDK version. For a nonstandard installation, set
   `RENDERMAN_LOCATION` or `RMANTREE` before launch.
   You can rename the shelf item to **Prman IPR**.

The **AOV** and **Channel** menus select the output and displayed components.
Use the mouse wheel to zoom around the pointer, left-drag a rectangle to zoom
to that area, middle-drag to pan, and **A** to fit the image. Open **Settings → Runtime** to
see the host runtime, OpenUSD and Qt versions, delegate library, and active
RenderMan version and installation. Choose **Auto**, **28.0**, or **27.3**
there and restart Stageviz to apply a different version.

The preview follows the active viewport's Light menu. Camera light, scene lights, dome light, dome background,
and the selected HDRI update live. Ambient occlusion is a screen-space preview
effect for delegates that expose a float depth AOV. The preview follows the
replacement stage after New or Open. Hydra scene synchronization and frame
readback run on the application thread. The preview copies its pixels before
returning them to Python.

IPR width and height can each be set up to 8192 pixels. Memory use grows with
the pixel count and the enabled AOVs. When **Remember state** is enabled,
Stageviz saves the viewport's active USD camera in the stage's
`.session` file. The viewport and IPR return to the default camera if the saved
camera is unavailable.

### Geometry and material purposes

The viewport and Prman IPR each have a **Purposes** menu. The geometry
checkboxes control which Guide, Proxy, and Render prims appear. The
**Material purposes** section in the same menu controls which binding shades
those prims. Storm starts with **Preview** selected and Prman IPR starts with
**Full** selected. Each choice is saved independently in the stage's companion
session file when **Remember state** is enabled. **Default** uses the unqualified
USD material binding. **Preview** and **Full** fall back to that binding when
there is no matching binding.

Use the Material Editor's **Assign** menu to author a binding by purpose.
**Relationships → Material** shows the resolved material and binding owner,
including inherited bindings, and lets you clear the selected purpose's local
opinion. A material that contains multiple surface outputs exposes them in its
graph's network selector. The renderer still chooses the render context within
the material that won the binding.

### Color management

The [Stageviz color management walkthrough](color-management/README.md) shows
the input-to-display pipeline and compares measured swatches in Storm, RIS,
and XPU.

The live IPR refreshes automatically after changes to **Exposure**, **Gamma**,
or **View transform** under **Render**.
The top-left toolbar's save icon exports all AOVs to one full-float EXR or a
single float AOV. Beauty also supports float TIFF. **Display image (8-bit)**
exports the current AOV and channel as seen in the preview and supports EXR,
TIFF, PNG and JPEG. Exports default to EXR and use the framebuffer dimensions.

The IPR follows the active viewport camera. **Settings** controls the preview's
minimum and maximum samples, render background, viewer background, checkerboard,
and letterbox. **Render background** fills transparent Beauty pixels before the
display transform. **Viewer background** colors the area around the image.
**Renderer** defaults to **RIS** and offers **XPU** when the delegate is
registered on Windows or Linux. XPU uses RenderMan's device configuration.
A USD RenderSettings prim can supply the resolution and sample counts. The
IPR can create or duplicate setups and edit supported authored settings.
Temporary preview controls include noise threshold, integrator, pixel filter,
motion blur and depth of field. Delegate settings are passed through the typed
`HydraRenderer.set_renderer_settings` binding. The RenderMan interactive
denoiser uses internal auxiliary AOVs which do not appear in the export menu.
Resolutions above the preview limit scale down to fit while preserving their aspect ratio.
The **Aspect ratio** control draws a centered framing guide independently of
resolution. The guide and letterbox are viewer overlays and stay out of exports.
The IPR toolbar and **View → Prman IPR** menu share a **Pause render** /
**Resume render** action. The last image stays available while paused.
Drag the title bar to dock IPR on either side of the main window.

Add [prmanattribs.py](../support/prman/prmanattribs.py) to the Python shelf
to open the selection-aware RenderMan attribute editor. It shows USD camera
properties and applicable RenderMan schemas for selected prims. Editing a
supported scalar property applies the schema when necessary, then authors
the value through undoable Stageviz commands.
For a light, apply `PxrAttributesAPI` and set **Camera Visibility** to false to
hide the emitter from primary camera rays while keeping its lighting contribution.

The viewport and RenderMan beauty preview use Stageviz's scene-linear Rec.709
display input and the sRGB display from its bundled OCIO ACES Studio config. Exposure
scales the scene-linear RGB first, the selected OCIO view maps that result to
the display, and viewing gamma is applied last. The default **Un-tone-mapped**
view applies the display encoding. The **ACES SDR** view also rolls off bright
highlights. The Raw view bypasses the OCIO
view while retaining exposure and gamma. The viewport applies these operations
on the GPU. IPR keeps its floating-point beauty values on the CPU until the
final conversion to an 8-bit Qt image. Alpha and data AOVs use diagnostic
display mappings independently of the OCIO view.

**Render → Exposure → Use camera settings** and the checkbox in **Prman IPR
Settings** share one view setting, off by default. With a scene camera active,
both viewers apply its USD exposure scale to linear RGB before the OCIO view.
The EV presets and **Gamma** under **Render** adjust the displayed image.
**Rendering space** selects the stage's linear working space. **View transform**
selects the OCIO display transform.
Both can be shown at the top of the viewport through **Display → Head-up
display**. When both readouts are enabled, they share one line such as
`Linear Rec.709 · Un-tone-mapped`. The **Raw** view leaves the transform name
off the readout. When the color readout is visible and either EV or gamma
compensation is active, a second line shows the EV multiplier and gamma,
for example `EV ×1 · Gamma 1.2`.
New stages start in Linear Rec.709. Use **Render → Rendering space**
to choose Linear Rec.709 or ACEScg at any time. The command authors
`renderingColorSpace` on the stage's active USD RenderSettings in the root
layer, creating a settings prim if needed. The stage keeps the choice when
saved and reopened. Undo and redo
restore the prior and next choices. With the patched OpenUSD SDK, Storm
refreshes materials and lights on the existing stage, including in isolation
mode. RenderMan IPR restarts when
its effective working space changes. An explicitly selected IPR RenderSettings
prim uses its own working-space opinion.
The display pipeline takes the renderer's actual linear RGB space as its input.
The bundled RIS delegate uses the active USD RenderSettings
`renderingColorSpace` for RenderMan's `user:scenecolorspace` option and
the MaterialX OSL shader target. Its supported working spaces are Linear
Rec.709 (`lin_rec709_scene`) and ACEScg (`lin_ap1_scene`). For ACEScg, the
shader generator extends the library's existing source transforms with a
conversion to AP1. Explicit input tags still describe the source. The IPR
uses the chosen working space for its OCIO input and records the primaries
in float EXR exports. The XPU IPR also uses both spaces with the patched
delegate. RIS and XPU convert tagged dome EXRs into the active working space
through the bundled `RtxHioImage` reader. RIS can also convert native `.tex`
dome textures in memory. With the patched OpenUSD SDK, Hydra
resolves the texture's explicit tag first, then the dome or nearest ancestor
with `ColorSpaceAPI`. GPU validation covers tagged MaterialX inputs, dome
EXRs, light colors and
color temperature, the display transform, and float EXR chromaticities.
The IPR reports an error if the requested space is unavailable for its delegate.
The OpenUSD 25.11 backports advertise support through the
`supportsUsdRenderingColorSpace` delegate setting. Stageviz reads that
capability and gets the requested space from USD RenderSettings.

The viewport and IPR render backdrops decode picker
RGB from sRGB before compositing. Qt backgrounds keep the picked sRGB values.
The IPR's float AOV export retains the renderer's original values. Its 8-bit
display export includes the viewer's adjustments.

MaterialX and other shading networks produce scene values upstream of the
display transform.

- A **tagged color input** uses its composed source space. The renderer converts
  the value to the working space where that shader path supports the source tag.
- **Untagged numeric RGB** is interpreted in the working space. Switching spaces
  keeps the numbers and can change the appearance, especially for saturated
  colors. **Inherit** removes the local override and can expose a weaker or
  inherited source tag. Untagged image files can also use a node's automatic
  encoding rules.
- **Raw data** such as normals, roughness, and masks bypasses color conversion.
- **Changing the working space** leaves shader values and source tags intact.
  Changing the view transform, exposure, or gamma affects presentation.

For example, tag an sRGB color PNG with its sRGB source space and an ACEScg
EXR with `lin_ap1_scene`. A tag matching the working space needs no conversion.
An explicit source tag keeps that interpretation if the stage later switches
spaces. For an RGB value like `(0.75, 0.2, 0.05)` entered in a shader color slot,
the same numbers represent different colors in Rec.709 and ACEScg unless a
supported source tag describes them. Select **Raw** for a roughness map even
when it is stored in a PNG.

The material browser's rendered swatches use the selected OCIO view with neutral
exposure and gamma. Storm and RenderMan can still produce different lighting,
shading, and texture results before display.

The Material Editor shows **Color space** below MaterialX texture filenames
and authors `colorSpace` metadata on the filename input. New edits use OpenUSD
canonical tokens where MaterialX recognizes them, such as `lin_ap1_scene` and
`srgb_p3d65_scene`. Existing MaterialX tags remain readable. It lists source spaces
from the installed MaterialX library with a direct transform to Storm's
linear Rec.709 target, including ACEScg and Display P3. Storm uses the built-in
MaterialX color management system for these transforms. **Inherit** clears the
current layer's override. **Raw** uses MaterialX's `none` color space.
On a USD Preview Surface **UV Texture** node, the same row edits the
`inputs:sourceColorSpace` token with **Auto**, **sRGB**, and **Raw** options.
The OpenUSD `ColorSpaceAPI` sets an inherited source space for the whole prim.
Use per-attribute metadata to tag a filename without changing the source space
of other inputs. Storm's UV texture loader reads `inputs:sourceColorSpace`
for sRGB decoding and raw reads. The working-space backport also uses source
tags for Preview Surface color textures, including UDIMs, and for dome textures.

For MaterialX in the bundled OpenUSD 25.11 RenderMan delegate, use a
**MaterialX Standard Surface** terminal. This delegate has no translation
adapter for a MaterialX OpenPBR Surface terminal, which can fall back to gray.

## Discovery

Inside Stageviz:

```python
import stageviz
for renderer in stageviz.HydraRenderer.available_renderers():
    print(renderer)
```

Dictionaries contain `id`, `display_name`, `library_path`, `priority`, and
`loaded`, in Hydra registry order. `loaded` reports existing Plug library state;
discovery does not change it. Registration does not establish compatibility,
device support, dependencies, or licensing. No delegates are created during
module initialization or enumeration. Construct `HydraRenderer` with a
registered renderer ID and request frames with `render_frame(width, height)`.
Pass `True` as the third positional argument to fit the camera framing to an
exact render resolution, as the Prman IPR shelf script does.

Configure `PXR_PLUGINPATH_NAME` before starting Stageviz for compatible builds.
Do not register incompatible Maya plugins just to make RenderMan appear:
registration can affect other USD clients and default renderer selection.

## RenderMan preflight on macOS

Run outside Stageviz, from the repository root:

```sh
python3 scripts/renderman_preflight.py --architecture arm64
```

Use `--json` for structured output. Target defaults are USD 25.11 and Python
3.9; override with `--usd-version` and `--python-version` for another build.
`--architecture` must describe Stageviz, which can differ from the Python
running this tool under Rosetta.

The script inspects matching Maya/Pro Server releases in the default installation
directory, configurable with `--pixar-root`, using Mach-O headers and `nm`/`otool`.
It does not load libraries, request a
license, change plugin search paths, or start rendering. Exit code 1 means no
candidate passed the initial checks. Zero establishes necessary architecture,
USD, and Python conditions only: transitive dependencies, compiler/C++ ABI,
devices, and licensing still require integration validation. Custom delegate
builds outside the Maya layout need separate inspection.

In-process rendering requires matching process architecture, USD/Python ABI,
and runtime dependencies. Rosetta does not resolve USD/Python ABI mismatches.
An external renderer worker would require its own compatible runtime and an
explicit IPC/synchronization design.

## Subsequent implementation phases

Future work includes moving scene synchronization and buffer reads to a worker
and adding custom render outputs. A paused or manually refreshed render session
will need an isolated scene snapshot.

## Current tests

`stageviz.hydra_renderer_discovery` registers metadata for a missing library and
checks repeated enumeration without loading it. No RenderMan or graphics context
is required. `CTest/python/testhydrarenderer.py` checks the binding and unchanged
USD/selection state with Qt snapshots. Set `STAGEVIZ_TEST_HYDRA_RENDERER` to
`HdPrmanLoaderRendererPlugin` for the RIS integration test with the delegate
registered. It exercises the RenderMan shelf setup, geometry and light
additions, camera motion, and light undo/redo.
Set `STAGEVIZ_TEST_PRMAN_XPU=1` to exercise RIS → XPU → RIS switching in the
IPR. For a GPU-only test, set `RMAN_XPU_CPUCONFIG=0` and
`RMAN_XPU_GPUCONFIG=0` to use the first GPU.
`python3 CTest/test_renderman_preflight.py`
checks synthetic Mach-O headers and mocked compatibility inspection.
