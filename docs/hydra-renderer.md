# Independent Hydra rendering

Stageviz provides an independent Hydra preview API. It follows the active
viewport camera and renders the live composed USD stage, including unsaved
geometry and light edits. The editing viewport uses Storm.

## RenderMan IPR

1. Install RenderMan Pro Server and configure a valid license.
2. On Windows, build Stageviz with `build_app.bat Release` or
   `build_app.bat release-debug` with the RenderMan 27.3 SDK present.
   The [normal and standalone build instructions](../support/prman/README.md)
   cover building against Stageviz's OpenUSD 25.11 installation.
   For a full OpenUSD build, enable `PXR_BUILD_PRMAN_PLUGIN` and set
   `RENDERMAN_LOCATION` to the SDK installation. RenderMan 27.3 uses
   Display API v4, which adds a trailing `const pxrcore::ParamList&` parameter
   to `DisplayHydra::Rebind`.
3. For a standalone build, set `STAGEVIZ_PLUGIN_PATH` to the installed
   delegate's `plugin/usd` directory. The integrated build is discovered
   directly from the app's plugin directory.
4. Drag [prman_ipr.py](../support/prman/prman_ipr.py) onto the Python
   shelf and activate the new item. The script uses `RMANTREE` if it points to
   RenderMan Pro Server and asks for the installation folder otherwise. You can
   rename the shelf item to **RenderMan IPR**.

The **AOV** and **Channel** menus select the output and displayed components.
Use the mouse wheel to zoom around the pointer, left-drag a rectangle to zoom
to that area, middle-drag to pan, and **A** to fit the image. Click **Runtime** in the status bar to
see the host runtime, OpenUSD and Qt versions, delegate library, and RenderMan installation.

The preview follows the active viewport's Light menu. Camera light, scene lights, dome light, dome background,
and the selected HDRI update live. Ambient occlusion is a screen-space preview
effect for delegates that expose a float depth AOV. The preview follows the
replacement stage after New or Open. Hydra scene synchronization and frame
readback run on the application thread. The preview copies its pixels before
returning them to Python.

### Color management

The live IPR refreshes automatically after changes to **Display → Color**.
Use **Save EXR** while viewing Beauty to save the latest scene-linear RGBA frame
as full-float OpenEXR with the delegate's alpha and highlight values.

**Attributes** follows the selected prim and shows its available RenderMan API schemas.
You can apply an available schema and edit supported scalar
attributes through Stageviz undoable commands. Select a camera and choose
**Render Through Selected Camera** to see its RenderMan camera settings in the IPR.
Use **Use Viewport Camera** to return to viewport framing.
Select a USD RenderSettings prim and choose **Render Using Selected Settings** to
use its resolution, camera relationship, and RenderMan **Min Samples** and
**Max Samples**. An explicitly
chosen camera takes precedence. Large resolutions are scaled to the IPR's
2048-pixel limit with the aspect ratio preserved.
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

MaterialX and other shading networks produce scene values upstream of the
display transform. Use the appropriate input color space for color textures
and raw sampling for data such as normals, roughness, and masks. Numeric
parameters enter the shader in their authored units, and color parameters are
linear shader inputs. Changing the view, exposure, or gamma changes presentation
only. This leaves authored shader values and texture metadata intact. The
material browser's rendered swatches use the selected OCIO view with neutral
exposure and gamma. Storm and RenderMan can still produce different lighting,
shading, and texture results before display.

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
exact render resolution, as the RenderMan IPR shelf script does.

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

Future work includes moving scene synchronization and buffer reads to a worker,
adding renderer settings and custom render outputs, preserving floating-point buffers for
export, and adding XPU support. A paused or manually refreshed render session
will need an isolated scene snapshot.

## Current tests

`stageviz.hydra_renderer_discovery` registers metadata for a missing library and
checks repeated enumeration without loading it. No RenderMan or graphics context
is required. `CTest/python/testhydrarenderer.py` checks the binding and unchanged
USD/selection state with Qt snapshots. Set `STAGEVIZ_TEST_HYDRA_RENDERER` to
`HdPrmanLoaderRendererPlugin` for the RIS integration test with the delegate
registered. It exercises the RenderMan shelf setup, geometry and light
additions, camera motion, and light undo/redo.
`python3 CTest/test_renderman_preflight.py`
checks synthetic Mach-O headers and mocked compatibility inspection.
