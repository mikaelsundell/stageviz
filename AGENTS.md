# Stageviz development guide

Use these conventions when adding or changing Stageviz functionality. Follow
nearby code when it establishes a more specific pattern, and keep changes
consistent with the existing architecture.

## Code formatting

- After every code edit, run `clang-format -i` on all changed C/C++ source and
  header files using the repository's `.clang-format`. Include newly added files
  and format whole files, not only edited lines. Before finishing a change,
  verify formatting with `clang-format --dry-run --Werror` on those files.

## Keyboard shortcuts and gestures

- Update [the shortcut reference](docs/keyboard-shortcuts.md) whenever adding,
  changing, or removing a shortcut or modifier gesture. Include focus-specific
  bindings, shortcuts assigned in code, and mouse or trackpad modifiers.
- For a shortcut audit, check Designer action definitions, C++ and Python
  shortcut registrations, and event handlers in both the app and bundled tools.

## Python scripts, bindings and documentation

- Before writing, reviewing or explaining Stageviz Python, read
  `skills/SKILL.md` and `skills/references/python-api.md`. For a fresh start,
  read `skills/references/python-start.md`; for Qt tools also read
  `skills/references/python-dialogs.md`. These documents must be sufficient
  without consulting example scripts.
- Match the CPython bindings, not similarly named C++ APIs. Preserve argument
  casing and positional/keyword support. Prefer undoable command bindings;
  account for asynchronous completion before dependent operations.
- When changing a binding, update its reference entry, constants and relevant
  guide/coverage notes in the same change. Run
  `python3 CTest/check_python_documentation.py` for documentation synchronization;
  this static check supplements the behavior regressions below.

## Sensitive local data

- `investigation/` contains sensitive local files. Never stage, commit, push,
  upload, or otherwise publish that directory or its contents, including by
  copying them into tracked files, patches, or release artifacts.
- Keep `investigation/` ignored by Git. Before staging or committing, check
  the staged file list and ensure no investigation files are included. Never
  use force-add to bypass this exclusion.
- Keep private dataset names, local paths, credentials, and sensitive data out
  of all checked-in files, including examples, fixtures, benchmarks,
  documentation, logs, and screenshots. Use synthetic fixtures or public test
  assets approved for sharing.

## macOS builds and runs

- Use `DYLD_IMAGE_SUFFIX=_debug` only for macOS Debug builds/runs that use
  debug-suffixed Qt frameworks. Release builds/runs must use release Qt
  frameworks with `DYLD_IMAGE_SUFFIX` unset, including clearing an inherited
  `_debug` value. Match the third-party prefix to the build configuration.

## UI and class structure

- Keep Qt Designer interfaces in `.ui` files and let `uic` generate the UI
  wrapper. Put widget tooltips in the `.ui` file so they are visible in the
  designer and stay with the control definition.
- Set icons in C++ through the Stageviz `ui()` API and its `UI::IconRole`
  values. Do not hard-code resource paths or construct duplicate icon styling
  in individual dialogs.
- For substantial dialogs and tools, provide a small, clear public interface
  and put implementation details in a private PIMPL class. Use the Layer
  Editor (`sources/layers/layerdialog.*` and `layertree.*`) as the current
  example for ownership, initialization, and signal wiring.
- Keep object state in the private class's `Data` struct. Initialize the
  struct and its owned objects through the class initialization path; access
  state as `p->d.*` from the public wrapper and `d.*` inside the private class.
- Organize the private implementation declarations consistently: lifecycle
  and initialization, utility functions, slots/actions, data accessors, then
  the `Data` struct. Keep the `Data` struct near the end of the private class.

## C++ header documentation

- Write API documentation in headers as multiline Doxygen blocks, even when
  the description is one line. Put `@brief` on its own documentation line and
  leave a blank documentation line before tags such as `@param` and `@return`.
- Place documentation blocks immediately before the declaration they describe.
  Do not use compact `/** @brief ... */` comments or trailing `///<` comments.
- Keep Doxygen grouping directives such as `@{` and `@}` in multiline blocks;
  they do not need an `@brief` tag.

## USD edits, settings, and notifications

- Route user-facing USD stage and layer modifications through undoable
  commands. Add command factories and implementations in the relevant family
  under `sources/commands/` (for example, `commandtransform.h` and
  `commandtransform.cpp`), then expose them through the Python bindings when
  Python users need the same authoring operation. Do not write USD directly from a UI
  callback when an undoable command is appropriate.
- Use `Session` and its notifications to observe stage, edit-target, dirty,
  and layer-state changes. Keep UI state derived from the current session and
  stage instead of maintaining a second, unsynchronized copy.
- For file dialogs that remember a directory between runs, use the existing
  `settings()` API. Name directory settings with a `Dir` suffix (for example,
  `layerDir`), use the current layer or stage path as the initial directory
  when available, and persist the directory selected by the user.

