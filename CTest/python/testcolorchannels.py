# SPDX-License-Identifier: BSD-3-Clause
"""Editor-side component changes submit complete values with authored undo/redo."""
import json
from pathlib import Path
import sys
import tempfile

import stageviz
from pxr import Gf, UsdShade

sys.path.insert(0, str(Path(__file__).parent))
import testbench as tb


def run(disposable=False, cleanup=True):
    assert disposable, 'color reset checks replace the stage; use a disposable app'
    session = stageviz.session()
    directory = Path(tempfile.mkdtemp(prefix='stageviz-color-channels-'))
    assert session.newStage()
    try:
        stageviz.command.new_material('/World', 'Paint')
        assert tb.wait_for_commands()
        material = UsdShade.Material(session.stage().GetPrimAtPath('/World/Paint'))
        shader = material.ComputeSurfaceSource()[0]
        assert shader
        stageviz.command.add_attributes([str(shader.GetPath())], 'inputs:diffuseColor', 'color3f', True)
        assert tb.wait_for_commands()
        attr = shader.GetInput('diffuseColor').GetAttr()
        path = str(attr.GetPath())
        initial = Gf.Vec3f(.2, .4, .6)
        # The simple command value converter accepts Vec3d, not Vec3f. Author
        # only this float-color fixture through USD; exercise resets via commands.
        attr.Set(initial)
        stageviz.command.select_paths([str(shader.GetPath())])
        assert tb.wait_for_commands()
        for invalid in ('/World', path + '_missing'):
            try:
                stageviz.command.set_attribute_values({invalid: (.1, .2, .3)})
            except ValueError:
                pass
            else:
                raise AssertionError('Invalid attribute mapping accepted')
        for channel in range(3):
            stageviz.command.clear()
            modified = list(attr.Get())
            modified[channel] = .18
            stageviz.command.set_attribute_values({path: modified})
            assert tb.wait_for_commands()
            expected = Gf.Vec3f(initial)
            expected[channel] = .18
            assert Gf.IsClose(attr.Get(), expected, 1e-6)
            QtCore, _, _, QtWidgets = tb.qt()
            tree = tb.find_widget('propertyTree', QtWidgets.QTreeWidget, tb.viewer())
            assert tb.wait_until(lambda: bool(tree.findItems(
                'inputs:diffuseColor', QtCore.Qt.MatchFlag.MatchExactly | QtCore.Qt.MatchFlag.MatchRecursive, 0)))
            row = tree.findItems('inputs:diffuseColor', QtCore.Qt.MatchFlag.MatchExactly | QtCore.Qt.MatchFlag.MatchRecursive, 0)[0]
            tree.expandItem(row.parent())
            tb.process_events(50)
            row = tree.findItems('inputs:diffuseColor', QtCore.Qt.MatchFlag.MatchExactly | QtCore.Qt.MatchFlag.MatchRecursive, 0)[0]
            tree.expandItem(row)
            tb.process_events(50)
            row = tree.findItems('inputs:diffuseColor', QtCore.Qt.MatchFlag.MatchExactly | QtCore.Qt.MatchFlag.MatchRecursive, 0)[0]
            assert [row.child(i).text(0) for i in range(3)] == ['R', 'G', 'B']
            for index in range(3):
                assert abs(tree.itemWidget(row.child(index), 1).value() - expected[index]) < 1e-6
            tree.scrollToItem(row)
            tb.process_events(50)
            label = 'reset_' + 'RGB'[channel]
            (directory / (label + '.json')).write_text(json.dumps(tb.snapshot_qt_state(label), indent=2))
            assert tb.viewer().grab().save(str(directory / (label + '.png')))
            stageviz.command.undo()
            assert tb.wait_for_commands() and Gf.IsClose(attr.Get(), initial, 1e-6)
            stageviz.command.redo()
            assert tb.wait_for_commands() and Gf.IsClose(attr.Get(), expected, 1e-6)
            stageviz.command.undo()
            assert tb.wait_for_commands() and Gf.IsClose(attr.Get(), initial, 1e-6)
        stageviz.command.add_attributes([str(shader.GetPath())], 'user:vector', 'double3', True)
        assert tb.wait_for_commands()
        vector_path = str(shader.GetPath()) + '.user:vector'
        stageviz.command.set_attribute_values([vector_path], (1, 2, 3))
        assert tb.wait_for_commands()
        vector = session.stage().GetAttributeAtPath(vector_path)
        stageviz.command.clear()
        stageviz.command.set_attribute_values({path: (.18, .4, .6), vector_path: (1, 0, 3)})
        assert tb.wait_for_commands()
        assert Gf.IsClose(attr.Get(), Gf.Vec3f(.18, .4, .6), 1e-6)
        assert vector.Get() == Gf.Vec3d(1, 0, 3)
        stageviz.command.undo()
        assert tb.wait_for_commands() and Gf.IsClose(attr.Get(), initial, 1e-6)
        assert vector.Get() == Gf.Vec3d(1, 2, 3), 'one undo restores each full value'
        stageviz.command.clear_attribute_values([path])
        assert tb.wait_for_commands() and not attr.HasAuthoredValueOpinion()
        assert session.stage().GetAttributeAtPath(path), 'clear retains the input slot'
        stageviz.command.undo()
        assert tb.wait_for_commands() and Gf.IsClose(attr.Get(), initial, 1e-6)
        print('COLOR_CHANNEL_CHECKPOINT ' + json.dumps(dict(shader=str(shader.GetPath()),
              attribute=attr.GetName(), selection=list(session.paths()))))
        print('PASS full-value component edits, parent clear, presentation and undo/redo; evidence:', directory)
        return True
    finally:
        if cleanup:
            assert session.newStage()
