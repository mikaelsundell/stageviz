# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Hydra preview API and optional native renderer integration."""

import os
import runpy
import subprocess
import sys
from contextlib import ExitStack
from tempfile import TemporaryDirectory
from pathlib import Path
from unittest.mock import patch
import stageviz
from pxr import Gf, Sdf, Usd, UsdGeom, UsdLux, UsdRender, UsdShade

if globals().get("__file__"):
    sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def test_discovery():
    runtime = stageviz.HydraRenderer.runtime_info()
    assert set(runtime) == {
        "configuration", "runtime", "qt_version", "usd_version", "max_preview_dimension", "packaged_renderman",
        "renderman_version", "renderman_root", "renderman_startup_preference", "renderman_preference",
    }
    assert runtime["configuration"] and runtime["runtime"] and runtime["qt_version"]
    assert runtime["max_preview_dimension"] >= 8192
    assert len(runtime["usd_version"]) == 3 and all(type(part) is int for part in runtime["usd_version"])
    preference = runtime["renderman_preference"]
    try:
        for version in ("auto", "28.0", "27.3"):
            stageviz.HydraRenderer.set_renderman_preference(version)
            current = stageviz.HydraRenderer.runtime_info()
            assert current == {**runtime, "renderman_preference": version}
        try:
            stageviz.HydraRenderer.set_renderman_preference("unsupported")
        except ValueError:
            pass
        else:
            raise AssertionError("RenderMan version preference must reject unsupported values")
    finally:
        stageviz.HydraRenderer.set_renderman_preference(preference)
    session = stageviz.session()
    filename = session.filename()
    paths = list(session.paths())
    stage = session.stage()
    text = stage.GetRootLayer().ExportToString() if stage else None
    tb.snapshot_qt_state("before Hydra metadata discovery")
    plugins = stageviz.HydraRenderer.available_renderers()
    if runtime["packaged_renderman"] and runtime["renderman_version"]:
        bundled = [plugin for plugin in plugins if plugin["id"].startswith("HdPrman")]
        assert bundled and all(Path(plugin["library_path"]).parent.name == runtime["renderman_version"]
                               for plugin in bundled), bundled
    assert isinstance(plugins, list)
    ids = set()
    for plugin in plugins:
        assert set(plugin) == {"id", "display_name", "library_path", "priority", "loaded"}, plugin
        assert isinstance(plugin["id"], str) and plugin["id"] and plugin["id"] not in ids
        assert isinstance(plugin["display_name"], str)
        assert isinstance(plugin["library_path"], str)
        assert type(plugin["priority"]) is int
        assert type(plugin["loaded"]) is bool
        ids.add(plugin["id"])
    assert stageviz.HydraRenderer.available_renderers() == plugins
    try:
        stageviz.HydraRenderer.available_renderers("unexpected argument")
    except TypeError:
        pass
    else:
        raise AssertionError("discovery must reject arguments")
    try:
        stageviz.HydraRenderer()
    except TypeError:
        pass
    else:
        raise AssertionError("HydraRenderer requires a renderer ID")
    try:
        stageviz.HydraRenderer("StagevizMissingRendererPlugin")
    except RuntimeError as error:
        assert "not registered" in str(error)
    else:
        raise AssertionError("an unregistered renderer must be rejected")
    plugin = next((entry for entry in plugins if entry["id"] not in
                   {"HdPrmanLoaderRendererPlugin", "HdPrmanRendererPlugin"}), None)
    if plugin:
        renderer = stageviz.HydraRenderer(plugin["id"])
        assert renderer.available_aovs() == ["color"]
        assert renderer.available_channels() == ["rgb", "r", "g", "b", "a"]
        assert renderer.renderer_settings() == {}
        controls = {"testBool": True, "testInt": 4, "testFloat": .25, "testText": "setting", "testPair": (2., .5)}
        renderer.set_renderer_settings(controls)
        assert renderer.renderer_settings() == controls
        for invalid, error_type in (({"setting": []}, TypeError), ({"setting": float("nan")}, ValueError),
                                    ({"setting": 2 ** 32}, OverflowError), ({"": 1}, ValueError),
                                    ({1: 2}, TypeError)):
            try:
                renderer.set_renderer_settings(invalid)
            except error_type:
                pass
            else:
                raise AssertionError(f"Accepted invalid settings: {invalid}")
            assert renderer.renderer_settings() == controls
        renderer.set_renderer_settings({})
        assert renderer.renderer_settings() == {}
        limit = runtime["max_preview_dimension"]
        for width, height in ((0, 64), (limit + 1, 64), (64, limit + 1)):
            try:
                renderer.render_frame(width, height)
            except ValueError:
                pass
            else:
                raise AssertionError(f"invalid render dimensions must be rejected: {width} × {height}")
        renderer.close()
        renderer.close()
        try:
            renderer.render_frame(64, 64)
        except RuntimeError as error:
            assert "closed" in str(error)
        else:
            raise AssertionError("a closed renderer must reject new frames")
        assert stageviz.HydraRenderer.available_renderers() == plugins
    assert session.filename() == filename and list(session.paths()) == paths
    assert (session.stage().GetRootLayer().ExportToString() if stage else None) == text
    tb.snapshot_qt_state("after Hydra metadata discovery")
    print("PASS: Hydra discovery returns typed metadata and preserves session state")


