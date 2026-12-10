# Independent Hydra rendering

Stageviz provides an independent Hydra preview API. It follows the active
viewport camera and renders the live composed USD stage, including unsaved
geometry and light edits. The editing viewport uses Storm.

## RenderMan IPR

1. Install RenderMan Pro Server and configure a valid license.
2. On Windows, build Stageviz in Release with the RenderMan 27.3 SDK present.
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

The preview displays the CPU render delegate's color AOV and follows the active
viewport's Light menu. Camera light, scene lights, dome light, dome background,
and the selected HDRI update live. Ambient occlusion is a screen-space preview
effect for delegates that expose a float depth AOV. The preview follows the
replacement stage after New or Open. Hydra scene synchronization and frame
readback run on the application thread. The preview copies its pixels before
returning them to Python.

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
adding renderer settings and AOVs, preserving floating-point buffers for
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
