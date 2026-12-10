# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Root companion state, save prompts and round trips in a disposable viewer."""
from pathlib import Path
import json
import runpy
import stageviz
from pxr import Sdf, Usd, UsdGeom

_base = runpy.run_path(str(Path(__file__).with_name('testviewport.py')),
                      init_globals={'_VIEWPORT_AUTORUN': False})
tb = _base['tb']


class PreserveStateTest(_base['ViewportTest']):
    def action(self, name):
        _, QtGui, _, _ = tb.qt()
        action = tb.viewer().findChild(QtGui.QAction, name)
        assert action is not None, name
        return action

    def settled(self):
        assert tb.wait_for_commands()
        tb.process_events(100)

    def setup(self):
        assert self.disposable
        session = stageviz.session()
        self.original_filename = session.filename()
        self.original_selection = list(session.paths())
        self.original_preserve = self.action('filePreserveState').isChecked()
        QtCore = tb.qt()[0]
        self.original_non_native_dialogs = QtCore.QCoreApplication.testAttribute(QtCore.Qt.ApplicationAttribute.AA_DontUseNativeDialogs)
        self.fixture = self.directory / 'root.usda'
        self.sidecar = Path(self.fixture.as_posix() + '.session')
        self.layer = self.directory / 'edit.usda'
        self.asset = self.directory / 'asset.usda'
        self.layer.write_text('#usda 1.0\ndef Xform "LayerPrim" { }\n')
        asset = Usd.Stage.CreateNew(self.asset.as_posix())
        asset.SetDefaultPrim(UsdGeom.Xform.Define(asset, '/Asset').GetPrim())
        UsdGeom.Sphere.Define(asset, '/Asset/Sphere')
        assert asset.GetRootLayer().Save()
        root = Usd.Stage.CreateNew(self.fixture.as_posix())
        root.GetRootLayer().subLayerPaths = [self.layer.as_posix()]
        root.SetDefaultPrim(UsdGeom.Xform.Define(root, '/World').GetPrim())
        assert root.DefinePrim('/Payload', 'Xform').GetPayloads().AddPayload(self.asset.as_posix())
        assert root.GetRootLayer().Save()
        del root, asset
        session.setPreserveState(True)
        assert session.load(self.fixture.as_posix())
        self.settled()
        self.usd_before = {p.as_posix(): p.read_bytes() for p in (self.fixture, self.layer, self.asset)}
        assert tb.viewer().findChild(tb.qt()[1].QAction, 'fileStateSave') is None
        assert self.action('fileLayerSaveAll').isEnabled(), 'root document save includes a missing companion'
        self.save()
        self.snapshot('state_baseline')

    def assert_usd_unchanged(self):
        assert all(Path(p).read_bytes() == data for p, data in self.usd_before.items())

    def save_document(self):
        QtCore, _, _, QtWidgets = tb.qt()
        failures = []
        def confirm():
            try:
                for dialog in QtWidgets.QApplication.topLevelWidgets():
                    if dialog.objectName() != 'changesDialog' or not dialog.isVisible():
                        continue
                    assert not dialog.findChild(QtWidgets.QPushButton, 'discardButton').isVisible()
                    button = dialog.findChild(QtWidgets.QPushButton, 'saveAllButton')
                    assert button.isEnabled()
                    button.click()
            except Exception as error:
                failures.append(repr(error))
                for dialog in QtWidgets.QApplication.topLevelWidgets():
                    if dialog.objectName() == 'changesDialog' and dialog.isVisible():
                        dialog.reject()
        timer = QtCore.QTimer()
        timer.timeout.connect(confirm)
        timer.start(25)
        try:
            self.action('fileLayerSaveAll').trigger()
        finally:
            timer.stop()
        self.settled()
        assert not failures, failures

    def save(self):
        self.settled()
        self.save_document()
        assert self.sidecar.is_file()
        assert not stageviz.session().isStateDirty()
        assert '*' not in tb.viewer().windowTitle()
        self.assert_usd_unchanged()

    def camera(self):
        session = stageviz.session()
        camera = session.viewState().camera()
        camera.setCameraDistance(camera.cameraDistance() * 1.2 + 1)
        self.settled()
        assert session.isStateDirty() and self.action('fileLayerSaveAll').isEnabled()
        assert '*' not in tb.viewer().windowTitle()
        distance = camera.cameraDistance()
        self.save()
        assert abs(json.loads(self.sidecar.read_text())['viewCamera']['cameraDistance'] - distance) < 1e-6
        camera.setCameraDistance(distance + 10)
        assert session.reload()
        self.settled()
        assert abs(session.viewState().camera().cameraDistance() - (distance + 10)) < 1e-6
        assert not session.isStateDirty()
        # View state belongs to root even with a sublayer as edit target.
        stageviz.command.set_edit_layer(self.layer.as_posix())
        self.settled()
        assert Path(session.editLayer()) == self.layer
        camera.setAxisYaw(camera.axisYaw() + 13)
        self.settled()
        assert not self.action('fileLayerSave').isEnabled(), 'state-only changes cannot enable a clean sublayer save'
        self.save()
        assert not session.isStateDirty()
        self.assert_usd_unchanged()
        assert not Path(self.layer.as_posix() + '.session').exists()
        assert Path(json.loads(self.sidecar.read_text())['stageFile']) == self.fixture
        self.snapshot('state_camera_sublayer')

    def views(self):
        session = stageviz.session()
        view = session.viewState()
        camera = view.camera()
        mutations = [
            (lambda: view.setGridEnabled(not view.gridEnabled()), lambda: view.gridEnabled()),
            (lambda: view.setBackgroundColor((0.17, 0.21, 0.25)), lambda: view.backgroundColor()),
            (lambda: view.setSceneLightsEnabled(not view.sceneLightsEnabled()), lambda: view.sceneLightsEnabled()),
            (lambda: view.setSceneMaterialsEnabled(not view.sceneMaterialsEnabled()), lambda: view.sceneMaterialsEnabled()),
            (lambda: view.setAmbientOcclusionEnabled(not view.ambientOcclusionEnabled()), lambda: view.ambientOcclusionEnabled()),
            (lambda: view.setAmbientOcclusionContactRadius(19), lambda: view.ambientOcclusionContactRadius()),
            (lambda: camera.setLetterboxEnabled(not camera.letterboxEnabled()), lambda: camera.letterboxEnabled()),
            (lambda: camera.setFov(51), lambda: camera.fov()),
        ]
        for change, read in mutations:
            change()
            self.settled()
            assert session.isStateDirty()
            expected = read()
            self.save()
            assert session.loadState(str(self.sidecar))
            self.settled()
            actual = read()
            if isinstance(expected, tuple):
                assert all(abs(a - b) <= 1 / 255 + 1e-6 for a, b in zip(actual, expected)), (expected, actual)
            else:
                assert actual == expected, (expected, actual)
            assert not session.isStateDirty()
        for mode in (stageviz.ProjectionOrthographic, stageviz.ProjectionPhysical, stageviz.ProjectionFieldOfView):
            camera.setProjectionMode(mode)
            camera.distance(1.3)
            self.save()
            camera.setFov(33)
            camera.distance(1.6)
            expected_distance = camera.cameraDistance()
            assert session.reload()
            self.settled()
            assert camera.projectionMode() == mode and not session.isStateDirty()
            check = self.directory / 'roundtrip.session'
            assert session.saveState(str(check))
            actual = json.loads(check.read_text())['viewCamera']
            assert abs(actual['cameraDistance'] - expected_distance) < 1e-4
        self.snapshot('state_views_roundtrip')

    def payloads(self):
        session = stageviz.session()
        stageviz.command.set_edit_layer(self.fixture.as_posix())
        self.settled()
        stageviz.command.unload_payloads(['/Payload'])
        self.settled()
        assert session.isStateDirty() and not session.stage().GetPrimAtPath('/Payload').IsLoaded()
        self.save()
        stageviz.command.undo()
        self.settled()
        assert session.isStateDirty() and session.stage().GetPrimAtPath('/Payload').IsLoaded()
        assert session.reload()
        self.settled()
        assert session.stage().GetPrimAtPath('/Payload').IsLoaded() and not session.isStateDirty()
        stageviz.command.set_layer_muted(self.layer.as_posix(), True)
        self.settled()
        assert session.isStateDirty()
        self.save()
        assert session.reload()
        self.settled()
        assert session.stage().IsLayerMuted(self.layer.as_posix()) and not session.isStateDirty()
        state = json.loads(self.sidecar.read_text())
        state['layerColors'] = {'$root': '#ffdf3f80', self.layer.as_posix(): '#ff5840d0'}
        self.sidecar.write_text(json.dumps(state))
        assert session.loadState(str(self.sidecar))
        self.settled()
        session.viewState().camera().setAxisPitch(23)
        self.save()
        colors = json.loads(self.sidecar.read_text())['layerColors']
        assert colors.pop('$root') == '#ffdf3f80'
        assert {Path(path): color for path, color in colors.items()} == {self.layer: '#ff5840d0'}
        assert session.reload()
        self.settled()
        assert not session.isStateDirty()
        self.snapshot('state_payload_mute_colors')

    def sublayer_save(self):
        session = stageviz.session()
        stageviz.command.set_layer_muted(self.layer.as_posix(), False)
        self.settled()
        stageviz.command.set_edit_layer(self.layer.as_posix())
        self.settled()
        stageviz.command.new_prim('/LayerPrim', 'SublayerEdit', 'Xform')
        self.settled()
        assert not session.stage().GetRootLayer().dirty
        assert session.stage().GetEditTarget().GetLayer().dirty
        assert '(*' + self.layer.name + ')' in tb.viewer().windowTitle()
        # A dirty sublayer uses the layer review even with a clean root USD layer.
        self.prompt('fileNew', 'cancel', sublayer=True)
        assert Path(session.filename()) == self.fixture
        assert session.stage().GetPrimAtPath('/LayerPrim/SublayerEdit')
        before = self.sidecar.read_bytes()
        camera = session.viewState().camera()
        camera.setAxisYaw(camera.axisYaw() + 3)
        self.settled()
        assert session.isStateDirty()
        self.action('fileLayerSave').trigger()
        self.settled()
        assert not session.stage().GetEditTarget().GetLayer().dirty
        assert '(' + self.layer.name + ')' in tb.viewer().windowTitle()
        assert '(*' + self.layer.name + ')' not in tb.viewer().windowTitle()
        assert '*' not in tb.viewer().windowTitle(), 'root state dirtiness is not shown as a USD edit'
        assert self.sidecar.read_bytes() == before and session.isStateDirty()
        assert not self.action('fileLayerSave').isEnabled(), 'a clean sublayer cannot save root state'
        self.usd_before[self.layer.as_posix()] = self.layer.read_bytes()
        self.save()
        assert not session.isStateDirty() and self.sidecar.read_bytes() != before
        # Save As for a sublayer likewise leaves root state pending.
        camera.setAxisYaw(camera.axisYaw() + 3)
        self.settled()
        before = self.sidecar.read_bytes()
        renamed = self.directory / 'renamed-edit.usda'
        assert session.saveLayerAs(self.layer.as_posix(), str(renamed))
        self.settled()
        assert self.sidecar.read_bytes() == before and session.isStateDirty()
        assert not Path(str(renamed) + '.session').exists()
        # Reload the fixture to discard the temporary retargeting opinions.
        assert session.reload()
        self.settled()
        stageviz.command.set_edit_layer(self.fixture.as_posix())
        self.settled()
        self.save()
        self.snapshot('state_sublayer_save')

    def layer_controls(self):
        session = stageviz.session()
        stageviz.command.set_layer_muted(self.layer.as_posix(), False)
        self.settled()
        self.save()
        usd_before = self.fixture.read_bytes(), self.layer.read_bytes()
        stageviz.command.set_edit_layer(self.layer.as_posix())
        self.settled()
        assert session.isStateDirty()
        self.save()
        assert session.reload()
        self.settled()
        assert Path(session.stage().GetEditTarget().GetLayer().identifier) == self.layer
        assert not session.isStateDirty()
        stageviz.command.set_edit_layer(self.fixture.as_posix())
        self.settled()
        self.save()
        stageviz.command.set_layer_permission_to_edit(self.layer.as_posix(), False)
        self.settled()
        assert session.isStateDirty() and not Sdf.Layer.Find(self.layer.as_posix()).permissionToEdit
        self.save()
        stageviz.command.undo()
        self.settled()
        assert session.isStateDirty() and Sdf.Layer.Find(self.layer.as_posix()).permissionToEdit
        stageviz.command.redo()
        self.settled()
        assert not Sdf.Layer.Find(self.layer.as_posix()).permissionToEdit
        stageviz.command.set_layer_muted(self.layer.as_posix(), True)
        self.settled()
        self.save()
        assert [Path(path) for path in json.loads(self.sidecar.read_text())['lockedLayers']] == [self.layer]
        assert session.reload()
        self.settled()
        assert not session.isStateDirty()
        assert session.stage().IsLayerMuted(self.layer.as_posix())
        assert not Sdf.Layer.Find(self.layer.as_posix()).permissionToEdit
        assert tb.trigger_action('fileLayers')
        self.settled()
        QtCore, _, _, QtWidgets = tb.qt()
        tree = next(w for w in QtWidgets.QApplication.allWidgets()
                    if w.objectName() == 'layerTree' and w.isVisible())
        model = tree.model()
        root = model.index(0, 0)
        role = QtCore.Qt.ItemDataRole
        assert model.data(model.index(0, 0, root), role.DisplayRole) == self.layer.name
        muted_tip = model.data(model.index(0, 1, root), role.ToolTipRole)
        locked_tip = model.data(model.index(0, 2, root), role.ToolTipRole)
        for tooltip in (muted_tip, locked_tip):
            assert tooltip.startswith('<qt>') and '<b>' + self.layer.name + '</b>' in tooltip
        assert 'Visibility' in muted_tip and 'Layer is muted. Click to unmute.' in muted_tip
        assert 'Permission' in locked_tip and 'Layer is locked. Click to allow editing.' in locked_tip
        assert not model.data(model.index(0, 1, root), role.DecorationRole).isNull()
        assert not model.data(model.index(0, 2, root), role.DecorationRole).isNull()
        del model, root
        tree.expandAll()
        assert tree.grab().save(str(self.directory / 'state_layer_controls_tree.png'))
        self.snapshot('state_layer_controls')
        next(w for w in QtWidgets.QApplication.topLevelWidgets()
             if w.objectName() == 'layerDialog').hide()
        stageviz.command.set_layer_permission_to_edit(self.layer.as_posix(), True)
        self.settled()
        self.save()
        assert (self.fixture.read_bytes(), self.layer.read_bytes()) == usd_before

    def prompt(self, action_name, response, expect_state=True, sublayer=False):
        QtCore, _, _, QtWidgets = tb.qt()
        seen, failures = [], []
        def answer():
            try:
                dialog = next(w for w in QtWidgets.QApplication.topLevelWidgets()
                              if isinstance(w, QtWidgets.QDialog) and w.isVisible()
                              and w.objectName() == ('changesDialog' if sublayer else 'MessageDialog'))
                if sublayer:
                    tree = dialog.findChild(QtWidgets.QTreeWidget, 'changesTree')
                    root = tree.topLevelItem(0)
                    assert root.text(1) == 'Root layer' and root.childCount() == 1
                    assert root.child(0).text(0) == self.layer.name
                    assert root.child(0).text(2) == 'USD edits'
                    assert not root.text(2).startswith('USD edits'), 'clean root must not be shown as dirty'
                    assert dialog.findChild(QtWidgets.QPushButton, 'saveAllButton').isEnabled()
                else:
                    assert dialog.findChild(QtWidgets.QTreeWidget, 'changesTree') is None
                    assert dialog.findChild(QtWidgets.QPushButton, 'accept').text() == 'Save'
                    assert dialog.findChild(QtWidgets.QPushButton, 'reject').isVisible()
                seen.append(dialog.objectName())
                assert dialog.grab().save(str(self.directory / ('state_prompt_' + response + '_dialog.png')))
                self.snapshot('state_prompt_' + response)
                if response == 'cancel':
                    dialog.reject()
                else:
                    button = ('saveAllButton' if response == 'save' else 'discardButton') if sublayer else ('accept' if response == 'save' else 'reject')
                    dialog.findChild(QtWidgets.QPushButton, button).click()
            except Exception as error:
                failures.append(repr(error))
                for widget in QtWidgets.QApplication.topLevelWidgets():
                    if isinstance(widget, QtWidgets.QDialog) and widget.isVisible():
                        widget.reject()
        timer = QtCore.QTimer()
        timer.setSingleShot(True)
        timer.timeout.connect(answer)
        timer.start(75)
        self.action(action_name).trigger()
        timer.stop()
        assert seen and not failures, failures
        self.settled()

    def prompts(self):
        session = stageviz.session()
        camera = session.viewState().camera()
        camera.setAxisYaw(47)
        self.settled()
        self.action('fileNew').trigger()
        self.settled()
        assert not session.filename()
        assert not session.isStateDirty()
        assert abs(json.loads(self.sidecar.read_text())['viewCamera']['axisYaw'] - 47) < 1e-6
        self.assert_usd_unchanged()
        assert session.load(self.fixture.as_posix())
        self.settled()
        assert not session.isStateDirty()
        assert abs(camera.axisYaw() - 47) < 1e-6
        camera.setAxisYaw(54)
        self.settled()
        self.action('fileReload').trigger()
        self.settled()
        assert Path(session.filename()) == self.fixture
        assert not session.isStateDirty() and abs(camera.axisYaw() - 54) < 1e-6
        camera.setAxisYaw(60)
        self.settled()
        self.action('fileClose').trigger()
        self.settled()
        assert not session.isLoaded() and not session.filename()
        assert abs(json.loads(self.sidecar.read_text())['viewCamera']['axisYaw'] - 60) < 1e-6
        assert session.load(self.fixture.as_posix())
        self.settled()
        assert abs(camera.axisYaw() - 60) < 1e-6
        # Mixed USD edits and state edits share the ordinary Save changes prompt.
        stageviz.command.new_prim('/World', 'SavedWithState', 'Xform')
        self.settled()
        camera.setAxisYaw(63)
        self.settled()
        self.prompt('fileNew', 'save', expect_state=False)
        assert session.load(self.fixture.as_posix())
        self.settled()
        assert session.stage().GetPrimAtPath('/World/SavedWithState')
        assert abs(session.viewState().camera().axisYaw() - 63) < 1e-6
        self.usd_before[self.fixture.as_posix()] = self.fixture.read_bytes()
        self.snapshot('state_prompt_saved')

    def disabled_and_failures(self):
        session = stageviz.session()
        baseline = self.sidecar.read_bytes()
        session.setPreserveState(False)
        session.viewState().camera().setAxisYaw(77)
        self.settled()
        assert tb.viewer().findChild(tb.qt()[1].QAction, 'fileStateSave') is None
        assert '*' not in tb.viewer().windowTitle()
        # No state-only question when preservation is disabled.
        self.action('fileNew').trigger()
        self.settled()
        assert not session.filename() and self.sidecar.read_bytes() == baseline
        assert session.load(self.fixture.as_posix())
        self.settled()
        session.setPreserveState(True)
        session.viewState().camera().setAxisYaw(81)
        self.settled()
        self.sidecar.unlink()
        self.sidecar.mkdir()
        self.save_document()
        assert session.isStateDirty() and self.action('fileLayerSaveAll').isEnabled()
        self.action('fileNew').trigger()
        self.settled()
        assert Path(session.filename()) == self.fixture, 'failed state save must stop document replacement'
        assert session.isStateDirty()
        self.sidecar.rmdir()
        self.sidecar.write_bytes(baseline)
        self.save()
        bad = self.directory / 'bad.session'
        bad.write_text('{ invalid json')
        camera = session.viewState().camera()
        before = camera.axisYaw()
        camera.setAxisYaw(before + 1)
        assert not session.loadState(str(bad)) and session.isStateDirty()
        assert camera.axisYaw() == before + 1
        self.save()
        self.snapshot('state_failure_recovered')

    def save_as_and_copy(self):
        session = stageviz.session()
        camera = session.viewState().camera()
        camera.setAxisYaw(92)
        copy = self.directory / 'copy.usda'
        assert session.copyToFile(str(copy)) and session.isStateDirty()
        assert Path(json.loads(Path(str(copy) + '.session').read_text())['stageFile']) == copy
        stageviz.command.set_layer_muted(self.layer.as_posix(), False)
        self.settled()
        stageviz.command.set_edit_layer(self.layer.as_posix())
        self.settled()
        assert Path(session.stage().GetEditTarget().GetLayer().identifier) == self.layer
        renamed = self.directory / 'renamed-root.usda'
        assert session.saveToFile(str(renamed))
        self.settled()
        assert not session.isStateDirty()
        assert Path(json.loads(Path(str(renamed) + '.session').read_text())['stageFile']) == renamed
        assert not Path(self.layer.as_posix() + '.session').exists()
        assert session.reload()
        self.settled()
        assert abs(camera.axisYaw() - 92) < 1e-6
        self.snapshot('state_save_as')

    def pristine(self):
        session = stageviz.session()
        core, _, _, widgets = tb.qt()
        assert session.newStage()
        session.viewState().camera().setCameraDistance(12)
        session.viewState().camera().tumble(15, 8)
        self.settled()
        assert not session.isStateDirty()
        assert '*' not in tb.viewer().windowTitle()
        reviewed = []
        def reject_unexpected():
            for dialog in widgets.QApplication.topLevelWidgets():
                if dialog.objectName() == 'changesDialog' and dialog.isVisible():
                    reviewed.append(True)
                    dialog.reject()
        core.QTimer.singleShot(0, reject_unexpected)
        self.action('fileNew').trigger()
        self.settled()
        assert not reviewed, 'New after camera-only changes must not ask to save'
        assert not session.isStateDirty()
        stageviz.command.new_prim('/World', 'Authored', type_name='Sphere')
        self.settled()
        session.viewState().camera().setCameraDistance(13)
        self.settled()
        assert session.isStateDirty() and self.action('fileLayerSaveAll').isEnabled()
        assert '*' in tb.viewer().windowTitle()
        self.snapshot('state_pristine_then_authored')
        assert session.load(self.fixture.as_posix())
        self.settled()

    def anonymous(self):
        session = stageviz.session()
        QtCore, _, _, QtWidgets = tb.qt()
        # Exercise file-dialog Save/Cancel paths deterministically through Qt.
        # Production continues to use the platform-native picker.
        QtCore.QCoreApplication.setAttribute(QtCore.Qt.ApplicationAttribute.AA_DontUseNativeDialogs, True)
        assert session.newStage()
        stageviz.command.add_sublayer(self.layer.as_posix())
        self.settled()
        stageviz.command.set_edit_layer(self.layer.as_posix())
        self.settled()
        session.viewState().camera().setCameraDistance(7)
        self.settled()
        named = self.directory / 'anonymous-root.usda'
        def run_dialog(cancel):
            seen, failures = [], []
            attempts = [0]
            def respond():
                try:
                    for review in QtWidgets.QApplication.topLevelWidgets():
                        if review.objectName() == 'changesDialog' and review.isVisible():
                            review.findChild(QtWidgets.QPushButton, 'saveAllButton').click()
                            QtCore.QTimer.singleShot(50, respond)
                            return
                    dialogs = [w for w in QtWidgets.QApplication.allWidgets()
                               if isinstance(w, QtWidgets.QFileDialog) and w.isVisible()]
                    if not dialogs:
                        attempts[0] += 1
                        assert attempts[0] < 80, 'save dialog not found'
                        QtCore.QTimer.singleShot(50, respond)
                        return
                    dialog = dialogs[0]
                    seen.append(dialog.windowTitle())
                    if cancel:
                        dialog.reject()
                    else:
                        dialog.setDirectory(str(named.parent))
                        def choose_file():
                            try:
                                edit = dialog.findChild(QtWidgets.QLineEdit, 'fileNameEdit')
                                assert edit is not None
                                edit.setText(named.name)
                                assert [Path(p) for p in dialog.selectedFiles()] == [named], dialog.selectedFiles()
                                dialog.accept()
                            except Exception as error:
                                failures.append(repr(error))
                                dialog.reject()
                        QtCore.QTimer.singleShot(50, choose_file)
                except Exception as error:
                    failures.append(repr(error))
                    for widget in QtWidgets.QApplication.allWidgets():
                        if isinstance(widget, QtWidgets.QFileDialog):
                            widget.reject()
            QtCore.QTimer.singleShot(50, respond)
            self.action('fileLayerSaveAll').trigger()
            self.settled()
            assert seen and not failures, failures
        run_dialog(True)
        assert not session.filename() and session.isStateDirty(), 'cancel keeps unnamed root state unsaved'
        run_dialog(False)
        assert Path(session.filename()) == named
        assert not session.isStateDirty()
        companion = Path(str(named) + '.session')
        assert companion.is_file() and Path(json.loads(companion.read_text())['stageFile']) == named
        assert Path(session.stage().GetEditTarget().GetLayer().identifier) == self.layer
        assert not Path(self.layer.as_posix() + '.session').exists()
        self.snapshot('state_anonymous_named_root')

    def checkpoint(self):
        session = stageviz.session()
        stage = session.stage()
        payload = stage.GetPrimAtPath('/Payload') if stage else None
        print('STATE_CHECKPOINT ' + json.dumps({'filename': session.filename(),
            'selection': list(session.paths()), 'dirty': session.isStateDirty(),
            'payloadLoaded': payload.IsLoaded() if payload else None}))

    def cleanup(self):
        QtCore = tb.qt()[0]
        QtCore.QCoreApplication.setAttribute(QtCore.Qt.ApplicationAttribute.AA_DontUseNativeDialogs, self.original_non_native_dialogs)
        stageviz.session().setPreserveState(self.original_preserve)
        super().cleanup()
