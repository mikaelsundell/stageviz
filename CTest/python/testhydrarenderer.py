# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Hydra preview API and optional native renderer integration."""

import os
import runpy
import sys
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
    assert set(runtime) == {"configuration", "runtime", "qt_version", "usd_version"}
    assert runtime["configuration"] and runtime["runtime"] and runtime["qt_version"]
    assert len(runtime["usd_version"]) == 3 and all(type(part) is int for part in runtime["usd_version"])
    session = stageviz.session()
    filename = session.filename()
    paths = list(session.paths())
    stage = session.stage()
    text = stage.GetRootLayer().ExportToString() if stage else None
    tb.snapshot_qt_state("before Hydra metadata discovery")
    plugins = stageviz.HydraRenderer.available_renderers()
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
        try:
            renderer.render_frame(0, 64)
        except ValueError:
            pass
        else:
            raise AssertionError("invalid render dimensions must be rejected")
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

    def frame(previous=None, fit_resolution=False, aov="color", channel="rgb"):
        samples = []

        def converged():
            try:
                result = renderer.render_frame(320, 240, fit_resolution, aov, channel)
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
        artifact_dir = os.environ.get("STAGEVIZ_TEST_SETTINGS_DIR")
        if artifact_dir:
            assert tb.viewer().grab().save(str(Path(artifact_dir) / "stageviz-viewport.png"))
    finally:
        renderer.close()
        for setter, original, _ in lighting:
            setter(original)
    print("PASS: Hydra preview follows the active camera and undoable geometry and light edits")