## Formatting

- After C++ edits, run `scripts/clang-format.sh` on macOS/Linux or
  `scripts\clang-format.bat` on Windows. These format only changed `.cpp` and
  `.h` files under `sources/` and `CTest/`, using the current branch's merge
  base with `master` (or `origin/master` when no local master exists).
- Include committed branch changes, staged/unstaged edits and untracked source
  files. Leave unchanged, deleted, ignored and investigation files alone. Use
  `--list` to inspect the selection, `--check` to validate without edits, and
  `--base REF` for branches targeting another base. Resolve clang-format from
  `PATH`, `CLANG_FORMAT`, or `--clang-format PATH`; keep machine paths local.

## Tests and live verification

- Use `./test_app.sh debug` on macOS/Linux or `test_app.bat Debug` on Windows
  for the complete automatic test run. Use `release` or `all` to test those
  configurations. The scripts refresh the cached CMake configuration with
  `BUILD_TESTING=ON`, then
  incrementally build the app and native test targets, run every registered
  CTest, then every discovered embedded Python
  suite, including its built-in performance checks. Use this complete run
  before final code review; focused checks remain appropriate during editing.
- Run the scripts from a configured development checkout with CMake and Python
  3 available. `--list` shows the embedded suites; `--no-build` uses existing
  binaries. Results, logs, JUnit, MCP evidence and screenshots are written under
  `build.test-results/` unless `--output` names a new directory. A failed build
  or test returns a nonzero exit code. CTests and GUI suites run serially.
- Keep new embedded suites discoverable as `CTest/python/test*.py` and add a
  phase adapter in `CTest/benchmark/pipeline/run_regressions.py` when a suite
  needs setup/cleanup phases. The aggregate `test.py` and `testbench.py` helper
  are not independent suites. Manual benchmark comparisons that require user
  datasets or an explicit baseline remain separate from automatic tests.
- For the Qt testing patterns used by the embedded Python suite, read
  `skills/references/python-qt-testing.md` and reuse `CTest/python/testbench.py`.
- Add native regression coverage in `CTest/regression.cpp` for critical
  command, USD, and session behavior. Add GUI/offscreen coverage in
  `CTest/gui_regression.cpp` for critical widget, signal, and presentation
  behavior. Register each case in `CTest/CMakeLists.txt` and document notable
  coverage in `CTest/README.md` when it changes the suite's scope.
- For workflows exposed to the embedded Python interpreter, add or update a
  `CTest/python/test*.py` script alongside the implementation. Build stage
  data through the public Stageviz command bindings where possible, then use
  Qt's QObject tree and stable `objectName` values to check both the underlying
  state and what the UI presents. Include undo and redo checks for authored
  changes.
- Prefer observable assertions over manual checkpoints: inspect command
  results, session state, QObject properties, tree rows, icons, enabled state,
  and dirty markers. A test may pause for a user only when the result cannot be
  detected or captured reliably through the available APIs.
- Use the configured Stageviz MCP server during development when it can inspect
  or exercise the running application and that would help verify the change.
  Combine it with automated regressions; live MCP inspection does not replace
  repeatable tests.
- For end-to-end tests against a running Stageviz instance, use the MCP server
  as an independent USD/session oracle. Capture `stageviz_get_stage_info` and,
  where relevant, `stageviz_list_prims`, `stageviz_get_prim_info`, or
  `stageviz_get_selection` before and after important test actions; compare the
  results with the script's USD and Qt assertions. Drive these MCP calls from
  an external client or test controller. MCP tool requests are dispatched on
  Stageviz's Qt application thread, so a synchronous MCP request from an
  embedded Python test can deadlock while that same thread is running the test.
  Avoid `stageviz_run_python` for read-only inspection because it clears undo
  history.
- Start the MCP server in the running app with
  `stageviz.startMcpServer()` (for example,
  `stageviz --execute 'stageviz.startMcpServer()'`; prefix with
  `DYLD_IMAGE_SUFFIX=_debug` only for a Debug framework build).
  Use the MCP `tools/list` response to confirm the endpoint and available
  Stageviz tools before testing. Keep MCP requests in the external controller;
  embedded Python scripts must not synchronously call back into the same MCP
  server.
- Use `stageviz_run_python` for UI automation, Qt snapshots, and tests that
  need to call Stageviz's Python command API. It runs on the Qt application
  thread and clears native undo history, so use it deliberately. For tests
  that author temporary changes in a user dataset, do not save the dataset;
  reload the original file after the test, clear temporary command history,
  and confirm the file path and stage contents are back at baseline.
