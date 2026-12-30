# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Call run(disposable=True) in a disposable viewer to check close-stage stats."""

from pathlib import Path
import runpy
import stageviz
from pxr import Usd, UsdGeom, UsdShade

_base = runpy.run_path(str(Path(__file__).with_name("testviewport.py")),
                      init_globals={"_VIEWPORT_AUTORUN": False})
tb = _base["tb"]


def run(disposable=False):
    assert disposable, "this check requires a disposable viewer"
    # View changes must not turn this close-stage rendering check into a
    # Save State prompt; testpreservestate covers that workflow separately.
    if tb.action_info("filePreserveState")["checked"]:
        assert tb.trigger_action("filePreserveState")
    assert not tb.action_info("filePreserveState")["checked"]
    helper = _base["ViewportTest"](disposable=True)
    session = stageviz.session()
    if session.isLoaded():
        assert tb.trigger_action("fileClose")
    state = session.viewState()
    state.setGridEnabled(False)
    state.setPerformanceStatsEnabled(False)
    state.setSceneStatsEnabled(True)
    state.setCameraNameEnabled(True)
    state.setCameraFilmbackLensEnabled(True)
    state.setCameraExposureEnabled(True)
    state.setCameraSettingsEnabled(False)
    assert abs(state.camera().letterboxOpacity() - 140 / 255) < 1e-8
    tb.process_events(150)

    menu_items = (("hudSceneStats", "Stage statistics"), ("hudPerformanceStats", "GPU performance"),
                  ("hudRenderingSpace", "Rendering space"), ("hudViewTransform", "View transform"),
                  ("hudCameraAxis", "Camera axis"), ("hudCameraName", "Camera name"),
                  ("hudCameraInfo", "Camera settings"))
    for action, text in menu_items:
        info = tb.action_info(action)
        assert info["text"] == text and info["checkable"]

    def stats_image():
        image = helper.viewport().grab().toImage()
        ratio = image.devicePixelRatio()
        return image.copy(0, 0, round(210 * ratio), round(155 * ratio))

    def camera_image():
        image = helper.viewport().grab().toImage()
        width, height = image.width(), image.height()
        return image.copy(width // 4, height - 90, width // 2, 90)

    empty = stats_image()
    assert tb.trigger_action("hudSceneStats")
    camera_label = camera_image()
    assert tb.trigger_action("hudCameraName")
    assert not state.cameraNameEnabled() and not state.sceneStatsEnabled()
    assert tb.wait_until(lambda: camera_image() != camera_label), "Camera name hides independently of Stage statistics"
    state.setCameraNameEnabled(True)
    assert tb.action_info("hudCameraName")["checked"]
    assert tb.wait_until(lambda: camera_image() == camera_label)
    assert tb.trigger_action("hudSceneStats")
    path = helper.directory / "scene_stats.usda"
    fixture = Usd.Stage.CreateNew(str(path))
    UsdGeom.Cube.Define(fixture, "/Cube")
    UsdShade.Material.Define(fixture, "/Looks/Paint1")
    UsdShade.Material.Define(fixture, "/Looks/Paint2")
    UsdGeom.SetStageMetersPerUnit(fixture, 0.001)
    fixture.SetTimeCodesPerSecond(48)
    fixture.SetFramesPerSecond(24)
    camera = UsdGeom.Camera.Define(fixture, "/HudCamera")
    camera.CreateHorizontalApertureAttr(36)
    camera.CreateVerticalApertureAttr(24)
    camera.CreateFocalLengthAttr(500)
    camera.CreateFStopAttr(2.8)
    camera.CreateShutterCloseAttr(0.5)
    camera.CreateExposureTimeAttr(1 / 48)
    camera.CreateExposureFStopAttr(5)
    camera.CreateExposureIsoAttr(800)
    camera.CreateExposureAttr(-1)
    camera.CreateExposureResponsivityAttr(1.25)
    camera.CreateFocusDistanceAttr(600)
    fixture.GetRootLayer().Save()
    assert session.loadFromFile(str(path))
    tb.process_events(150)
    core, gui, _, widgets = tb.qt()
    viewer = stageviz.application().window()
    hud = viewer.findChild(widgets.QMenu, "menu_3")
    assert [None if action.isSeparator() else action.text() for action in hud.actions()] == [
        "Stage statistics", "GPU performance", None, "Rendering space", "View transform", None, "Camera axis",
        "Camera name", "Camera settings"]
    state.setSceneStatsEnabled(False)
    state.setRenderingSpaceVisible(False)
    state.setViewTransformVisible(False)

    def color_image():
        image = helper.viewport().grab().toImage()
        return image.copy(image.width() // 4, 0, image.width() // 2, round(65 * image.devicePixelRatio()))

    tb.process_events(100)
    color_hidden = color_image()
    assert tb.trigger_action("hudRenderingSpace") and state.renderingSpaceVisible()
    assert tb.wait_until(lambda: color_image() != color_hidden)
    rendering_space_only = color_image()
    assert tb.trigger_action("hudViewTransform") and state.viewTransformVisible()
    assert tb.wait_until(lambda: color_image() != rendering_space_only)
    state.setViewTransformVisible(False)
    assert tb.wait_until(lambda: color_image() == rendering_space_only)
    state.setRenderingSpaceVisible(False)
    assert tb.wait_until(lambda: color_image() == color_hidden)
    state.setSceneStatsEnabled(True)
    for menu_name in ("editSelectAllMenu", "editSelectInvertMenu"):
        menu = viewer.findChild(widgets.QMenu, menu_name)
        menu.aboutToShow.emit()
        entries = [None if action.isSeparator() else action.text() for action in menu.actions()]
        assert entries[:3] == ["All", None, "Geometry"] and entries[-2:] == [None, "Untyped"]
        assert "Camera" in entries[3:-2] and "Cube" in entries[3:-2] and None not in entries[3:-2]
    areas = core.Qt.DockWidgetArea
    for action, object_name in (("materialEditor", "materialDialog"), ("viewPython", "pythonDialog"),
                                ("viewProgress", "progressDialog")):
        dock = viewer.findChild(widgets.QDockWidget, object_name)
        assert dock and dock.widget()
        assert tb.trigger_action(action) and dock.isVisible()
        for side in (areas.LeftDockWidgetArea, areas.RightDockWidgetArea):
            viewer.addDockWidget(side, dock)
            dock.setFloating(False)
            assert dock.isVisible() and viewer.dockWidgetArea(dock) == side
            tb.process_events(40)
            close = dock.findChild(widgets.QAbstractButton, "qt_dockwidget_closebutton")
            undock = dock.findChild(widgets.QAbstractButton, "qt_dockwidget_floatbutton")
            assert close.isVisible() and undock.isVisible()
            assert abs(close.geometry().center().y() - undock.geometry().center().y()) <= 1
            assert abs(close.geometry().center().y() - dock.widget().y() / 2) <= 2
            for button, role in ((close, stageviz.UI.IconRole.Close), (undock, stageviz.UI.IconRole.Undock)):
                expected = gui.QIcon(stageviz.ui().iconPath(role)).pixmap(16, 16)
                assert not expected.isNull()
                assert button.icon().pixmap(16, 16).toImage() == expected.toImage(), button.objectName()
        assert tb.trigger_action(action) and not dock.isVisible()
    assert tb.trigger_action("viewConsole")
    console = next(widget for widget in widgets.QApplication.topLevelWidgets()
                   if widget.windowTitle() == "Console" and widget.isVisible())
    assert isinstance(console, widgets.QDialog)
    console.close()
    assert stats_image() != empty, "loaded stage displays populated counts"
    helper.snapshot("stats_loaded")
    loaded = stats_image()
    session.selection().updatePaths(['/Looks/Paint1'])
    tb.process_events(150)
    assert stats_image() != loaded, "selected material updates the statistics overlay"
    helper.snapshot("stats_material_selected")
    session.selection().clear()
    tb.process_events(150)
    assert stats_image() == loaded, "clearing selection restores total-only counts"

    viewport = helper.viewport()
    x = viewport.width() // 2
    def camera_tooltip(matches):
        for offset in range(10, 70, 5):
            point = core.QPoint(x, viewport.height() - offset)
            event = gui.QHelpEvent(core.QEvent.Type.ToolTip, point, viewport.mapToGlobal(point))
            core.QCoreApplication.sendEvent(viewport, event)
            text = widgets.QToolTip.text().replace(",", ".")
            if matches(text):
                widgets.QToolTip.hideText()
                return text
        raise AssertionError(f"Unexpected camera tooltip: {widgets.QToolTip.text()!r}")

    assert not tb.action_info("hudCameraInfo")["enabled"]
    camera_tooltip(lambda text: text == "Default")
    helper.snapshot("view_camera_name_hud")
    context_test = runpy.run_path(str(Path(__file__).with_name("testcontextmenu.py")))["ContextMenuTest"]
    context_test(disposable=True).menu(["/HudCamera"], "lookThroughCamera")
    assert tb.action_info("hudCameraInfo")["enabled"]
    dimmed_tooltip = camera_tooltip(lambda text: text.startswith("/HudCamera\n") and "ISO 800" in text)
    helper.snapshot("camera_exposure_dimmed")
    assert tb.trigger_action("displayUseCameraExposure")
    helper.snapshot("camera_optics_hud")
    tooltip = camera_tooltip(lambda text: text.startswith("/HudCamera\n") and "ISO 800" in text)
    assert tooltip == dimmed_tooltip
    _, optics, exposure = tooltip.splitlines()
    expected_optics = ["3.6 × 2.4 mm", "50 mm", "f/2.8", "90°", "f 0.60 m"]
    expected_exposure = ["f/5", "1/48 s", "ISO 800", "-1 EV", "Sensor ×1.25"]
    assert [value.strip() for value in optics.split("·")] == expected_optics, tooltip
    assert [value.strip() for value in exposure.split("·")] == expected_exposure, tooltip
    stageviz.command.set_attribute_value("/HudCamera.exposure:time", 0.5)
    assert tb.wait_for_commands()
    camera_tooltip(lambda text: "1/2 s" in text and "90°" in text)
    stageviz.command.undo()
    assert tb.wait_for_commands()
    camera_tooltip(lambda text: "1/48 s" in text)
    stageviz.command.set_attribute_value("/HudCamera.exposure:responsivity", 2.5)
    assert tb.wait_for_commands()
    camera_tooltip(lambda text: "Sensor ×2.5" in text)
    stageviz.command.undo()
    assert tb.wait_for_commands()
    camera_tooltip(lambda text: "Sensor ×1.25" in text)
    assert session.saveToFile(str(path))
    assert tb.trigger_action("hudCameraInfo")
    assert not state.cameraFilmbackLensEnabled() and not state.cameraExposureEnabled()
    assert state.cameraSettingsEnabled()
    camera_tooltip(lambda text: text == "/HudCamera")
    assert tb.trigger_action("hudCameraName")
    assert tb.trigger_action("hudCameraInfo")
    assert state.cameraFilmbackLensEnabled() and state.cameraExposureEnabled()
    assert not state.cameraNameEnabled() and tb.action_info("hudCameraInfo")["checked"]
    details_only = camera_tooltip(lambda text: "50 mm" in text and "ISO 800" in text and "/HudCamera" not in text)
    assert len(details_only.splitlines()) == 2
    state.setCameraExposureEnabled(False)
    assert tb.action_info("hudCameraInfo")["checked"] and state.cameraSettingsEnabled()
    camera_tooltip(lambda text: "50 mm" in text and "ISO 800" not in text)
    state.setCameraExposureEnabled(True)
    camera_tooltip(lambda text: "ISO 800" in text)
    state.setCameraNameEnabled(True)
    assert tb.trigger_action("displayUseCameraExposure")
    assert not state.cameraSettingsEnabled() and state.cameraExposureEnabled()
    camera_tooltip(lambda text: "50 mm" in text and "ISO 800" in text)
    assert tb.trigger_action("displayUseCameraExposure")
    camera_tooltip(lambda text: "ISO 800" in text)
    assert tb.trigger_action("displayReturnToViewCamera")
    tb.process_events(40)
    info = tb.action_info("hudCameraInfo")
    assert not info["enabled"] and info["checked"]
    assert tb.action_info("displayReturnToViewCamera")["text"] == "Default"
    camera_tooltip(lambda text: text == "Default")

    assert tb.trigger_action("fileClose")
    tb.process_events(150)
    assert not session.isLoaded()
    assert not list(session.paths())
    assert stats_image() == empty, "File > Close restores empty scene statistics"
    helper.snapshot("stats_closed")

    assert session.loadFromFile(str(path))
    tb.process_events(100)
    state.setSceneStatsEnabled(False)
    assert tb.trigger_action("fileClose")
    assert not session.isLoaded()
    state.setSceneStatsEnabled(True)
    tb.process_events(150)
    assert stats_image() == empty, "hidden stats also reset when the stage closes"
    print("PASS close-stage stats, File menu, hidden stats, and Qt image comparison")
    print("Artifacts:", helper.directory)
    return True
