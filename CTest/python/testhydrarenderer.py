# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Hydra preview API and optional native renderer integration."""

import os
import runpy
import sys
from pathlib import Path
from unittest.mock import patch
import stageviz
from pxr import Gf, UsdGeom

if globals().get("__file__"):
    sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def test_discovery():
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
    if plugins:
        renderer = stageviz.HydraRenderer(plugins[0]["id"])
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

    def frame(previous=None, fit_resolution=False):
        samples = []

        def converged():
            try:
                result = renderer.render_frame(320, 240, fit_resolution)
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
    qt_core, _, _, widgets = tb.qt()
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
            width.setValue(320)
            assert surface.widget().size() == qt_core.QSize(320, 360)
            assert preview.findChild(widgets.QStatusBar, "renderManPreviewStatus")
            tb.snapshot_qt_state("RenderMan preview after choosing the installation")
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


test_discovery()
renderer_id = os.environ.get("STAGEVIZ_TEST_HYDRA_RENDERER")
if renderer_id:
    if renderer_id in {"HdPrmanLoaderRendererPlugin", "HdPrmanRendererPlugin"} and os.environ.get("RMANTREE"):
        test_renderman_shelf(os.environ["RMANTREE"])
    test_preview(renderer_id)
_TEST_RESULT = True