def test_renderman_shelf(renderman_root):
    script = Path(__file__).resolve().parents[2] / "support" / "prman" / "prman_ipr.py"
    qt_core, qt_gui, qt_test, widgets = tb.qt()
    session = stageviz.session()
    assert session.newStage()
    stageviz.command.new_prim("/", "IprShelfSphere", "Sphere")
    assert tb.wait_for_commands()
    session.viewState().camera().frame(((-1, -1, -1), (1, 1, 1)))
    with patch.dict(os.environ, {"RMANTREE": ""}):
        with patch.object(widgets.QFileDialog, "getExistingDirectory", return_value="") as browse:
            cancelled = runpy.run_path(str(script))
            assert cancelled["_stageviz_renderman_preview"] is None
            browse.assert_called_once()
        with patch.object(widgets.QFileDialog, "getExistingDirectory", return_value=renderman_root) as browse:
            tool = runpy.run_path(str(script))
            browse.assert_called_once()
        preview = tool["_stageviz_renderman_preview"]
        try:
            assert Path(os.environ["RMANTREE"]) == Path(renderman_root).resolve()
            assert preview.isVisible()
            surface = preview.findChild(widgets.QScrollArea, "renderManPreviewSurface")
            width = preview.findChild(widgets.QSpinBox, "renderManResolutionWidth")
            height = preview.findChild(widgets.QSpinBox, "renderManResolutionHeight")
            zoom = preview.findChild(widgets.QComboBox, "renderManPreviewZoom")
            aov = preview.findChild(widgets.QComboBox, "renderManPreviewAov")
            channel = preview.findChild(widgets.QComboBox, "renderManPreviewChannel")
            runtime = preview.findChild(widgets.QToolButton, "renderManPreviewBuild")
            assert runtime.text() == "Runtime"
            assert "border: none" in preview.findChild(widgets.QStatusBar, "renderManPreviewStatus").styleSheet()
            assert renderman_root.casefold().replace("\\", "/") in runtime.toolTip().casefold().replace("\\", "/")
            with patch.object(widgets.QMessageBox, "information") as show_details:
                runtime.click()
                show_details.assert_called_once_with(preview, "RenderMan Runtime", runtime.toolTip())
            assert tb.wait_until(lambda: aov.findData("depth") >= 0 and channel.findData("a") >= 0)
            aov.setCurrentIndex(aov.findData("depth"))
            assert tb.wait_until(lambda: channel.currentData() == "value")
            aov.setCurrentIndex(aov.findData("color"))
            assert tb.wait_until(lambda: channel.findData("a") >= 0)
            assert zoom.currentText() == "100%" and zoom.x() < width.x()
            assert surface.widget().size() == qt_core.QSize(640, 360)
            zoom.setCurrentText("50%")
            assert surface.widget().size() == qt_core.QSize(320, 180)
            assert (width.value(), height.value()) == (640, 360)
            zoom.setCurrentText("Fit")
            preview.resize(400, 290)
            expected = qt_core.QSize(640, 360).scaled(
                surface.viewport().size(), qt_core.Qt.AspectRatioMode.KeepAspectRatio
            )
            assert surface.widget().size() == expected
            zoom.setCurrentText("100%")
            assert surface.widget().size() == qt_core.QSize(640, 360)
            image = surface.widget()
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
            assert (image.mapToGlobal(qt_core.QPoint(400, 225)) - pointer).manhattanLength() <= 2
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
            assert (image.mapTo(viewport, region_center) - viewport.rect().center()).manhattanLength() <= 3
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
            assert surface.widget().size() == qt_core.QSize(320, 360)
            status = preview.findChild(widgets.QStatusBar, "renderManPreviewStatus")
            assert tb.wait_until(lambda: status.currentMessage().strip().startswith("Render finished in "), timeout=60)
            state = session.viewState()
            original_exposure = state.exposure()
            initial = preview._ready_pixels
            try:
                state.setExposure(original_exposure - 1)
                assert tb.wait_until(lambda: preview._ready_pixels not in (None, initial), timeout=30)
            finally:
                state.setExposure(original_exposure)
            save = preview.findChild(widgets.QPushButton, "renderManSaveExr")
            assert save.text() == "Save EXR"
            assert tb.wait_until(save.isEnabled)
            with TemporaryDirectory() as output:
                filename = Path(output) / "preview.exr"
                with patch.object(widgets.QFileDialog, "getSaveFileName", return_value=(str(filename), "")):
                    save.click()
                assert filename.read_bytes()[:4] == b"\x76\x2f\x31\x01"

            fixture = Usd.Stage.CreateInMemory()
            camera = UsdGeom.Camera.Define(fixture, "/IprPhysicalCamera")
            camera.AddTranslateOp().Set(Gf.Vec3d(0, 0, 6))
            settings = UsdRender.Settings.Define(fixture, "/IprSettings")
            settings.CreateResolutionAttr(Gf.Vec2i(128, 72))
            settings.CreateCameraRel().SetTargets([camera.GetPath()])
            light = UsdLux.RectLight.Define(fixture, "/IprHiddenLight")
            light.AddTranslateOp().Set(Gf.Vec3d(-3, 0, 3))
            command = stageviz.command
            command.merge_stage(fixture)
            assert tb.wait_for_commands()
            command.select_paths(["/IprPhysicalCamera"])
            assert tb.wait_for_commands()
            preview.findChild(widgets.QPushButton, "renderManPropertiesButton").click()
            dialog = preview.findChild(widgets.QDialog, "renderManProperties")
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
            dialog.findChild(widgets.QPushButton, "renderManUseCamera").click()
            assert preview._camera_path == "/IprPhysicalCamera"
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
            dialog.findChild(widgets.QPushButton, "renderManUseSettings").click()
            assert tb.wait_until(lambda: (width.value(), height.value()) == (128, 72))
            assert tb.wait_until(lambda: status.currentMessage().strip().startswith("Render finished in "), timeout=60)
            frame = surface.widget().pixmap().toImage()
            assert (frame.width(), frame.height()) == (128, 72)
            horizontal = sum(frame.pixelColor(x, 36).red() > 50 for x in range(128))
            vertical = sum(frame.pixelColor(64, y).red() > 50 for y in range(72))
            assert vertical > 10 and abs(horizontal - vertical) < vertical * .15, (horizontal, vertical)
            command.undo()
            assert tb.wait_for_commands()
            assert sample_count.Get() == original_samples
            command.select_paths(["/IprHiddenLight"])
            assert tb.wait_for_commands()
            selected = dialog.findChild(widgets.QLabel, "renderManSelectedPrim")
            assert tb.wait_until(lambda: selected.text() == "/IprHiddenLight" and schemas.currentText() == "PxrAttributesAPI")
            dialog.findChild(widgets.QPushButton, "renderManApplySchema").click()
            assert tb.wait_for_commands()
            assert session.stage().GetPrimAtPath("/IprHiddenLight").HasAPI("PxrAttributesAPI")
            visibility = "primvars:ri:attributes:visibility:camera"
            assert tb.wait_until(lambda: property_row(visibility) >= 0)
            row = property_row(visibility)
            with patch.object(widgets.QInputDialog, "getText", return_value=("false", True)):
                table.cellDoubleClicked.emit(row, 1)
            assert tb.wait_for_commands()
            attribute = session.stage().GetAttributeAtPath("/IprHiddenLight.primvars:ri:attributes:visibility:camera")
            assert attribute.Get() is False
            command.undo()
            assert tb.wait_for_commands()
            assert attribute.Get() is True
            dialog.close()
            assert tb.wait_until(lambda: status.currentMessage().strip().startswith("Render finished in "), timeout=60)
            zoom.setCurrentText("Fit")
            preview.resize(780, 500)
            tb.snapshot_qt_state("RenderMan preview after choosing the installation")
            artifact_dir = os.environ.get("STAGEVIZ_TEST_SETTINGS_DIR")
            if artifact_dir:
                assert preview.grab().save(str(Path(artifact_dir) / "renderman-ipr.png"))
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


test_discovery()
renderer_id = os.environ.get("STAGEVIZ_TEST_HYDRA_RENDERER")
if renderer_id:
    if renderer_id in {"HdPrmanLoaderRendererPlugin", "HdPrmanRendererPlugin"} and os.environ.get("RMANTREE"):
        test_renderman_shelf(os.environ["RMANTREE"])
        test_renderman_materialx(renderer_id)
    test_preview(renderer_id)
_TEST_RESULT = True
