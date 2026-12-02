# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Keep the active object's gizmo frame stable after sweep selection."""

from pathlib import Path
import runpy

import stageviz
from pxr import Gf, UsdGeom

_base = runpy.run_path(str(Path(__file__).with_name('testviewport.py')),
                      init_globals={'_VIEWPORT_AUTORUN': False})
tb = _base['tb']


def run(disposable=False):
    assert disposable, 'gizmo frame regression requires a disposable process'
    test = _base['ViewportTest'](disposable=True)
    core, gui, qt_test, widgets = tb.qt()
    session = stageviz.session()
    assert session.newStage()
    paths = ['/World/First', '/World/Last']
    for path in paths:
        stageviz.command.new_prim('/World', path.rsplit('/', 1)[-1], type_name='Cube')
        assert tb.wait_for_commands()
    def rows(matrix):
        return tuple(tuple(float(matrix[r][c]) for c in range(4)) for r in range(4))
    transforms = [Gf.Matrix4d(1).SetRotate(Gf.Rotation(Gf.Vec3d(0, 0, 1), 17)),
                  Gf.Matrix4d(1).SetScale(Gf.Vec3d(-1, 1, 1))
                  * Gf.Matrix4d(1).SetRotate(Gf.Rotation(Gf.Vec3d(0, 0, 1), 90))]
    for matrix, position in zip(transforms, (-3, 3)):
        matrix.SetTranslateOnly(Gf.Vec3d(position, 0, 0))
    stageviz.command.set_transforms(paths, [rows(Gf.Matrix4d(1))] * 2, [rows(m) for m in transforms])
    assert tb.wait_for_commands()
    camera = session.viewState().camera()
    camera.frame(session.boundingBox()); camera.distance(1.7)
    def matrices():
        cache = UsdGeom.XformCache()
        return [cache.GetLocalToWorldTransform(session.stage().GetPrimAtPath(p)) for p in paths]
    def axes():
        matrix = UsdGeom.XformCache().GetLocalToWorldTransform(
            session.auxiliary().GetPrimAtPath('/Display/Transform'))
        return [matrix.GetRow3(i).GetNormalized() for i in range(3)]
    def assert_axes(expected):
        assert all(Gf.IsClose(a, b, 1e-6) for a, b in zip(axes(), expected)), 'drag retains active object axes'
    for mode in ('Move', 'Scale'):
        test.activate_mode('Select')
        stageviz.command.select_paths([]); assert tb.wait_for_commands()
        widget = test.viewport()
        start = core.QPoint(8, 8)
        end = core.QPoint(widget.width()-8, widget.height()-8)
        qt_test.QTest.mousePress(widget, core.Qt.MouseButton.LeftButton, pos=start)
        qt_test.QTest.mouseMove(widget, end, 50)
        qt_test.QTest.mouseRelease(widget, core.Qt.MouseButton.LeftButton, pos=end)
        tb.process_events(150)
        assert set(session.paths()) == set(paths), 'sweep selects both differently oriented objects'
        test.activate_mode(mode)
        test.frame_handle()
        stageviz.command.clear()
        before = matrices(); before_axes = axes()
        test.snapshot('lead_' + mode + '_before')
        widget = test.viewport()
        start = core.QPoint(*test.center); end = start + core.QPoint(24, -10)
        qt_test.QTest.mousePress(widget, core.Qt.MouseButton.LeftButton, pos=start)
        try:
            for point in (start, start + core.QPoint(12, -5), end):
                event = gui.QMouseEvent(core.QEvent.Type.MouseMove, core.QPointF(point),
                                       core.QPointF(widget.mapToGlobal(point)), core.Qt.MouseButton.NoButton,
                                       core.Qt.MouseButton.LeftButton, core.Qt.KeyboardModifier.NoModifier)
                widgets.QApplication.sendEvent(widget, event)
                tb.process_events(25)
                assert_axes(before_axes)
            test.snapshot('lead_' + mode + '_drag')
        finally:
            qt_test.QTest.mouseRelease(widget, core.Qt.MouseButton.LeftButton, pos=end)
        assert tb.wait_for_commands()
        after = matrices(); assert_axes(before_axes)
        assert all(not Gf.IsClose(a, b, 1e-6) for a, b in zip(before, after))
        stageviz.command.undo(); assert tb.wait_for_commands()
        assert all(Gf.IsClose(a, b, 1e-6) for a, b in zip(matrices(), before))
        assert not stageviz.command.can_undo(), 'one undo restores the entire gesture'
        assert_axes(before_axes)
        stageviz.command.redo(); assert tb.wait_for_commands()
        assert all(Gf.IsClose(a, b, 1e-6) for a, b in zip(matrices(), after))
        assert_axes(before_axes)
        stageviz.command.undo(); assert tb.wait_for_commands()
        camera.frame(session.boundingBox()); camera.distance(1.7)
    assert session.newStage()
    print('PASS sweep lead frame, Move/Scale previews, reflected axes, undo/redo')
    print('Gizmo frame artifacts:', test.directory)
    return True
