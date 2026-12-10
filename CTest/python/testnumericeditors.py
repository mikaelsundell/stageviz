# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Numeric typing and repeated property scrubs in a disposable viewer."""

from pathlib import Path
import runpy
import stageviz

_base = runpy.run_path(str(Path(__file__).with_name("testviewport.py")),
                      init_globals={"_VIEWPORT_AUTORUN": False})
tb = _base["tb"]


class NumericEditorTest(_base["ViewportTest"]):
    def exercise_shortcuts(self):
        QtCore, _, QtTest, QtWidgets = tb.qt()
        self.activate_mode('Select')
        assert tb.wait_for_commands()
        session = stageviz.session()
        assert session.newStage()
        stageviz.command.new_prim('/World', 'ShortcutCube', 'Cube')
        assert tb.wait_for_commands()
        state = session.viewState()
        original_complexity = state.complexityLevel()
        try:
            for mode in ('Move', 'Rotate', 'Scale'):
                self.activate_mode(mode)
                tb.process_events(100)
                spin = tb.find_widget('valueX', QtWidgets.QDoubleSpinBox, tb.viewer())
                line = spin.findChild(QtWidgets.QLineEdit)
                self.viewport().setFocus()
                state.setComplexityLevel(stageviz.ComplexityLow)
                stageviz.command.clear()
                before = session.stage().GetRootLayer().ExportToString()
                start = line.rect().center()
                end = start + QtCore.QPoint(35, 0)
                QtTest.QTest.mousePress(line, QtCore.Qt.MouseButton.LeftButton, pos=start)
                event = tb.qt()[1].QMouseEvent(QtCore.QEvent.Type.MouseMove, QtCore.QPointF(end),
                    QtCore.QPointF(line.mapToGlobal(end)), QtCore.Qt.MouseButton.NoButton,
                    QtCore.Qt.MouseButton.LeftButton, QtCore.Qt.KeyboardModifier.NoModifier)
                QtWidgets.QApplication.sendEvent(line, event)
                QtTest.QTest.mouseRelease(line, QtCore.Qt.MouseButton.LeftButton, pos=end)
                assert tb.wait_for_commands()
                assert line.isReadOnly() and not line.hasFocus() and not spin.hasFocus()
                scrubbed = session.stage().GetRootLayer().ExportToString()
                assert scrubbed != before
                QtTest.QTest.keyClick(QtWidgets.QApplication.focusWidget() or self.viewport(), QtCore.Qt.Key.Key_4)
                assert tb.wait_until(lambda: state.complexityLevel() == stageviz.ComplexityVeryHigh)
                assert session.stage().GetRootLayer().ExportToString() == scrubbed, '4 changes complexity after scrubbing'
                self.snapshot('shortcut_after_' + mode + '_scrub')

                state.setComplexityLevel(stageviz.ComplexityLow)
                QtTest.QTest.mouseDClick(line, QtCore.Qt.MouseButton.LeftButton, pos=line.rect().center())
                assert line.hasFocus() and not line.isReadOnly()
                QtTest.QTest.keyClick(line, QtCore.Qt.Key.Key_4)
                assert spin.value() == 4 and state.complexityLevel() == stageviz.ComplexityLow
                self.snapshot('shortcut_during_' + mode + '_entry')
                QtTest.QTest.keyClick(line, QtCore.Qt.Key.Key_Return)
                assert tb.wait_for_commands()
                assert line.isReadOnly() and not line.hasFocus() and not spin.hasFocus()
                stageviz.command.undo()
                assert tb.wait_for_commands()
                assert session.stage().GetRootLayer().ExportToString() == scrubbed, 'manual entry is one undo step'
                stageviz.command.redo()
                assert tb.wait_for_commands() and spin.value() == 4
                stageviz.command.undo()
                assert tb.wait_for_commands()
                stageviz.command.undo()
                assert tb.wait_for_commands()
                assert session.stage().GetRootLayer().ExportToString() == before, 'scrub is one undo step'

                option = QtWidgets.QStyleOptionSpinBox()
                option.initFrom(spin)
                option.buttonSymbols = spin.buttonSymbols()
                option.frame = spin.hasFrame()
                arrow = spin.style().subControlRect(QtWidgets.QStyle.ComplexControl.CC_SpinBox, option,
                                                    QtWidgets.QStyle.SubControl.SC_SpinBoxUp, spin).center()
                QtTest.QTest.mouseClick(spin, QtCore.Qt.MouseButton.LeftButton, pos=arrow)
                assert tb.wait_for_commands()
                assert not spin.hasFocus() and not line.hasFocus()
                assert session.stage().GetRootLayer().ExportToString() != before, 'arrow click commits without focus'
                stageviz.command.undo()
                assert tb.wait_for_commands()
                assert session.stage().GetRootLayer().ExportToString() == before, 'arrow click is one undo step'
        finally:
            state.setComplexityLevel(original_complexity)

    def setup(self):
        assert self.disposable
        self.original_filename = stageviz.session().filename()
        self.original_selection = list(stageviz.session().paths())
        assert stageviz.session().newStage()
        stageviz.command.new_light("/World", "Light", type="rect")
        assert tb.wait_until(lambda: list(stageviz.session().paths()) == ["/World/Light"])

    def tree(self):
        QtWidgets = tb.qt()[3]
        for widget in tb.all_widgets():
            try:
                if widget.objectName() == "propertyTree" and isinstance(widget, QtWidgets.QTreeWidget) and widget.isVisible():
                    widget.model()
                    return widget
            except RuntimeError:
                continue
        raise AssertionError("visible propertyTree")

    def property_row(self, name):
        QtCore = tb.qt()[0]
        tree = self.tree()
        rows = tree.findItems(name, QtCore.Qt.MatchFlag.MatchExactly | QtCore.Qt.MatchFlag.MatchRecursive, 0)
        assert rows, name
        return tree, rows[0]

    def editor(self):
        QtCore, _, _, QtWidgets = tb.qt()
        # Selection can be visible in Session before the queued property-tree
        # refresh. Reacquire the tree while waiting rather than using stale rows.
        assert tb.wait_until(lambda: bool(self.tree().findItems(
            "Attributes", QtCore.Qt.MatchFlag.MatchExactly, 0))), "selected prim attributes are presented"
        tree = self.tree()
        attributes = tree.findItems("Attributes", QtCore.Qt.MatchFlag.MatchExactly, 0)[0]
        tree.expandItem(attributes)
        row = tree.findItems("inputs:specular", QtCore.Qt.MatchFlag.MatchExactly | QtCore.Qt.MatchFlag.MatchRecursive, 0)[0]
        tree.scrollToItem(row)
        tree.setCurrentItem(row, 1)
        if tree.itemWidget(row, 1) is None:
            tree.editItem(row, 1)
        tb.process_events(50)
        tree, row = self.property_row('inputs:specular')
        spin = tree.itemWidget(row, 1)
        if spin is None:
            spin = next(w for w in tree.findChildren(QtWidgets.QDoubleSpinBox) if w.isVisible()
                        and tree.itemAt(tree.viewport().mapFromGlobal(w.mapToGlobal(w.rect().center()))) is row)
        line = spin.findChild(QtWidgets.QLineEdit)
        tree.window().raise_()
        tree.window().activateWindow()
        QtWidgets.QApplication.setActiveWindow(tree.window())
        tb.process_events(50)
        assert spin.focusPolicy() == QtCore.Qt.FocusPolicy.NoFocus
        assert line.focusPolicy() == QtCore.Qt.FocusPolicy.NoFocus
        return tree, spin, line

    def exercise_keypad(self):
        QtCore, _, QtTest, QtWidgets = tb.qt()
        session = stageviz.session()
        stageviz.command.add_attributes(['/World/Light'], 'user:count', 'int', True)
        assert tb.wait_for_commands()
        stageviz.command.set_attribute_value('/World/Light.user:count', 1)
        assert tb.wait_for_commands()
        for name, value in (('inputs:exposure', 2.5), ('user:count', 7)):
            path = '/World/Light.' + name
            attribute = lambda: session.stage().GetAttributeAtPath(path)
            baseline = attribute().Get()
            for commit in ('return', 'keypad-enter', 'focus-out'):
                tree = self.tree()
                assert tb.wait_until(lambda: bool(self.tree().findItems(
                    name, QtCore.Qt.MatchFlag.MatchExactly | QtCore.Qt.MatchFlag.MatchRecursive, 0)))
                tree = self.tree()
                row = tree.findItems(name, QtCore.Qt.MatchFlag.MatchExactly | QtCore.Qt.MatchFlag.MatchRecursive, 0)[0]
                tree.expandAll()
                unrelated = tree.topLevelItem(0)
                selected_name = unrelated.text(0)
                tree.scrollToItem(unrelated)
                row_position = QtCore.QPoint(tree.columnWidth(0) - 6, tree.visualItemRect(unrelated).center().y())
                QtTest.QTest.mouseClick(tree.viewport(), QtCore.Qt.MouseButton.LeftButton, pos=row_position)
                assert [item.text(0) for item in self.tree().selectedItems()] == [selected_name], (
                    'clicking row background selects the row')
                # Mouse events can deliver a queued property-tree refresh.
                # Reacquire rows after event delivery, never retain deleted items.
                tree, row = self.property_row(name)
                tree.scrollToItem(row)
                assert tree.itemWidget(row, 1) is not None, 'scalar value exposes its numeric control immediately'
                tb.process_events(50)
                tree, row = self.property_row(name)
                spin = next(widget for widget in tree.findChildren(QtWidgets.QAbstractSpinBox)
                            if widget.isVisible() and tree.itemAt(tree.viewport().mapFromGlobal(
                                widget.mapToGlobal(widget.rect().center()))) is row)
                line = spin.findChild(QtWidgets.QLineEdit)
                QtTest.QTest.mouseDClick(line, QtCore.Qt.MouseButton.LeftButton, pos=line.rect().center())
                assert [item.text(0) for item in self.tree().selectedItems()] == [selected_name], (
                    'numeric entry preserves explicit row selection')
                line.selectAll()
                assert not line.isReadOnly()
                stageviz.command.clear()
                text = str(value).replace('.', spin.locale().decimalPoint())
                for character in text:
                    key = (getattr(QtCore.Qt.Key, 'Key_' + character) if character.isdigit()
                           else QtCore.Qt.Key.Key_Comma if character == ',' else QtCore.Qt.Key.Key_Period)
                    QtTest.QTest.keyClick(line, key, QtCore.Qt.KeyboardModifier.KeypadModifier)
                assert abs(spin.value() - value) < 1e-6
                self.snapshot('property_' + name.replace(':', '_') + '_' + commit + '_typed')
                if commit == 'focus-out':
                    tree.setFocus()
                else:
                    key = QtCore.Qt.Key.Key_Enter if commit == 'keypad-enter' else QtCore.Qt.Key.Key_Return
                    modifiers = (QtCore.Qt.KeyboardModifier.KeypadModifier if commit == 'keypad-enter'
                                 else QtCore.Qt.KeyboardModifier.NoModifier)
                    QtTest.QTest.keyClick(line, key, modifiers)
                assert tb.wait_until(lambda: abs(attribute().Get() - value) < 1e-6), (name, commit)
                assert tb.wait_for_commands()
                assert [item.text(0) for item in self.tree().selectedItems()] == [selected_name], (
                    'numeric commit preserves the clicked row selection')
                self.snapshot('property_' + name.replace(':', '_') + '_' + commit + '_committed')
                stageviz.command.undo()
                assert tb.wait_for_commands() and abs(attribute().Get() - baseline) < 1e-6
                stageviz.command.redo()
                assert tb.wait_for_commands() and abs(attribute().Get() - value) < 1e-6
                stageviz.command.undo()
                assert tb.wait_for_commands() and abs(attribute().Get() - baseline) < 1e-6

    def exercise(self):
        QtCore, QtGui, QtTest, QtWidgets = tb.qt()
        tree, spin, line = self.editor()
        assert line.isReadOnly()
        assert line.cursor().shape() == QtCore.Qt.CursorShape.SizeHorCursor
        attr = lambda: stageviz.session().stage().GetAttributeAtPath("/World/Light.inputs:specular")
        baseline = attr().Get()
        stageviz.command.clear()
        activated = []
        shortcuts = [QtGui.QShortcut(QtGui.QKeySequence(key), tree.window()) for key in ("5", "A")]
        for shortcut in shortcuts:
            shortcut.activated.connect(lambda: activated.append(True))
        try:
            self.snapshot("numeric_before_double_click")
            tree, spin, line = self.editor()
            QtTest.QTest.mouseDClick(line, QtCore.Qt.MouseButton.LeftButton, pos=line.rect().center())
            assert line.hasFocus() and not line.isReadOnly()
            assert line.cursor().shape() == QtCore.Qt.CursorShape.IBeamCursor
            assert line.selectedText() == line.text(), "double-click selects the whole value"
            QtTest.QTest.keyClicks(line, "5")
            assert spin.value() == 5.0, "first digit replaces the selected value"
            QtTest.QTest.keyClicks(line, "a")
            assert not activated, "application shortcuts must not run during numeric entry"
            assert spin.value() == 5.0, "invalid numeric input preserves the value"
            QtTest.QTest.keyClick(line, QtCore.Qt.Key.Key_Return)
            assert tb.wait_for_commands()
            assert abs(attr().Get() - 5.0) < 1e-6
            self.snapshot("numeric_double_click_committed")
            stageviz.command.undo()
            assert tb.wait_for_commands() and abs(attr().Get() - baseline) < 1e-6
            stageviz.command.redo()
            assert tb.wait_for_commands() and abs(attr().Get() - 5.0) < 1e-6
        finally:
            for shortcut in shortcuts:
                shortcut.setEnabled(False)
                shortcut.deleteLater()
        tree, spin, line = self.editor()
        decimal = spin.locale().decimalPoint()
        QtTest.QTest.mouseDClick(line, QtCore.Qt.MouseButton.LeftButton, pos=line.rect().center())
        QtTest.QTest.keyClicks(line, "0" + decimal + "25")
        assert abs(spin.value() - .25) < 1e-8 and not line.isReadOnly(), spin.value()
        assert tree.currentItem().text(0) == "inputs:specular", "typing must not jump to another row"
        QtTest.QTest.keyClick(line, QtCore.Qt.Key.Key_Return)
        assert tb.wait_until(lambda: abs(attr().Get() - .25) < 1e-6)
        tree, spin, line = self.editor()
        # Focus is released after each scrub. Reacquire delegate editors after
        # asynchronous USD updates rather than retaining deleted Qt wrappers.
        stageviz.command.clear()
        values = [attr().Get()]
        for _ in range(2):
            tree, spin, line = self.editor()
            start = QtCore.QPoint(max(4, line.width()//2), line.height()//2)
            end = start + QtCore.QPoint(30, 0)
            QtTest.QTest.mousePress(line, QtCore.Qt.MouseButton.LeftButton, pos=start)
            event = QtGui.QMouseEvent(QtCore.QEvent.Type.MouseMove, QtCore.QPointF(end),
                                     QtCore.QPointF(line.mapToGlobal(end)), QtCore.Qt.MouseButton.NoButton,
                                     QtCore.Qt.MouseButton.LeftButton, QtCore.Qt.KeyboardModifier.NoModifier)
            QtWidgets.QApplication.sendEvent(line, event)
            assert line.cursor().shape() == QtCore.Qt.CursorShape.SizeHorCursor
            assert spin.cursor().shape() == QtCore.Qt.CursorShape.SizeHorCursor
            expected = spin.value()
            QtTest.QTest.mouseRelease(line, QtCore.Qt.MouseButton.LeftButton, pos=end)
            assert tb.wait_until(lambda: abs(attr().Get() - expected) < 1e-6)
            focus = QtWidgets.QApplication.focusWidget()
            assert not (isinstance(focus, QtWidgets.QDoubleSpinBox) or
                        (focus is not None and isinstance(focus.parentWidget(), QtWidgets.QDoubleSpinBox))), "scrubbing releases numeric keyboard focus"
            assert expected > values[-1], (expected, values)
            values.append(expected)
        stageviz.command.undo()
        assert tb.wait_until(lambda: abs(attr().Get() - values[1]) < 1e-6)
        tree, spin, line = self.editor()
        assert abs(spin.value() - values[1]) < 1e-6, "undo refreshes the numeric editor"
        stageviz.command.undo()
        assert tb.wait_until(lambda: abs(attr().Get() - values[0]) < 1e-6)
        stageviz.command.redo()
        assert tb.wait_until(lambda: abs(attr().Get() - values[1]) < 1e-6)
        # Manual entry starts only with an explicit double-click.
        tree, spin, line = self.editor()
        QtTest.QTest.mouseDClick(line, QtCore.Qt.MouseButton.LeftButton, pos=line.rect().center())
        QtTest.QTest.keyClicks(line, "0" + decimal + "5")
        assert abs(spin.value() - .5) < 1e-8
        QtTest.QTest.keyClick(line, QtCore.Qt.Key.Key_Return)
        assert tb.wait_until(lambda: abs(attr().Get() - .5) < 1e-6)
        self.tree().setFocus()
        tb.process_events(100)
        self.snapshot("numeric_entry_complete")
        print("PASS numeric replacement, row focus, repeated scrub editor lifetime, undo/redo and keyboard commit")

    def exercise_gizmo_panel(self):
        QtCore, _, QtTest, QtWidgets = tb.qt()
        root = tb.viewer()
        stageviz.command.new_prim("/World", "TestSphere", type_name="Sphere")
        path = "/World/TestSphere"
        assert tb.wait_until(lambda: bool(stageviz.session().stage().GetPrimAtPath(path)))
        self.activate_mode("Move")
        tb.process_events(100)

        panel = tb.find_widget("panelWidget", QtWidgets.QStackedWidget, root)
        frame = tb.find_widget("frame", QtWidgets.QFrame, root)
        fields = [tb.find_widget("value" + axis, QtWidgets.QDoubleSpinBox, root) for axis in "XYZ"]
        assert panel.currentIndex() == 1 and frame.isVisible(), "selected object shows Move panel"

        fields[0].setValue(5.0)
        tb.process_events(75)
        matrix = lambda: stageviz.session().stage().GetPrimAtPath(path).GetAttribute("xformOp:transform").Get()
        assert abs(matrix()[3][0] - 5.0) < 1e-6, "numeric Move authors its preview"
        fields[0].setValue(8.0)
        tb.process_events(75)
        assert abs(matrix()[3][0] - 8.0) < 1e-6, "successive numeric values replace the preview"
        assert not frame.isHidden(), "gizmo panel remains visible while editing values"
        self.snapshot("gizmo_move_numeric")

        # Exercise the viewport's normal click-to-deselect path as well as the
        # command API; this is where a stale operation page used to linger.
        viewport = self.viewport()
        QtTest.QTest.mouseClick(viewport, QtCore.Qt.MouseButton.LeftButton, pos=QtCore.QPoint(4, 4))
        assert tb.wait_until(lambda: not stageviz.session().paths())
        assert panel.currentIndex() == 0 and not frame.isVisible(), (
            f"deselect hides the gizmo panel (page={panel.currentIndex()}, visible={frame.isVisible()})")
        assert [field.value() for field in fields] == [0.0, 0.0, 0.0], "deselect resets Move values"

        stageviz.command.select_paths([path])
        tb.process_events(75)
        self.activate_mode("Scale")
        tb.process_events(75)
        assert panel.currentIndex() == 1 and frame.isVisible(), "selected object shows Scale panel"
        assert [field.value() for field in fields] == [1.0, 1.0, 1.0], "Scale starts at neutral factors"
        fields[0].setValue(2.0)
        tb.process_events(75)
        fields[0].setValue(3.0)
        tb.process_events(75)
        scaled = matrix()
        assert abs(scaled[0][0] - 3.0) < 1e-6, "successive numeric Scale values replace the preview"
        assert abs(scaled[3][0] - 8.0) < 1e-6, "Scale preserves the translated pivot"
        stageviz.command.select_paths([])
        tb.process_events(75)
        assert panel.currentIndex() == 0 and not frame.isVisible(), "deselect hides Scale panel"
        assert [field.value() for field in fields] == [1.0, 1.0, 1.0], "deselect resets Scale values"
        self.snapshot("gizmo_scale_deselected")

        # Switching selection must refresh the numeric baseline before a
        # multi-object edit. Otherwise a stale value from the prior object is
        # treated as the lead object's starting TRS and the delta jumps.
        self.activate_mode("Move")
        stageviz.command.select_paths([path])
        tb.process_events(75)
        fields[0].setValue(8.0)
        tb.process_events(75)

        second_path = "/World/SecondSphere"
        stageviz.command.new_prim("/World", "SecondSphere", type_name="Sphere")
        assert tb.wait_until(lambda: list(stageviz.session().paths()) == [second_path])
        assert tb.wait_until(lambda: abs(fields[0].value()) < 1e-6), (
            "new selection refreshes the panel from the new object's transform")

        stageviz.command.select_paths([path, second_path])
        tb.process_events(75)
        assert list(stageviz.session().paths()) == [path, second_path]
        assert abs(fields[0].value()) < 1e-6, "multi-selection panel shows the most recently selected object's X value"
        fields[0].setValue(1.0)
        tb.process_events(75)
        assert abs(matrix()[3][0] - 9.0) < 1e-6, "numeric delta moves the first selected sphere by one unit"
        second_matrix = lambda: stageviz.session().stage().GetPrimAtPath(second_path).GetAttribute(
            "xformOp:transform").Get()
        assert abs(second_matrix()[3][0] - 1.0) < 1e-6, "numeric delta moves the active sphere by one unit"
        self.snapshot("gizmo_multiselection_numeric")

        # Match the Outliner workflow: select World, then add a sibling prim.
        # The clicked Cube row must become the active selection even though Qt
        # reports selected rows in visual tree order.
        cube_path = "/Cube"
        stageviz.command.new_prim("/", "Cube", type_name="Cube")
        assert tb.wait_until(lambda: list(stageviz.session().paths()) == [cube_path])
        fields[0].setValue(17.0)
        tb.process_events(75)
        tree = tb.find_widget("outlinerTree", QtWidgets.QTreeWidget, root)
        world_item = tree.findItems("World", QtCore.Qt.MatchFlag.MatchExactly | QtCore.Qt.MatchFlag.MatchRecursive, 0)[0]
        cube_item = tree.findItems("Cube", QtCore.Qt.MatchFlag.MatchExactly | QtCore.Qt.MatchFlag.MatchRecursive, 0)[0]
        QtTest.QTest.mouseClick(tree.viewport(), QtCore.Qt.MouseButton.LeftButton,
                                pos=tree.visualItemRect(world_item).center())
        tb.process_events(75)
        QtTest.QTest.mouseClick(tree.viewport(), QtCore.Qt.MouseButton.LeftButton,
                                QtCore.Qt.KeyboardModifier.ControlModifier,
                                tree.visualItemRect(cube_item).center())
        tb.process_events(75)
        assert list(stageviz.session().paths()) == ["/World", cube_path], (
            "the Outliner keeps its current selected row last")
        assert tree.currentItem() is cube_item, "the clicked Cube row is the current Outliner item"
        assert abs(fields[0].value() - 17.0) < 1e-6, "the active Cube supplies the panel TRS values"
        self.snapshot("gizmo_outliner_active_prim")
        print("PASS gizmo panel selection refresh, numeric multi-selection delta, Move/Scale and deselection")


def run(disposable=False):
    test = NumericEditorTest(disposable=disposable)
    try:
        test.setup()
        test.exercise()
        test.exercise_keypad()
        test.exercise_gizmo_panel()
        test.exercise_shortcuts()
    finally:
        test.cleanup()
    return str(test.directory)