def test_preview(renderer_id):
    session = stageviz.session()
    assert session.newStage()
    assert tb.wait_until(lambda: session.stage() is not None)
    command = stageviz.command
    state = session.viewState()
    camera = state.camera()
    lighting = (
        (state.setDefaultCameraLightEnabled, state.defaultCameraLightEnabled(), False),
        (state.setDefaultDomeLightEnabled, state.defaultDomeLightEnabled(), False),
        (state.setDomeLightCameraVisibility, state.domeLightCameraVisibility(), False),
        (state.setSceneLightsEnabled, state.sceneLightsEnabled(), True),
        (state.setAmbientOcclusionEnabled, state.ambientOcclusionEnabled(), False),
        (state.setAmbientOcclusionDebugMode, state.ambientOcclusionDebugMode(), stageviz.AmbientOcclusionCombined),
    )
    for setter, _, value in lighting:
        setter(value)
    camera.frame(((-1, -1, -1), (1, 1, 1)))
    camera.distance(1.5)
    command.new_light("/", "IprFill", "dome")
    assert tb.wait_for_commands()

    renderer = stageviz.HydraRenderer(renderer_id)

    def frame(previous=None, fit_resolution=False, aov="color", channel="rgb", camera_path=""):
        samples = []

        def converged():
            try:
                result = renderer.render_frame(320, 240, fit_resolution, aov, channel, camera_path)
            except RuntimeError as error:
                raise AssertionError(str(error)) from error
            if result is not None and result[3] and result[:3] != previous:
                width, height, pixels, _ = result
                assert 0 < width <= 320 and 0 < height <= 240
                assert isinstance(pixels, bytes) and len(pixels) == width * height * 4
                samples.append(result[:3])
                return True
            return False

        assert tb.wait_until(converged, timeout=60), "Hydra preview did not converge with a new frame"
        return samples[0]

    try:
        tb.snapshot_qt_state("before Hydra preview edits")
        empty = frame()
        command.new_prim("/", "IprCube", "Cube")
        assert tb.wait_for_commands()
        assert session.stage().GetPrimAtPath("/IprCube")
        cube = frame(empty)
        command.new_light("/", "IprLight", "distant")
        assert tb.wait_for_commands()
        assert session.stage().GetPrimAtPath("/IprLight")
        lit = frame(cube)
        camera.distance(1.35)
        moved = frame(lit)
        command.undo()
        assert tb.wait_for_commands()
        assert not session.stage().GetPrimAtPath("/IprLight")
        unlit = frame(moved)
        command.redo()
        assert tb.wait_for_commands()
        assert session.stage().GetPrimAtPath("/IprLight")
        frame(unlit)
        assert frame(fit_resolution=True)[:2] == (320, 240)
        tb.snapshot_qt_state("after Hydra preview geometry, light and camera edits")
        if renderer_id == "HdPrmanLoaderRendererPlugin":
            command.delete_paths(["/IprFill", "/IprLight"])
            assert tb.wait_for_commands()
            command.new_light("/", "IprSpot", "spot")
            assert tb.wait_for_commands()
            identity = Gf.Matrix4d(1)
            aimed = Gf.Matrix4d(1).SetTranslate(Gf.Vec3d(0, 0, 4))
            command.set_transforms(["/IprSpot"], [identity], [aimed])
            assert tb.wait_for_commands()
            spot = session.stage().GetPrimAtPath("/IprSpot")
            assert spot.GetAttribute("inputs:radius").Get() == 1.0
            pixels = frame(fit_resolution=True)[2]
            assert any(any(pixels[channel::4]) for channel in range(3)), "The spot-only render is black"
            assert spot.GetAttribute("inputs:radius").Get() == 1.0
            command.undo()
            assert tb.wait_for_commands()
            assert UsdGeom.Xformable(spot).GetLocalTransformation() == identity
            command.redo()
            assert tb.wait_for_commands()
            assert UsdGeom.Xformable(spot).GetLocalTransformation() == aimed
            pixels = frame(fit_resolution=True)
            tb.trigger_action("displaySceneLights")
            scene_off = frame(pixels, fit_resolution=True)
            assert not state.sceneLightsEnabled()
            assert not any(any(scene_off[2][channel::4]) for channel in range(3))
            tb.trigger_action("displayCameraLight")
            camera_light = frame(scene_off, fit_resolution=True)
            assert state.defaultCameraLightEnabled()
            assert any(any(camera_light[2][channel::4]) for channel in range(3))
            tb.trigger_action("displayCameraLight")
            assert not state.defaultCameraLightEnabled()
            tb.trigger_action("lightUseDefaultDomeTexture")
            dome = frame(scene_off, fit_resolution=True)
            assert state.defaultDomeLightEnabled()
            assert any(any(dome[2][channel::4]) for channel in range(3))
            tb.trigger_action("displayDomeBackground")
            dome_background = frame(dome, fit_resolution=True)
            assert state.domeLightCameraVisibility() and any(dome_background[2][:3])
            tb.trigger_action("displayDomeBackground")
            dome = frame(dome_background, fit_resolution=True)
            tb.trigger_action("displayAmbientOcclusion")
            ao = frame(dome, fit_resolution=True)
            assert state.ambientOcclusionEnabled()
            assert ao[2][:3] == b"\xff\xff\xff"
            tb.trigger_action("displayAmbientOcclusion")
            dome = frame(ao, fit_resolution=True)
            assert session.newStage()
            assert not session.stage().GetPrimAtPath("/IprCube")
            empty_replacement = frame(dome, fit_resolution=True)
            assert not any(any(empty_replacement[2][channel::4]) for channel in range(3))
            command.new_prim("/", "IprReplacement", "Sphere")
            assert tb.wait_for_commands()
            camera.frame(((-1, -1, -1), (1, 1, 1)))
            replacement = frame(empty_replacement, fit_resolution=True)
            assert any(any(replacement[2][channel::4]) for channel in range(3))
            tb.snapshot_qt_state("after Light menu updates and replacing the IPR stage")
            assert {"color", "depth", "normal", "primId"} <= set(renderer.available_aovs())
            depth = frame(aov="depth")[2]
            assert renderer.available_channels() == ["value"]
            assert depth[0::4] == depth[1::4] == depth[2::4]
            depth_values, depth_display = renderer.sample_pixel(0, 0)
            assert len(depth_values) == 1 and depth_display == tuple(depth[:3][::-1])
            normal = frame(aov="normal")[2]
            assert any(normal[0::4]) and renderer.available_channels() == ["rgb", "r", "g", "b"]
            mask = frame(channel="a")[2]
            assert mask[0::4] == mask[1::4] == mask[2::4] and any(mask[0::4])
            assert renderer.available_channels() == ["rgb", "r", "g", "b", "a"]

            fixture = Usd.Stage.CreateInMemory()
            sphere = UsdGeom.Sphere.Define(fixture, "/IprReplacement")
            material = UsdShade.Material.Define(fixture, "/IprHighlightMaterial")
            shader = UsdShade.Shader.Define(fixture, "/IprHighlightMaterial/Surface")
            shader.CreateIdAttr("UsdPreviewSurface")
            shader.CreateInput("diffuseColor", Sdf.ValueTypeNames.Color3f).Set(Gf.Vec3f(0))
            shader.CreateInput("emissiveColor", Sdf.ValueTypeNames.Color3f).Set(Gf.Vec3f(2, 4, 8))
            shader.CreateOutput("surface", Sdf.ValueTypeNames.Token)
            material.CreateSurfaceOutput().ConnectToSource(shader.ConnectableAPI(), "surface")
            UsdShade.MaterialBindingAPI.Apply(sphere.GetPrim()).Bind(material)
            command.delete_paths(["/IprReplacement"])
            assert tb.wait_for_commands()
            command.merge_stage(fixture)
            assert tb.wait_for_commands()
            assert session.stage().GetPrimAtPath("/IprHighlightMaterial")
            original = (state.colorView(), state.exposure(), state.gamma(), state.defaultDomeLightEnabled())
            try:
                state.setDefaultDomeLightEnabled(False)
                state.setColorView("Raw")
                state.setExposure(-3)
                state.setGamma(1)
                width, height, pixels = frame(fit_resolution=True)
                center = 4 * (width * (height // 2) + width // 2)
                # Native little-endian RGB32 stores the preview bytes in B, G, R, A order.
                blue, green, red = pixels[center:center + 3]
                assert 48 <= red <= 80 and 110 <= green <= 145 and blue >= 236, (red, green, blue)
                values, display = renderer.sample_pixel(width // 2, height // 2)
                assert all(abs(actual - expected) < .1 for actual, expected in zip(values, (2, 4, 8, 1))), values
                assert len(values) == 4 and display == (red, green, blue)
                assert renderer.sample_pixel(-1, 0) is None and renderer.sample_pixel(0, height) is None
                import OpenImageIO as oiio
                with TemporaryDirectory() as output:
                    filename = str(Path(output) / "bright.exr")
                    renderer.save_linear_exr(filename)
                    exr = oiio.ImageBuf(filename)
                    assert exr.spec().nchannels == 4
                    exported = exr.getpixel(width // 2, height // 2)
                    assert all(abs(actual - expected) < .1 for actual, expected in zip(exported, (2, 4, 8, 1))), exported
                state.setGamma(2)
                _, _, adjusted = frame((width, height, pixels), fit_resolution=True)
                assert adjusted[center + 2] > red + 30 and adjusted[center + 1] > green + 25
                _, _, only_red = frame(fit_resolution=True, channel="r")
                assert only_red[center:center + 3] == adjusted[center + 2:center + 3] * 3
                state.setGamma(1)
                state.setColorView(next(view for view in state.colorViews() if "ACES" in view and "SDR" in view))
                _, _, aces = frame((width, height, pixels), fit_resolution=True)
                assert aces[center:center + 3] != pixels[center:center + 3]
            finally:
                state.setColorView(original[0])
                state.setExposure(original[1])
                state.setGamma(original[2])
                state.setDefaultDomeLightEnabled(original[3])
                command.undo()
                assert tb.wait_for_commands()
                command.undo()
                assert tb.wait_for_commands()
            assert not session.stage().GetPrimAtPath("/IprHighlightMaterial")
            assert session.stage().GetPrimAtPath("/IprReplacement")
            fixture = Usd.Stage.CreateInMemory()
            for path, horizontal in (("/IprViewportCamera", 40), ("/IprOverrideCamera", 20)):
                authored = UsdGeom.Camera.Define(fixture, path)
                authored.AddTranslateOp().Set(Gf.Vec3d(0, 0, 6))
                authored.GetHorizontalApertureAttr().Set(horizontal)
                authored.GetVerticalApertureAttr().Set(20)
            command.merge_stage(fixture)
            assert tb.wait_for_commands()
            context_test = runpy.run_path(str(Path(__file__).with_name("testcontextmenu.py")))["ContextMenuTest"]
            context_test(disposable=True).menu(["/IprViewportCamera"], "lookThroughCamera")
            try:
                assert frame()[:2] == (320, 160), "IPR uses the active viewport camera gate"
                assert frame(camera_path="/IprOverrideCamera")[:2] == (240, 240), "explicit IPR camera takes precedence"
            finally:
                assert tb.trigger_action("displayReturnToViewCamera")
        artifact_dir = os.environ.get("STAGEVIZ_TEST_SETTINGS_DIR")
        if artifact_dir:
            assert tb.viewer().grab().save(str(Path(artifact_dir) / "stageviz-viewport.png"))
    finally:
        renderer.close()
        for setter, original, _ in lighting:
            setter(original)
    print("PASS: Hydra preview follows the active camera and undoable geometry and light edits")


def test_renderman_shelf(renderman_root):
    script = Path(__file__).resolve().parents[2] / "support" / "prman" / "prmanipr.py"
    qt_core, qt_gui, qt_test, widgets = tb.qt()
    session = stageviz.session()
    assert session.newStage()
    stageviz.command.new_prim("/", "IprShelfSphere", "Sphere")
    assert tb.wait_for_commands()
    session.viewState().camera().frame(((-1, -1, -1), (1, 1, 1)))
    packaged = stageviz.HydraRenderer.runtime_info()["packaged_renderman"]
    with patch.dict(os.environ, {"RMANTREE": "", "RENDERMAN_LOCATION": ""}):
        with patch.dict(os.environ, {"ProgramFiles": ""}):
            if packaged:
                with patch.object(widgets.QFileDialog, "getExistingDirectory") as browse:
                    tool = runpy.run_path(str(script))
                    browse.assert_not_called()
            else:
                with patch.object(widgets.QFileDialog, "getExistingDirectory", return_value="") as browse:
                    cancelled = runpy.run_path(str(script))
                    assert cancelled["_stageviz_renderman_preview"] is None
                    browse.assert_called_once()
                with patch.object(widgets.QFileDialog, "getExistingDirectory", return_value=renderman_root) as browse:
                    tool = runpy.run_path(str(script))
                    browse.assert_called_once()
        preview = tool["_stageviz_renderman_preview"]
        try:
            assert preview._renderman_root == Path(renderman_root).resolve()
            plugin_dir = Path(preview._plugins["RIS"]["library_path"]).parent
            marker = plugin_dir / "stageviz-renderman-version.txt"
            if marker.is_file():
                version = marker.read_text(encoding="ascii").strip()
                assert tool["_renderman_version"](Path(renderman_root)) == version
                pixar = Path(renderman_root).resolve().parent
                other = pixar / f"RenderManProServer-{'27.3' if version == '28.0' else '28.0'}"
                if pixar.name == "Pixar" and Path(renderman_root).name == f"RenderManProServer-{version}":
                    with patch.dict(os.environ, {"RMANTREE": str(other), "ProgramFiles": str(pixar.parent)}):
                        with patch.object(widgets.QFileDialog, "getExistingDirectory") as browse:
                            assert tool["_renderman_root"](None, plugin_dir) == Path(renderman_root).resolve()
                            browse.assert_not_called()
            assert preview.isVisible()
            parent = stageviz.application().window()
            areas = qt_core.Qt.DockWidgetArea
            assert isinstance(preview, widgets.QDockWidget)
            assert preview.windowTitle() == "Prman IPR"
            format_duration = tool["_format_duration"]
            assert format_duration(11.442) == "11.44 s"
            assert format_duration(108.526) == "1 min 48.53 s"
            preview.resize(800, 500)
            tb.process_events(40)
            surface = preview.findChild(widgets.QScrollArea, "renderManPreviewSurface")
            image = preview.findChild(widgets.QLabel, "renderManPreviewImage")
            assert image.x() >= 24, "The preview needs a visible viewer margin"
            margin = surface.viewport().grab()
            pixels = margin.toImage()
            scale = margin.devicePixelRatio()
            assert pixels.pixelColor(round(6 * scale), round(6 * scale)) != pixels.pixelColor(
                round(18 * scale), round(6 * scale)), "Checkerboard is visible before opening Settings"
            for action, side in (("prmanDockLeft", areas.LeftDockWidgetArea),
                                 ("prmanDockRight", areas.RightDockWidgetArea)):
                assert tb.trigger_action(action)
                assert parent.dockWidgetArea(preview) == side and not preview.isFloating()
                tb.process_events(40)
                close_button = preview.findChild(widgets.QAbstractButton, "qt_dockwidget_closebutton")
                assert close_button.isVisible() and close_button.geometry().center().x() < preview.width() // 2
                close_button.click()
                assert not preview.isVisible()
                preview.show()
            preview.setFloating(True)
            preview.resize(800, 500)
            tb.process_events(40)
            width = preview.findChild(widgets.QSpinBox, "renderManResolutionWidth")
            height = preview.findChild(widgets.QSpinBox, "renderManResolutionHeight")
            limit = stageviz.HydraRenderer.runtime_info()["max_preview_dimension"]
            assert width.maximum() == height.maximum() == limit
            zoom = preview.findChild(widgets.QComboBox, "renderManPreviewZoom")
            aspect = preview.findChild(widgets.QComboBox, "renderManPreviewAspect")
            controls = preview.findChild(widgets.QWidget, "renderManPreviewControls")
            titles = [label for label in controls.findChildren(widgets.QLabel) if label.buddy()]
            preview.resize(1000, 500)
            assert tb.wait_until(lambda: titles and all(label.isVisible() for label in titles))
            assert aspect.currentText() == "Auto"
            aspect.setCurrentText("1:1")
            assert (width.value(), height.value()) == (640, 360)
            aspect.setCurrentText("9:16")
            height.setValue(720)
            assert (width.value(), height.value()) == (640, 720)
            aspect.setCurrentText("16:9")
            height.setValue(360)
            assert (width.value(), height.value()) == (640, 360)
            aspect.setCurrentText("Auto")
            assert aspect.x() > width.x()
            aov = preview.findChild(widgets.QComboBox, "renderManPreviewAov")
            channel = preview.findChild(widgets.QComboBox, "renderManPreviewChannel")
            assert "border: none" in preview.findChild(widgets.QStatusBar, "renderManPreviewStatus").styleSheet()
            settings_button = preview.findChild(widgets.QPushButton, "renderManSettingsButton")

            def preview_sampling(settings_dialog):
                tabs = settings_dialog.findChild(widgets.QTabWidget, "renderManSettingsTabs")
                assert [tabs.tabText(i) for i in range(tabs.count())] == ["Options", "Runtime"]
                assert tabs.currentIndex() == 0
                tabs.setCurrentIndex(1)
                runtime = settings_dialog.findChild(widgets.QPlainTextEdit, "renderManRuntimeDetails")
                assert tabs.currentWidget().isAncestorOf(runtime) and runtime.isReadOnly()
                assert str(Path(renderman_root).resolve()).casefold() in runtime.toPlainText().casefold()
                assert "Delegate library:" in runtime.toPlainText()
                if packaged:
                    version_preference = settings_dialog.findChild(widgets.QComboBox, "renderManVersionPreference")
                    assert [version_preference.itemData(i) for i in range(version_preference.count())] == [
                        "auto", "28.0", "27.3",
                    ]
                    assert f"RenderMan Pro Server {version}" in runtime.toPlainText()
                tabs.setCurrentIndex(0)
                settings_dialog.findChild(widgets.QSpinBox, "renderManMinimumSamples").setValue(2)
                settings_dialog.findChild(widgets.QSpinBox, "renderManMaximumSamples").setValue(16)
                settings_dialog.findChild(widgets.QDoubleSpinBox, "renderManNoiseThreshold").setValue(.02)
                return widgets.QDialog.DialogCode.Accepted

            with patch.object(widgets.QDialog, "exec", preview_sampling):
                settings_button.click()
            assert preview._samples == (2, 16)
            assert preview._quality == {"convergedVariance": .02}
            assert tb.wait_until(lambda: aov.findData("depth") >= 0 and channel.findData("a") >= 0), (
                preview.findChild(widgets.QStatusBar, "renderManPreviewStatus").currentMessage(),
                [aov.itemData(i) for i in range(aov.count())],
            )
            assert tb.wait_until(lambda: abs(preview._renderer.renderer_settings().get("convergedVariance", 0) - .02) < 1e-6)
            assert Path(os.environ["RMANTREE"]) == Path(renderman_root).resolve()
            aov.setCurrentIndex(aov.findData("depth"))
            assert tb.wait_until(lambda: channel.currentData() == "value")
            aov.setCurrentIndex(aov.findData("color"))
            assert tb.wait_until(lambda: channel.findData("a") >= 0)
            assert zoom.currentText() == "100%" and zoom.x() < width.x()
            assert image.size() == qt_core.QSize(640, 360)
            zoom.setCurrentText("50%")
            assert image.size() == qt_core.QSize(320, 180)
            assert (width.value(), height.value()) == (640, 360)
            zoom.setCurrentText("Fit")
            preview.resize(400, 290)
            assert tb.wait_until(lambda: all(not label.isVisible() for label in titles))
            toolbar = (aov, channel, zoom, width, height, aspect)
            assert preview.width() < 520, (preview.width(), preview.minimumSizeHint(), controls.minimumSizeHint(),
                                          [control.minimumSizeHint().width() for control in toolbar])
            assert max(control.geometry().center().y() for control in toolbar) - min(
                control.geometry().center().y() for control in toolbar) <= 1
            assert all(control.toolTip() for control in toolbar)
            expected = qt_core.QSize(640, 360).scaled(
                surface.viewport().size(), qt_core.Qt.AspectRatioMode.KeepAspectRatio
            )
            assert image.size() == expected
            zoom.setCurrentText("100%")
            assert image.size() == qt_core.QSize(640, 360)
            pointer = image.mapToGlobal(qt_core.QPoint(320, 180))
            no_button = qt_core.Qt.MouseButton.NoButton
            no_modifiers = qt_core.Qt.KeyboardModifier.NoModifier

            def wheel(delta):
                event = qt_gui.QWheelEvent(
                    qt_core.QPointF(image.mapFromGlobal(pointer)), qt_core.QPointF(pointer), qt_core.QPoint(),
                    qt_core.QPoint(0, delta), no_button, no_modifiers, qt_core.Qt.ScrollPhase.NoScrollPhase, False,
                )
                qt_core.QCoreApplication.sendEvent(image, event)

            wheel(120)
            assert zoom.currentText() == "125%" and image.size() == qt_core.QSize(800, 450)
            def cursor_anchored():
                offset = image.mapToGlobal(qt_core.QPoint(400, 225)) - pointer
                for bar, distance in ((surface.horizontalScrollBar(), offset.x()),
                                      (surface.verticalScrollBar(), offset.y())):
                    if (abs(distance) > 2 and bar.minimum() < bar.value() + distance < bar.maximum()):
                        return False
                return True

            assert tb.wait_until(cursor_anchored)
            wheel(-120)
            assert zoom.currentText() == "100%" and (width.value(), height.value()) == (640, 360)
            preview.activateWindow()
            assert tb.wait_until(preview.isActiveWindow)
            surface.setFocus()
            qt_test.QTest.keyClick(surface, qt_core.Qt.Key.Key_A)
            assert tb.wait_until(lambda: zoom.currentText() == "Fit" and image.size() == expected), (
                zoom.currentText(), image.size(), expected,
            )

            types = qt_core.QEvent.Type

            def send_mouse(event_type, position, changed_button, held_buttons):
                event = qt_gui.QMouseEvent(
                    event_type, qt_core.QPointF(position), qt_core.QPointF(image.mapToGlobal(position)),
                    changed_button, held_buttons, no_modifiers,
                )
                qt_core.QCoreApplication.sendEvent(image, event)

            zoom.setCurrentText("50%")
            middle = qt_core.Qt.MouseButton.MiddleButton
            viewport = surface.viewport()
            assert not surface.horizontalScrollBar().maximum() and not surface.verticalScrollBar().maximum()
            top_left = image.mapTo(viewport, qt_core.QPoint())
            start = image.rect().center()
            delta = qt_core.QPoint(25, 16)
            send_mouse(types.MouseButtonPress, start, middle, middle)
            send_mouse(types.MouseMove, start + delta, no_button, middle)
            assert image.mapTo(viewport, qt_core.QPoint()) == top_left + delta
            pointer = image.mapToGlobal(start)
            wheel(-120)
            assert zoom.currentText() == "25%"
            assert tb.wait_until(lambda: (image.mapToGlobal(image.rect().center()) - pointer).manhattanLength() <= 3)
            send_mouse(types.MouseButtonRelease, image.rect().center(), middle, no_button)
            artifact_dir = os.environ.get("STAGEVIZ_TEST_SETTINGS_DIR")
            if artifact_dir:
                assert preview.grab().save(str(Path(artifact_dir) / "renderman-compact-pan.png"))

            preview.resize(650, 400)
            tb.process_events(40)
            zoom.setCurrentText("100%")
            start = qt_core.QPoint(240, 85)
            end = qt_core.QPoint(400, 165)
            selection = preview.findChild(widgets.QRubberBand)
            left = qt_core.Qt.MouseButton.LeftButton
            send_mouse(types.MouseButtonPress, start, left, left)
            send_mouse(types.MouseMove, end, no_button, left)
            assert selection.isVisible() and selection.geometry().size() == qt_core.QSize(161, 81)
            send_mouse(types.MouseButtonRelease, end, left, no_button)
            assert zoom.currentData() > 100 and not selection.isVisible()
            region_center = qt_core.QPoint(image.width() // 2, round(image.height() * 125 / 360))
            viewport = surface.viewport()
            assert tb.wait_until(
                lambda: (image.mapTo(viewport, region_center) - viewport.rect().center()).manhattanLength() <= 3)
            assert (width.value(), height.value()) == (640, 360)

            zoom.setCurrentText("200%")
            bar = surface.horizontalScrollBar()
            assert tb.wait_until(lambda: bar.maximum() > 0)
            bar.setValue(0)
            button = qt_core.Qt.MouseButton.MiddleButton
            send_mouse(types.MouseButtonPress, qt_core.QPoint(100, 50), button, button)
            send_mouse(types.MouseMove, qt_core.QPoint(60, 50), no_button, button)
            send_mouse(types.MouseButtonRelease, qt_core.QPoint(60, 50), button, no_button)
            assert bar.value() > 0 and (width.value(), height.value()) == (640, 360)
            zoom.setCurrentText("100%")
            width.setValue(320)
            assert image.size() == qt_core.QSize(320, 360)
            status = preview.findChild(widgets.QStatusBar, "renderManPreviewStatus")
            assert tb.wait_until(lambda: status.currentMessage().strip().startswith("Render finished in "), timeout=60)
            assert status.currentMessage().endswith(" s")
            playback = preview.findChild(widgets.QToolButton, "renderManPlayback")
            pause = tb.viewer().findChild(widgets.QMenu, "renderManIprMenu").actions()[-1]
            old_frame = preview._ready_pixels
            pause.trigger()
            assert playback.isChecked() and playback.text() == "Resume render" and not playback.icon().isNull()
            assert status.currentMessage().strip() == "Paused" and not preview._timer.isActive()
            assert preview._renderer.set_paused(True), "the RenderMan delegate reports a paused state"
            tb.process_events(200)
            assert preview._ready_pixels == old_frame and preview.isVisible()
            playback.click()
            assert not playback.isChecked() and preview._timer.isActive()
            pick = preview.findChild(widgets.QToolButton, "renderManPickPixel")
            label = preview.findChild(widgets.QLabel, "renderManPixelValues")
            swatch = preview.findChild(widgets.QLabel, "renderManPixelSwatch")
            assert pick.isCheckable() and not pick.icon().isNull()
            zoom.setCurrentText("50%")
            pick.click()
            assert pick.isChecked() and label.isVisible() and not status.currentMessage()
            send_mouse(types.MouseButtonPress, qt_core.QPoint(30, 32), left, left)
            assert label.text().startswith("60, 64   Linear")
            center = qt_core.QPoint(80, 90)
            send_mouse(types.MouseMove, center, no_button, left)
            send_mouse(types.MouseButtonRelease, center, left, no_button)
            values, rgb = preview._renderer.sample_pixel(160, 180)
            assert label.text().startswith("160, 180   Linear")
            assert all(f"{component} {value:.6g}" in label.text() for component, value in zip("RGBA", values))
            display = "   ".join(f"{name} {value}" for name, value in zip("RGB", rgb))
            assert label.text().endswith(f"Display   {display}")
            assert swatch.isVisible() and swatch.pixmap().toImage().pixelColor(6, 6) == qt_gui.QColor(*rgb)
            controls = preview.findChild(widgets.QWidget, "renderManPreviewControls")
            assert abs(swatch.mapTo(preview, qt_core.QPoint()).x()
                       - controls.mapTo(preview, qt_core.QPoint()).x() - controls.layout().contentsMargins().left()) <= 1
            assert zoom.currentText() == "50%" and not selection.isVisible()
            text_width = label.fontMetrics().horizontalAdvance(label.text())
            assert tb.wait_until(lambda: label.width() >= text_width)
            artifact_dir = os.environ.get("STAGEVIZ_TEST_SETTINGS_DIR")
            if artifact_dir:
                assert preview.grab().save(str(Path(artifact_dir) / "renderman-pixel-picker.png"))
            preview.resize(400, 290)
            assert tb.wait_until(lambda: label.width() < text_width
                                 and label.heightForWidth(label.width()) > label.fontMetrics().height()
                                 and label.height() >= label.heightForWidth(label.width()))
            if artifact_dir:
                assert preview.grab().save(str(Path(artifact_dir) / "renderman-compact-pixel-picker.png"))
            preview.resize(650, 400)
            assert tb.wait_until(lambda: label.width() >= text_width
                                 and preview._render_message.strip().startswith("Render finished in "), timeout=60)
            finished_message = preview._render_message
            right = qt_core.Qt.MouseButton.RightButton
            send_mouse(types.MouseButtonPress, center, right, right)
            send_mouse(types.MouseButtonRelease, center, right, no_button)
            assert not pick.isChecked() and not label.isVisible() and status.currentMessage() == finished_message
            pick.click()
            width.setValue(321)
            send_mouse(types.MouseButtonPress, center, right, right)
            send_mouse(types.MouseButtonRelease, center, right, no_button)
            assert not pick.isChecked() and status.currentMessage().strip() == "Rendering..."
            width.setValue(320)
            zoom.setCurrentText("100%")
            assert tb.wait_until(lambda: status.currentMessage().strip().startswith("Render finished in "), timeout=60)
            state = session.viewState()
            original_exposure = state.exposure()
            initial = preview._ready_pixels
            try:
                state.setExposure(original_exposure - 1)
                assert tb.wait_until(lambda: preview._ready_pixels not in (None, initial), timeout=30)
            finally:
                state.setExposure(original_exposure)
            save = preview.findChild(widgets.QToolButton, "renderManSaveImage")
            save_position = save.mapTo(preview, qt_core.QPoint())
            controls_position = aov.mapTo(preview, qt_core.QPoint())
            margins = preview.widget().layout().contentsMargins()
            assert (margins.left(), margins.right()) == (4, 4)
            surface_position = surface.mapTo(preview, qt_core.QPoint())
            assert not save.icon().isNull() and save_position.x() < surface_position.x()
            assert abs(save_position.y() - controls_position.y()) <= 2 and save_position.y() < surface_position.y()
            assert tb.wait_until(save.isEnabled)

            def choose_render_background(color):
                def choose(settings_dialog):
                    background_button = settings_dialog.findChild(widgets.QPushButton, "renderManRenderBackground")
                    with patch.object(widgets.QColorDialog, "getColor", return_value=color):
                        background_button.click()
                    assert background_button.text() == color.name()
                    return widgets.QDialog.DialogCode.Accepted
                return choose

            original_raw, original_display = preview._renderer.sample_pixel(0, 0)
            assert original_raw[3] < 0.01
            with patch.object(widgets.QDialog, "exec", choose_render_background(qt_gui.QColor(32, 180, 64))):
                settings_button.click()
            assert tb.wait_until(lambda: preview._renderer.sample_pixel(0, 0)[1] != original_display)
            changed_raw, changed_display = preview._renderer.sample_pixel(0, 0)
            assert all(abs(a - b) < 1e-5 for a, b in zip(original_raw, changed_raw))
            assert changed_display[1] > max(changed_display[0], changed_display[2])
            with patch.object(widgets.QDialog, "exec", choose_render_background(qt_gui.QColor(0, 0, 0))):
                settings_button.click()
            assert tb.wait_until(lambda: preview._renderer.sample_pixel(0, 0)[1] == original_display)

            def choose_output(caption):
                def choose(dialog):
                    combo = dialog.findChild(widgets.QComboBox, "renderManSaveOutput")
                    supported = preview._renderer.available_aovs()
                    assert [combo.itemData(index + 1) for index in range(len(supported))] == supported
                    assert combo.itemText(combo.count() - 2) == ""
                    separator = combo.model().index(combo.count() - 2, 0)
                    assert not (combo.model().flags(separator) & qt_core.Qt.ItemFlag.ItemIsEnabled)
                    assert combo.itemText(combo.count() - 1) == "Display image (8-bit)"
                    index = combo.findText(caption)
                    assert index >= 0
                    combo.setCurrentIndex(index)
                    return widgets.QDialog.DialogCode.Accepted
                return choose

            with TemporaryDirectory() as output:
                import OpenImageIO as oiio

                def exr_channels(path):
                    source = oiio.ImageInput.open(str(path))
                    assert source is not None, oiio.geterror()
                    try:
                        spec = source.spec()
                        assert (spec.width, spec.height) == (320, 360)
                        assert str(spec.format) == "float"
                        return set(spec.channelnames)
                    finally:
                        source.close()

                filename = Path(output) / "preview.exr"
                with patch.object(widgets.QDialog, "exec", choose_output("All AOVs (float)")):
                    with patch.object(widgets.QFileDialog, "getSaveFileName", return_value=(str(filename), "")):
                        save.click()
                channels = exr_channels(filename)
                assert {"R", "G", "B", "A", "depth", "normal.X", "normal.Y", "normal.Z"} <= channels
                for token in preview._renderer.available_aovs():
                    if token != "color":
                        assert any(name == token or name.startswith(token + ".") for name in channels)
                depth = Path(output) / "depth.exr"
                with patch.object(widgets.QDialog, "exec", choose_output("Depth (float)")):
                    with patch.object(widgets.QFileDialog, "getSaveFileName", return_value=(str(depth), "")):
                        save.click()
                assert exr_channels(depth) == {"depth"}
                display = Path(output) / "display.png"
                aspect.setCurrentText("2.39:1")
                assert image.aspect == 2.39
                with patch.object(widgets.QDialog, "exec", choose_output("Display image (8-bit)")):
                    with patch.object(widgets.QFileDialog, "getSaveFileName", return_value=(str(display), "")):
                        save.click()
                saved = qt_gui.QImage(str(display)).convertToFormat(qt_gui.QImage.Format.Format_RGB32)
                expected_image = image.pixmap().toImage().convertToFormat(qt_gui.QImage.Format.Format_RGB32)
                assert saved.size() == expected_image.size(), (saved.size(), expected_image.size())
                saved_bytes, expected_bytes = bytes(saved.constBits()), bytes(expected_image.constBits())
                difference = next((i for i, pair in enumerate(zip(saved_bytes, expected_bytes))
                                   if pair[0] != pair[1]), None)
                assert difference is None, (difference, saved_bytes[difference:difference + 8],
                                            expected_bytes[difference:difference + 8])
                aspect.setCurrentText("Auto")

            fixture = Usd.Stage.CreateInMemory()
            camera = UsdGeom.Camera.Define(fixture, "/IprPhysicalCamera")
            camera.AddTranslateOp().Set(Gf.Vec3d(0, 0, 6))
            settings = UsdRender.Settings.Define(fixture, "/IprSettings")
            settings.CreateResolutionAttr(Gf.Vec2i(128, 72))
            settings.CreateCameraRel().SetTargets([camera.GetPath()])
            light = UsdLux.RectLight.Define(fixture, "/IprHiddenLight")
            light.AddTranslateOp().Set(Gf.Vec3d(-3, 0, 3))
            UsdGeom.Mesh.Define(fixture, "/IprAttributeMesh").MakeInvisible()
            command = stageviz.command
            command.merge_stage(fixture)
            assert tb.wait_for_commands()
            command.select_paths(["/IprPhysicalCamera"])
            assert tb.wait_for_commands()
            dialog = runpy.run_path(str(script.with_name("prmanattribs.py")))["_stageviz_renderman_attributes"]
            schemas = dialog.findChild(widgets.QComboBox, "renderManSchema")
            assert tb.wait_until(lambda: schemas.findText("PxrCameraScreenWindowAPI") >= 0)
            assert schemas.findText("USD Camera") >= 0
            schemas.setCurrentText("PxrCameraScreenWindowAPI")
            dialog.findChild(widgets.QPushButton, "renderManApplySchema").click()
            assert tb.wait_for_commands()
            assert session.stage().GetPrimAtPath("/IprPhysicalCamera").HasAPI("PxrCameraScreenWindowAPI")
            command.undo()
            assert tb.wait_for_commands()
            assert not session.stage().GetPrimAtPath("/IprPhysicalCamera").HasAPI("PxrCameraScreenWindowAPI")
            context_test = runpy.run_path(str(Path(__file__).with_name("testcontextmenu.py")))["ContextMenuTest"]
            context_test(disposable=True).menu(["/IprPhysicalCamera"], "lookThroughCamera")
            command.select_paths(["/IprSettings"])
            assert tb.wait_for_commands()
            assert tb.wait_until(lambda: schemas.findText("PxrOptionsAPI") >= 0)
            table = dialog.findChild(widgets.QTableWidget, "renderManPropertiesTable")
            schemas.setCurrentText("PxrOptionsAPI")
            role = qt_core.Qt.ItemDataRole.UserRole

            def property_row(name):
                return next((row for row in range(table.rowCount()) if table.item(row, 0).data(role) == name), -1)

            row = property_row("ri:hider:maxsamples")
            assert row >= 0
            sample_count = session.stage().GetAttributeAtPath("/IprSettings.ri:hider:maxsamples")
            original_samples = sample_count.Get()
            with patch.object(widgets.QInputDialog, "getText", return_value=("16", True)):
                table.cellDoubleClicked.emit(row, 1)
            assert tb.wait_for_commands()
            assert sample_count.Get() == 16
            def choose_settings(settings_dialog):
                settings_dialog.findChild(widgets.QComboBox, "renderManSettingsSource").setCurrentText("/IprSettings")
                assert settings_dialog.findChild(widgets.QSpinBox, "renderManMaximumSamples").value() == 16
                settings_dialog.accept()
                return widgets.QDialog.DialogCode.Accepted

            with patch.object(widgets.QDialog, "exec", choose_settings):
                settings_button.click()
            assert tb.wait_until(lambda: (width.value(), height.value()) == (128, 72))
            assert aspect.isEnabled() and not width.isEnabled()
            assert tb.wait_until(lambda: status.currentMessage().strip().startswith("Render finished in "), timeout=60)
            frame = image.pixmap().toImage()
            assert (frame.width(), frame.height()) == (128, 72)
            # The UI only offers supported values. Author an external token to exercise live recovery.
            working_space = session.stage().GetAttributeAtPath("/IprSettings.renderingColorSpace")
            assert working_space.Set("stageviz_test_unsupported")
            assert tb.wait_until(lambda: "stageviz_test_unsupported" in status.currentMessage(), timeout=10)
            assert preview._timer.isActive() and not save.isEnabled()
            assert not image.pixmap() or image.pixmap().isNull()
            assert working_space.Clear()
            assert tb.wait_until(lambda: save.isEnabled()
                                 and status.currentMessage().strip().startswith("Render finished in "), timeout=60)
            horizontal = sum(frame.pixelColor(x, 36).red() > 50 for x in range(128))
            vertical = sum(frame.pixelColor(64, y).red() > 50 for y in range(72))
            assert vertical > 10 and abs(horizontal - vertical) < vertical * .15, (horizontal, vertical)
            original_frame = preview._ready_pixels
            assert tb.trigger_action("displayReturnToViewCamera")
            assert tb.wait_until(lambda: preview._ready_pixels not in (None, original_frame), timeout=60)
            command.undo()
            assert tb.wait_for_commands()
            assert sample_count.Get() == original_samples

            def edit_authored_samples(settings_dialog):
                samples = settings_dialog.findChild(widgets.QSpinBox, "renderManMaximumSamples")
                assert samples.isEnabled()
                samples.setValue(24)
                return widgets.QDialog.DialogCode.Accepted

            with patch.object(widgets.QDialog, "exec", edit_authored_samples):
                settings_button.click()
            assert tb.wait_for_commands() and sample_count.Get() == 24
            command.undo()
            assert tb.wait_for_commands() and sample_count.Get() == original_samples

            command.select_paths(["/IprHiddenLight"])
            assert tb.wait_for_commands()
            selected = dialog.findChild(widgets.QLabel, "renderManSelectedPrim")
            assert tb.wait_until(lambda: selected.text() == "/IprHiddenLight" and schemas.currentText() == "PxrAttributesAPI")
            visibility = "primvars:ri:attributes:visibility:camera"
            assert tb.wait_until(lambda: property_row(visibility) >= 0)
            row = property_row(visibility)
            with patch.object(widgets.QInputDialog, "getText", return_value=("false", True)):
                table.cellDoubleClicked.emit(row, 1)
            assert tb.wait_until(lambda: session.stage().GetAttributeAtPath(
                f"/IprHiddenLight.{visibility}") and session.stage().GetAttributeAtPath(
                    f"/IprHiddenLight.{visibility}").Get() is False)
            assert tb.wait_for_commands()
            attribute = session.stage().GetAttributeAtPath("/IprHiddenLight.primvars:ri:attributes:visibility:camera")
            assert attribute.Get() is False
            command.undo()
            assert tb.wait_for_commands()
            assert attribute.Get() is True
            command.undo()
            assert tb.wait_for_commands()
            assert not session.stage().GetPrimAtPath("/IprHiddenLight").HasAPI("PxrAttributesAPI")
            command.select_paths(["/IprAttributeMesh"])
            assert tb.wait_for_commands()
            assert tb.wait_until(lambda: selected.text() == "/IprAttributeMesh" and property_row(visibility) >= 0)
            dialog.close()
            assert tb.wait_until(lambda: status.currentMessage().strip().startswith("Render finished in "), timeout=60)
            zoom.setCurrentText("Fit")
            aspect.setCurrentText("2.39:1")
            preview.resize(780, 500)
            tb.snapshot_qt_state("RenderMan preview after choosing the installation")
            artifact_dir = os.environ.get("STAGEVIZ_TEST_SETTINGS_DIR")
            if artifact_dir:
                assert preview.grab().save(str(Path(artifact_dir) / "renderman-ipr.png"))
            pause.trigger()
            assert pause.isChecked() and not preview._timer.isActive()
        finally:
            preview.close()
        qt_core.QCoreApplication.sendPostedEvents(None, qt_core.QEvent.Type.DeferredDelete)
    with patch.object(widgets.QFileDialog, "getExistingDirectory") as browse:
        preview = runpy.run_path(str(script))["_stageviz_renderman_preview"]
        try:
            browse.assert_not_called()
            assert preview.isVisible()
        finally:
            preview.close()
    print("PASS: RenderMan IPR handles cancellation and configures the selected or existing installation")


def test_renderman_materialx(renderer_id):
    session = stageviz.session()
    assert session.newStage()
    fixture = Usd.Stage.CreateInMemory()
    sphere = UsdGeom.Sphere.Define(fixture, "/MaterialXSphere")
    material = UsdShade.Material.Define(fixture, "/BlueMaterial")
    surface = UsdShade.Shader.Define(fixture, "/BlueMaterial/Surface")
    surface.CreateIdAttr("ND_standard_surface_surfaceshader")
    surface.CreateInput("base", Sdf.ValueTypeNames.Float).Set(0.)
    surface.CreateInput("specular", Sdf.ValueTypeNames.Float).Set(0.)
    surface.CreateInput("emission", Sdf.ValueTypeNames.Float).Set(1.)
    pattern = UsdShade.Shader.Define(fixture, "/BlueMaterial/Multiply")
    pattern.CreateIdAttr("ND_multiply_color3")
    pattern.CreateInput("in1", Sdf.ValueTypeNames.Color3f).Set(Gf.Vec3f(0.03, 0.06, 0.8))
    pattern.CreateInput("in2", Sdf.ValueTypeNames.Color3f).Set(Gf.Vec3f(1.0))
    surface.CreateInput("emission_color", Sdf.ValueTypeNames.Color3f).ConnectToSource(
        pattern.CreateOutput("out", Sdf.ValueTypeNames.Color3f))
    material.CreateSurfaceOutput("mtlx").ConnectToSource(surface.CreateOutput("out", Sdf.ValueTypeNames.Token))
    stageviz.command.merge_stage(fixture)
    assert tb.wait_for_commands()
    state = session.viewState()
    state.camera().frame(((-1, -1, -1), (1, 1, 1)))
    original = state.colorView(), state.exposure(), state.gamma()
    renderer = stageviz.HydraRenderer(renderer_id)
    try:
        state.setColorView("Raw")
        state.setExposure(0)
        state.setGamma(1)
        center = 4 * (96 * 48 + 48)
        samples = []

        def converged(expect_blue):
            frame = renderer.render_frame(96, 96, True)
            if frame is None or not frame[3]:
                return False
            blue, green, red = frame[2][center:center + 3]
            samples.append((red, green, blue))
            return (blue > 150 and blue > 2 * max(red, green)) == expect_blue

        assert tb.wait_until(lambda: converged(False), timeout=60)
        stageviz.command.assign_material([str(sphere.GetPath())], str(material.GetPath()))
        assert tb.wait_for_commands()
        assert tb.wait_until(lambda: converged(True), timeout=45), samples[-5:]
    finally:
        renderer.close()
        state.setColorView(original[0])
        state.setExposure(original[1])
        state.setGamma(original[2])


def test_renderman_rendering_space(renderer_id, native_option_probe=True):
    session = stageviz.session()
    _, gui, _, _ = tb.qt()
    with ExitStack() as stack:
        directory = stack.enter_context(TemporaryDirectory(prefix="stageviz-prman-color-"))
        if os.name == "nt":
            runtime = Path(os.environ["RMANTREE"])
            for subdirectory in ("bin", "lib"):
                stack.enter_context(os.add_dll_directory(str(runtime / subdirectory)))
        texture_path = Path(directory) / "red.png"
        image = gui.QImage(4, 4, gui.QImage.Format.Format_RGB32)
        image.fill(gui.QColor(255, 0, 0))
        assert image.save(str(texture_path))
        stage_file = Path(directory) / "color.usda"
        fixture = Usd.Stage.CreateNew(str(stage_file))
        plane = UsdGeom.Mesh.Define(fixture, "/Plane")
        plane.CreatePointsAttr([(-1, -1, 0), (1, -1, 0), (1, 1, 0), (-1, 1, 0)])
        plane.CreateFaceVertexCountsAttr([4])
        plane.CreateFaceVertexIndicesAttr([0, 1, 2, 3])
        plane.CreateSubdivisionSchemeAttr(UsdGeom.Tokens.none)
        camera = UsdGeom.Camera.Define(fixture, "/Camera")
        camera.AddTranslateOp().Set((0, 0, 6))
        material = UsdShade.Material.Define(fixture, "/Material")
        surface = UsdShade.Shader.Define(fixture, "/Material/Surface")
        surface.CreateIdAttr("ND_standard_surface_surfaceshader")
        for name, value in (("base", 0), ("specular", 0), ("emission", 1)):
            surface.CreateInput(name, Sdf.ValueTypeNames.Float).Set(value)
        texture = UsdShade.Shader.Define(fixture, "/Material/Texture")
        texture.CreateIdAttr("ND_image_color3")
        filename = texture.CreateInput("file", Sdf.ValueTypeNames.Asset)
        filename.Set(Sdf.AssetPath(texture_path.as_posix()))
        filename.GetAttr().SetColorSpace("srgb_rec709_scene")
        surface.CreateInput("emission_color", Sdf.ValueTypeNames.Color3f).ConnectToSource(
            texture.CreateOutput("out", Sdf.ValueTypeNames.Color3f))
        material.CreateSurfaceOutput("mtlx").ConnectToSource(surface.CreateOutput("out", Sdf.ValueTypeNames.Token))
        UsdShade.MaterialBindingAPI.Apply(plane.GetPrim()).Bind(material)
        # Verify the option from inside RIS independently of MaterialX and OCIO.
        native_source = Path(directory) / "StagevizSceneSpace.osl"
        native_shader = native_source.with_suffix(".oso")
        native_source.write_text(
            'shader StagevizSceneSpace(output color resultRGB = 0) {\n'
            '    string value = "";\n'
            '    getattribute("global", "user:scenecolorspace", value);\n'
            '    if (value == "ACEScg") resultRGB = color(0, 1, 0);\n'
            '    else if (value == "Rec709") resultRGB = color(1, 0, 0);\n'
            '}\n', encoding="ascii")
        subprocess.run(
            [str(Path(os.environ["RMANTREE"]) / "bin" / ("oslc.exe" if os.name == "nt" else "oslc")),
             "-q", "-o", str(native_shader), str(native_source)],
            check=True, capture_output=True, timeout=30,
            creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
        native = UsdShade.Material.Define(fixture, "/Native")
        probe = UsdShade.Shader.Define(fixture, "/Native/Probe")
        probe.SetSourceAsset(Sdf.AssetPath(native_shader.as_posix()), "OSL")
        native_surface = UsdShade.Shader.Define(fixture, "/Native/Surface")
        native_surface.CreateIdAttr("PxrSurface")
        native_surface.CreateInput("diffuseGain", Sdf.ValueTypeNames.Float).Set(0)
        native_surface.CreateInput("glowGain", Sdf.ValueTypeNames.Float).Set(1)
        native_surface.CreateInput("glowColor", Sdf.ValueTypeNames.Color3f).ConnectToSource(
            probe.CreateOutput("resultRGB", Sdf.ValueTypeNames.Color3f))
        native.CreateSurfaceOutput("ri").ConnectToSource(
            native_surface.CreateOutput("bxdf", Sdf.ValueTypeNames.Token))
        for name, token in (("Rec709", "lin_rec709_scene"), ("ACEScg", "lin_ap1_scene"),
                            ("Unsupported", "lin_rec2020_scene")):
            config = UsdRender.Settings.Define(fixture, "/Render/" + name)
            config.CreateRenderingColorSpaceAttr(token)
            config.GetPrim().CreateAttribute("ri:hider:maxsamples", Sdf.ValueTypeNames.Int).Set(16)
        fixture.SetMetadata("renderSettingsPrimPath", "/Render/ACEScg")
        fixture.GetRootLayer().Save()
        del fixture
        assert session.load(str(stage_file)) and tb.wait_for_commands()
        state = session.viewState()
        state.camera().frame(((-1, -1, -1), (1, 1, 1)))
        state.setColorView("Un-tone-mapped")
        state.setExposure(0)
        state.setGamma(1)
        import OpenImageIO as oiio
        renderer = stageviz.HydraRenderer(renderer_id)
        try:
            def sample(path):
                def converged():
                    try:
                        frame = renderer.render_frame(64, 64, True, "color", "rgb", "/Camera", path, 4, 16)
                    except RuntimeError as error:
                        raise AssertionError(f"{renderer_id} could not render {path or 'the stage settings'}: {error}") from error
                    return frame is not None and frame[3]
                assert tb.wait_until(converged, timeout=90), (path, renderer.sample_pixel(32, 32))
                return renderer.sample_pixel(32, 32)

            def check_exports(stem, expected_primaries, expected_rgb):
                export = str(Path(directory) / f"{stem}.exr")
                aov_export = str(Path(directory) / f"{stem}-aovs.exr")
                renderer.save_linear_exr(export)
                renderer.save_aovs(aov_export, "color")
                for path in (export, aov_export):
                    exr = oiio.ImageBuf(path)
                    chromaticities = exr.spec().getattribute("chromaticities")
                    assert chromaticities and len(chromaticities) == len(expected_primaries) and all(
                        abs(a - b) < 0.0001 for a, b in zip(chromaticities, expected_primaries)
                    ), (path, chromaticities, expected_primaries)
                    assert all(abs(a - b) < 0.015 for a, b in zip(exr.getpixel(32, 32)[:3], expected_rgb)), path

            aces, aces_display = sample("")
            assert tb.trigger_action("renderingSpaceRec709") and tb.wait_for_commands()
            rec709, rec709_display = sample("")
            check_exports("rec709", (0.640, 0.330, 0.300, 0.600, 0.150, 0.060, 0.3127, 0.3290), (1, 0, 0))
            stageviz.command.undo()
            assert tb.wait_for_commands()
            back_to_aces, _ = sample("")
            expected_aces = Gf.ColorSpace("lin_ap1_scene").Convert(
                Gf.ColorSpace("lin_rec709_scene"), Gf.Vec3f(1, 0, 0)).GetRGB()
            print(renderer_id, "linear Beauty", tuple(rec709[:3]), tuple(aces[:3]))
            assert all(abs(a - b) < 0.015 for a, b in zip(aces[:3], expected_aces)), (aces, expected_aces)
            assert all(abs(a - b) < 0.015 for a, b in zip(back_to_aces[:3], expected_aces)), back_to_aces
            assert all(abs(a - b) < 0.015 for a, b in zip(rec709[:3], (1, 0, 0))), rec709
            assert all(abs(a - b) <= 3 for a, b in zip(aces_display, rec709_display)), (aces_display, rec709_display)
            check_exports("acescg", (0.713, 0.293, 0.165, 0.830, 0.128, 0.044, 0.32168, 0.33767), expected_aces)
            try:
                renderer.render_frame(64, 64, True, "color", "rgb", "", "/Render/Unsupported")
            except ValueError as error:
                assert "lin_rec2020_scene" in str(error)
            else:
                raise AssertionError("RenderMan accepted an unsupported working space")
            if native_option_probe:
                stageviz.command.assign_material(["/Plane"], "/Native")
                assert tb.wait_for_commands()
                native_rec709, _ = sample("/Render/Rec709")
                native_aces, _ = sample("/Render/ACEScg")
                assert native_rec709[0] > 0.9 and native_rec709[1] < 0.01, native_rec709
                assert native_aces[0] < 0.01 and native_aces[1] > 0.9, native_aces
        finally:
            renderer.close()
        assert session.newStage() and tb.wait_for_commands()


def test_renderman_xpu():
    script = Path(__file__).resolve().parents[2] / "support" / "prman" / "prmanipr.py"
    _, _, _, widgets = tb.qt()
    session = stageviz.session()
    assert session.newStage()
    stageviz.command.new_prim("/", "IprBackendSphere", "Sphere")
    assert tb.wait_for_commands()
    state = session.viewState()
    state.setDefaultDomeLightEnabled(True)
    state.camera().frame(((-1, -1, -1), (1, 1, 1)))
    preview = runpy.run_path(str(script))["_stageviz_renderman_preview"]
    assert preview is not None
    try:
        width = preview.findChild(widgets.QSpinBox, "renderManResolutionWidth")
        height = preview.findChild(widgets.QSpinBox, "renderManResolutionHeight")
        settings = preview.findChild(widgets.QPushButton, "renderManSettingsButton")
        status = preview.findChild(widgets.QStatusBar, "renderManPreviewStatus")
        image = preview.findChild(widgets.QLabel, "renderManPreviewImage")
        def verify_render(backend):
            def rendered():
                message = status.currentMessage().strip()
                assert not message.startswith("Error"), message
                return message.startswith("Render finished")

            assert tb.wait_until(rendered, timeout=240), (backend, status.currentMessage())
            pixels = image.pixmap().toImage()
            assert (pixels.width(), pixels.height()) == (96, 96)
            assert any(pixels.pixelColor(48, y).red() > 5 for y in range(96)), f"{backend} rendered black"
            def inspect_runtime(dialog):
                runtime = dialog.findChild(widgets.QPlainTextEdit, "renderManRuntimeDetails")
                assert f"Renderer: {backend}" in runtime.toPlainText()
                if backend == "XPU":
                    assert "HdPrmanXpuLoaderRendererPlugin" in runtime.toPlainText()
                return widgets.QDialog.DialogCode.Rejected

            with patch.object(widgets.QDialog, "exec", inspect_runtime):
                settings.click()
            print(f"PASS: {backend} finished in IPR at {pixels.width()}x{pixels.height()}")

        def select_backend(expected, target, max_samples=None):
            def edit(dialog):
                combo = dialog.findChild(widgets.QComboBox, "renderManSettingsBackend")
                assert combo.currentText() == expected
                assert combo.model().item(combo.findText(target)).isEnabled(), target
                combo.setCurrentText(target)
                if max_samples is not None:
                    dialog.findChild(widgets.QComboBox, "renderManSettingsSource").setCurrentIndex(0)
                    dialog.findChild(widgets.QSpinBox, "renderManMaximumSamples").setValue(max_samples)
                dialog.accept()
                return widgets.QDialog.DialogCode.Accepted

            with patch.object(widgets.QDialog, "exec", edit):
                settings.click()

        select_backend("RIS", "RIS", max_samples=16)
        width.setValue(96)
        height.setValue(96)
        verify_render("RIS")
        select_backend("RIS", "XPU")
        verify_render("XPU")
        artifact_dir = os.environ.get("STAGEVIZ_TEST_SETTINGS_DIR")
        if artifact_dir:
            assert preview.grab().save(str(Path(artifact_dir) / "renderman-xpu-ipr.png"))
        select_backend("XPU", "RIS")
        verify_render("RIS")
    finally:
        preview.close()


if globals().get("_HYDRA_AUTORUN", True):
    test_discovery()
    if os.environ.get("STAGEVIZ_TEST_PRMAN_XPU"):
        test_renderman_rendering_space("HdPrmanXpuLoaderRendererPlugin", native_option_probe=False)
        test_renderman_xpu()
    renderer_id = os.environ.get("STAGEVIZ_TEST_HYDRA_RENDERER")
    if renderer_id:
        if renderer_id in {"HdPrmanLoaderRendererPlugin", "HdPrmanRendererPlugin"} and os.environ.get("RMANTREE"):
            test_renderman_shelf(os.environ["RMANTREE"])
            test_renderman_materialx(renderer_id)
            test_renderman_rendering_space(renderer_id)
        test_preview(renderer_id)
    _TEST_RESULT = True
