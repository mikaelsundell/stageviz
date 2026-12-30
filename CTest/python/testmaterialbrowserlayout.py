# SPDX-License-Identifier: BSD-3-Clause
"""Collapsed material panels and browsing position survive modal saves and reshow."""
import json
from pathlib import Path
import sys
import tempfile

import stageviz
from pxr import Sdf, Usd, UsdShade
from PySide6 import QtCore, QtWidgets

sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def run(disposable=False):
    assert disposable, 'requires a disposable app'
    directory = Path(tempfile.mkdtemp(prefix='stageviz-browser-layout-'))
    session = stageviz.session()
    assert session.newStage()
    session.setPreserveState(False)
    fixture = Usd.Stage.CreateInMemory()
    for index in range(36):
        path = '/Materials/Paint%02d' % index
        material = UsdShade.Material.Define(fixture, path)
        shader = UsdShade.Shader.Define(fixture, path + '/Surface')
        shader.CreateIdAttr('UsdPreviewSurface')
        shader.CreateInput('diffuseColor', Sdf.ValueTypeNames.Color3f).Set((.2, .4, .6))
        material.CreateSurfaceOutput().ConnectToSource(shader.CreateOutput('surface', Sdf.ValueTypeNames.Token))
    stageviz.command.merge_stage(fixture)
    assert tb.wait_for_commands()
    assert session.saveToFile(str(directory / 'first.usda'))
    assert tb.trigger_action('materialEditor')
    qt_roots = list(QtWidgets.QApplication.allWidgets())
    editor = tb.find_widget('materialDialog')
    assert editor is not None
    assert tb.wait_until(editor.isVisible)
    editor.findChild(QtWidgets.QToolButton, 'follow').setChecked(True)
    stageviz.command.select_paths(['/Materials/Paint00'])
    assert tb.wait_for_commands()
    tb.process_events(200)
    outer = editor.findChild(QtWidgets.QSplitter, 'splitter')
    browser = editor.findChild(QtWidgets.QSplitter, 'browserSplitter')
    content = editor.widget()
    assert content.minimumWidth() == 480
    initial_size = editor.size()
    editor.resize(600, editor.height())
    tb.process_events(40)
    swatches_width, properties_width = outer.sizes()
    editor.resize(content.minimumWidth(), editor.height())
    tb.process_events(40)
    assert content.width() == 480, content.width()
    narrow_swatches, narrow_properties = outer.sizes()
    assert swatches_width - narrow_swatches > abs(properties_width - narrow_properties), (
        (swatches_width, properties_width), (narrow_swatches, narrow_properties))
    assert editor.grab().save(str(directory / 'compact.png'))
    editor.resize(initial_size)
    tb.process_events(40)
    sizes = browser.sizes()
    assert sizes[0] > 0 and sizes[1] == 0, sizes
    icons = editor.findChild(QtWidgets.QListWidget, 'icons')
    assert icons is not None and icons.isVisible()
    selected = [item.text() for item in icons.selectedItems()]
    # Exercise the signal emitted before the OS starts its native drag loop.
    material_browser = editor.findChild(QtWidgets.QWidget, 'browserWidget')
    assert QtCore.QMetaObject.invokeMethod(material_browser, 'materialDragStarted')
    assert browser.sizes()[1] > 0, 'starting the drag reveals the network without a drop'
    assert [item.text() for item in icons.selectedItems()] == selected
    assert editor.grab().save(str(directory / 'network-revealed.png'))
    tb.snapshot_qt_state('network-revealed-by-drag')
    outer.setSizes([outer.width(), 0])
    browser.setSizes([browser.height(), 0])
    tb.process_events(150)
    scroll = icons.verticalScrollBar()
    assert scroll.maximum() > 0
    scroll.setValue(scroll.maximum() // 2)
    tb.process_events(150)

    def state():
        return dict(splitters={s.objectName(): s.sizes() for s in editor.findChildren(QtWidgets.QSplitter)},
                    scroll=icons.verticalScrollBar().value(),
                    selected=[item.text() for item in icons.selectedItems()],
                    selection=session.paths(), size=[editor.width(), editor.height()])

    baseline = state()
    assert baseline['splitters']['splitter'][1] == 0
    assert baseline['splitters']['browserSplitter'][1] == 0
    assert baseline['scroll'] > 0 and baseline['selected']
    assert editor.grab().save(str(directory / 'before.png'))
    tb.snapshot_qt_state('collapsed-browser-before-save')
    records = []

    def check(label):
        tb.process_events(300)
        after = state()
        (directory / (label + '-state.json')).write_text(json.dumps(dict(before=baseline, after=after), indent=2))
        assert editor.grab().save(str(directory / (label + '.png')))
        tb.snapshot_qt_state(label)
        assert after == baseline, (label, baseline, after)
        records.append(dict(label=label, state=after))

    # Exercise the viewer save action, rather than only the Session entry point.
    assert tb.trigger_action('fileLayerSaveAll')
    check('ordinary-resave')

    # Use Qt's file dialog so the regression can drive the real modal Save As
    # action without relying on a native operating-system dialog's widget tree.
    attribute = QtCore.Qt.ApplicationAttribute.AA_DontUseNativeDialogs
    original = QtWidgets.QApplication.testAttribute(attribute)
    QtWidgets.QApplication.setAttribute(attribute, True)
    timer = QtCore.QTimer()
    timer.setInterval(25)
    modal_seen = []
    modal_ticks = [0]
    failures = []

    def accept_save():
        dialog = QtWidgets.QApplication.activeModalWidget()
        if isinstance(dialog, QtWidgets.QFileDialog):
            modal_ticks[0] += 1
            if editor.isVisible() and modal_ticks[0] < 100:
                return
            try:
                modal_seen.append(not editor.isVisible())
                dialog.setDirectory(str(directory))
                dialog.selectFile('resaved.usda')
                dialog.findChild(QtWidgets.QLineEdit, 'fileNameEdit').setText('resaved.usda')
                QtCore.QMetaObject.invokeMethod(dialog, 'accept', QtCore.Qt.ConnectionType.QueuedConnection)
            except Exception as exc:
                failures.append(str(exc))
                dialog.reject()
            timer.stop()

    def cancel_stuck_dialog():
        for dialog in QtWidgets.QApplication.topLevelWidgets():
            if isinstance(dialog, QtWidgets.QDialog) and dialog.isVisible() and dialog.isModal():
                failures.append('save dialog did not finish')
                dialog.reject()

    timer.timeout.connect(accept_save)
    timer.start()
    QtCore.QTimer.singleShot(10000, cancel_stuck_dialog)
    try:
        assert tb.trigger_action('fileLayerSaveAs')
    finally:
        timer.stop()
        QtWidgets.QApplication.setAttribute(attribute, original)
    assert modal_seen and all(modal_seen) and not failures, (modal_seen, failures)
    assert tb.wait_until(editor.isVisible)
    assert Path(session.filename()) == directory / 'resaved.usda', session.filename()
    check('modal-save-as')

    editor.hide()
    assert tb.trigger_action('materialEditor')
    assert tb.wait_until(editor.isVisible)
    check('close-and-reopen')
    (directory / 'results.json').write_text(json.dumps(records, indent=2))
    assert qt_roots
    print('PASS: collapsed material panels and scrolled browser survive resave', directory)
