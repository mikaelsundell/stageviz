# Stageviz RenderMan support

Drag a script from this directory onto the Stageviz Python shelf, then click
the new item to open its tool. You can also open a script in the Stageviz
Python editor and run it there. Use Stageviz with a compatible hdPrman delegate
and a licensed RenderMan Pro Server installation.

| Script | Tool |
| --- | --- |
| [prmanipr.py](prmanipr.py) | Open the dockable Prman IPR. Preview the active camera, choose RIS or XPU, inspect pixels, and save linear or display images. |
| [prmanattribs.py](prmanattribs.py) | Inspect RenderMan schemas for selected USD prims and apply supported schemas and values. |

The [rendering guide](../../docs/hydra-renderer.md) describes scene cameras,
material purposes and the color pipeline shared by the viewport and IPR.

## Build the RenderMan Hydra delegate

### Normal Stageviz build

On Windows, `build_app.bat Release` builds the delegate when the active
`THIRDPARTY_DIR` contains the x64 Release OpenUSD 25.11 install and the
RenderMan Pro Server 28.0 or 27.3 SDK is available. The integrated build
builds a delegate for each installed SDK it finds. Set `RENDERMAN_LOCATION`
in CMake or the environment to point to a custom SDK location. Discovery also
checks `RMANTREE` and the standard Pixar installation folders.

By default, the delegate sources are read from
`<THIRDPARTY_DIR>/src/openusd/OpenUSD-25.11`. If the prefix contains only the
installed headers and libraries, point `OPENUSD_SOURCE_DIR` to a matching
OpenUSD 25.11 checkout before building.

```powershell
$env:OPENUSD_SOURCE_DIR = 'C:\src\OpenUSD-25.11'
.\build_app.bat Release
```

When configuring Stageviz directly with CMake, use
`-DOPENUSD_SOURCE_DIR=C:/src/OpenUSD-25.11` to override the environment setting.

The generated Visual Studio solution has a `stageviz_hdprman` target. Building
Stageviz in Release runs that target. It stages each delegate next to
`Stageviz.exe` under `plugin/hdprman/<version>`. Development and deployed
Release builds register only the selected bundle at startup. Debug builds skip the delegate. The
delegate uses the Release MSVC runtime (`/MD`) and links to the Release
OpenUSD libraries and the RenderMan SDK. Since Stageviz loads the delegate in
process, the delegate and host must use compatible OpenUSD C++ ABIs.
`--deploy` copies the built bundles, both shelf scripts, and this README.
Versioned DLLs stay inside their bundles so Windows loads a single SDK build.
Install a licensed RenderMan Pro Server version that matches one of the
bundles on the machine running Stageviz. Set
`STAGEVIZ_BUILD_HDPRMAN=OFF` when configuring Stageviz through CMake to disable
the integration. On macOS and Linux, `stageviz_hdprman` is a placeholder for
future build integration.

### Debugging IPR on Windows

Set `THIRDPARTY_DIR` to the same x64 Release prefix used by the normal build
and run these commands from the repository root.

```powershell
.\build_app.bat release-debug
.\test_app.bat release-debug
```

Open the Visual Studio solution under `build.release-debug` and select
**RelWithDebInfo**. Stageviz and its built hdPrman delegate get PDBs and
compile without optimization in this profile. They link against the Release
MSVC DLL runtime (`/MD`) and the Release dependencies. The delegate PDBs live
under `build.release-debug/prman/<version>/symbols`. The app PDB is next to the executable
under `build.release-debug/RelWithDebInfo`. Keep the regular Debug checkout for
testing with Debug dependencies. Open **Settings → Runtime** in Prman IPR to
see the host configuration, delegate library, and RenderMan installation path.

### Standalone Windows build

[The standalone CMake project](CMakeLists.txt) uses
the installed x64 Release OpenUSD 25.11 headers and
libraries. It builds OpenUSD 25.11's RenderMan plugin sources and shader
resources with the selected 28.0 or 27.3 SDK.
The Display API v4 fix is applied to `framebuffer.cpp` generated in the build
directory. A generated OSL parser source resolves RenderMan when a shader is
queried, so OpenUSD can register the parser before the shelf script selects an
installation. The plugin also uses a small emitter for USD point and spot
lights with an authored radius of zero, which would otherwise produce a
singular transform in RenderMan. The authored USD radius is preserved. The
OpenUSD sources, build cache, and installed libraries serve as inputs.

From the Stageviz repository root, use CMake with MSVC and the same Release
dependency set as Stageviz. Activate the x64 Release dependency environment so
`THIRDPARTY_DIR` points to the installed prefix. The example uses Visual Studio 2026.

```powershell
cmake -S support/prman -B build.hdprman -G "Visual Studio 18 2026" -A x64 `
  "-DRENDERMAN_LOCATION=C:/Program Files/Pixar/RenderManProServer-28.0"
