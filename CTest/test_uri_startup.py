#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Load a synthetic URI resolver before Ar, without PXR_PLUGINPATH_NAME."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).parent / 'benchmark'))
from mcp_runtime import qt_runtime_environment


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--app', required=True)
    parser.add_argument('--configuration', required=True)
    parser.add_argument('--resolver', required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='stageviz-uri-') as directory:
        root = Path(directory)
        plugins = root / 'plugins' / 'resolver' / 'resources'
        plugins.mkdir(parents=True)
        (plugins / 'plugInfo.json').write_text(json.dumps({'Plugins': [{
            'Type': 'library', 'Name': 'stageviz_test_uri_resolver', 'Root': '.',
            'LibraryPath': str(Path(args.resolver).resolve()), 'ResourcePath': '.',
            'Info': {'Types': {'StagevizTestUriResolver': {
                'bases': ['ArDefaultResolver'], 'uriSchemes': ['svtest', 'http']}}},
        }]}))
        (root / 'world.usda').write_text('''#usda 1.0
(defaultPrim = "World")
 def Xform "World" (
     references = @component.usda@</Component>
 ) {}
''')
        (root / 'component.usda').write_text('#usda 1.0\ndef Xform "Component" {\n def Sphere "Shape" {}\n}\n')
        environment = qt_runtime_environment(os.environ, args.configuration, Path(args.app))
        environment.pop('PXR_PLUGINPATH_NAME', None)
        environment.pop('PXR_DISABLE_STANDARD_PLUG_SEARCH_PATH', None)
        environment['STAGEVIZ_PLUGIN_PATH'] = str(root / 'plugins')
        environment['STAGEVIZ_TEST_URI_ROOT'] = str(root)
        environment['STAGEVIZ_TEST_SETTINGS_DIR'] = str(root / 'settings')
        result = root / 'result.txt'
        uri = 'svtest://fixture/world.usda?local=1'
        check = '''import os, subprocess, sys
from pxr import Ar, Plug, Tf
builtin = Plug.Registry().GetPluginWithName('stageviz_http_resolver')
assert builtin.GetMetadataForType(Tf.Type.FindByName('StagevizHttpResolver'))['uriSchemes'] == ['https']
session = stageviz.session()
session.setPreserveState(True)
assert session.filename() == URI, session.filename()
assert session.stage().GetRootLayer().identifier == URI
assert session.stage().GetPrimAtPath('/World/Shape'), str(session.stage().GetCompositionErrors())
assert Ar.GetResolver().GetExtension(URI) == 'usda'
assert str(Ar.GetResolver().Resolve(URI))
assert 'PXR_DISABLE_STANDARD_PLUG_SEARCH_PATH' not in os.environ
child = subprocess.run([TEST_PYTHON, '-c', 'import os; assert "PXR_DISABLE_STANDARD_PLUG_SEARCH_PATH" not in os.environ'], capture_output=True)
assert child.returncode == 0, child.stderr
session.viewState().setExposure(1.0)
assert session.reload()
assert session.filename() == URI
assert not session.save(URI)
assert not session.copy(URI)
assert not session.flatten(URI)
assert session.save(LOCAL)
assert Path(session.filename()) == Path(LOCAL), session.filename()
assert session.stage().GetPrimAtPath('/World/Shape'), str(session.stage().GetCompositionErrors())
assert session.save(LOCAL)
assert session.close()
# A local root may reference a URI asset too, using the normal undoable API.
import sys
sys.path.insert(0, TEST_HELPERS)
import testbench as tb
assert session.newStage()
stageviz.command.new_reference('/World', 'Remote', URI)
assert tb.wait_for_commands()
assert session.stage().GetPrimAtPath('/World/Remote/Shape')
stageviz.command.undo()
assert tb.wait_for_commands()
assert not session.stage().GetPrimAtPath('/World/Remote')
stageviz.command.redo()
assert tb.wait_for_commands()
assert session.stage().GetPrimAtPath('/World/Remote/Shape')
stageviz.command.add_sublayer(URI)
assert tb.wait_for_commands()
assert URI in session.stage().GetRootLayer().subLayerPaths
assert session.stage().GetPrimAtPath('/World/Shape'), str(session.stage().GetCompositionErrors())
stageviz.command.undo()
assert tb.wait_for_commands()
assert URI not in session.stage().GetRootLayer().subLayerPaths
stageviz.command.redo()
assert tb.wait_for_commands()
assert URI in session.stage().GetRootLayer().subLayerPaths
assert session.save(LOCAL_REFERENCING)
assert session.close()
assert session.load(LOCAL_REFERENCING)
assert session.stage().GetPrimAtPath('/World/Remote/Shape')
assert session.close()
# Open Location exercises the same URI through the UI rather than --open.
try:
    from PySide6 import QtGui, QtWidgets
except ImportError:
    from PyQt6 import QtGui, QtWidgets
window = stageviz.application().window()
action = window.findChild(QtGui.QAction, 'fileOpenLocation')
assert action is not None and action.isEnabled()
def accept_location():
    dialog = window.findChild(QtWidgets.QInputDialog, 'openLocationDialog')
    assert dialog is not None
    dialog.setTextValue(URI)
    dialog.accept()
QtCore.QTimer.singleShot(100, accept_location)
action.trigger()
assert session.filename() == URI
assert session.stage().GetPrimAtPath('/World/Shape'), str(session.stage().GetCompositionErrors())
assert session.close()
assert not list(ROOT.glob('svtest*'))
'''
        code = '''import traceback
from pathlib import Path
try:
    from PySide6 import QtCore
except ImportError:
    from PyQt6 import QtCore
URI, LOCAL, ROOT = %r, %r, Path(%r)
TEST_HELPERS, LOCAL_REFERENCING, TEST_PYTHON = %r, %r, %r
try:
%s
    Path(%r).write_text('passed')
except BaseException:
    Path(%r).write_text(traceback.format_exc())
finally:
    QtCore.QCoreApplication.quit()
''' % (uri, str(root / 'saved.usda'), str(root), str(Path(__file__).parent / 'python'), str(root / 'referencing.usda'), sys.executable,
       '\n'.join('    ' + line for line in check.splitlines()), str(result), str(result))
        completed = subprocess.run([args.app, '--no-startup', '--open', uri, '--execute', code],
                                   env=environment, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
        message = result.read_text() if result.exists() else 'Missing URI test result'
        assert completed.returncode == 0 and message == 'passed', 'Exit %s: %s\n%s' % (completed.returncode, message, completed.stdout.decode(errors='replace'))
    print('URI resolver startup, open, references, reload, child environment and local Save As passed')


if __name__ == '__main__':
    main()
