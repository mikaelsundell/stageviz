# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Keep selected ancestor handles available while a descendant is isolated."""

from pathlib import Path
import runpy

import stageviz
from pxr import Gf, UsdGeom

_base = runpy.run_path(str(Path(__file__).with_name('testviewport.py')),
                      init_globals={'_VIEWPORT_AUTORUN': False})
tb = _base['tb']


class IsolatedParentTest(_base['ViewportTest']):
    def setup(self):
        assert self.disposable
        session = stageviz.session()
        self.original_filename = session.filename()
        self.original_selection = list(session.paths())
        assert session.newStage()
        for parent, name, kind in (('/World', 'Parent', 'Xform'),
                                    ('/World/Parent', 'Nested', 'Xform'),
                                    ('/World/Parent/Nested', 'Cube', 'Cube'),
                                    ('/World', 'Other', 'Cube')):
            stageviz.command.new_prim(parent, name, type_name=kind)
            assert tb.wait_for_commands()
        self.parent = '/World/Parent'
        self.child = self.parent + '/Nested/Cube'
        stageviz.command.isolate_paths([self.child])
        assert tb.wait_for_commands()
        stageviz.command.select_paths([self.parent])
        assert tb.wait_for_commands()
        assert list(session.mask()) == [self.child]

    def exercise(self):
        core, gui, qt_test, widgets = tb.qt()
        session = stageviz.session()
        def world(path):
            return UsdGeom.XformCache().GetLocalToWorldTransform(session.stage().GetPrimAtPath(path))
        for mode in ('Move', 'Rotate', 'Scale'):
            self.activate_mode(mode)
            self.frame_handle()
            assert self.handle_visible(), 'selected parent has rendered handles during descendant isolation'
            self.snapshot('isolated_parent_' + mode)
            assert list(session.paths()) == [self.parent]
            assert list(session.mask()) == [self.child]
        self.activate_mode('Move')
        self.frame_handle()
        stageviz.command.clear()
        before_parent = world(self.parent)
        before_child = world(self.child)
        before_other = world('/World/Other')
        widget = self.viewport()
        start = core.QPoint(*self.center)
        end = start + core.QPoint(30, -12)
        qt_test.QTest.mousePress(widget, core.Qt.MouseButton.LeftButton, pos=start)
        try:
            event = gui.QMouseEvent(core.QEvent.Type.MouseMove, core.QPointF(end),
                core.QPointF(widget.mapToGlobal(end)), core.Qt.MouseButton.NoButton,
                core.Qt.MouseButton.LeftButton, core.Qt.KeyboardModifier.NoModifier)
            widgets.QApplication.sendEvent(widget, event)
            tb.process_events(50)
            self.snapshot('isolated_parent_move_preview')
        finally:
            qt_test.QTest.mouseRelease(widget, core.Qt.MouseButton.LeftButton, pos=end)
        assert tb.wait_for_commands()
        after_parent = world(self.parent)
        after_child = world(self.child)
        assert not Gf.IsClose(before_parent, after_parent, 1e-6)
        assert not Gf.IsClose(before_child, after_child, 1e-6), 'isolated descendant follows its edited parent'
        assert Gf.IsClose(world('/World/Other'), before_other, 1e-6)
        stageviz.command.undo()
        assert tb.wait_for_commands()
        assert Gf.IsClose(world(self.parent), before_parent, 1e-6)
        assert Gf.IsClose(world(self.child), before_child, 1e-6)
        assert not stageviz.command.can_undo(), 'parent gesture is one undo step'
        stageviz.command.redo()
        assert tb.wait_for_commands()
        assert Gf.IsClose(world(self.parent), after_parent, 1e-6)
        assert Gf.IsClose(world(self.child), after_child, 1e-6)
        assert list(session.paths()) == [self.parent] and list(session.mask()) == [self.child]
        self.snapshot('isolated_parent_move_redo')
        print('Isolated parent artifacts:', self.directory)
