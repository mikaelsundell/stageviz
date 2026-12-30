# SPDX-License-Identifier: BSD-3-Clause
"""OCIO import, view controls, remembered state and visible outline regression."""
import contextlib
import io
import json
import os
from pathlib import Path
import runpy
import sys
import tempfile

import stageviz
import PyOpenColorIO as OCIO
from pxr import Gf, Sdf, Usd, UsdGeom, UsdRender, UsdShade
from PySide6 import QtCore, QtGui, QtTest, QtWidgets, QtOpenGLWidgets

sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def test_new_stage_rendering_space(directory):
    session = stageviz.session()
    assert tb.trigger_action('fileNew') and tb.wait_for_commands()
    stage = session.stage()
    assert stage and not UsdRender.Settings.GetStageRenderSettings(stage)
    before = stage.GetRootLayer().ExportToString()
    assert '*' not in stageviz.application().window().windowTitle()
    try:
        stageviz.command.set_rendering_color_space('unsupported_space')
    except ValueError:
        pass
    else:
        raise AssertionError('The command must reject unsupported rendering spaces')
    assert stage.GetRootLayer().ExportToString() == before
    stageviz.command.set_rendering_color_space('lin_ap1_scene')
    assert tb.wait_for_commands()
    assert UsdRender.Settings.GetStageRenderSettings(stage).GetRenderingColorSpaceAttr().Get() == 'lin_ap1_scene'
    stageviz.command.undo()
    assert tb.wait_for_commands()
    assert stage.GetRootLayer().ExportToString() == before
    stageviz.command.redo()
    assert tb.wait_for_commands()
    assert UsdRender.Settings.GetStageRenderSettings(stage).GetRenderingColorSpaceAttr().Get() == 'lin_ap1_scene'
    saved_file = directory / 'acescg.usda'
    assert session.saveToFile(str(saved_file))
    reopened = Usd.Stage.Open(str(saved_file))
    assert UsdRender.Settings.GetStageRenderSettings(reopened).GetRenderingColorSpaceAttr().Get() == 'lin_ap1_scene'