- Capture live app screenshots through the MCP-run script using the actual
  viewer widget (`viewer.grab().save(...)`) and inspect the saved image after
  meaningful operations. Pair screenshots with `testbench.snapshot_qt_state`
  and USD assertions so the check covers both appearance and composed state.
  Stageviz's Outliner uses pointer-backed virtual selection for performance;
  standard `QTreeWidgetItem.isSelected()` and snapshots based on it may report
  no selected rows. Verify selected paths with `stageviz.session().paths()` or
  `stageviz_get_selection`, and use the live screenshot to check the visual
  selection state.
- For performance checks, use the scripts in `CTest/benchmark` through the
  Stageviz MCP server on a disposable app process. They measure command
  dispatch and end-to-end completion using `Session.primsUpdate()`, verify the
  resulting USD state, and capture viewer screenshots. Include a populated
  Outliner branch, parent moves, and deterministic sweep or fixed-seed random
  selections when the issue involves a large stage. These scripts replace the
  active stage with generated fixtures, so never run them in an app session
  that contains unsaved user work.
- Capture reusable Qt snapshots at meaningful UI checkpoints, especially
  before and after dialogs open/close and after state-changing commands. Include
  top-level windows and dialogs, stable `objectName` values, visible/enabled
  state, dialog labels and buttons, action state, and tree headers/rows with
  expansion state. Verify selection through Stageviz's selection API. Store
  plain Python data in snapshots rather than
  retaining Qt wrappers across event processing. Native OS dialogs that are
  outside Qt's widget tree still need a GUI-level screenshot or automation
  check. Enumerate widgets with the static
  `QApplication.topLevelWidgets()` / `QApplication.allWidgets()` APIs rather
  than methods on `QApplication.instance()`; PySide may expose that instance as
  a `QCoreApplication` wrapper.
- Run the focused build and regression cases relevant to the change, then
  report exactly what was and was not verified.

## Rendering color management

- Read the stage working space from its active USD RenderSettings
  `renderingColorSpace`. New stages default to Linear Rec.709. Use the undoable
  Render → Rendering space command to author `lin_rec709_scene` or
  `lin_ap1_scene` in the root layer. Preserve authored materials, source tags,
  and other RenderSettings values.
- Convert tagged color inputs from their composed source space. Untagged RGB
  uses the working space and keeps its numbers when that space changes. Inherit
  clears the local tag override and can expose a weaker or inherited tag. Keep
  raw data maps out of color transforms. MaterialX file inputs use attribute
  `colorSpace` metadata. USD Preview Surface's `UsdUVTexture` also has a
  separate `inputs:sourceColorSpace` control for encoding and raw reads.
- Use the renderer's actual linear framebuffer space as the OCIO input and
  preserve it in float EXR metadata. Exposure, gamma, and the view transform
  are presentation settings. Verify live Storm edits and undo/redo on the same
  stage. Verify RenderMan IPR convergence and float output after a space change.
- Keep the OpenUSD 25.11 renderer patches application-neutral. Stageviz reads
  their `supportsUsdRenderingColorSpace` capability and handles the viewport
  display and IPR lifecycle in the application.
- For HDRI checks, compare a tagged EXR against a preconverted control and
  check attribute, dome and parent tag precedence. RIS supports conversion of
  native Pixar .tex domes. For XPU use a tagged EXR or a native .tex already in
  the working space. Reopen IPR after changing an inherited dome source tag.
- Keep active RenderSettings in the viewport's isolation population. On OpenUSD
  25.11, rebind active settings when the working-space token changes in place
  so Storm refreshes cached color inputs before the next frame.
- Windows tests cover Storm on OpenGL and Vulkan and RenderMan 28 RIS and XPU
  in the Release runtime. Keep native Metal results separate and use synthetic
  fixtures for any pixel comparisons or screenshots.

## Commit messages

- Include a DCO `Signed-off-by: Name <email>` trailer in every commit, using
  the contributor's Git identity. Use `git commit --signoff` (`-s`), including
  when amending commits. An `Authorized-by:` trailer does not satisfy DCO.
- Write commit messages with a short, lowercase type prefix and a concise
  summary, followed by dash bullets. Each bullet starts with a clear subject
  header, then describes that part of the change. For example:

  ```text
  fix: disable native instancing for leaf geometry prims
  - Context menu: Disable Duplicate > Instance for leaf geometry prims
  - Edit menu: Disable Duplicate > Instance for leaf geometry prims
  ```

## Final PR preparation

- Fetch the PR's current target branch and inspect every commit introduced
  by the PR for a valid `Signed-off-by:` trailer matching its author. Do not
  assume that signing off the latest commit covers earlier commits.
- Repair missing sign-offs before declaring the PR ready for merge. Preserve
  other contributors' identities; do not certify their contributions on their
  behalf. If authorized history rewriting is needed, verify that the source
  tree is unchanged and push with an explicit `--force-with-lease` guard.
- Verify the DCO check on the updated PR alongside the required regression
  and CI checks. Report checks that are pending or could not be verified.
