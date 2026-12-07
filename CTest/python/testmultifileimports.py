# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Multiple merge selections, file drops and serialized plugin options."""

from pathlib import Path
import runpy

import stageviz
from pxr import Sdf, Usd, UsdGeom

_base = runpy.run_path(str(Path(__file__).with_name('testviewport.py')),
                      init_globals={'_VIEWPORT_AUTORUN': False})
tb = _base['tb']


class MultiFileImportTest(_base['ViewportTest']):
    def setup(self):
        assert self.disposable
        session = stageviz.session()
        self.original_filename = session.filename()
        self.original_selection = list(session.paths())
        self.files = []
        for i in range(10):
            path = self.directory / ('asset%02d.usda' % i)
            stage = Usd.Stage.CreateNew(str(path))
            root = UsdGeom.Xform.Define(stage, '/Model')
            UsdGeom.Sphere.Define(stage, '/Model/Shape%02d' % i)
            stage.SetDefaultPrim(root.GetPrim())
            stage.GetRootLayer().Save()
            self.files.append(path)
        del stage, root
        core, _, _, _ = tb.qt()
        self.native_dialogs_disabled = core.QCoreApplication.testAttribute(
            core.Qt.ApplicationAttribute.AA_DontUseNativeDialogs)
        core.QCoreApplication.setAttribute(core.Qt.ApplicationAttribute.AA_DontUseNativeDialogs, True)
        self.reset()

    def reset(self, target=False):
        assert stageviz.session().newStage()
        stageviz.command.select_paths(['/World'] if target else [])
        assert tb.wait_for_commands()
        stageviz.command.clear()
        self.baseline = stageviz.session().stage().GetRootLayer().ExportToString()

    def wait(self):
        assert tb.wait_for_commands()

    def choose(self, action_name, paths, cancel=False):
        core, gui, _, widgets = tb.qt()
        errors = []
        def accept_files():
            dialog = widgets.QApplication.activeModalWidget()
            try:
                assert isinstance(dialog, widgets.QFileDialog)
                assert dialog.fileMode() == widgets.QFileDialog.FileMode.ExistingFiles
                dialog.setDirectory(str(paths[0].parent))
                line = dialog.findChild(widgets.QLineEdit, 'fileNameEdit')
                line.setText(' '.join('"%s"' % p.name for p in paths))
                assert dialog.grab().save(str(self.directory / (action_name + '_dialog.png')))
                self.snapshot(action_name + '_dialog')
                if cancel:
                    dialog.reject()
                else:
                    core.QMetaObject.invokeMethod(dialog, 'accept', core.Qt.ConnectionType.QueuedConnection)
            except Exception as error:
                errors.append(repr(error))
                if dialog is not None:
                    dialog.reject()
        core.QTimer.singleShot(100, accept_files)
        action = tb.viewer().findChild(gui.QAction, action_name)
        assert action and action.isEnabled()
        action.trigger()
        assert not errors, errors
        self.wait()

    def history(self):
        session = stageviz.session()
        after = session.stage().GetRootLayer().ExportToString()
        assert after != self.baseline
        assert stageviz.command.can_undo()
        stageviz.command.undo()
        assert tb.wait_for_commands()
        assert not stageviz.command.can_undo(), 'the whole import is one history entry'
        assert session.stage().GetRootLayer().ExportToString() == self.baseline
        stageviz.command.redo()
        assert tb.wait_for_commands()
        assert session.stage().GetRootLayer().ExportToString() == after

    def dialogs(self):
        for action in ('fileMergeStage', 'fileMergeFlattened', 'fileMergeReference', 'fileMergePayload'):
            self.reset(target=True)
            self.choose(action, self.files)
            stage = stageviz.session().stage()
            if action in ('fileMergeStage', 'fileMergeFlattened'):
                roots = [p for p in stage.GetPseudoRoot().GetChildren() if str(p.GetPath()) != '/World']
                assert len(roots) == 10
                for i, root in enumerate(roots):
                    assert root.GetChild('Shape%02d' % i), 'selected files merge in dialog order'
            else:
                world = stage.GetPrimAtPath('/World')
                for i in range(10):
                    assert world.GetChild('Shape%02d' % i)
                field = 'references' if action == 'fileMergeReference' else 'payload'
                assert len(world.GetMetadata(field).GetAppliedItems()) == 10
                assert list(stageviz.session().paths()) == ['/World'], 'batch keeps its original composition target'
            self.snapshot(action + '_after')
            self.history()

    def cancellation(self):
        self.reset(target=True)
        self.choose('fileMergeStage', self.files, cancel=True)
        assert not stageviz.command.can_undo()
        assert stageviz.session().stage().GetRootLayer().ExportToString() == self.baseline

    def drop(self, paths, action_name):
        core, gui, qt_test, widgets = tb.qt()
        viewer = tb.viewer()
        mime = core.QMimeData()
        mime.setUrls([core.QUrl.fromLocalFile(str(p)) for p in paths])
        enter = gui.QDragEnterEvent(core.QPoint(25, 25), core.Qt.DropAction.CopyAction,
            mime, core.Qt.MouseButton.LeftButton, core.Qt.KeyboardModifier.NoModifier)
        widgets.QApplication.sendEvent(viewer, enter)
        assert enter.isAccepted()
        errors = []
        def select():
            menu = viewer.findChild(widgets.QMenu, 'fileDropMenu')
            try:
                assert menu and menu.isVisible()
                assert menu.findChild(gui.QAction, 'dropOpen').isEnabled() == (len(paths) == 1)
                if any(p.suffix == '.svbatch' for p in paths):
                    assert not menu.findChild(gui.QAction, 'dropMergeReference').isEnabled()
                    assert not menu.findChild(gui.QAction, 'dropMergePayload').isEnabled()
                self.snapshot('drop_menu_' + action_name)
                action = menu.findChild(gui.QAction, action_name)
                assert action and action.isEnabled()
                menu.setActiveAction(action)
                qt_test.QTest.keyClick(menu, core.Qt.Key.Key_Return)
            except Exception as error:
                errors.append(repr(error))
                if menu:
                    menu.close()
        core.QTimer.singleShot(50, select)
        event = gui.QDropEvent(core.QPointF(25, 25), core.Qt.DropAction.CopyAction,
            mime, core.Qt.MouseButton.LeftButton, core.Qt.KeyboardModifier.NoModifier)
        widgets.QApplication.sendEvent(viewer, event)
        assert not errors, errors
        assert event.isAccepted()
        self.wait()

    def drops(self):
        for action in ('dropMergeStage', 'dropMergeFlattened', 'dropMergeReference', 'dropMergePayload'):
            self.reset()
            self.drop(self.files, action)
            roots = list(stageviz.session().stage().GetPseudoRoot().GetChildren())
            assert len(roots) == 11
            for i, root in enumerate(roots[1:]):
                assert root.GetChild('Shape%02d' % i)
            self.snapshot(action + '_after')
            self.history()

    def plugins(self):
        core, _, _, widgets = tb.qt()
        formats = stageviz.plugins
        options_calls = []
        loaded = []
        requested = {'scale': 7.0, 'axes': {'flip': True}}
        def options(path, operation, parent):
            assert operation == 'merge'
            assert formats.importOptions(name='Batch fixture')['scale'] in (2.0, 7.0)
            options_calls.append(Path(path).stem)
            count = len(options_calls)
            dialog = widgets.QDialog(parent)
            dialog.setObjectName('batchPluginOptions')
            core.QTimer.singleShot(60, dialog.accept)
            dialog.exec()
            assert len(options_calls) == count, 'modal import options cannot reenter the batch dispatcher'
            return None if Path(path).stem == 'cancel' else dict(requested)
        def loader(path, settings):
            name = Path(path).stem
            if name == 'bad':
                raise ValueError('Synthetic import failure')
            loaded.append((name, settings['scale']))
            stage = Usd.Stage.CreateInMemory()
            root = UsdGeom.Sphere.Define(stage, '/' + name)
            root.GetRadiusAttr().Set(settings['scale'])
            stage.SetDefaultPrim(root.GetPrim())
            settings['scale'] = 999.0
            return stage
        formats.registerFileFormat('Batch fixture', ['svbatch'], loader=loader, options=options)
        try:
            paths = [self.directory / (name + '.svbatch') for name in ('first', 'cancel', 'bad', 'last')]
            for path in paths:
                path.write_text('synthetic')
            formats.setImportOptions(name='Batch fixture', options={'scale': 2.0, 'axes': {'flip': True}})
            copy = formats.importOptions('Batch fixture')
            copy['axes']['flip'] = False
            assert formats.importOptions('Batch fixture')['axes']['flip'], 'UI edits to returned values need explicit acceptance'
            self.reset()
            self.drop([paths[0]], 'dropMergeStage')
            assert options_calls == ['first'] and loaded == [('first', 7.0)]
            assert formats.importOptions('Batch fixture')['scale'] == 7.0, 'loader mutation cannot overwrite accepted settings'
            self.reset()
            loaded.clear()
            self.drop(paths, 'dropMergeStage')
            assert options_calls == ['first'], 'multi-file drops are silent'
            assert loaded == [('first', 7.0), ('cancel', 7.0), ('last', 7.0)]
            self.history()
            assert len(loaded) == 3, 'redo does not rerun conversion or settings'
            requested['scale'] = 9.0
            self.reset()
            self.drop([paths[1]], 'dropMergeStage')
            assert not stageviz.command.can_undo()
            self.drop([paths[2]], 'dropMergeStage')
            assert not stageviz.command.can_undo()
            assert formats.importOptions('Batch fixture')['scale'] == 7.0
            self.reset()
            calls = len(options_calls)
            stageviz.command.merge_stage(source=[str(paths[0]), str(paths[3])], interactive=False)
            self.wait()
            assert len(options_calls) == calls
            self.history()
            self.reset()
            requested['scale'] = 7.0
            stageviz.command.merge_flattened_stage(source=[str(paths[0]), str(paths[3])], interactive=True)
            self.wait()
            assert len(options_calls) == calls + 2, 'Python can explicitly request import dialogs'
            self.history()
            self.snapshot('plugin_batch_after')
        finally:
            formats.unregisterFileFormat('Batch fixture')

    def persistence(self, phase):
        formats = stageviz.plugins
        name = 'Persistent options fixture'
        source = self.directory / 'fixture.svpersist'
        source.write_text('synthetic')
        expected = {'scale': 3.5, 'axes': {'flip': True}, 'labels': ['a', 'b']}
        def options(path, operation, parent):
            assert phase == 'store', 'a silent import after restart must not present any UI'
            return expected
        def loader(path, options):
            stage = Usd.Stage.CreateInMemory()
            sphere = UsdGeom.Sphere.Define(stage, '/Persistent')
            sphere.GetRadiusAttr().Set(options.get('scale', 1.0))
            stage.SetDefaultPrim(sphere.GetPrim())
            return stage
        formats.registerFileFormat(name, ['svpersist'], loader=loader, options=options)
        try:
            if phase == 'store':
                assert formats.importOptions(name) == {}
                stage = formats.readFile(source, interactive=True)
            else:
                assert formats.importOptions(name=name) == expected, 'options were restored in a fresh process'
                stage = formats.readFile(source, interactive=False, operation='merge')
            assert UsdGeom.Sphere(stage.GetPrimAtPath('/Persistent')).GetRadiusAttr().Get() == 3.5
            assert formats.importOptions(name) == expected
            formats.unregisterFileFormat(name)
            formats.registerFileFormat(name, ['svpersist'], loader=loader, options=options)
            assert formats.importOptions(name) == expected, 'persisted values survive registration replacement'
            token = object()
            formats.setImportOptions(name, token)
            assert formats.importOptions(name) is token, 'opaque options remain usable in the session'
            from collections import OrderedDict
            typed = {'pair': (1, 2), 'ordered': OrderedDict([('first', 1)])}
            formats.setImportOptions(name, typed)
            restored = formats.importOptions(name)
            assert isinstance(restored['pair'], tuple) and isinstance(restored['ordered'], OrderedDict)
            formats.setImportOptions(name, expected)
        finally:
            formats.unregisterFileFormat(name)

    def api(self):
        session = stageviz.session()
        for operation in (stageviz.command.merge_stage, stageviz.command.merge_flattened_stage):
            self.reset()
            incoming = Usd.Stage.CreateInMemory()
            root = UsdGeom.Xform.Define(incoming, '/Prepared')
            incoming.SetDefaultPrim(root.GetPrim())
            operation([str(self.files[0]), incoming, str(self.files[1])])
            assert session.primsUpdate() == stageviz.PrimsDeferred, 'list imports expose asynchronous completion'
            incoming.DefinePrim('/Later')
            self.wait()
            stage = session.stage()
            assert stage.GetPrimAtPath('/Prepared') and not stage.GetPrimAtPath('/Later')
            assert len(list(stage.GetPseudoRoot().GetChildren())) == 4
            self.history()
            for bad in ([], (), ['', incoming], [object()]):
                try:
                    operation(bad)
                except (TypeError, ValueError):
                    pass
                else:
                    raise AssertionError('invalid merge batch was accepted')
        for operation in (stageviz.command.add_reference, stageviz.command.add_payload):
            for target in (None, '/World'):
                self.reset(target=target is not None)
                paths = tuple(str(path) for path in self.files[:2])
                if target is None:
                    operation(paths)
                else:
                    operation(paths, target)
                self.wait()
                if target is None:
                    assert session.stage().GetPrimAtPath('/asset00/Shape00')
                    assert session.stage().GetPrimAtPath('/asset01/Shape01')
                else:
                    assert session.stage().GetPrimAtPath('/World/Shape00')
                    assert session.stage().GetPrimAtPath('/World/Shape01')
                self.history()
                for bad in ([], [''], [object()]):
                    try:
                        operation(bad, target)
                    except (TypeError, ValueError):
                        pass
                    else:
                        raise AssertionError('invalid composition batch was accepted')
        self.snapshot('composition_batch_api')

    def cleanup(self):
        core, _, _, _ = tb.qt()
        core.QCoreApplication.setAttribute(core.Qt.ApplicationAttribute.AA_DontUseNativeDialogs,
                                          self.native_dialogs_disabled)
        super().cleanup()
