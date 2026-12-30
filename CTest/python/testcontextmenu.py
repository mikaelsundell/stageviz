# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell
"""Grouped prim menus, native relationship provenance and undoable clearing."""
from pathlib import Path
import json
import runpy
import traceback

import stageviz
from pxr import Gf, Sdf, Usd, UsdGeom, UsdShade

_base = runpy.run_path(str(Path(__file__).with_name('testviewport.py')),
                      init_globals={'_VIEWPORT_AUTORUN': False})
tb = _base['tb']


class ContextMenuTest(_base['ViewportTest']):
    child = '/World/Group/Cube'

    def setup(self):
        assert self.disposable
        self.original_filename = stageviz.session().filename()
        self.original_selection = list(stageviz.session().paths())
        base = Usd.Stage.CreateNew(str(self.directory / 'base.usda'))
        red = UsdShade.Material.Define(base, '/Looks/Red')
        blue = UsdShade.Material.Define(base, '/Looks/Blue')
        UsdShade.Material.Define(base, '/Looks/Green')
        group = UsdGeom.Xform.Define(base, '/World/Group').GetPrim()
        cube = UsdGeom.Cube.Define(base, self.child).GetPrim()
        UsdGeom.Cube.Define(base, '/World/Group/Sibling')
        UsdShade.MaterialBindingAPI.Apply(group).Bind(red, UsdShade.Tokens.strongerThanDescendants)
        UsdShade.MaterialBindingAPI.Apply(cube).Bind(blue)
        cube.CreateRelationship('link').SetTargets(['/WeakTarget'])
        UsdGeom.Xform.Define(base, '/WeakTarget')
        UsdGeom.Xform.Define(base, '/LocalTarget')
        inherited = UsdGeom.Xform.Define(base, '/World/Inherited').GetPrim()
        UsdShade.MaterialBindingAPI.Apply(inherited).Bind(red)
        UsdGeom.Cube.Define(base, '/World/Inherited/Cube')
        source = UsdGeom.Xform.Define(base, '/Library/Source').GetPrim()
        UsdGeom.Cube.Define(base, '/Library/Source/Cube')
        UsdShade.MaterialBindingAPI.Apply(source).Bind(red)
        instance = UsdGeom.Xform.Define(base, '/World/Instance').GetPrim()
        instance.GetReferences().AddInternalReference('/Library/Source')
        instance.SetInstanceable(True)
        base.GetRootLayer().Save()
        base = None
        self.fixture = self.directory / 'scene.usda'
        layer = Sdf.Layer.CreateNew(str(self.fixture))
        layer.subLayerPaths = [str(self.directory / 'base.usda')]
        fixture = Usd.Stage.Open(layer)
        child = fixture.OverridePrim(self.child)
        child.GetRelationship('link').SetTargets(['/LocalTarget'])
        child.GetRelationship('link').SetDocumentation('Preserve local relationship metadata')
        child.CreateAttribute('customNote', Sdf.ValueTypeNames.String, custom=True).Set('keep')
        layer.Save()
        del fixture, child, layer
        assert stageviz.session().load(str(self.fixture)) and tb.wait_for_commands()
        self.command(stageviz.command.select_paths, [self.child])
        self.snapshot('context_loaded')

    def command(self, function, *args):
        function(*args)
        assert tb.wait_for_commands()

    def menu(self, selected, action_name=None, target='outliner'):
        QtCore, QtGui, QtTest, QtWidgets = tb.qt()
        self.command(stageviz.command.select_paths, selected)
        tree = next(w for w in tb.all_widgets() if w.objectName() == 'outlinerTree' and w.isVisible())
        tree.expandToDepth(5)
        iterator = QtWidgets.QTreeWidgetItemIterator(tree)
        while iterator.value() and iterator.value().data(0, QtCore.Qt.ItemDataRole.UserRole + 1) != selected[0]:
            iterator += 1
        assert iterator.value() is not None
        tree.scrollToItem(iterator.value())
        widget = tree.viewport() if target == 'outliner' else self.viewport()
        point = tree.visualItemRect(iterator.value()).center() if target == 'outliner' else widget.rect().center()
        captured, errors, keep, triggered = [], [], [], []

        def close():
            for w in QtWidgets.QApplication.topLevelWidgets():
                if isinstance(w, QtWidgets.QMenu) and w.isVisible():
                    w.close()

        def snapshot(menu):
            actions = menu.actions()
            keep.extend([menu, *actions])
            rows = []
            for action in actions:
                row = {'text': action.text(), 'name': action.objectName(),
                       'enabled': action.isEnabled(), 'separator': action.isSeparator()}
                child = action.menu()
                if child is not None:
                    row['name'] = child.objectName() or row['name']
                    keep.append(child)
                    row['children'] = snapshot(child)
                rows.append(row)
            return rows

        def inspect():
            try:
                root = QtWidgets.QApplication.activePopupWidget()
                assert isinstance(root, QtWidgets.QMenu) and root.objectName() == 'primContextMenu'
                captured.append(snapshot(root))
                suffix = 'editable' if stageviz.session().stage().GetEditTarget().GetLayer().permissionToEdit else 'locked'
                assert root.grab().save(str(self.directory / ('menu-main-' + suffix + '.png')))
                if action_name is None:
                    close()
                    return
                def find_route(menu, trail):
                    for action in menu.actions():
                        route = trail + [(menu, action)]
                        if action.objectName() == action_name:
                            return route
                        child = action.menu()
                        if child:
                            keep.append(child)
                            result = find_route(child, route)
                            if result:
                                return result
                    return None
                route = find_route(root, [])
                assert route, 'Missing action ' + action_name
                def open_route(index):
                    try:
                        menu, action = route[index]
                        assert action.isEnabled(), action_name
                        menu.setActiveAction(action)
                        if index == len(route) - 1:
                            action.triggered.connect(lambda: triggered.append(action_name))
                            assert menu.grab().save(str(self.directory / (action_name + '.png')))
                            QtTest.QTest.keyClick(menu, QtCore.Qt.Key.Key_Return)
                            return
                        child = action.menu()
                        child.popup(menu.mapToGlobal(menu.actionGeometry(action).topRight()))
                        QtCore.QTimer.singleShot(50, lambda: open_route(index + 1))
                    except Exception:
                        errors.append(traceback.format_exc())
                        close()
                open_route(0)
            except Exception:
                errors.append(traceback.format_exc())
                close()
        watchdog = QtCore.QTimer(widget)
        watchdog.setSingleShot(True)
        watchdog.timeout.connect(close)
        watchdog.start(5000)
        QtCore.QTimer.singleShot(50, inspect)
        event = QtGui.QContextMenuEvent(QtGui.QContextMenuEvent.Reason.Mouse, point, widget.mapToGlobal(point))
        QtWidgets.QApplication.sendEvent(widget, event)
        watchdog.stop()
        watchdog.deleteLater()
        assert captured and not errors, errors
        assert action_name is None or triggered == [action_name], ('context action was not triggered', action_name, triggered)
        assert tb.wait_for_commands()
        self.snapshot('context_' + str(len(list(self.directory.glob('context_*.json')))))
        (self.directory / 'menu.json').write_text(json.dumps(captured[0], indent=2))
        return captured[0]

    @staticmethod
    def find(rows, name):
        for row in rows:
            if row['name'] == name:
                return row
            found = ContextMenuTest.find(row.get('children', []), name)
            if found:
                return found
        return None

    def structure(self):
        rows = self.menu([self.child])
        labels = [r['text'] for r in rows if not r['separator']]
        assert labels == ['Frame', 'Isolate', 'Convert to mesh', 'Visibility', 'Transform', 'Relationships',
                          'Opinions', 'Composition', 'Copy', 'Group', 'Duplicate', 'Delete'], labels
        assert self.find(rows,'overrideInCurrentLayer') is None
        visibility = self.find(rows, 'visibilityMenu')['children']
        assert ['separator' if r['separator'] else r['text'] for r in visibility] == [
            'Show', 'Selected', 'Hierarchy', 'separator', 'Hide', 'Selected', 'Hierarchy']
        assert not visibility[0]['enabled'] and not visibility[4]['enabled']
        opinions = self.find(rows, 'clearOpinionsMenu')['children']
        assert [r['text'] for r in opinions if not r['separator']] == ['Clear', 'All', 'Other']
        assert not opinions[0]['enabled'] and opinions[-2]['separator']
        material = self.find(rows, 'materialBindingMenu')['children']
        assert any(r['text'] == 'Ancestor override: /World/Group' and not r['enabled'] for r in material)
        assert any(r['text'] == 'Layer: base.usda' for r in material)
        assert not self.find(rows, 'materialBindingClear')['enabled']
        assert self.find(rows, 'materialBindingSource')['enabled']
        inherited = self.menu(['/World/Inherited/Cube'])
        assert any(r['text'] == 'Inherited from /World/Inherited' for r in self.find(inherited, 'materialBindingMenu')['children'])
        proxy = self.menu(['/World/Instance/Cube'], target='viewport')
        assert any(r['text'] == 'Instance owner: /World/Instance' for r in self.find(proxy, 'materialBindingMenu')['children'])
        assert self.find(proxy, 'instanceSelectRoots')['enabled']
        multi = self.menu([self.child, '/World/Inherited/Cube'])
        assert any(r['text'] == 'Multiple owners (2)' for r in self.find(multi, 'materialBindingMenu')['children'])

    def actions(self):
        camera = stageviz.session().viewState().camera()
        camera.resetView()
        assert camera.isIdentity()
        self.menu([self.child], 'frame')
        assert not camera.isIdentity()
        self.menu([self.child], 'materialBindingSource')
        assert list(stageviz.session().paths()) == ['/Looks/Red']
        self.menu([self.child], 'materialBindingOwner')
        assert list(stageviz.session().paths()) == ['/World/Group'], list(stageviz.session().paths())
        self.menu([self.child], 'visibilityHideSelected')
        stage = stageviz.session().stage()
        assert UsdGeom.Imageable(stage.GetPrimAtPath(self.child)).ComputeVisibility() == 'invisible'
        self.command(stageviz.command.undo)
        assert UsdGeom.Imageable(stage.GetPrimAtPath(self.child)).ComputeVisibility() == 'inherited'
        layer = stage.GetRootLayer()
        original = layer.ExportToString()
        self.menu([self.child], 'relationshipClear_link')
        assert stage.GetPrimAtPath(self.child).GetRelationship('link').GetTargets() == [Sdf.Path('/WeakTarget')]
        assert not layer.GetRelationshipAtPath(self.child + '.link')
        self.command(stageviz.command.undo)
        assert layer.ExportToString() == original
        self.command(stageviz.command.redo)
        assert stage.GetPrimAtPath(self.child).GetRelationship('link').GetTargets() == [Sdf.Path('/WeakTarget')]
        self.command(stageviz.command.undo)
        assert layer.ExportToString() == original
        subject = '/World/Inherited/Cube'
        self.command(stageviz.command.assign_material, [subject], '/Looks/Blue', 'preview')
        self.command(stageviz.command.assign_material, [subject], '/Looks/Green', 'full')
        rows = self.menu([subject])
        bindings = UsdShade.MaterialBindingAPI(stage.GetPrimAtPath(subject))
        for purpose, target in (('preview', '/Looks/Blue'), ('full', '/Looks/Green')):
            assert str(bindings.ComputeBoundMaterial(purpose)[0].GetPath()) == target
            purpose_menu = self.find(rows, 'materialBindingMenu_' + purpose)['children']
            names = [entry['text'] for entry in purpose_menu]
            assert target in names and '/Looks/Red' not in names and 'Includes all-purpose fallback' not in names
        self.menu([subject], 'materialBindingSource_preview')
        assert list(stageviz.session().paths()) == ['/Looks/Blue']
        self.menu([subject], 'materialBindingSource_full')
        assert list(stageviz.session().paths()) == ['/Looks/Green']
        layer.SetPermissionToEdit(False)
        try:
            rows = self.menu([self.child])
            assert not self.find(rows, 'clearOpinionsMenu')['enabled']
            assert not self.find(rows, 'materialBindingClear')['enabled']
            assert not self.find(rows, 'transformMenu')['enabled']
            assert not self.find(rows, 'visibilityMenu')['enabled']
            assert not self.find(rows, 'relationshipClear_link')['enabled']
            assert self.find(rows, 'materialBindingSource')['enabled']
        finally:
            layer.SetPermissionToEdit(True)
        print('CONTEXT_CHECKPOINT', json.dumps({'selection':list(stageviz.session().paths()),
              'targets':[str(p) for p in stage.GetPrimAtPath(self.child).GetRelationship('link').GetTargets()]}))

    def cameras(self):
        assert stageviz.IconCamera == stageviz.UI.IconRole.Camera
        session = stageviz.session()
        state = session.viewState()
        view_camera = state.viewCamera()
        assert state.camera().fov() == view_camera.fov()
        assert type(state.currentCamera()) is type(view_camera.camera())
        stage = session.stage()
        layer = stage.GetRootLayer()
        core, gui, qt_test, widgets = tb.qt()
        create = tb.viewer().findChild(widgets.QMenu, 'menuCreate')
        assert create.actions()[-1].objectName() == 'createCamera'
        assert [action.text() for action in create.actions() if 'camera' in action.text().lower()] == ['Camera']
        display_camera = tb.viewer().findChild(widgets.QMenu, 'displayCameraView')
        return_action, divider = display_camera.actions()[:2]
        assert return_action.text() == 'Default' and divider.isSeparator()
        assert display_camera.actions()[-2].isSeparator()
        aspect = tb.viewer().findChild(widgets.QMenu, 'displayCameraAspect')
        assert aspect.title() == 'Aspect ratio'
        assert [action.text() if not action.isSeparator() else '-' for action in aspect.actions()] == [
            'Auto', '-', '1:1', '4:3', '16:9', '9:16', '2.39:1', '-', 'Letterbox']
        self.command(stageviz.command.set_stage_up, stageviz.StageUpY)
        UsdGeom.SetStageMetersPerUnit(stage, 0.001)
        stage.SetTimeCodesPerSecond(48)
        stage.SetFramesPerSecond(24)
        view_camera.setAxisRoll(30)
        self.command(stageviz.command.select_paths, ['/World'])
        assert tb.trigger_action('createCamera') and tb.wait_for_commands()
        camera_path = list(session.paths())[0]
        camera = UsdGeom.Camera.Get(stage, camera_path)
        assert camera.GetPrim().GetName() == 'Camera'
        assert camera and camera.GetProjectionAttr().Get() == 'perspective'
        assert abs(camera.GetHorizontalApertureAttr().Get() - 360) < 1e-4
        assert abs(camera.GetVerticalApertureAttr().Get() - 240) < 1e-4
        assert abs(camera.GetFocalLengthAttr().Get() - 500) < 1e-4
        assert camera.GetFStopAttr().HasAuthoredValueOpinion()
        assert camera.GetFStopAttr().Get() == 0.0
        assert camera.GetExposureFStopAttr().Get() == 1.0
        assert camera.GetExposureTimeAttr().Get() == 1.0
        assert camera.GetShutterOpenAttr().Get() == -0.5
        assert camera.GetShutterCloseAttr().Get() == 0.5
        clipping = camera.GetClippingRangeAttr().Get()
        assert abs(clipping[0] - view_camera.nearClipping()) < 1e-6
        assert abs(clipping[1] - view_camera.farClipping()) < 1e-3
        matrix = camera.ComputeLocalToWorldTransform(Usd.TimeCode(0))
        assert matrix == Gf.Matrix4d(1), 'a Y-up camera uses identity even from a rotated view'
        stage.SetFramesPerSecond(30)
        assert tb.trigger_action('createCamera') and tb.wait_for_commands()
        other_path = list(session.paths())[0]
        assert other_path != camera_path
        assert UsdGeom.Camera.Get(stage, other_path).GetProjectionAttr().Get() == 'perspective'
        self.command(stageviz.command.undo)
        assert not stage.GetPrimAtPath(other_path)
        self.command(stageviz.command.redo)
        other_camera = UsdGeom.Camera.Get(stage, other_path)
        assert other_camera.GetFStopAttr().Get() == 0.0
        assert other_camera.GetExposureFStopAttr().Get() == 1.0
        assert other_camera.GetExposureTimeAttr().Get() == 1.0
        assert abs(other_camera.GetShutterCloseAttr().Get() - 0.4) < 1e-8
        assert abs(other_camera.GetShutterOpenAttr().Get() + 0.4) < 1e-8
        stage.SetFramesPerSecond(24)

        original = layer.ExportToString()
        assert not tb.action_info('displayReturnToViewCamera')['enabled']
        rows = self.menu([camera_path], 'lookThroughCamera')
        assert [row['text'] if not row['separator'] else '-' for row in rows[:5]] == [
            'Frame', 'Isolate', '-', 'Look through', '-']
        assert tb.action_info('displayReturnToViewCamera')['enabled']
        assert state.cameraPath() == camera_path
        assert type(state.currentCamera()) is type(view_camera.camera())
        assert layer.ExportToString() == original
        assert tb.trigger_action('displayCameraAspectWide')
        assert tb.action_info('displayCameraAspectWide')['checked']
        assert view_camera.aspectRatioLocked()
        assert abs(view_camera.aspectRatio() - 16 / 9) < 1e-8
        self.snapshot('scene_camera_widescreen')
        assert tb.trigger_action('displayCameraLetterbox')
        assert not tb.action_info('displayCameraLetterbox')['checked']
        assert not view_camera.letterboxEnabled()
        view_camera.setLetterboxEnabled(True)
        assert tb.action_info('displayCameraLetterbox')['checked']
        view_camera.setAspectRatio(4 / 3)
        assert tb.action_info('displayCameraAspectClassic')['checked']
        assert tb.trigger_action('displayCameraAspectAutomatic')
        assert not view_camera.aspectRatioLocked()
        assert layer.ExportToString() == original, 'output framing does not alter the USD camera'
        self.snapshot('scene_camera_active')
        self.command(stageviz.command.select_paths, [self.child])
        assert tb.action_info('displayReturnToViewCamera')['enabled']
        before_transform = camera.ComputeLocalToWorldTransform(Usd.TimeCode(0))
        assert tb.trigger_action('displayCameraTop') and tb.wait_for_commands()
        camera = UsdGeom.Camera.Get(stage, camera_path)
        assert camera.GetProjectionAttr().Get() == 'orthographic'
        assert camera.ComputeLocalToWorldTransform(Usd.TimeCode(0)) != before_transform
        assert layer.ExportToString() != original
        self.command(stageviz.command.undo)
        assert layer.ExportToString() == original
        self.command(stageviz.command.redo)
        assert camera.GetProjectionAttr().Get() == 'orthographic'
        self.command(stageviz.command.undo)
        viewport = self.viewport()
        center = viewport.rect().center()
        button = core.Qt.MouseButton.MiddleButton
        qt_test.QTest.mousePress(viewport, button, pos=center)
        try:
            qt_test.QTest.mouseMove(viewport, center + core.QPoint(25, 10), 30)
            qt_test.QTest.mouseMove(viewport, center + core.QPoint(55, 20), 30)
            assert layer.ExportToString() == original, 'camera drag preview authors on release'
        finally:
            qt_test.QTest.mouseRelease(viewport, button, pos=center + core.QPoint(55, 20))
        assert tb.wait_for_commands()
        assert layer.ExportToString() != original, 'camera pan moves the scene camera'
        assert camera.ComputeLocalToWorldTransform(Usd.TimeCode(0)) != before_transform
        self.command(stageviz.command.undo)
        assert layer.ExportToString() == original, 'one undo restores the entire camera gesture'
        focus_distance = camera.GetFocusDistanceAttr().Get()
        self.command(stageviz.command.select_paths, [self.child])
        assert tb.trigger_action('displayFrameSelected') and tb.wait_for_commands()
        before_dolly = camera.ComputeLocalToWorldTransform(Usd.TimeCode(0)).ExtractTranslation()

        def dolly(previous):
            event = gui.QWheelEvent(
                core.QPointF(center), core.QPointF(viewport.mapToGlobal(center)), core.QPoint(),
                core.QPoint(0, 120), core.Qt.MouseButton.NoButton, core.Qt.KeyboardModifier.NoModifier,
                core.Qt.ScrollPhase.NoScrollPhase, False)
            core.QCoreApplication.sendEvent(viewport, event)
            def position():
                return camera.ComputeLocalToWorldTransform(Usd.TimeCode(0)).ExtractTranslation()
            assert tb.wait_until(lambda: position() != previous)
            assert tb.wait_for_commands()
            return position()

        first_dolly = dolly(before_dolly)
        second_dolly = dolly(first_dolly)
        assert ((second_dolly - first_dolly) - (first_dolly - before_dolly) * .88).GetLength() < 1e-8
        assert camera.GetFocusDistanceAttr().Get() == focus_distance
        self.command(stageviz.command.undo)
        self.command(stageviz.command.undo)
        self.command(stageviz.command.undo)
        assert layer.ExportToString() == original
        assert tb.trigger_action('displayReturnToViewCamera')
        assert not tb.action_info('displayReturnToViewCamera')['enabled']
        assert layer.ExportToString() == original
        self.snapshot('view_camera_active')
        self.menu([camera_path], 'lookThroughCamera')
        self.command(stageviz.command.delete_paths, [camera_path])
        assert not stage.GetPrimAtPath(camera_path)
        assert not tb.action_info('displayReturnToViewCamera')['enabled']
        self.command(stageviz.command.set_stage_up, stageviz.StageUpZ)
        view_camera.setCameraView(stageviz.CameraViewTop)
        assert tb.trigger_action('createCamera') and tb.wait_for_commands()
        top_camera = UsdGeom.Camera.Get(stage, list(session.paths())[0])
        matrix = top_camera.ComputeLocalToWorldTransform(Usd.TimeCode(0))
        assert matrix.ExtractTranslation() == Gf.Vec3d(0)
        assert (matrix.TransformDir(Gf.Vec3d(0, 1, 0)) - Gf.Vec3d(0, 0, 1)).GetLength() < 1e-8
        assert (matrix.TransformDir(Gf.Vec3d(0, 0, -1)) - Gf.Vec3d(0, 1, 0)).GetLength() < 1e-8
        try:
            self.sampled_scene_camera()
            self.focus_scene_camera()
            self.orthographic_scene_camera()
        finally:
            assert session.load(str(self.fixture)) and tb.wait_for_commands()

    def sampled_scene_camera(self):
        session = stageviz.session()
        assert session.newStage()
        fixture = Usd.Stage.CreateInMemory()
        path = '/SampledCamera'
        camera = UsdGeom.Camera.Define(fixture, path)
        offset = camera.AddTransformOp(opSuffix='stagevizCamera')
        for time, distance in ((1, 4), (2, 6), (3, 8)):
            assert offset.Set(Gf.Matrix4d(1).SetTranslate(Gf.Vec3d(0, 0, distance)), time)
        self.command(stageviz.command.merge_stage, fixture)
        self.command(stageviz.command.set_stage_time_code_range, 1, 3)
        _, _, _, widgets = tb.qt()
        timeline = tb.viewer().findChild(widgets.QWidget, 'timelineControls')
        frame = timeline.findChild(widgets.QSpinBox, 'frame')
        frame.setValue(2)
        assert frame.value() == 2
        self.menu([path], 'lookThroughCamera')
        stage = session.stage()
        camera = UsdGeom.Camera.Get(stage, path)
        root = stage.GetRootLayer()
        original = root.ExportToString()
        poses = {time: camera.ComputeLocalToWorldTransform(time) for time in (1, 2, 3)}
        assert tb.trigger_action('displayCameraFront') and tb.wait_for_commands()
        edited = camera.ComputeLocalToWorldTransform(2)
        assert edited != poses[2]
        assert all(camera.ComputeLocalToWorldTransform(time) == poses[time] for time in (1, 3))
        self.snapshot('scene_camera_animated_navigation')
        self.command(stageviz.command.undo)
        assert root.ExportToString() == original and camera.ComputeLocalToWorldTransform(2) == poses[2]
        self.command(stageviz.command.redo)
        assert camera.ComputeLocalToWorldTransform(2) == edited

    def orthographic_scene_camera(self):
        session = stageviz.session()
        assert session.newStage()
        self.command(stageviz.command.set_stage_up, stageviz.StageUpY)
        assert tb.trigger_action('createCamera') and tb.wait_for_commands()
        path = list(session.paths())[0]
        stage = session.stage()
        camera = UsdGeom.Camera.Get(stage, path)
        projection = camera.GetProjectionAttr()
        clipping = camera.GetClippingRangeAttr()
        authored = clipping.Get()
        pose = Gf.Matrix4d(1).SetRotate(Gf.Rotation(Gf.Vec3d(1, 0, 0), -30))
        pose.SetTranslateOnly(Gf.Vec3d(0, 3.5, 6.062177826))
        self.command(stageviz.command.set_transforms, [path], [Gf.Matrix4d(1)], [pose])
        self.command(stageviz.command.new_prim, '/', 'ClippingSphere', 'Sphere')
        sphere = '/ClippingSphere'
        self.command(stageviz.command.set_attribute_value, sphere + '.radius', 0.25)
        session.viewState().setGridEnabled(True)
        self.menu([path], 'lookThroughCamera')
        render = stageviz.render()
        assert tb.wait_until(lambda: sphere in render.capture().paths())
        assert render.inspectPrim(sphere)['camera']['clippingRange'] == list(authored)

        core, _, _, widgets = tb.qt()
        tree = tb.find_widget('propertyTree', widgets.QTreeWidget, tb.viewer())
        flags = core.Qt.MatchFlag.MatchExactly | core.Qt.MatchFlag.MatchRecursive
        assert tb.wait_until(lambda: bool(tree.findItems('projection', flags, 0)))
        tree.expandItem(tree.findItems('projection', flags, 0)[0].parent())
        assert tb.wait_until(lambda: bool(tree.findItems('projection', flags, 0)))
        row = tree.findItems('projection', flags, 0)[0]
        tree.scrollToItem(row)
        tree.setCurrentItem(row, 1)
        tree.editItem(row, 1)
        editor = next(combo for combo in tree.findChildren(widgets.QComboBox)
                      if combo.isVisible() and combo.findText('orthographic') >= 0)
        editor.setCurrentText('orthographic')
        tree.itemDelegate().commitData.emit(editor)
        assert tb.wait_for_commands()
        assert projection.Get() == 'orthographic'
        assert tb.wait_until(lambda: sphere in render.capture().paths())
        assert clipping.Get() == authored
        near, far = render.inspectPrim(sphere)['camera']['clippingRange']
        assert authored[0] <= near < 6 and 8 < far < 50, (near, far)
        self.snapshot('orthographic_sphere')

        self.command(stageviz.command.undo)
        assert projection.Get() == 'perspective'
        self.command(stageviz.command.redo)
        assert projection.Get() == 'orthographic'
        # The clipping range is a USD float2, outside the simple command binding.
        for clip in (Gf.Vec2f(1, 6), Gf.Vec2f(8, 20)):
            assert clipping.Set(clip)
            assert tb.wait_until(lambda: sphere not in render.capture().paths())
            assert clipping.Set(authored)
            assert tb.wait_until(lambda: sphere in render.capture().paths())

    def focus_scene_camera(self):
        session = stageviz.session()
        assert session.newStage()
        self.command(stageviz.command.set_stage_up, stageviz.StageUpY)
        assert tb.trigger_action('createCamera') and tb.wait_for_commands()
        camera_path = list(session.paths())[0]
        stage = session.stage()
        camera = UsdGeom.Camera.Get(stage, camera_path)
        self.command(stageviz.command.new_prim, '/', 'FocusTarget', 'Cube')
        identity = Gf.Matrix4d(1)
        target = Gf.Matrix4d(1).SetTranslate(Gf.Vec3d(0, 0, -6))
        self.command(stageviz.command.set_transforms, ['/FocusTarget'], [identity], [target])
        self.command(stageviz.command.set_attribute_value, camera_path + '.focusDistance', 1000.0)
        self.menu([camera_path], 'lookThroughCamera')
        layer = stage.GetRootLayer()
        original = layer.ExportToString()
        focus_distance = camera.GetFocusDistanceAttr().Get()
        start = camera.ComputeLocalToWorldTransform(Usd.TimeCode(0))
        assert start == identity
        core, _, qt_test, _ = tb.qt()
        viewport = self.viewport()
        center = viewport.rect().center()
        point = center + core.QPoint(24, 0)
        button = core.Qt.MouseButton.MiddleButton
        qt_test.QTest.mousePress(viewport, button, pos=center)
        try:
            qt_test.QTest.mouseMove(viewport, point, 30)
        finally:
            qt_test.QTest.mouseRelease(viewport, button, pos=point)
        assert tb.wait_for_commands()
        translation = camera.ComputeLocalToWorldTransform(Usd.TimeCode(0)).ExtractTranslation()
        viewport_aspect = viewport.width() / viewport.height()
        display_aperture = max(camera.GetVerticalApertureAttr().Get(),
                               camera.GetHorizontalApertureAttr().Get() / viewport_aspect)
        aperture_to_focal = display_aperture / camera.GetFocalLengthAttr().Get()
        # A camera at the stage origin uses a one-unit pan scale before it has an offset.
        expected = 24 * aperture_to_focal / viewport.height()
        assert abs(translation[0] + expected) < expected * .10, (translation, expected)
        self.command(stageviz.command.undo)
        assert layer.ExportToString() == original

        def focused(modifiers, changed):
            if changed():
                return True
            if session.primsUpdate() == stageviz.PrimsImmediate:
                qt_test.QTest.mouseDClick(viewport, core.Qt.MouseButton.LeftButton,
                                         modifiers, point)
            return False

        alt = core.Qt.KeyboardModifier.AltModifier
        assert tb.wait_until(lambda: focused(alt, lambda: camera.ComputeLocalToWorldTransform(Usd.TimeCode(0)) != start),
                             timeout=8), 'Alt-double-click centers the scene camera on a picked surface'
        assert tb.wait_for_commands()
        position = camera.ComputeLocalToWorldTransform(Usd.TimeCode(0)).ExtractTranslation()
        assert abs(position[0]) > 1e-6, position
        assert camera.GetFocusDistanceAttr().Get() == focus_distance
        self.command(stageviz.command.undo)
        assert layer.ExportToString() == original
        both = alt | core.Qt.KeyboardModifier.ShiftModifier
        assert tb.wait_until(lambda: focused(both, lambda: camera.GetFocusDistanceAttr().Get() != focus_distance),
                             timeout=8), 'Alt+Shift-double-click sets the camera focus distance'
        assert tb.wait_for_commands()
        assert camera.ComputeLocalToWorldTransform(Usd.TimeCode(0)) == start
        assert 4 < camera.GetFocusDistanceAttr().Get() < 7
        self.command(stageviz.command.undo)
        assert layer.ExportToString() == original
        self.command(stageviz.command.select_paths, ['/FocusTarget'])
        assert tb.trigger_action('displayFrameSelected') and tb.wait_for_commands()
        assert camera.ComputeLocalToWorldTransform(Usd.TimeCode(0)) != start
        self.command(stageviz.command.undo)
        assert layer.ExportToString() == original
