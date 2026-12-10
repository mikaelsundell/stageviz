# SPDX-License-Identifier: BSD-3-Clause
"""Exercise USDZ exports through the real file dialogs in a disposable app."""
import json
from pathlib import Path
import sys
import tempfile
import zipfile

import stageviz
from pxr import Sdf, Usd, UsdGeom, UsdShade
from PySide6 import QtCore, QtGui, QtWidgets

sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def run(disposable=False):
    assert disposable, 'requires a disposable app'
    directory = Path(tempfile.mkdtemp(prefix='stageviz-usdz-export-'))
    texture = directory / 'texture.png'
    image = QtGui.QImage(4, 4, QtGui.QImage.Format.Format_RGB32)
    image.fill(QtGui.QColor(30, 190, 80))
    assert image.save(str(texture))
    session = stageviz.session()
    assert session.newStage()
    session.setPreserveState(False)
    fixture = Usd.Stage.CreateInMemory()
    material = UsdShade.Material.Define(fixture, '/Looks/Paint')
    shader = UsdShade.Shader.Define(fixture, '/Looks/Paint/Texture')
    shader.CreateIdAttr('UsdUVTexture')
    shader.CreateInput('file', Sdf.ValueTypeNames.Asset).Set(Sdf.AssetPath(str(texture)))
    for name in ('Shown', 'Other', 'Hidden'):
        cube = UsdGeom.Cube.Define(fixture, '/' + name)
        UsdShade.MaterialBindingAPI.Apply(cube.GetPrim()).Bind(material)
        if name == 'Hidden':
            cube.MakeInvisible()
    stageviz.command.merge_stage(fixture)
    assert tb.wait_for_commands()
    stage = session.stage()
    session.selection().updatePaths(['/Shown'])
    before = stage.GetRootLayer().ExportToString()
    filename = session.filename()
    attribute = QtCore.Qt.ApplicationAttribute.AA_DontUseNativeDialogs
    original = QtCore.QCoreApplication.testAttribute(attribute)
    QtCore.QCoreApplication.setAttribute(attribute, True)
    records = []
    try:
        for action, name in (('fileExportAll', 'all'), ('fileExportSelected', 'selected'), ('fileExportVisible', 'visible')):
            output = directory / (name + '.usdz')
            errors = []
            handled = []

            def choose():
                dialog = QtWidgets.QApplication.activeModalWidget()
                if not isinstance(dialog, QtWidgets.QFileDialog):
                    QtCore.QTimer.singleShot(20, choose)
                    return
                try:
                    filters = list(dialog.nameFilters())
                    package = next(value for value in filters if value.startswith('USDZ Package'))
                    assert '*.usdz' in package
                    dialog.selectNameFilter(package)
                    tb.process_events(100)
                    dialog.setDirectory(str(directory))
                    dialog.findChild(QtWidgets.QLineEdit, 'fileNameEdit').setText(output.name)
                    tb.snapshot_qt_state(name + '-export-dialog')
                    handled.append(filters)
                    dialog.findChild(QtWidgets.QLineEdit, 'fileNameEdit').setText(output.name)
                    QtCore.QMetaObject.invokeMethod(dialog, 'accept', QtCore.Qt.ConnectionType.QueuedConnection)
                except Exception as error:
                    errors.append(str(error))
                    dialog.reject()

            QtCore.QTimer.singleShot(0, choose)
            assert tb.trigger_action(action)
            assert not errors and handled and output.is_file(), (errors, handled)
            with zipfile.ZipFile(output) as package:
                assert any(package.read(path) == texture.read_bytes() for path in package.namelist() if path.endswith('.png'))
            packaged = Usd.Stage.Open(str(output))
            assert packaged.GetPrimAtPath('/Shown') and packaged.GetPrimAtPath('/Looks/Paint')
            if name == 'selected':
                assert not packaged.GetPrimAtPath('/Other') and not packaged.GetPrimAtPath('/Hidden')
            if name == 'visible':
                assert packaged.GetPrimAtPath('/Other') and not packaged.GetPrimAtPath('/Hidden')
            assert session.stage() == stage and session.filename() == filename
            assert session.paths() == ['/Shown'] and stage.GetRootLayer().ExportToString() == before
            assert tb.viewer().grab().save(str(directory / (name + '.png')))
            records.append(dict(action=action, output=str(output), filters=handled[0]))
        texture.rename(directory / 'moved-texture.png')
        for record in records:
            packaged = Usd.Stage.Open(record['output'])
            value = packaged.GetPrimAtPath('/Looks/Paint/Texture').GetAttribute('inputs:file').Get()
            assert '.usdz[' in value.resolvedPath, 'package resolves texture internally without source file'
        stageviz.command.undo()
        assert tb.wait_for_commands() and not stage.GetPrimAtPath('/Shown'), 'exports preserve native undo history'
        stageviz.command.redo()
        assert tb.wait_for_commands() and stage.GetPrimAtPath('/Shown')
        (directory / 'results.json').write_text(json.dumps(records, indent=2))
        print('PASS USDZ All/Selected/Visible exports preserve source and include textures', directory)
    finally:
        QtCore.QCoreApplication.setAttribute(attribute, original)