cmake --build build.hdprman --config Release --parallel
cmake --install build.hdprman --config Release
```

Use a fresh build directory or add `--fresh` at configure time if an existing
standalone cache points to the previous source directory.

- `OPENUSD_ROOT` defaults to `THIRDPARTY_DIR` from CMake or the environment.
  It must contain the Release `pxrConfig.cmake` install and its matching dependencies.
- `OPENUSD_SOURCE_DIR` defaults to
  `<OPENUSD_ROOT>/src/openusd/OpenUSD-25.11`. Override it in CMake or the
  environment for a separate OpenUSD 25.11 source tree.
- `RENDERMAN_LOCATION` overrides automatic SDK discovery when set to a
  supported SDK.
- `CMAKE_INSTALL_PREFIX` defaults to `build.hdprman/install`.

The install includes the delegate, loaders, shader discovery and parser
plugins, shader binaries, and schema metadata under `install/plugin/usd`.
The generated top-level `plugInfo.json` registers that entire directory.

## Run Stageviz

For a standalone build, set `STAGEVIZ_PLUGIN_PATH` to the absolute path of
`build.hdprman/install/plugin/usd` before launching Stageviz. An integrated
Windows Release or release-debug build discovers `plugin/hdprman/<version>`
beside `Stageviz.exe`.
When launching a development build from a shell, put the matching Release
third-party `bin` and `lib` directories on `PATH`.

The installed delegate records its SDK version. For the integrated build,
Stageviz sets `RMANTREE` to a matching installation before registering the USD
plugins. It checks `RENDERMAN_LOCATION`, `RMANTREE`, and the standard
Pixar installation folder. **Auto** prefers 28.0 and falls back to 27.3
when a matching bundle and installation are available. **Prman IPR →
Settings → Runtime** shows the active version, paths, and backend. Choose
**Auto**, **28.0**, or **27.3** there and restart Stageviz to apply a new
preference. When the selected version is unavailable, the shelf script opens
the Runtime tab so you can change the preference.
For a standalone build, set `RMANTREE` to the matching installation before
launching Stageviz.
For a custom launcher, see the [OpenUSD RenderMan runtime guide](https://openusd.org/25.11/plugins_renderman.html#running-hdprman).

### Use Prman IPR

Use the preview's **Resolution** fields to set the render size up to 8192
pixels per axis. The preview fits the viewport camera's framing to that
resolution without moving the camera.
Use **AOV** and **Channel** to select a delegate output and its components.
Use **Zoom** or scroll the mouse wheel over the image to zoom around the pointer.
Left-drag a rectangle to zoom to that area and press **A** to fit the image.
At **100%**, each image pixel occupies one widget pixel. Middle-drag pans the
image at any zoom level and preserves render resolution and camera framing.
At narrow widths the controls stay on one row and
their labels move to tooltips. **Aspect ratio** draws a
framing guide and optional letterbox over the preview. The left toolbar's save
icon exports all AOVs in one float EXR, a single float AOV, or the 8-bit display
image. EXR is the default.
Use **Pick** and drag over the image to show the pixel coordinates, display
color and original AOV values in the status bar. Right-click the image to exit.
Use **Pause render** in the toolbar or **View → Prman IPR** to hold the
current image. The same action resumes rendering. Drag the title bar to move
the IPR or choose **Dock left** or **Dock right** in **View → Prman IPR**.
**Settings** controls samples, noise threshold, integrator, pixel filter,
motion blur, depth of field, the Beauty backdrop, and the viewer background
and letterbox. Choose **Preview** for temporary settings or select a USD
`RenderSettings` prim to view and edit its supported authored values. If the
referenced settings prim is missing, IPR uses Preview and shows the missing
path above the image. See the [color management walkthrough](../../docs/color-management/README.md)
for rendering spaces and source tags. **New**
and **Duplicate** create undoable render setups on the stage. **Prman Attributes**
shows the selected camera, light, mesh, render settings, product or variable
with the relevant RenderMan schemas. **Clear value** removes a selected
attribute's authored default from the active edit layer.

### Denoising and renderers

**Denoise Beauty** uses RenderMan's interactive denoiser when its display
driver is installed. It supports a minimum sample count, interval and fast
first pass. Float exports use the delegate's returned buffers. Turn denoising
off for an unfiltered Beauty render.
Choose **RIS** or **XPU** in **Settings → Renderer**. RIS is the default.
XPU is available on Windows and Linux when the XPU delegate is registered.

### Render output

**View → Prman IPR → Render output** renders the selected USD settings and
camera with `usdrecord` using a temporary stage snapshot. Use an authored EXR
product or choose EXR precision and compression, raster or deep output, and
optional depth, normals or a custom light path expression. For production denoising, include **Denoiser
variance channels** in a raster EXR, then run **Denoise output** on one or more
variance frames. The output configuration stays in the render snapshot. Put
`usdrecord` and its matching OpenUSD Python runtime on `PATH` when launching
Stageviz. Render and denoise jobs run in separate processes with their own log
and cancel controls.

### Cameras and color

Use **Look through** in the Outliner to switch both the viewport and IPR to a
scene camera.
See [Color management](../../docs/hydra-renderer.md#color-management) for the
display settings shared by the viewport and IPR.
