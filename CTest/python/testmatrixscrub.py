# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Scrub individual transform matrix cells without distorting the gizmo."""

from pathlib import Path
import math
import runpy

import stageviz
from pxr import Gf, UsdGeom

_base = runpy.run_path(str(Path(__file__).with_name('testviewport.py')),
                      init_globals={'_VIEWPORT_AUTORUN': False})
tb = _base['tb']


class MatrixScrubTest(_base['ViewportTest']):
    def setup(self):
        assert self.disposable
        session = stageviz.session()
        self.original_filename = session.filename()
        self.original_selection = list(session.paths())
        assert session.newStage()
        stageviz.command.new_prim('/World', 'Sphere', type_name='Sphere')
        assert tb.wait_for_commands()
        identity = tuple(tuple(float(r == c) for c in range(4)) for r in range(4))
        self.baseline = tuple(tuple(14.9508121833 if r == c and r < 3 else identity[r][c]
                                    for c in range(4)) for r in range(4))
        stageviz.command.set_transforms(['/World/Sphere'], [identity], [self.baseline])
        assert tb.wait_for_commands()
        stageviz.command.select_paths(['/World/Sphere'])
        assert tb.wait_for_commands()
        camera = session.viewState().camera()
        camera.frame(session.boundingBox())
        camera.distance(1.7)
        self.activate_mode('Scale')
        tb.process_events(150)
        self.snapshot('matrix_before')

    def matrix(self):
        return stageviz.session().stage().GetPrimAtPath('/World/Sphere').GetAttribute(
            'xformOp:transform').Get()

    def assert_matrix(self, column, value):
        actual = self.matrix()
        for r in range(4):
            for c in range(4):
                expected = value if r == 0 and c == column else self.baseline[r][c]
                assert abs(actual[r][c] - expected) < 1e-7, (r, c, actual, expected)

    def gizmo(self):
        matrix = UsdGeom.XformCache().GetLocalToWorldTransform(
            stageviz.session().auxiliary().GetPrimAtPath('/Display/Transform'))
        assert all(abs(matrix[r][3]) < 1e-9 for r in range(3)), matrix
        assert abs(matrix[3][3] - 1) < 1e-9, matrix
        lengths = [matrix.GetRow3(r).GetLength() for r in range(3)]
        assert all(math.isfinite(n) and n > 0 for n in lengths), lengths
        assert max(lengths) - min(lengths) < 1e-6, lengths
        axes = [matrix.GetRow3(r).GetNormalized() for r in range(3)]
        assert all(abs(Gf.Dot(axes[a], axes[b])) < 1e-6
                   for a, b in ((0, 1), (0, 2), (1, 2))), axes
        return matrix

    def editor(self, column):
        core, _, _, widgets = tb.qt()
        tree = tb.find_widget('propertyTree', widgets.QTreeWidget, tb.viewer())
        flags = core.Qt.MatchFlag.MatchExactly | core.Qt.MatchFlag.MatchRecursive
        def find():
            matches = tree.findItems('xformOp:transform', flags, 0)
            assert matches
            return matches[0]
        attributes = tree.findItems('Attributes', flags, 0)
        assert attributes
        attributes[0].setExpanded(True)
        find().setExpanded(True)
        item = find()
        item.child(0).setExpanded(True)
        item = find()
        cell = item.child(0).child(column)
        tree.scrollToItem(cell)
        return tree.itemWidget(cell, 1)

    def exercise(self):
        core, gui, qt_test, widgets = tb.qt()
        for column in (2, 3):
            self.editor(column)
            tb.process_events(100)
            spin = self.editor(column)
            assert isinstance(spin, widgets.QDoubleSpinBox)
            line = spin.findChild(widgets.QLineEdit)
            stageviz.command.clear()
            before_gizmo = self.gizmo()
            start = line.rect().center()
            qt_test.QTest.mousePress(line, core.Qt.MouseButton.LeftButton, pos=start)
            end = start
            try:
                for delta in (-29, -58, -87):
                    end = start + core.QPoint(delta, 0)
                    event = gui.QMouseEvent(core.QEvent.Type.MouseMove, core.QPointF(end),
                        core.QPointF(line.mapToGlobal(end)), core.Qt.MouseButton.NoButton,
                        core.Qt.MouseButton.LeftButton, core.Qt.KeyboardModifier.NoModifier)
                    widgets.QApplication.sendEvent(line, event)
                    tb.process_events(30)
                    self.assert_matrix(column, delta * .01)
                    self.gizmo()
                self.snapshot('matrix_column_%d_preview' % column)
            finally:
                qt_test.QTest.mouseRelease(line, core.Qt.MouseButton.LeftButton, pos=end)
            assert tb.wait_for_commands()
            self.assert_matrix(column, -.87)
            after_gizmo = self.gizmo()
            if column == 3:
                assert Gf.IsClose(before_gizmo, after_gizmo, 1e-6), 'projective cell cannot change gizmo frame'
            stageviz.command.undo()
            assert tb.wait_for_commands()
            self.assert_matrix(column, 0)
            assert not stageviz.command.can_undo(), 'one undo restores the entire scrub'
            self.gizmo()
            stageviz.command.redo()
            assert tb.wait_for_commands()
            self.assert_matrix(column, -.87)
            self.gizmo()
            self.snapshot('matrix_column_%d_redo' % column)
            if column == 2:
                stageviz.command.undo()
                assert tb.wait_for_commands()
        print('Matrix scrub artifacts:', self.directory)
