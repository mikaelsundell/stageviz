# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell
"""Verify stage metadata editing, undo and timeline refresh."""

from pathlib import Path
import sys

import stageviz
from pxr import UsdGeom

sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def run(disposable=False):
    assert disposable
    core, _, test, widgets = tb.qt()
    session = stageviz.session()
    assert session.newStage()
    assert tb.wait_for_commands()
    stage = session.stage()
    root = stage.GetRootLayer()
    original = root.ExportToString()
    viewer = tb.viewer()

    def field(name, widget_type=widgets.QLineEdit):
        return viewer.findChild(widget_type, "stageMetadata_" + name)

    def edit_number(name, value):
        editor = field(name)
        assert editor is not None
        editor.setFocus()
        editor.setText(editor.locale().toString(value))
        test.QTest.keyClick(editor, core.Qt.Key.Key_Return)
        assert tb.wait_for_commands()

    edit_number("metersPerUnit", 0.01)
    assert UsdGeom.GetStageMetersPerUnit(stage) == 0.01
    stageviz.command.undo()
    assert tb.wait_for_commands() and root.ExportToString() == original
    expected_units = UsdGeom.GetStageMetersPerUnit(stage)
    assert tb.wait_until(lambda: abs(field("metersPerUnit").locale().toDouble(
        field("metersPerUnit").text())[0] - expected_units) < 1e-12)
    stageviz.command.redo()
    assert tb.wait_for_commands() and UsdGeom.GetStageMetersPerUnit(stage) == 0.01

    axes = field("upAxis", widgets.QComboBox)
    axes.setCurrentText("Y")
    axes.textActivated.emit("Y")
    assert tb.wait_for_commands() and UsdGeom.GetStageUpAxis(stage) == "Y"
    stageviz.command.undo()
    assert tb.wait_for_commands() and UsdGeom.GetStageUpAxis(stage) == "Z"

    edit_number("endTimeCode", 72.0)
    assert stage.GetEndTimeCode() == 72.0
    assert not stage.HasAuthoredMetadata("startTimeCode")
    stageviz.command.set_stage_time_code_range(12.0, 96.0)
    assert tb.wait_for_commands() and (stage.GetStartTimeCode(), stage.GetEndTimeCode()) == (12.0, 96.0)
    assert tb.wait_until(lambda: viewer.findChild(widgets.QLineEdit, "range").text() == "12 – 96")
    stageviz.command.set_stage_time_codes_per_second(48.0)
    assert tb.wait_for_commands() and stage.GetTimeCodesPerSecond() == 48.0
    assert tb.wait_until(lambda: field("timeCodesPerSecond").text() == "48")
    stageviz.command.undo()
    assert tb.wait_for_commands() and stage.GetTimeCodesPerSecond() == 24.0
    assert not stage.HasAuthoredMetadata("timeCodesPerSecond")
    stageviz.command.redo()
    assert tb.wait_for_commands() and stage.GetTimeCodesPerSecond() == 48.0
    stageviz.command.undo()
    assert tb.wait_for_commands()
    stageviz.command.undo()
    assert tb.wait_for_commands()
    assert not stage.HasAuthoredMetadata("startTimeCode")
    assert stage.GetEndTimeCode() == 72.0
    assert tb.wait_until(lambda: viewer.findChild(widgets.QLineEdit, "range").text() == "0 – 72")
    stageviz.command.redo()
    assert tb.wait_for_commands() and (stage.GetStartTimeCode(), stage.GetEndTimeCode()) == (12.0, 96.0)

    for command, args in (
        (stageviz.command.set_stage_meters_per_unit, (0.0,)),
        (stageviz.command.set_stage_time_codes_per_second, (-1.0,)),
        (stageviz.command.set_stage_time_code_range, (1.0, float("inf"))),
    ):
        try:
            command(*args)
        except ValueError:
            pass
        else:
            raise AssertionError((command.__name__, args))
    tb.snapshot_qt_state("stage metadata edited and restored")
