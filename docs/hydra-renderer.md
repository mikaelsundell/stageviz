# Rendering, cameras and Prman IPR

Stageviz renders the editing viewport with Storm. A second, independent Hydra
renderer can follow the same viewport camera and render the live composed USD
stage, including unsaved geometry, material and light edits. Prman IPR uses it
to show RenderMan next to the viewport.

This guide covers scene cameras, Prman IPR and Prman Attributes, material
purposes and the color pipeline shared by both viewers. For shortcuts, see
[keyboard shortcuts and gestures](keyboard-shortcuts.md). To build and install
the RenderMan delegate, see [RenderMan support](../support/prman/README.md).

## Contents

- [Scene cameras](#scene-cameras)
  - [Look through a camera](#look-through-a-camera)
  - [Head-up display](#head-up-display)
  - [Navigation, framing and clipping](#navigation-framing-and-clipping)
  - [Depth of field](#depth-of-field)
- [Prman IPR](#prman-ipr)
  - [Set up](#set-up)
  - [View the image](#view-the-image)
  - [Settings and render setups](#settings-and-render-setups)
  - [Save images](#save-images)
  - [Pause, dock and runtime](#pause-dock-and-runtime)
- [Prman Attributes](#prman-attributes)
- [Geometry and material purposes](#geometry-and-material-purposes)
- [Color management](#color-management)
  - [Display pipeline](#display-pipeline)
  - [Exposure, gamma and the head-up display](#exposure-gamma-and-the-head-up-display)
  - [Rendering space](#rendering-space)
  - [Shader values and source tags](#shader-values-and-source-tags)
  - [Texture color spaces in the Material Editor](#texture-color-spaces-in-the-material-editor)
  - [MaterialX in RenderMan](#materialx-in-renderman)
- [Python: HydraRenderer](#python-hydrarenderer)
- [RenderMan preflight on macOS](#renderman-preflight-on-macos)
- [Limits and future work](#limits-and-future-work)
- [Tests](#tests)

## Scene cameras

**Create → Camera** adds a perspective USD camera named `Camera` at the stage
origin with a 36 × 24 mm filmback and a 50 mm lens. New cameras start with
depth of field off (`fStop = 0`). Exposure starts at the USD defaults of f/1
and 1 second. The 180° motion shutter is set independently using the stage
frame rate. New cameras use the configured near and far clipping distances.

The camera has a fixed, axis-aligned orientation and a pickable wireframe body
and lens. Y-up uses the USD identity orientation; Z-up rotates it 90 degrees
around X. Change the camera's **projection** property to switch to
orthographic.

USD stores lens and filmback values in tenths of a scene unit. On a stage in
millimeters, a 50 mm lens is `focalLength 500`.

### Look through a camera

Right-click a camera in the Outliner and choose **Look through** to follow its
authored transform and lens at the current frame. The viewport and Prman IPR
both switch to it. **Display → Camera → Default** restores the free view. When
**Remember state** is enabled, Stageviz saves the active USD camera in the
stage's `.session` file and restores it on open. The viewport and IPR return to
the default camera if the saved camera is unavailable.

Transform handles are hidden for the active look-through camera when it is
selected on its own.

### Head-up display

**View → Head-up display** has separate **Camera name** and **Camera settings**
toggles for the bottom-center readout.

- The lens and filmback row shows filmback size, focal length, depth-of-field
  f-stop, motion shutter angle and focus distance.
- The exposure row shows the exposure f-stop, shutter speed, ISO, exposure
  compensation in EV and sensor responsivity (**Sensor**). It dims when
  **Use camera settings** is off.

**Camera settings** toggles both rows for scene cameras. The free **Default**
camera shows only its name, with **Camera settings** disabled. The HUD converts
filmback size from tenths of a scene unit to millimeters using the stage's
`metersPerUnit`.

### Navigation, framing and clipping

**Display → Camera** presets and navigation edits affect the active camera and
can be undone for a USD camera. Scene camera navigation starts with an orbit
pivot at the stage origin. **F** frames the selection. Alt-double-click centers
the view on a picked surface and sets the orbit target. **Display → Reset
view** moves the active camera to the default stage-aligned view; when looking
through a USD camera, the move can be undone.

Use **Display → Camera → Aspect ratio** to draw a centered framing guide over
the current image. **Auto** uses the authored aperture ratio for a USD camera
and fills the viewport for the **Default** camera. The submenu's **Letterbox**
action shades the area outside the frame. The viewport draws the full scene on
both sides of the framing guide.

In an empty stage, the viewport extends its display range to include the
editor grid. For orthographic scene cameras, the viewport fits the depth range
to the scene and grid to improve precision while respecting the authored
clipping limits on scene geometry.

### Depth of field

Alt+Shift-double-click a surface to set the active USD camera's depth-of-field
focus distance to that surface without moving the camera or its orbit target.

Storm draws the scene in focus. RenderMan IPR applies the scene camera's depth
of field, so a short focus distance can blur the entire subject while it stays
sharp in Storm. Set focus on the subject with Alt+Shift-double-click, or use
**Disable depth of field** in IPR Settings to check the framing without blur.

## Prman IPR

### Set up

1. Install RenderMan Pro Server and configure a valid license.
2. On Windows, build Stageviz with `build_app.bat Release` or
   `build_app.bat release-debug` with the RenderMan 28.0 or 27.3 SDK present.
   The integrated build can package both delegates. At launch, **Auto** selects
   28.0 when available and falls back to 27.3. The
   [normal and standalone build instructions](../support/prman/README.md)
   cover building against Stageviz's OpenUSD 25.11 installation.
   For a full OpenUSD build, enable `PXR_BUILD_PRMAN_PLUGIN` and set
   `RENDERMAN_LOCATION` to the SDK installation. RenderMan 27.3 uses Display
   API v4, which adds a trailing `const pxrcore::ParamList&` parameter to
   `DisplayHydra::Rebind`.
3. For a standalone build, set `STAGEVIZ_PLUGIN_PATH` to the installed
   delegate's `plugin/usd` directory. The integrated build is discovered
   directly from the app's plugin directory.
4. Drag [prmanipr.py](../support/prman/prmanipr.py) onto the Python shelf and
   activate the new item. Stageviz finds the installation matching the
   delegate's SDK version. For a nonstandard installation, set
   `RENDERMAN_LOCATION` or `RMANTREE` before launch. You can rename the shelf
   item to **Prman IPR**.

### View the image

The IPR follows the active viewport camera and the viewport's **Light** menu:
camera light, scene lights, dome light, dome background and the selected HDRI
update live. It follows the replacement stage after New or Open.

- **AOV** and **Channel** select the output and the displayed components.
- The mouse wheel zooms around the pointer, a left-drag rectangle zooms to that
  area, middle-drag pans and **A** fits the image.
- **Pick** shows the pixel coordinates, display color and original AOV values
  in the status bar while you drag over the image.
- **Aspect ratio** draws a centered framing guide independently of resolution.
  The guide and letterbox are viewer overlays and stay out of exports.

Ambient occlusion is a screen-space preview effect for delegates that expose a
float depth AOV.

### Settings and render setups

**Settings** controls the preview's minimum and maximum samples, render
background, viewer background, checkerboard and letterbox. **Render
background** fills transparent Beauty pixels before the display transform.
**Viewer background** colors the area around the image.

**Renderer** defaults to **RIS** and offers **XPU** when the delegate is
registered on Windows or Linux. XPU uses RenderMan's device configuration.

A USD RenderSettings prim can supply the resolution and sample counts. The IPR
can create or duplicate setups and edit supported authored settings. Temporary
preview controls include noise threshold, integrator, pixel filter, motion blur
and depth of field. **Denoise Beauty** uses RenderMan's interactive denoiser,
whose internal auxiliary AOVs do not appear in the export menu. Delegate
settings are passed through the typed `HydraRenderer.set_renderer_settings`
binding.

IPR width and height can each be set up to 8192 pixels. Resolutions above the
preview limit scale down to fit while preserving their aspect ratio. Memory use
grows with the pixel count and the enabled AOVs.

### Save images

The top-left toolbar's save icon exports all AOVs to one full-float EXR or a
single float AOV. Beauty also supports float TIFF. Float exports keep the
renderer's original values. **Display image (8-bit)** exports the current AOV
and channel as seen in the preview, including the viewer's adjustments, and
supports EXR, TIFF, PNG and JPEG. Exports default to EXR and use the
framebuffer dimensions.

For final frames, **View → Prman IPR → Render output** renders the selected
settings and camera with `usdrecord` in a separate process. See
[RenderMan support](../support/prman/README.md#run-stageviz) for render output
and denoising.

### Pause, dock and runtime

The IPR toolbar and **View → Prman IPR** menu share a **Pause render** /
**Resume render** action. The last image stays available while paused. Drag the
title bar to dock IPR on either side of the main window.

Open **Settings → Runtime** to see the host runtime, OpenUSD and Qt versions,
delegate library, and active RenderMan version and installation. Choose
**Auto**, **28.0** or **27.3** there and restart Stageviz to apply a different
version.

Hydra scene synchronization and frame readback run on the application thread.
The preview copies its pixels before returning them to Python.

## Prman Attributes

Add [prmanattribs.py](../support/prman/prmanattribs.py) to the Python shelf to
open the selection-aware RenderMan attribute editor. It shows USD camera
properties and applicable RenderMan schemas for selected prims. Editing a
supported scalar property applies the schema when necessary, then authors the
value through undoable Stageviz commands.

For a light, apply `PxrAttributesAPI` and set **Camera Visibility** to false to
hide the emitter from primary camera rays while keeping its lighting
contribution.

## Geometry and material purposes

The viewport and Prman IPR each have a **Purposes** menu. The geometry
checkboxes control which Guide, Proxy and Render prims appear. The **Material
purposes** section in the same menu controls which binding shades those prims.

| Choice | Uses |
| --- | --- |
| **Default** | The unqualified USD material binding |
| **Preview** | The `preview` binding, falling back to Default. Storm starts here. |
| **Full** | The `full` binding, falling back to Default. Prman IPR starts here. |

Each choice is saved independently in the stage's companion session file when
**Remember state** is enabled.

Use the Material Editor's **Assign** menu to author a binding by purpose.
**Relationships → Material** shows the resolved material and binding owner,
including inherited bindings, and lets you clear the selected purpose's local
opinion. A material that contains multiple surface outputs exposes them in its
graph's network selector. The renderer still chooses the render context within
the material that won the binding.

## Color management

The [color management walkthrough](color-management/README.md) shows the
input-to-display pipeline step by step and compares measured swatches in Storm,
RIS and XPU. This section is the reference.

### Display pipeline

The viewport and RenderMan beauty preview use the scene-linear working space as
display input and the sRGB display from Stageviz's bundled OCIO ACES Studio
config:

1. **Exposure** scales the scene-linear RGB.
2. The selected OCIO **view** maps that result to the display. The default
   **Un-tone-mapped** view applies the display encoding. **ACES SDR** also
   rolls off bright highlights. **Raw** bypasses the OCIO view while retaining
   exposure and gamma.
3. Viewing **gamma** is applied last.

The viewport applies these operations on the GPU. IPR keeps its floating-point
beauty values on the CPU until the final conversion to an 8-bit Qt image. Alpha
and data AOVs use diagnostic display mappings independently of the OCIO view.
The live IPR refreshes automatically after changes to **Exposure**, **Gamma**
or **View transform** under **Render**.

The viewport and IPR render backdrops decode picker RGB from sRGB before
compositing. Qt backgrounds keep the picked sRGB values. The material browser's
rendered swatches use the selected OCIO view with neutral exposure and gamma.
Storm and RenderMan can still produce different lighting, shading and texture
results before display.

### Exposure, gamma and the head-up display

**Render → Exposure → Use camera settings** and the checkbox in **Prman IPR
Settings** share one view setting, off by default. With a scene camera active,
both viewers apply its USD exposure scale to linear RGB before the OCIO view.
The EV presets and **Gamma** under **Render** adjust the displayed image.

**Rendering space** and **View transform** can be shown at the top of the
viewport through **Display → Head-up display**. When both readouts are enabled,
they share one line such as `Linear Rec.709 · Un-tone-mapped`. The **Raw** view
leaves the transform name off the readout. When the color readout is visible
and either EV or gamma compensation is active, a second line shows the EV
multiplier and gamma, for example `EV ×1 · Gamma 1.2`.

### Rendering space

New stages start in Linear Rec.709. Use **Render → Rendering space** to choose
**Linear Rec.709** (`lin_rec709_scene`) or **ACEScg** (`lin_ap1_scene`) at any
time. The command authors `renderingColorSpace` on the stage's active USD
RenderSettings in the root layer, creating a settings prim if needed. The stage
keeps the choice when saved and reopened. Undo and redo restore the prior and
next choices.

- **Storm** refreshes materials and lights on the existing stage with the
  patched OpenUSD SDK, including in isolation mode.
- **RenderMan IPR** restarts when its effective working space changes. An
  explicitly selected IPR RenderSettings prim uses its own working-space
  opinion. The IPR reports an error if the requested space is unavailable for
  its delegate.

The display pipeline takes the renderer's actual linear RGB space as its input.
The bundled RIS delegate uses the active USD RenderSettings
`renderingColorSpace` for RenderMan's `user:scenecolorspace` option and the
MaterialX OSL shader target. For ACEScg, the shader generator extends the
library's existing source transforms with a conversion to AP1. The IPR uses the
chosen working space for its OCIO input and records the primaries in float EXR
exports. The XPU IPR also uses both spaces with the patched delegate.

RIS and XPU convert tagged dome EXRs into the active working space through the
bundled `RtxHioImage` reader. RIS can also convert native `.tex` dome textures
in memory. With the patched OpenUSD SDK, Hydra resolves the texture's explicit
tag first, then the dome or nearest ancestor with `ColorSpaceAPI`.

The OpenUSD 25.11 backports advertise support through the
`supportsUsdRenderingColorSpace` delegate setting. Stageviz reads that
capability and gets the requested space from USD RenderSettings. GPU validation
covers tagged MaterialX inputs, dome EXRs, light colors and color temperature,
the display transform and float EXR chromaticities.

### Shader values and source tags

MaterialX and other shading networks produce scene values upstream of the
display transform.

- A **tagged color input** uses its composed source space. The renderer
  converts the value to the working space where that shader path supports the
  source tag.
- **Untagged numeric RGB** is interpreted in the working space. Switching
  spaces keeps the numbers and can change the appearance, especially for
  saturated colors. **Inherit** removes the local override and can expose a
  weaker or inherited source tag. Untagged image files can also use a node's
  automatic encoding rules.
- **Raw data** such as normals, roughness and masks bypasses color conversion.
- **Changing the working space** leaves shader values and source tags intact.
  Changing the view transform, exposure or gamma affects presentation only.

For example, tag an sRGB color PNG with its sRGB source space and an ACEScg EXR
with `lin_ap1_scene`. A tag matching the working space needs no conversion. An
explicit source tag keeps that interpretation if the stage later switches
spaces. For an RGB value like `(0.75, 0.2, 0.05)` entered in a shader color
slot, the same numbers represent different colors in Rec.709 and ACEScg unless
a supported source tag describes them. Select **Raw** for a roughness map even
when it is stored in a PNG.

### Texture color spaces in the Material Editor

The Material Editor shows **Color space** below MaterialX texture filenames and
authors `colorSpace` metadata on the filename input. New edits use OpenUSD
canonical tokens where MaterialX recognizes them, such as `lin_ap1_scene` and
`srgb_p3d65_scene`. Existing MaterialX tags remain readable. It lists source
spaces from the installed MaterialX library with a direct transform to Storm's
linear Rec.709 target, including ACEScg and Display P3. Storm uses the built-in
MaterialX color management system for these transforms. **Inherit** clears the
current layer's override. **Raw** uses MaterialX's `none` color space.

On a USD Preview Surface **UV Texture** node, the same row edits the
`inputs:sourceColorSpace` token with **Auto**, **sRGB** and **Raw** options.
Storm's UV texture loader reads it for sRGB decoding and raw reads. The
working-space backport also uses source tags for Preview Surface color
textures, including UDIMs, and for dome textures.

The OpenUSD `ColorSpaceAPI` sets an inherited source space for the whole prim.
Use per-attribute metadata to tag a filename without changing the source space
of other inputs.

### MaterialX in RenderMan

For MaterialX in the bundled OpenUSD 25.11 RenderMan delegate, use a
**MaterialX Standard Surface** terminal. This delegate has no translation
adapter for a MaterialX OpenPBR Surface terminal, which can fall back to gray.

## Python: HydraRenderer

Inside Stageviz, list the registered renderers:

```python
import stageviz
for renderer in stageviz.HydraRenderer.available_renderers():
    print(renderer)
```

Dictionaries contain `id`, `display_name`, `library_path`, `priority` and
`loaded`, in Hydra registry order. `loaded` reports existing Plug library
state; discovery does not change it. Registration does not establish
compatibility, device support, dependencies or licensing. No delegates are
created during module initialization or enumeration.

Construct `HydraRenderer` with a registered renderer ID and request frames with
`render_frame(width, height)`. Pass `True` as the third positional argument to
fit the camera framing to an exact render resolution, as the Prman IPR shelf
script does. See the [Python API reference](../skills/references/python-api.md)
for the full binding.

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

The script inspects matching Maya/Pro Server releases in the default
installation directory, configurable with `--pixar-root`, using Mach-O headers
and `nm`/`otool`. It does not load libraries, request a license, change plugin
search paths or start rendering. Exit code 1 means no candidate passed the
initial checks. Zero establishes necessary architecture, USD and Python
conditions only: transitive dependencies, compiler/C++ ABI, devices and
licensing still require integration validation. Custom delegate builds outside
the Maya layout need separate inspection.

In-process rendering requires matching process architecture, USD/Python ABI and
runtime dependencies. Rosetta does not resolve USD/Python ABI mismatches. An
external renderer worker would require its own compatible runtime and an
explicit IPC/synchronization design.

## Limits and future work

- The integrated hdPrman build is Windows-only. On macOS and Linux,
  `stageviz_hdprman` is a placeholder, and a compatible delegate must be
  registered separately.
- Scene synchronization and frame readback run on the application thread.
  Future work includes moving them to a worker and adding custom render
  outputs. A paused or manually refreshed render session will need an isolated
  scene snapshot.

## Tests

`stageviz.hydra_renderer_discovery` registers metadata for a missing library
and checks repeated enumeration without loading it. No RenderMan or graphics
context is required. `CTest/python/testhydrarenderer.py` checks the binding and
unchanged USD/selection state with Qt snapshots.

- Set `STAGEVIZ_TEST_HYDRA_RENDERER` to `HdPrmanLoaderRendererPlugin` for the
  RIS integration test with the delegate registered. It exercises the
  RenderMan shelf setup, geometry and light additions, camera motion, and light
  undo/redo.
- Set `STAGEVIZ_TEST_PRMAN_XPU=1` to exercise RIS → XPU → RIS switching in the
  IPR. For a GPU-only test, set `RMAN_XPU_CPUCONFIG=0` and
  `RMAN_XPU_GPUCONFIG=0` to use the first GPU.
- `python3 CTest/test_renderman_preflight.py` checks synthetic Mach-O headers
  and mocked compatibility inspection.
