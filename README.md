# <img src="resources/AppIcon.png" valign="middle" alt="Stageviz" width="50" height="50"> Stageviz: A playground for USD

[![License](https://img.shields.io/badge/license-BSD%203--Clause-blue.svg?style=flat-square)](https://github.com/mikaelsundell/stageviz/blob/master/README.md)

<img src="resources/stageviz.jpg" style="padding-bottom: 20px;" />

## Table of contents

- [Introduction](#introduction)
- [Why Stageviz?](#why-stageviz)
- **Using Stageviz**
  - [The everyday USD stuff](#the-everyday-usd-stuff)
  - [A viewport for looking and understanding](#a-viewport-for-looking-and-understanding)
  - [Cameras, color and rendering](#cameras-color-and-rendering)
  - [Materials should be visual](#materials-should-be-visual)
- **Extending Stageviz**
  - [Python is part of the application](#python-is-part-of-the-application)
  - [Stageviz + AI agents](#stageviz--ai-agents)
  - [Stageviz + RenderMan](#stageviz--renderman)
  - [Stageviz + MCP](#stageviz--mcp)
- **About the project**
  - [How Stageviz is developed](#how-stageviz-is-developed)
  - [The idea behind it](#the-idea-behind-it)
  - [One more thing](#one-more-thing)
- [Documentation](#documentation)
- **Developing Stageviz**
  - [Building](#building)
  - [Testing](#testing)
  - [Formatting](#formatting)
- [Copyright](#copyright)

## Introduction

**Open a stage. See what is really there. Change it. Undo it. Script the rest.**

Stageviz is a lightweight desktop OpenUSD viewer and editor for macOS and Windows. It started as an educational project for learning USD and Hydra from the inside out, and slowly turned into the kind of USD tool I wanted to have around every day.

It is not trying to be a full DCC. It is a focused place to look, inspect, edit, experiment and build small tools around USD without carrying an entire content-creation application with you.

Stageviz is very much an evolving project. Some ideas are experimental, some workflows may still be rough around the edges, while other parts have already been heavily optimized. It is a place to explore different ways of working with USD — not necessarily define the definitive one.

Found a better way? Contributions, [issues](https://github.com/mikaelsundell/stageviz/issues) and experiments are very welcome. Help shape what a small, fast and hackable everyday USD tool can become.

## Why Stageviz?

USD is incredibly powerful, but sometimes you just want to open a file and answer a few questions.

> What's actually in this stage?
>
> Where did this prim come from?
>
> Which payloads are loaded?
>
> What happens if I switch this variant?
>
> What material is this mesh using?
>
> Can I move this prim, fix that value and save the file?
>
> Could I make a tiny tool for this instead of doing it manually?

That last question is especially important to Stageviz.

The application has a useful native editing core, but it is also deliberately **hackable**. Python, OpenUSD, Qt and the Stageviz Python bindings are available together, so a workflow can start as an idea and become a shelf tool or a complete dialog surprisingly quickly.

And when you do not feel like writing that tool yourself, there is an **Agent skill** for that too.

## The everyday USD stuff

### Explore the stage, not just the file

The **Outliner** shows the **composed OpenUSD stage**. You are looking at the result of layers, references, payloads, variants and authored opinions working together — not merely a dump of one USD layer.

Navigate large hierarchies, select prims, inspect payloads, switch variants, rename things, reparent things and generally poke around until the stage makes sense.

Stageviz is useful both when you already know exactly what you need to change and when the first task is simply figuring out what somebody else put in the file.

### Edit without making it scary

The **Property Editor** turns common USD properties and metadata into practical editors: numbers behave like numbers, colors like colors, booleans like switches, asset paths like paths, and known tokens can be presented as choices.

Edits are authored into the editable USD layer rather than flattening away the structure that makes USD useful.

Clear the selection and the Property Editor shows the stage itself: **units, up axis, time-code rate and start and end time codes** are editable there, and the timeline follows. Changing the units updates the stage's `metersPerUnit` metadata and leaves existing geometry and camera values as authored.

### Undo and redo all the way

Undo/redo is not an afterthought. Normal Stageviz editing is backed by a **full undo/redo command stack**: property edits, hierarchy and namespace operations, material assignments, edit-layer changes and stage settings all participate in the same history.

Try something. Inspect the result. Hit Undo. Try something else.

> USD can be sophisticated without every edit feeling dangerous.

### Composition, namespaces and selection

Payloads, references, variants, sublayers and edit layers are part of normal USD life. Stageviz makes them visible and practical rather than hiding composition behind the final rendered stage. The **Layer Editor** shows the layer stack and lets you choose where edits go.

Rename, reparent and reorganize prims while working with USD namespace semantics. Select from the Outliner or directly in the viewport; selection is shared with Python so scripts can operate on what you are already working with.

### Drag, drop, inspect, repeat

Stageviz is a desktop application. Opening a file, dropping in an asset, selecting something, changing a value and continuing should feel ordinary even when the data underneath is USD.

## A viewport for looking *and* understanding

See [Keyboard shortcuts and gestures](docs/keyboard-shortcuts.md) for the
viewport, editor, and tool controls.

### Hydra underneath

The viewport is built on OpenUSD's **Hydra imaging architecture**. Stageviz uses Hydra for interactive rendering while keeping inspection and viewport-only behavior separate from authored scene data where possible.

Orbit, pan, zoom, frame selections and work directly against the composed stage. Scene materials and scene lights can be enabled when you want the authored look, while simpler display and lighting modes are useful when you just want to understand the geometry.

### Light it quickly

A USD asset is much easier to judge when it is not sitting in the dark.

Stageviz supports scene lighting, **dome lights and HDRI environments**, making it easy to move from a basic inspection light to image-based lighting when materials need a more useful context.

**OpenImageIO** is part of the image pipeline, giving Stageviz access to the image formats and workflows commonly used in graphics and VFX.

### Viewport tricks without damaging the stage

Hydra Scene Indices are used for viewport-side functionality and overrides. That opens the door to useful diagnostic views and material overrides without having to bake every temporary visualization back into the USD stage.

Selection visualization, normal-direction inspection and other debugging looks belong here: useful while you need them, gone when you do not.

### Sample what you see

Press **S** in the viewport tools to switch to **Sample**, then click or drag over the image. The tools panel shows the scene-linear RGBA value under the pointer next to the 8-bit display color, and a click on the swatch copies both to the clipboard. **Esc** returns to Select.

## Cameras, color and rendering

### Scene cameras

**Create → Camera** adds a USD camera with a 36 × 24 mm filmback and a 50 mm lens. Right-click any camera in the Outliner and choose **Look through** to follow its transform and lens. Navigating while looking through a camera moves the camera itself, and those moves can be undone.

The head-up display can show the camera name, lens, filmback, depth of field and exposure. **Display → Camera → Aspect ratio** draws a framing guide with an optional letterbox. **Alt+Shift+double-click** a surface to set the camera's focus distance there.

### Color you can reason about

The **Render** menu holds the color pipeline shared by the viewport and RenderMan:

- **Rendering space** authors the stage's working space, **Linear Rec.709** or **ACEScg**, on its USD RenderSettings. It is undoable and saved with the stage.
- **Exposure** steps through EV presets and can use the active camera's own exposure settings.
- **View transform** selects an **OCIO** display view, and **Gamma** adjusts the final image.

MaterialX texture inputs carry their own **source color space**, so an sRGB PNG and an ACEScg EXR can sit in the same material and still be converted correctly. The [color management walkthrough](docs/color-management/README.md) shows the whole pipeline with measured swatches in Storm, RIS and XPU.

### A second renderer next to the viewport

Storm renders the interactive viewport. **Prman IPR** renders the same live stage in RenderMan, next to it, following the viewport camera, lights and unsaved edits. See [Stageviz + RenderMan](#stageviz--renderman) and the [rendering guide](docs/hydra-renderer.md).

## Materials should be visual

### Material Browser

Materials are much nicer to work with when they look like materials instead of paths in a tree.

The **Material Browser** provides visual material browsing and swatches so you can quickly understand what is available in the stage and select the material you actually meant to work with.

### Material Editor

The **Material Editor** exposes useful material parameters in an approachable property interface. Materials can be inspected, edited, renamed and assigned without requiring you to manually navigate every shader prim in the Outliner.

New materials can start as a **USD Preview Surface**, a **MaterialX Standard Surface**, **OpenPBR Surface** or **glTF PBR**, or be loaded from a MaterialX file. Standard shader inputs are shown before they are authored, and the graph view shows the network behind the material. A material with several surface outputs gets a network selector.

Stageviz works with standard **UsdShade** workflows and supports **MaterialX** through USD/Hydra where supported by the active renderer and OpenUSD configuration.

This makes Stageviz useful for everyday material work, but also for experiments: car paint, plastics, wood-like materials, diagnostic shaders, display-color conversion, material cleanup or whatever strange look-development utility happens to be useful that day.

### Material purposes

USD lets one prim bind different materials for different purposes. The **Purposes** menu in the viewport and in Prman IPR chooses which binding shades the scene: **Default**, **Preview** or **Full**. Storm starts with Preview and Prman IPR with Full, so a lightweight preview material and a full production material can live side by side. The Material Editor's **Assign** menu authors a binding for a specific purpose.

### MaterialX

MaterialX is particularly interesting in Stageviz because it sits nicely between authored USD material networks and renderer-independent material descriptions.

The goal is not to turn Stageviz into a giant node editor. The interesting part is being able to expose the useful interface of a material, work with it visually and let USD, MaterialX and Hydra handle the network underneath.

## Python is part of the application

### OpenUSD + Stageviz bindings

Stageviz embeds Python and exposes application functionality through its own Python bindings while keeping the normal OpenUSD `pxr` modules available.

Start with the [Python guide](skills/references/python-start.md), then keep the
[API reference](skills/references/python-api.md) beside your editor. They cover
running code, command completion, undo, selection, layers, transforms, rendering
and saving without requiring example scripts. For interfaces, read
[dialogs and panels](skills/references/python-dialogs.md). The
[Python documentation index](skills/README.md) links the complete set.

That means a script can use **OpenUSD directly for scene data** and use **Stageviz for application state and behavior** such as selection, commands, view state, cameras and rendering.

A tiny script can create geometry directly on the current stage. This example
deliberately uses untracked OpenUSD authoring for its typed color array; use
Stageviz commands for supported user edits that should be undoable:

```python
import stageviz

from pxr import Gf, UsdGeom

session = stageviz.Session()
stage = session.stage()
if stage is None:
    raise RuntimeError("Open a USD stage first.")
if session.primsUpdate() != stageviz.PrimsImmediate:
    raise RuntimeError("Wait for the current scene edit to finish.")

cube = UsdGeom.Cube.Define(stage, "/Cube")
cube.CreateSizeAttr(2.0)
cube.CreateDisplayColorAttr([
    Gf.Vec3f(1.0, 0.4, 0.0)
])

session.notifyRedraw()
```

Python is the expert path. Starting a script clears the existing undo/redo history because direct `pxr` edits cannot be tracked safely. Calls through `stageviz.command` then build a **fresh undo/redo history**, including edit-layer changes; direct `pxr` edits remain intentionally untracked.

For example, switch edit layer through the command API when you want the change to be undoable:

```python
stageviz.command.set_edit_layer(layer.identifier)
```

### The shelf: turn scripts into tools

This is where Stageviz becomes especially useful.

A Python script can live on the **Stageviz shelf** and become a reusable application tool. No C++ rebuild. No plug-in project. No installer for every little pipeline idea.

One shelf button might find empty Xforms. Another might clean an export hierarchy. Another can manage sublayers, inspect payloads, convert display colors into shared materials, validate a stage or build a completely custom Qt dialog.

The shelf is deliberately simple: **if a script solves the problem, that can be the tool.**

### Plugins and file formats

Add loaders and savers through `stageviz.plugins` to bring other file formats
into Open, Merge and Export. Imports become editable USD content, and multiple
files can be merged in one undoable batch. Single-file imports can show custom
options; batches run silently using each format's saved settings. JSON-compatible
options persist across restarts. Reference and payload imports remain native USD operations.

Register adapters in `stageviz.py` beside the executable or in your home directory
to make them available at startup. See the [plugin guide](skills/references/python-file-formats.md)
and [sample adapter](scripts/fileformats/simple_shapes.py) for the API and examples.

## Stageviz + AI agents

This has become one of the more fun parts of the project.

Stageviz includes an **Agent skill** describing the Stageviz Python interface and the conventions an AI coding agent needs in order to build tools against it correctly.

Point the agent directly to [skills/SKILL.md](skills/SKILL.md), and ask it to read
the linked API reference before writing Stageviz calls. A directory link alone
does not guarantee that the skill is loaded. The reference describes this source
revision; an older installed application may have a smaller API.

Instead of explaining your application API from scratch every time, give the skill to a compatible AI agent and describe what you want:

> "Give me a dialog that finds empty leaf Xforms below the current selection."

> "Make a tool that lists the stage sublayers and lets me switch the edit layer."

> "Find all geometry using displayColor and convert the colors into shared materials."

> "Build a material tool that creates a MaterialX material and assigns it to my selection."

The result can be ordinary Python using **Stageviz bindings + OpenUSD + Qt**. Paste it into Stageviz, run it, and a one-off request can become an interactive dialog or a permanent shelf tool.

That makes Stageviz a particularly nice companion for AI-assisted pipeline work: the native application stays small, while specialized workflows can be generated when they are actually needed.

**Read the skill. Ask the agent. Run the tool. Keep the useful ones.**

## Stageviz + RenderMan

Stageviz ships two RenderMan tools as Python shelf scripts. They are also a reference implementation for integrating a Hydra render delegate and editing RenderMan schemas in USD.

- **Prman IPR** renders the live stage in RenderMan **RIS** or **XPU**. It follows the viewport camera and lights, can use the stage's USD RenderSettings or temporary preview settings, denoises interactively and shows any AOV. Sample pixels, pause, and save float EXRs or exactly what you see. Dock it on either side of the viewport.
- **Prman Attributes** follows the selection and edits RenderMan schemas and attributes on cameras, lights, meshes and render settings through undoable commands.

On Windows the Release build packages delegates for **RenderMan 28.0 and 27.3**. At launch Stageviz prefers 28.0 and falls back to 27.3 when only that Pro Server is installed; **Settings → Runtime** in Prman IPR shows and changes the choice. See the [RenderMan setup](support/prman/README.md) to build and run it, and the [rendering guide](docs/hydra-renderer.md) for everything it can do.

## Stageviz + MCP

Stageviz can host a local MCP server for tools that inspect or operate on the
active session. See the [MCP server setup guide](docs/MCP.md).

For developer performance investigations, see the
[native performance logging guide](docs/performance-logging.md) and
[MCP benchmarks](CTest/benchmark/README.md).

## How Stageviz is developed

Stageviz mixes manual coding, design work and agent-assisted development in a short loop: **prototype, test, evaluate and refine**. A developer can sketch an interaction, write the difficult part by hand, ask an agent to explore an implementation, then revise the design together after trying it in the application. The work can move between manual and agent coding throughout a feature.

Human judgment guides the goals, architecture and feel of the tools. Agents help investigate unfamiliar code, build prototypes, carry changes through related APIs, write tests and run checks. Both work within the same codebase conventions, and both kinds of changes need review and evidence that they behave as intended.

The practical workflow is:

1. **Prototype a concrete goal.** Start with a small, reviewable change and a clear example of the behavior it should enable.
2. **Test the behavior.** Exercise the UI and Python API, check the composed USD state, and verify undo/redo where edits are involved. Add repeatable regression coverage for important behavior.
3. **Evaluate the result.** Try real workflows and representative data. Use screenshots, state inspection, timings and MCP-driven checks to understand what works and what still needs attention.
4. **Refine the design.** Adjust the interaction, simplify the implementation and rerun the relevant checks before keeping the change.

The aim is to reach useful, well-understood results faster through shorter feedback loops. A prototype gives us something to discuss, tests make assumptions visible, and hands-on use tells us whether the feature actually solves the problem.

See the [development conventions](AGENTS.md) and [regression test guide](CTest/README.md) for the details used by developers and agents alike.

## The idea behind it

Stageviz started as a way to learn **OpenUSD, Hydra and Qt by actually building something with them**.

That is still a big part of its personality.

It is intentionally not a giant framework around USD. Whenever possible, the application works with the concepts USD already has and exposes enough of them that Stageviz can also be useful for learning what is going on.

At the same time, educational does not have to mean toy application. The project has gradually accumulated the practical things that make it comfortable to keep open during real work: property editing, material tools, payload and variant workflows, undo/redo, selection, persistent UI, HDRI lighting, scene cameras, color management, a RenderMan preview, Python bindings and the shelf.

The guiding idea is simple:

> **Keep the native editor focused. Make the scripting layer powerful. Let specialized tools grow around it.**

## One more thing

Stageviz is still evolving, and that is intentional.

It began as a way to learn USD by building something with it. Now it is also a place to try ideas, inspect real production data, make small fixes and turn annoying repetitive jobs into tiny tools.

**Open a stage. Pull it apart. Understand it. Change it. Script it. Ask an agent to build the weird tool you need today.**

And hopefully make working with USD a little more enjoyable.

## Documentation

| Guide | What it covers |
| --- | --- |
| [Keyboard shortcuts and gestures](docs/keyboard-shortcuts.md) | Every shortcut, modifier and mouse gesture, by editor |
| [Rendering, cameras and Prman IPR](docs/hydra-renderer.md) | Scene cameras, Prman IPR, material purposes and the color pipeline in detail |
| [Color management walkthrough](docs/color-management/README.md) | Rendering spaces, source tags and display views, step by step with measured swatches |
| [RenderMan setup](support/prman/README.md) | Building the hdPrman delegate and running the RenderMan shelf tools |
| [Python guide](skills/references/python-start.md) and [API reference](skills/references/python-api.md) | Writing scripts and tools; the [Python documentation index](skills/README.md) links the complete set |
| [Python shelf examples](support/python/README.md) | Ready-made shelf tools to learn from |
| [File format plugins](skills/references/python-file-formats.md) | Adding loaders and savers, with the [Wavefront OBJ sample](support/fileformats/README.md) |
| [MCP server](docs/MCP.md) | Letting local agents inspect and drive the running application |
| [Application architecture](docs/architecture.md) | The code, the editing flow and the rendering pipeline |
| [Path collections](docs/path-collections.md) | Working with large selections and bulk loops efficiently |
| [Performance logging](docs/performance-logging.md) and [benchmarks](CTest/benchmark/README.md) | Measuring and comparing performance |
| [Regression tests](CTest/README.md) | Running the test suites and what they cover |
| [Development conventions](AGENTS.md) | Code, documentation and commit conventions for developers and agents |

## Building

Stageviz is written in C++ using **Qt** and **OpenUSD** and expects a compatible Stageviz third-party environment containing its dependencies.

### macOS

Set the third-party dependency directory:

```shell
export THIRDPARTY_DIR=<path>
```

Build Debug:

```shell
./build_app.sh debug
```

Build Release:

```shell
./build_app.sh release
```

Create a macOS release bundle and ZIP archive:

```shell
./build_app.sh release --github
```

The `.app` bundle and versioned ZIP are written to `deploy.release/`.

Finder file associations are generated from the readable native formats reported
by the linked USD SDK during the app build. Deployment regenerates them after
copying the bundled USD plugins and before signing. Rebuild after installing a
native USD format plugin; there is no fixed extension list in the bundle template.
Python adapters registered through `stageviz.plugins` are initialized at runtime
and do not add Finder associations during the build.

To repackage an existing deployment build without running CMake or compiling:

```shell
./build_app.sh release --deploy --no-build
```

The macOS build and test scripts select `_debug` Qt framework extensions only
for Debug. Release clears `DYLD_IMAGE_SUFFIX`, including an inherited `_debug`
value, and uses release Qt frameworks. For a manual Debug app launch only,
prefix the command with `DYLD_IMAGE_SUFFIX=_debug`; keep it unset for Release.

### Windows

Configure the Visual Studio development environment. For example:

```shell
"C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvarsall.bat" x86_amd64
```

Set the third-party dependency directory:

```shell
set THIRDPARTY_DIR=<path>
```

Build Debug with `THIRDPARTY_DIR` pointing to the Debug dependency prefix
(typically `3rdparty/build/win/x64.debug`):

```shell
call build_app.bat Debug --deploy
```

Build Release:

```shell
call build_app.bat Release --deploy
```

With the x64 Release OpenUSD 25.11 prefix, the build prefers RenderMan Pro
Server 28.0 and falls back to 27.3. Set `RENDERMAN_LOCATION` to choose an SDK
explicitly. Visual Studio exposes the same build as `stageviz_hdprman`. The
deployed delegate uses the corresponding RenderMan Pro Server version at
runtime. See the [RenderMan build and runtime setup](support/prman/README.md).

To debug in Visual Studio, open the solution in `build.Debug` or
`build.Release` and choose the matching configuration. Generate each
solution with the matching `THIRDPARTY_DIR`. Stageviz is the startup
project, and the debugger prepends the discovered Python and third-party
DLL directories to the inherited `PATH`.

To repackage an existing Release build configured with `DEPLOY_BUILD=ON`,
skip CMake and compilation:

```shell
call build_app.bat Release --deploy --no-build
```

For a Release build with debug symbols, use `build_app.bat release-debug`; see
[Debugging IPR on Windows](support/prman/README.md#debugging-ipr-on-windows).

The deployment and its ZIP include the [Python shelf examples](support/python/README.md),
the [Wavefront OBJ adapter](support/fileformats/README.md), and the
[RenderMan shelf scripts](support/prman/README.md) under `support/` beside the
application.

## Testing

Run `./test_app.sh debug` on macOS/Linux or `test_app.bat Debug` on Windows to
incrementally build and run all native, GUI, documentation and embedded Python
tests. Use `release` or `all` for those configurations. See
[test commands and reports](CTest/README.md#run-all-tests) for options.

## Formatting

Run `scripts/clang-format.sh` or `scripts\clang-format.bat` to format C++ files
changed on the current branch, including staged, unstaged and untracked files.
The scripts use the branch's merge base with `master` and leave unchanged files
alone. Use `--list` to preview, `--check` to validate without editing, or
`--base REF` for a different target branch. Python 3, Git and clang-format on
`PATH` are required; `CLANG_FORMAT` or `--clang-format PATH` can select the tool.

## Copyright

Copyright (c) 2025 - present Mikael Sundell.

Stageviz is distributed under the **BSD 3-Clause License**.

### Third-party libraries

Stageviz includes and uses software developed by third parties. The copyrights and terms of those projects remain the property of their respective copyright holders.

Stageviz uses software including OpenUSD, Qt, MaterialX, OpenImageIO, oneTBB and their respective dependencies. Use of these components is subject to the licenses and terms of their respective projects. Their inclusion does not imply endorsement of Stageviz by their authors or organizations.

Stageviz also uses [Bootstrap Icons](https://icons.getbootstrap.com/), copyright
2019–2024 The Bootstrap Authors, under the MIT License. The full notice is
included in [third-party acknowledgments](resources/Copyright.txt), also available
through the application's copyright dialog.
