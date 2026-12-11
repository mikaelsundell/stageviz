# Build the RenderMan 27.3 Hydra delegate

## Normal Stageviz build

On Windows, `build_app.bat Release` builds the delegate when the active
`THIRDPARTY_DIR` contains the x64 Release OpenUSD 25.11 install and the
RenderMan Pro Server 27.3 SDK is available. SDK discovery checks
the CMake `RENDERMAN_LOCATION` setting, the `RENDERMAN_LOCATION` and
`RMANTREE` environment variables, and the standard Pixar installation.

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
Stageviz in Release runs that target. The target stages the delegate next to
`Stageviz.exe` under `plugin/usd/hdprman`. Development and deployed Release
builds discover it there on startup. Debug builds skip the delegate. The
delegate uses the Release MSVC runtime (`/MD`) and links to the Release
OpenUSD libraries and the RenderMan SDK. Since Stageviz loads the delegate in
process, the delegate and host must use compatible OpenUSD C++ ABIs.
`--deploy` copies that package and the shelf script into the deployment.
Install RenderMan Pro Server 27.3 on the machine running Stageviz. Set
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
under `build.release-debug/prman/symbols`; the app PDB is next to the executable
under `build.release-debug/RelWithDebInfo`. Keep the regular Debug checkout for
testing with Debug dependencies. The IPR status bar shows the host configuration
and opens the runtime and library details when clicked.

## Standalone Windows build

[The standalone CMake project](CMakeLists.txt) uses
the installed x64 Release OpenUSD 25.11 headers and
libraries. It builds Pixar's RenderMan 27 plugin sources and shader resources.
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
  "-DRENDERMAN_LOCATION=C:/Program Files/Pixar/RenderManProServer-27.3"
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
- `RENDERMAN_LOCATION` defaults to `RMANTREE` and must point to the 27.3 SDK.
- `CMAKE_INSTALL_PREFIX` defaults to `build.hdprman/install`.

The install includes the delegate, loaders, shader discovery and parser
plugins, shader binaries, and schema metadata under `install/plugin/usd`.
The generated top-level `plugInfo.json` registers that entire directory.

## Run Stageviz

For a standalone build, set `STAGEVIZ_PLUGIN_PATH` to the absolute path of
`build.hdprman/install/plugin/usd` before launching Stageviz. An integrated
Windows Release or release-debug build discovers `plugin/usd/hdprman` beside `Stageviz.exe`.
When launching a development build from a shell, put the matching Release
third-party `bin` and `lib` directories on `PATH`.

Drag [prman_ipr.py](prman_ipr.py) from `support/prman` onto the Stageviz Python
shelf and click it. The script uses a valid `RMANTREE` if one is set. Otherwise,
it asks for the RenderMan Pro Server installation folder. It sets up RenderMan's
runtime search paths in the current Stageviz process before opening the preview.
For a custom launcher, see the [OpenUSD RenderMan runtime guide](https://openusd.org/25.11/plugins_renderman.html#running-hdprman).

Use the preview's **Resolution** fields to set the render size. The preview
fits the viewport camera's framing to that resolution without moving the camera.
Use **AOV** and **Channel** to select a delegate output and its components.
Use **Zoom** or scroll the mouse wheel over the image to zoom around the pointer.
Left-drag a rectangle to zoom to that area and press **A** to fit the image.
At **100%**, each image
pixel occupies one widget pixel. Middle-drag pans a zoomed image while leaving
the render resolution and camera framing unchanged. The status bar shows
**Render finished in … ms** when RenderMan finishes the frame. **Runtime** opens
the build and renderer details. **Save EXR** exports linear Beauty and
**Attributes** opens the selection-driven RenderMan editor.
See [Color management](../../docs/hydra-renderer.md#color-management) for the
display settings shared by the viewport and IPR.