def test_storm_rendering_space(directory):
    session = stageviz.session()
    state = session.viewState()
    original = state.colorView(), state.exposure(), state.gamma(), state.gridEnabled()
    state.setExposure(0)
    state.setGamma(1)
    state.setGridEnabled(False)
    emitted = Gf.Vec3f(0.75, 0.2, 0.05)
    viewer = tb.viewer()
    menu = viewer.findChild(QtWidgets.QMenu, 'displayRenderingSpace')
    display_pixels = {}

    def frame():
        viewport = viewer.findChild(QtOpenGLWidgets.QOpenGLWidget, 'imagingGLWidget')
        viewport.repaint()
        return viewport.grabFramebuffer()

    def center(image):
        color = image.pixelColor(image.width() // 2, image.height() // 2)
        return color.red(), color.green(), color.blue()

    def matches(left, right, tolerance):
        return max(abs(a - b) for a, b in zip(left, right)) <= tolerance

    try:
        fixture = directory / 'storm.usda'
        stage = Usd.Stage.CreateNew(str(fixture))
        cube = UsdGeom.Cube.Define(stage, '/Cube')
        settings = UsdRender.Settings.Define(stage, '/Render/Settings')
        settings.CreateRenderingColorSpaceAttr().Set('lin_rec709_scene')
        settings.CreateResolutionAttr().Set(Gf.Vec2i(1920, 1080))
        assert stage.SetMetadata('renderSettingsPrimPath', '/Render/Settings')
        material = UsdShade.Material.Define(stage, '/Material')
        shader = UsdShade.Shader.Define(stage, '/Material/Surface')
        shader.CreateIdAttr('UsdPreviewSurface')
        shader.CreateInput('diffuseColor', Sdf.ValueTypeNames.Color3f).Set(Gf.Vec3f(0))
        emissive = shader.CreateInput('emissiveColor', Sdf.ValueTypeNames.Color3f)
        emissive.Set(emitted)
        emissive.GetAttr().SetColorSpace('lin_rec709_scene')
        material.CreateSurfaceOutput().ConnectToSource(shader.CreateOutput('surface', Sdf.ValueTypeNames.Token))
        UsdShade.MaterialBindingAPI.Apply(cube.GetPrim()).Bind(material)
        stage.GetRootLayer().Save()
        del stage, cube, settings, material, shader, emissive
        assert session.load(str(fixture)) and tb.wait_for_commands()
        state.camera().frame(session.boundingBox())
        stage = session.stage()
        settings = UsdRender.Settings.GetStageRenderSettings(stage)
        before = stage.GetRootLayer().ExportToString()

        def verify(token, action, tagged=True):
            assert settings.GetRenderingColorSpaceAttr().Get() == token
            assert tuple(settings.GetResolutionAttr().Get()) == (1920, 1080)
            emissive = stage.GetAttributeAtPath('/Material/Surface.inputs:emissiveColor')
            assert emissive.Get() == emitted
            assert emissive.GetColorSpace() == ('lin_rec709_scene' if tagged else '')
            menu.aboutToShow.emit()
            assert tb.action_info(action)['checked']
            state.setColorView('Raw')
            expected_rgb = (Gf.ColorSpace(token).Convert(Gf.ColorSpace('lin_rec709_scene'), emitted).GetRGB()
                            if tagged else emitted)
            expected = tuple(round(value * 255) for value in expected_rgb)
            assert tb.wait_until(lambda: matches(center(frame()), expected, 3), timeout=15), (token, center(frame()), expected)
            state.setColorView('ACES 1.0 - SDR Video')
            display_pixels[token] = center(frame())
            assert viewer.grab().save(str(directory / ('storm-' + token + '-display.png')))

        verify('lin_rec709_scene', 'renderingSpaceRec709')
        assert tb.trigger_action('renderingSpaceAcescg') and tb.wait_for_commands()
        verify('lin_ap1_scene', 'renderingSpaceAcescg')
        stageviz.command.undo()
        assert tb.wait_for_commands()
        assert stage.GetRootLayer().ExportToString() == before
        verify('lin_rec709_scene', 'renderingSpaceRec709')
        stageviz.command.redo()
        assert tb.wait_for_commands()
        verify('lin_ap1_scene', 'renderingSpaceAcescg')
        assert matches(*display_pixels.values(), tolerance=3), display_pixels
        assert tb.trigger_action('renderingSpaceRec709') and tb.wait_for_commands()
        verify('lin_rec709_scene', 'renderingSpaceRec709')
        emissive = stage.GetAttributeAtPath('/Material/Surface.inputs:emissiveColor')
        assert emissive.ClearColorSpace()
        assert tb.trigger_action('renderingSpaceAcescg') and tb.wait_for_commands()
        verify('lin_ap1_scene', 'renderingSpaceAcescg', tagged=False)
        assert not matches(*display_pixels.values(), tolerance=3), display_pixels
        emissive.SetColorSpace('lin_rec709_scene')
        stageviz.command.select_paths(['/Cube'])
        assert tb.wait_for_commands()
        assert tb.trigger_action('displayIsolate') and tb.wait_for_commands()
        assert session.mask() == ['/Cube']
        verify('lin_ap1_scene', 'renderingSpaceAcescg')
        assert tb.trigger_action('renderingSpaceRec709') and tb.wait_for_commands()
        verify('lin_rec709_scene', 'renderingSpaceRec709')
        assert tb.trigger_action('displayIsolate') and tb.wait_for_commands()
        stageviz.command.set_rendering_color_space('lin_ap1_scene')
        assert tb.wait_for_commands()
        saved = directory / 'storm-acescg.usda'
        preserve = tb.action_info('filePreserveState')['checked']
        if preserve:
            assert tb.trigger_action('filePreserveState')
        try:
            assert session.saveToFile(str(saved))
        finally:
            if preserve:
                assert tb.trigger_action('filePreserveState')
        assert not saved.with_suffix(saved.suffix + '.session').exists()
        del stage, settings, emissive
        assert session.newStage(policy=stageviz.LoadAll) and tb.wait_for_commands()
        assert not UsdRender.Settings.GetStageRenderSettings(session.stage())
        assert session.load(str(saved)) and tb.wait_for_commands()
        state.camera().frame(session.boundingBox())
        stage = session.stage()
        settings = UsdRender.Settings.GetStageRenderSettings(stage)
        verify('lin_ap1_scene', 'renderingSpaceAcescg')
        print('PASS Storm working-space menu, framebuffer, display transform, undo/redo and USD reload')
    finally:
        state.setColorView(original[0])
        state.setExposure(original[1])
        state.setGamma(original[2])
        state.setGridEnabled(original[3])


def run(disposable=False):
    assert disposable, 'this suite replaces the stage; use a disposable process'
    directory = Path(tempfile.mkdtemp(prefix='stageviz-color-management-'))
    test_new_stage_rendering_space(directory)
    test_storm_rendering_space(directory)
    session = stageviz.session()
    state = session.viewState()
    original = (state.exposure(), state.gamma(), state.colorView(), state.backgroundColor())
    selection_color = stageviz.ui().color(stageviz.UI.ColorRole.Selection)
    fixture = directory / 'color.usda'
    stage = Usd.Stage.CreateNew(str(fixture))
    UsdGeom.Cube.Define(stage, '/Cube')
    camera = UsdGeom.Camera.Define(stage, '/ExposureCamera')
    camera.AddTranslateOp().Set((0, 0, 8))
    camera.CreateExposureIsoAttr(25)
    render_settings = stage.DefinePrim('/ACEScgRender', 'RenderSettings')
    render_settings.CreateAttribute('renderingColorSpace', Sdf.ValueTypeNames.Token).Set('lin_ap1_scene')
    stage.GetRootLayer().Save()
    stage = None
    assert session.load(str(fixture))
    assert tb.wait_for_commands()
    state.setGridEnabled(False)
    state.setSceneStatsEnabled(False)
    stageviz.command.select_paths(['/Cube'])
    assert tb.wait_for_commands()
    viewer = tb.viewer()
    state.camera().frame(session.boundingBox())
    assert tb.wait_until(lambda: any(w.objectName() == 'imagingGLWidget' and w.isVisible()
                                    for w in QtWidgets.QApplication.allWidgets()))
    viewport = lambda: next(w for w in QtWidgets.QApplication.allWidgets()
                           if w.objectName() == 'imagingGLWidget' and w.isVisible())
    stageviz.ui().setColor(stageviz.UI.ColorRole.Selection, 255, 0, 255)
    assert OCIO.GetVersion()
    config = OCIO.Config.CreateFromBuiltinConfig('studio-config-v2.2.0_aces-v1.3_ocio-v2.4')
    assert state.colorViews() == list(config.getViews('sRGB - Display'))
    menu = viewer.findChild(QtWidgets.QMenu, 'menuRender')
    assert menu.title() == 'Render'
    menu_names = [a.menu().objectName() for a in viewer.menuBar().actions() if a.menu()]
    material_index = menu_names.index('menuMaterial')
    assert menu_names[material_index:material_index + 3] == ['menuMaterial', 'menuRender', 'menuView']
    assert [None if a.isSeparator() else a.text() for a in menu.actions()] == [
        'Rendering space', None, 'Exposure', 'Gamma', None, 'View transform']
    rendering_space = menu.findChild(QtWidgets.QMenu, 'displayRenderingSpace')
    assert rendering_space.isEnabled()
    assert [action.text() for action in rendering_space.actions()] == ['Linear Rec.709', 'ACEScg']
    display = viewer.findChild(QtWidgets.QMenu, 'menuDisplay')
    draw = display.findChild(QtWidgets.QMenu, 'displayRender')
    assert [action.text() for action in draw.actions()] == ['Wireframe', 'Shaded']
    entries = [None if action.isSeparator() else action.text() for action in display.actions()]
    assert entries[:7] == ['Isolate', None, 'Draw', None, 'Camera', None, 'Complexity']
    assert not tb.action_info('displayUseCameraExposure')['enabled']
    assert state.cameraPath() == '' and not state.cameraSettingsEnabled()
    exposure = viewer.findChild(QtWidgets.QMenu, 'displayExposure')
    gamma = viewer.findChild(QtWidgets.QMenu, 'displayGamma')
    assert [None if a.isSeparator() else a.text() for a in exposure.actions()] == [
        'EV +3', 'EV +2', 'EV +1', None, 'EV 0', None, 'EV -1', 'EV -2', 'EV -3', None,
        'Increase', 'Decrease', None, 'Use camera settings']
    assert exposure.actions()[-1].isCheckable()
    assert [None if a.isSeparator() else a.text() for a in gamma.actions()] == [
        '2.0', '1.5', '1.2', None, '1.0', None, '0.8', '0.6', '0.5', None, 'Increase', 'Decrease']

    def checked(menu):
        return [round(a.data(), 5) for a in menu.actions() if a.data() is not None and a.isChecked()]

    def choose(menu, value):
        next(a for a in menu.actions() if a.data() is not None and abs(a.data()-value)<1e-5).trigger()
        assert checked(menu) == [value]
    views = viewer.findChild(QtWidgets.QMenu, 'displayColorView')
    assert [a.text() for a in views.actions()] == state.colorViews()

    def image(label):
        viewport().repaint()
        assert tb.wait_until(lambda: viewport().isValid())
        result = viewport().grabFramebuffer()
        assert not result.isNull()
        assert viewer.grab().save(str(directory / (label + '.png')))
        rgba = result.convertToFormat(result.Format.Format_RGBA8888)
        data = bytes(rgba.constBits())
        assert sum(r > 220 and g < 70 and b > 220 for r,g,b in
                   zip(data[0::4], data[1::4], data[2::4])) > 8, 'selection color survives view changes'
        return data

    try:
        renderer = stageviz.HydraRenderer('HdStormRendererPlugin')
        try:
            renderer.render_frame(64, 64, False, 'color', 'rgb', '', '/ACEScgRender')
        except ValueError as error:
            assert 'lin_ap1_scene' in str(error) and 'Linear Rec.709' in str(error)
        else:
            raise AssertionError('The IPR must report an unsupported rendering space')
        finally:
            renderer.close()
        state.setExposure(0)
        state.setGamma(1)
        picked_rgb = (128, 64, 192)
        state.setBackgroundColor(tuple(value / 255 for value in picked_rgb))
        stored_rgb = tuple(round(value * 255) for value in state.backgroundColor()[:3])
        assert stored_rgb == picked_rgb

        def corner_rgb():
            tb.process_events(100)
            frame = viewport().grabFramebuffer()
            return frame.pixelColor(10, 10).getRgb()[:3]

        chip = viewer.findChild(QtWidgets.QToolButton, 'backgroundColor')

        def chip_rgb():
            color = QtGui.QColor(chip.styleSheet().split(':', 1)[-1].strip().rstrip(';'))
            return color.getRgb()[:3] if color.isValid() else None

        def check_background(expected):
            rgb = corner_rgb()
            assert all(abs(a - b) <= 2 for a, b in zip(rgb, expected)), (rgb, expected)
            assert tb.wait_until(lambda: chip_rgb() == expected), (chip_rgb(), expected)

        state.setColorView('Raw')
        check_background((55, 13, 134))
        picker_colors = []

        def dismiss_picker():
            picker = QtWidgets.QApplication.activeModalWidget()
            if isinstance(picker, QtWidgets.QColorDialog):
                picker_colors.append(picker.currentColor().getRgb()[:3])
                picker.reject()

        app = QtWidgets.QApplication.instance()
        native_dialogs = QtCore.Qt.ApplicationAttribute.AA_DontUseNativeDialogs
        original_dialog_setting = app.testAttribute(native_dialogs)
        timer = QtCore.QTimer()
        timer.timeout.connect(dismiss_picker)
        try:
            app.setAttribute(native_dialogs, True)
            timer.start(30)
            QtTest.QTest.mouseClick(chip, QtCore.Qt.MouseButton.LeftButton)
        finally:
            timer.stop()
            app.setAttribute(native_dialogs, original_dialog_setting)
        assert picker_colors == [picked_rgb], picker_colors

        state.setGamma(2)
        check_background((118, 58, 185))
        state.setGamma(1)
        state.setColorView('Un-tone-mapped')
        check_background(picked_rgb)
        state.setColorView('ACES 1.0 - SDR Video')
        check_background((97, 33, 165))
        state.setExposure(1)
        check_background((154, 63, 211))
        assert viewer.grab().save(str(directory / 'background-chip.png'))
        assert tuple(round(value * 255) for value in state.backgroundColor()[:3]) == picked_rgb
        state.setExposure(0)
        state.setColorView('Un-tone-mapped')
        state.setBackgroundColor(original[3])
        assert checked(exposure) == [0] and checked(gamma) == [1]
        widget = viewport()
        widget.setFocus()
        keys = QtCore.Qt.Key
        modifiers = QtCore.Qt.KeyboardModifier
        for key, modifier, ev, gamma_value in (
                (keys.Key_Plus, modifiers.NoModifier, 1, 1.0),
                (keys.Key_Minus, modifiers.NoModifier, 0, 1.0),
                (keys.Key_Equal, modifiers.NoModifier, 1, 1.0),
                (keys.Key_Plus, modifiers.ShiftModifier, 1, 1.2),
                (keys.Key_Minus, modifiers.ShiftModifier, 1, 1.0),
                (keys.Key_Underscore, modifiers.ShiftModifier, 1, 0.8),
                (keys.Key_Equal, modifiers.ShiftModifier, 1, 1.0)):
            QtTest.QTest.keyClick(widget, key, modifier)
            assert checked(exposure) == [ev] and checked(gamma) == [gamma_value], (key, modifier, ev, gamma_value)
        for preset in [3, 2, 1, 0, -1, -2, -3, -3, 0]:
            choose(exposure, preset)
            assert state.exposure() == preset
        for preset in [2, 1.5, 1.2, 1, .8, .6, .5, .5, 1]:
            choose(gamma, preset)
            assert abs(state.gamma()-preset)<1e-5
        state.setExposure(1.25)
        state.setGamma(1.1)
        assert checked(exposure) == [] and checked(gamma) == []
        choose(exposure, 0)
        choose(gamma, 1)
        normal = image('srgb')
        choose(exposure, 2)
        assert state.exposure() == 2
        brighter = image('exposure')
        assert normal != brighter
        state.setExposure(0)
        choose(gamma, 2)
        assert state.gamma() == 2
        assert image('gamma') != normal
        state.setGamma(1)
        for view in state.colorViews():
            next(a for a in views.actions() if a.data() == view).trigger()
            assert state.colorView() == view
            image('view-' + str(state.colorViews().index(view)))
            assert next(a for a in views.actions() if a.data() == view).isChecked()
        trace = os.environ.get('STAGEVIZ_PERF_LOG')
        def program_count():
            if not trace:
                return None
            return sum(json.loads(line).get('phase') == 'color_management.program.create'
                       for line in Path(trace).read_text().splitlines() if line)
        compiled = program_count()
        for view in state.colorViews():
            state.setColorView(view)
            state.setExposure(0.5)
            state.setGamma(1.1)
            image('cached-' + str(state.colorViews().index(view)))
        assert program_count() == compiled, 'revisiting views or changing exposure/gamma recompiled OCIO'
        for getter, setter in [(state.exposure, state.setExposure), (state.gamma, state.setGamma)]:
            before = getter()
            for value in [float('nan'), float('inf'), -float('inf')]:
                try:
                    setter(value)
                except ValueError:
                    pass
                else:
                    raise AssertionError('nonfinite adjustment accepted')
            assert getter() == before
        try:
            state.setColorView('not-a-view')
        except ValueError:
            pass
        else:
            raise AssertionError('unsupported view accepted')
        state.setExposure(1.25)
        state.setGamma(1.2)
        state.setColorView('ACES 1.0 - SDR Video')
        saved = directory / 'remembered.json'
        assert session.saveState(str(saved))
        state.setExposure(0)
        state.setGamma(1)
        state.setColorView('Raw')
        assert session.loadState(str(saved))
        assert abs(state.exposure()-1.25)<1e-5 and abs(state.gamma()-1.2)<1e-5
        assert state.colorView() == 'ACES 1.0 - SDR Video'
        assert checked(exposure) == [] and checked(gamma) == [1.2]
        assert session.paths() == ['/Cube']
        with contextlib.redirect_stdout(io.StringIO()):
            snapshot = tb.snapshot_qt_state('color-management')
        (directory / 'qt.json').write_text(json.dumps(snapshot, indent=2))
        for label, submenu in [('exposure-menu', exposure), ('gamma-menu', gamma)]:
            submenu.popup(viewer.mapToGlobal(QtCore.QPoint(250, 120)))
            assert tb.wait_until(lambda: submenu.isVisible())
            assert submenu.grab().save(str(directory / (label + '.png')))
            submenu.hide()
        context_test = runpy.run_path(str(Path(__file__).with_name('testcontextmenu.py')))['ContextMenuTest']
        context_test(disposable=True).menu(['/ExposureCamera'], 'lookThroughCamera')
        assert state.cameraPath() == '/ExposureCamera'
        stageviz.command.select_paths(['/Cube'])
        assert tb.wait_for_commands()
        camera = UsdGeom.Camera.Get(session.stage(), '/ExposureCamera')
        stageviz.command.set_attribute_value('/ExposureCamera.fStop', 4.0)
        assert tb.wait_for_commands()
        assert camera.GetFStopAttr().Get() == 4.0 and camera.GetExposureFStopAttr().Get() == 1.0
        stageviz.command.undo()
        assert tb.wait_for_commands()
        assert camera.GetFStopAttr().Get() == 0.0 and camera.GetExposureFStopAttr().Get() == 1.0
        state.setColorView('Raw')
        state.setGamma(1)
        state.setExposure(-2)
        display_only = image('display-exposure-minus-two')
        display_only_chip = chip_rgb()
        state.setExposure(0)
        usd_before_exposure = session.stage().GetRootLayer().ExportToString()
        assert image('without-camera-exposure') != display_only
        assert tb.trigger_action('displayUseCameraExposure')
        assert state.cameraSettingsEnabled()
        assert tb.action_info('displayUseCameraExposure')['checked']
        assert image('with-camera-exposure') == display_only
        assert chip_rgb() == display_only_chip
        assert session.stage().GetRootLayer().ExportToString() == usd_before_exposure
        stageviz.command.set_attribute_value('/ExposureCamera.exposure:iso', 100.0)
        assert tb.wait_for_commands()
        assert camera.ComputeLinearExposureScale() == 1.0
        neutral = image('neutral-camera-exposure')
        assert tb.trigger_action('displayUseCameraExposure')
        assert not state.cameraSettingsEnabled()
        assert image('neutral-camera-exposure-off') == neutral
        assert tb.trigger_action('displayUseCameraExposure')
        stageviz.command.undo()
        assert tb.wait_for_commands()
        assert camera.ComputeLinearExposureScale() == 0.25
        assert image('camera-exposure-after-undo') == display_only
        state.setCameraSettingsEnabled(False)
        assert tb.trigger_action('displayReturnToViewCamera')
        assert not tb.action_info('displayUseCameraExposure')['enabled']
        print('PASS testcolormanagement: OCIO import, controls, views, outlines and remembered state')
        print('Color management evidence: ' + str(directory))
    finally:
        state.setExposure(original[0])
        state.setGamma(original[1])
        state.setColorView(original[2])
        state.setBackgroundColor(original[3])
        stageviz.ui().setColor(stageviz.UI.ColorRole.Selection, *selection_color)
