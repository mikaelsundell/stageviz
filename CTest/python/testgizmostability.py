# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Orbit with Rotate active in a disposable viewer, checking meshes and pixels.

Use an external MCP controller for setup(), orbit(), distances(), edge_on(),
option_drag(), move_axis_on(), clipping() and cleanup().
This stress case replaces the stage and must not run on unsaved user work.
"""

from pathlib import Path
import math
import runpy

import stageviz
from pxr import Gf, UsdGeom

_base = runpy.run_path(str(Path(__file__).with_name('testviewport.py')),
                      init_globals={'_VIEWPORT_AUTORUN': False})
tb = _base['tb']


class GizmoStabilityTest(_base['ViewportTest']):
    def setup(self):
        assert self.disposable, 'gizmo stress requires a disposable process'
        self.original_filename = ''
        self.original_selection = []
        assert stageviz.session().newStage()
        state = stageviz.session().viewState()
        state.setCameraAxisEnabled(False)
        state.setCameraNameEnabled(False)
        state.setSceneStatsEnabled(False)
        state.setPerformanceStatsEnabled(False)
        self.activate_mode('Select')
        tb.process_events(100)
        aux = stageviz.session().auxiliary()
        assert UsdGeom.Imageable(aux.GetPrimAtPath('/Display/Transform')).ComputeVisibility() == 'invisible'
        for mode in ('Move', 'Rotate', 'Scale'):
            for axis in 'XYZ':
                assert aux.GetPrimAtPath('/Display/Transform/' + mode + '/' + axis), 'handles prepared before selection'
        self.snapshot('gizmo_hidden_warmup')
        self.activate_mode('Rotate')
        for name in ('Plane', 'Sphere'):
            stageviz.command.new_prim('/World', name, type_name=name)
            assert tb.wait_for_commands()
        stageviz.command.new_scope('/', 'Materials')
        assert tb.wait_for_commands()
        stageviz.command.new_material('/Materials', 'Test')
        assert tb.wait_for_commands()
        assert stageviz.session().stage().GetPrimAtPath('/Materials/Test')
        stageviz.command.bind_material(['/World/Sphere'], '/Materials/Test')
        assert tb.wait_for_commands()
        assert stageviz.session().stage().GetPrimAtPath('/World/Sphere').GetRelationship('material:binding').GetTargets()
        tb.trigger_action('materialEditor')
        tb.process_events(300)
        stageviz.command.select_paths(['/World/Sphere'])
        assert tb.wait_for_commands()
        self.frame_handle()
        self.topology = {}
        aux = stageviz.session().auxiliary()
        for mode in ('Move', 'Rotate', 'Scale'):
            for axis in 'XYZ':
                path = '/Display/Transform/' + mode + '/' + axis
                mesh = UsdGeom.Mesh(aux.GetPrimAtPath(path))
                assert mesh.GetSubdivisionSchemeAttr().Get() == 'none'
                self.topology[path] = (mesh.GetPointsAttr().Get(), mesh.GetFaceVertexIndicesAttr().Get())
        for mode in ('Move', 'Scale'):
            for plane in ('XY', 'XZ', 'YZ'):
                mesh = UsdGeom.Mesh(aux.GetPrimAtPath('/Display/Transform/' + mode + '/' + plane))
                assert mesh and len(mesh.GetPointsAttr().Get()) == 4
                assert list(mesh.GetFaceVertexIndicesAttr().Get()) == [0, 1, 2, 3]
                assert mesh.GetDoubleSidedAttr().Get()
        self.check('gizmo_orbit_setup')

    def planes(self):
        core, gui, qt_test, widgets = tb.qt()
        session = stageviz.session()
        camera = session.viewState().camera()
        path = '/World/Sphere'
        def matrix():
            return UsdGeom.XformCache().GetLocalToWorldTransform(session.stage().GetPrimAtPath(path))
        for mode in ('Move', 'Scale'):
            self.activate_mode(mode)
            camera.setCameraUp(stageviz.CameraUpY)
            camera.setCameraView(stageviz.CameraViewFront)
            camera.setAxisYaw(0)
            self.frame_handle()
            widget = self.viewport()
            size = stageviz.ui().gizmoSize(stageviz.UI.UIScale.Medium)
            start = core.QPoint(widget.width() // 2 + round(size * .4),
                                widget.height() // 2 - round(size * .4))
            end = start + core.QPoint(30, -30)
            before = matrix()
            stageviz.command.clear()
            self.snapshot('gizmo_plane_' + mode + '_before')
            qt_test.QTest.mousePress(widget, core.Qt.MouseButton.LeftButton, pos=start)
            try:
                event = gui.QMouseEvent(core.QEvent.Type.MouseMove, core.QPointF(end),
                                       core.QPointF(widget.mapToGlobal(end)), core.Qt.MouseButton.NoButton,
                                       core.Qt.MouseButton.LeftButton, core.Qt.KeyboardModifier.NoModifier)
                widgets.QApplication.sendEvent(widget, event)
            finally:
                qt_test.QTest.mouseRelease(widget, core.Qt.MouseButton.LeftButton, pos=end)
            assert tb.wait_for_commands()
            after = matrix()
            delta = before.GetInverse() * after
            assert not Gf.IsClose(before, after, 1e-6)
            if mode == 'Move':
                translation = delta.ExtractTranslation()
                assert translation[0] > 0 and translation[1] > 0 and abs(translation[2]) < 1e-6
            else:
                assert delta[0][0] > 1 and delta[1][1] > 1 and abs(delta[2][2] - 1) < 1e-6
            self.snapshot('gizmo_plane_' + mode + '_after')
            stageviz.command.undo()
            assert tb.wait_for_commands() and Gf.IsClose(matrix(), before, 1e-6)
            assert not stageviz.command.can_undo(), 'plane drag is one undo step'
            stageviz.command.redo()
            assert tb.wait_for_commands() and Gf.IsClose(matrix(), after, 1e-6)
            stageviz.command.undo()
            assert tb.wait_for_commands() and Gf.IsClose(matrix(), before, 1e-6)
        camera.setCameraView(stageviz.CameraViewPerspective)
        self.activate_mode('Rotate')

    def check(self, label):
        widget = self.viewport()
        widget.repaint()
        aux = stageviz.session().auxiliary()
        for path, (points, indices) in self.topology.items():
            mesh = UsdGeom.Mesh(aux.GetPrimAtPath(path))
            assert mesh.GetPointsAttr().Get() == points and mesh.GetFaceVertexIndicesAttr().Get() == indices
        matrix = UsdGeom.XformCache().GetLocalToWorldTransform(aux.GetPrimAtPath('/Display/Transform'))
        assert all(math.isfinite(matrix[r][c]) for r in range(4) for c in range(4))
        assert list(stageviz.session().paths()) == ['/World/Sphere'], (label, list(stageviz.session().paths()))
        self.snapshot(label)
        widget = self.viewport()
        # Check the rendered handles as well as their USD points. A GPU-only
        # spike would leave the authored mesh unchanged. The neutral fixture
        # has its HUD disabled so colored text pixels cannot affect the bounds.
        image = widget.grab().toImage().scaledToWidth(320)
        ratio = image.width() / widget.width()
        colored = []
        for y in range(image.height()):
            for x in range(image.width()):
                c = image.pixelColor(x, y)
                r, g, b = c.red(), c.green(), c.blue()
                if ((r > 100 and r > 2.5 * g and r > 2 * b)
                        or (g > 100 and g > 1.7 * r and g > 1.7 * b)
                        or (b > 100 and b > 1.7 * r and b > 1.5 * g)):
                    colored.append((x, y))
        assert len(colored) >= 5, 'rotation handles are visible in the rendered frame'
        limit = 2.8 * stageviz.ui().gizmoSize(stageviz.UI.Medium) * ratio
        for component in (0, 1):
            span = max(p[component] for p in colored) - min(p[component] for p in colored)
            assert span < limit, ('rendered gizmo extends beyond its screen-space size', label, span, limit)

    def orbit(self):
        camera = stageviz.session().viewState().camera()
        for i in range(144):
            camera.tumble(7.5, 5.0)
            self.viewport().repaint()
            tb.process_events(5)
            if i % 24 == 23:
                self.check('gizmo_orbit_' + str(i))

    def reload(self):
        session = stageviz.session()
        session.setPreserveState(False)
        filename = str(self.directory / 'gizmo_reload.usda')
        assert session.copyToFile(filename)
        auxiliary_id = session.auxiliary().GetRootLayer().identifier
        for index in range(2):
            assert session.loadFromFile(filename)
            tb.process_events(100)
            assert session.auxiliary().GetRootLayer().identifier == auxiliary_id
            assert not self.handle_visible(), 'document reload clears the active handle'
            stageviz.command.select_paths(['/World/Sphere'])
            assert tb.wait_for_commands()
            self.activate_mode('Rotate')
            self.frame_handle()
            self.check('gizmo_reload_' + str(index))

    def distances(self):
        camera = stageviz.session().viewState().camera()
        for distance in (1.15, 2.5, 8.0, 35.0):
            camera.setCameraDistance(distance)
            for i in range(48):
                camera.tumble(7.5, -7.5)
                self.viewport().repaint()
                tb.process_events(5)
            self.check('gizmo_distance_' + str(distance))

    def option_drag(self):
        core, gui, qt_test, widgets = tb.qt()
        session = stageviz.session()
        for mode in ('Move', 'Rotate', 'Scale'):
            self.activate_mode(mode)
            for modifier in (core.Qt.KeyboardModifier.AltModifier, core.Qt.KeyboardModifier.MetaModifier):
                self.frame_handle()
                widget = self.viewport()
                start = core.QPoint(widget.width() // 2, widget.height() // 2)
                before = {layer.identifier: layer.ExportToString() for layer in session.stage().GetLayerStack()}
                camera = session.viewState().camera()
                angles = (camera.axisYaw(), camera.axisPitch(), camera.axisRoll())
                end = start + core.QPoint(24, 12)
                qt_test.QTest.mousePress(widget, core.Qt.MouseButton.LeftButton, modifier, start)
                try:
                    assert camera.cameraMode() == stageviz.CameraModeTumble, 'navigation modifier wins over ' + mode + ' centre handle'
                    event = gui.QMouseEvent(core.QEvent.Type.MouseMove, core.QPointF(end),
                                           core.QPointF(widget.mapToGlobal(end)), core.Qt.MouseButton.NoButton,
                                           core.Qt.MouseButton.LeftButton, modifier)
                    widgets.QApplication.sendEvent(widget, event)
                    tb.process_events(20)
                finally:
                    qt_test.QTest.mouseRelease(self.viewport(), core.Qt.MouseButton.LeftButton, modifier, end)
                assert (camera.axisYaw(), camera.axisPitch(), camera.axisRoll()) != angles
                assert {layer.identifier: layer.ExportToString() for layer in session.stage().GetLayerStack()} == before
                assert list(session.paths()) == ['/World/Sphere']
                self.snapshot('gizmo_option_' + mode + '_' + str(int(modifier.value)))
        self.activate_mode('Rotate')

    def move_axis_on(self):
        core, _, qt_test, widgets = tb.qt()
        wireframe = next(w for w in tb.all_widgets() if isinstance(w, widgets.QToolButton)
                         and w.objectName() == 'wireframe' and w.isVisible())
        previous_wireframe = wireframe.isChecked()
        self.activate_mode('Move')
        if not previous_wireframe:
            qt_test.QTest.mouseClick(wireframe, core.Qt.MouseButton.LeftButton)
        self.frame_handle()
        camera = stageviz.session().viewState().camera()
        before = stageviz.session().stage().GetRootLayer().ExportToString()
        try:
            for axis, (pitch, roll) in enumerate(((0, 0), (0, 90), (90, 0))):
                camera.setAxisYaw(0)
                camera.setAxisPitch(pitch)
                camera.setAxisRoll(roll)
                for i in range(33):
                    angle = -2 + i * .125
                    camera.setAxisRoll(roll + angle)
                    self.viewport().repaint()
                    tb.process_events(8)
                    if i % 8 == 0:
                        self.check('gizmo_move_axis_%d_%d' % (axis, i))
            assert stageviz.session().stage().GetRootLayer().ExportToString() == before
        finally:
            wireframe = next(w for w in tb.all_widgets() if isinstance(w, widgets.QToolButton)
                             and w.objectName() == 'wireframe' and w.isVisible())
            if wireframe.isChecked() != previous_wireframe:
                qt_test.QTest.mouseClick(wireframe, core.Qt.MouseButton.LeftButton)
            self.activate_mode('Rotate')

    def clipping(self):
        """Handles remain visible and resize outside the document clip range."""
        session = stageviz.session()
        camera = session.viewState().camera()
        original_clipping = (camera.nearClipping(), camera.farClipping())
        before = session.stage().GetRootLayer().ExportToString()
        try:
            camera.setNearClipping(1000)
            camera.setFarClipping(1001)
            for mode in ('Move', 'Rotate', 'Scale'):
                self.activate_mode(mode)
                radii = []
                for distance in (8., 16.):
                    camera.setCameraDistance(distance)
                    self.viewport().repaint()
                    tb.process_events(20)
                    self.check('gizmo_clipping_' + mode + '_' + str(distance))
                    handle = session.auxiliary().GetPrimAtPath('/Display/Transform')
                    matrix = UsdGeom.XformCache().GetLocalToWorldTransform(handle)
                    radii.append(sum(matrix[0][i] ** 2 for i in range(3)) ** .5)
                    assert (camera.nearClipping(), camera.farClipping()) == (1000, 1001)
                assert radii[1] > radii[0] * 1.5, 'handles still resize with camera distance'
            assert session.stage().GetRootLayer().ExportToString() == before
        finally:
            camera.setNearClipping(original_clipping[0])
            camera.setFarClipping(original_clipping[1])
            self.activate_mode('Rotate')

    def edge_on(self):
        camera = stageviz.session().viewState().camera()
        camera.setAxisYaw(0)
        camera.setAxisPitch(45)
        camera.setCameraDistance(2.5)
        for sweep in range(4):
            for i in range(41):
                angle = -5 + i * .25
                camera.setAxisRoll(angle if sweep % 2 == 0 else -angle)
                self.viewport().repaint()
                tb.process_events(8)
                if i % 10 == 0:
                    self.check('gizmo_edge_on_%d_%d' % (sweep, i))
        # Exercise the actual Alt-left orbit route, not only camera setters.
        core, gui, qt_test, widgets = tb.qt()
        before = stageviz.session().stage().GetRootLayer().ExportToString()
        camera.setAxisRoll(0)
        camera.setCameraDistance(5)
        widget = self.viewport()
        start = core.QPoint(20, widget.height() // 2)
        qt_test.QTest.mousePress(widget, core.Qt.MouseButton.LeftButton,
                                core.Qt.KeyboardModifier.AltModifier, start)
        for i in range(121):
            x = round(20 * math.sin(i * math.pi / 30))
            pos = start + core.QPoint(x, 0)
            widget = self.viewport()
            event = gui.QMouseEvent(core.QEvent.Type.MouseMove, core.QPointF(pos),
                                   core.QPointF(widget.mapToGlobal(pos)), core.Qt.MouseButton.NoButton,
                                   core.Qt.MouseButton.LeftButton, core.Qt.KeyboardModifier.AltModifier)
            widgets.QApplication.sendEvent(widget, event)
            widget.repaint()
            tb.process_events(8)
            if i % 30 == 0:
                self.check('gizmo_edge_on_mouse_' + str(i))
        qt_test.QTest.mouseRelease(self.viewport(), core.Qt.MouseButton.LeftButton,
                                  core.Qt.KeyboardModifier.AltModifier, start)
        assert stageviz.session().stage().GetRootLayer().ExportToString() == before, 'camera orbit does not edit the prim'


def run(disposable=False):
    test = GizmoStabilityTest(disposable=disposable)
    try:
        test.setup()
        test.reload()
        test.orbit()
        test.distances()
        test.edge_on()
        test.option_drag()
        test.move_axis_on()
        test.clipping()
    finally:
        test.cleanup()


if globals().get('_VIEWPORT_AUTORUN', True):
    run(disposable=globals().get('_VIEWPORT_DISPOSABLE', False))
