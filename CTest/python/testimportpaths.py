# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Unicode files inside extension-named folders and rejected directory imports."""

import json
from pathlib import Path
import runpy

import stageviz
from pxr import Usd, UsdGeom

_base = runpy.run_path(str(Path(__file__).with_name('testmultifileimports.py')),
                      init_globals={'_VIEWPORT_AUTORUN': False})
tb = _base['tb']


class ImportPathsTest(_base['MultiFileImportTest']):
    def setup(self):
        super().setup()
        self.loaded = []
        self.option_calls = []
        self.folders = []
        self.results = []

        def loader(path, options):
            self.loaded.append(path)
            stage = Usd.Stage.CreateInMemory()
            UsdGeom.Cube.Define(stage, '/Probe')
            return stage

        def options(path, operation, parent):
            self.option_calls.append((path, operation))
            return {}

        stageviz.plugins.registerFileFormat('Import path fixture', ['svpath'], loader=loader, options=options)

    def file_open(self, path):
        core, _, _, widgets = tb.qt()
        errors = []

        def accept():
            dialog = widgets.QApplication.activeModalWidget()
            try:
                assert isinstance(dialog, widgets.QFileDialog)
                dialog.setDirectory(str(path.parent))
                dialog.selectFile(path.name)
                dialog.findChild(widgets.QLineEdit, 'fileNameEdit').setText(path.name)
                core.QMetaObject.invokeMethod(dialog, 'accept', core.Qt.ConnectionType.QueuedConnection)

                def timeout():
                    try:
                        if dialog.isVisible():
                            errors.append('file dialog did not accept the selected file')
                            dialog.reject()
                    except RuntimeError:
                        pass

                core.QTimer.singleShot(5000, timeout)
            except Exception as error:
                errors.append(repr(error))
                if dialog:
                    dialog.reject()

        tb.process_events(100)
        core.QTimer.singleShot(100, accept)
        assert tb.trigger_action('fileOpen')
        assert not errors, errors
        self.wait()

    def exercise_files(self):
        for label, parent, name in (
                ('ascii', 'plain', 'part'),
                ('spaces', 'parent with spaces', 'part with spaces'),
                ('unicode-parent', 'p\u00e4rent_\u4e2d\u6587', 'part'),
                ('unicode-basename', 'plain', 'r\u00e4ksm\u00f6rg\u00e5s_\u4e2d\u6587_\U0001f600'),
                ('percent-hash', 'literal %20 #', 'part %23 #')):
            folder = self.directory / parent / (name + '.svpath')
            folder.mkdir(parents=True)
            inner = folder / folder.name
            inner.write_text('synthetic converter fixture')
            self.folders.append(folder)
            expected = inner.resolve()
            for route in ('drop', 'file-open', 'session', 'registry'):
                self.reset()
                start = len(self.loaded)
                option_start = len(self.option_calls)
                if route == 'drop':
                    self.drop([inner], 'dropOpen')
                elif route == 'file-open':
                    self.file_open(inner)
                elif route == 'session':
                    assert stageviz.session().loadFromFile(str(inner), interactive=True)
                else:
                    isolated = stageviz.plugins.readFile(str(inner), interactive=True)
                    assert isolated.GetPrimAtPath('/Probe')
                loaded = self.loaded[start:]
                options = self.option_calls[option_start:]
                assert [Path(path) for path in loaded] == [expected], (label, route, loaded)
                assert [(Path(path), operation) for path, operation in options] == [(expected, 'open')], (
                    label, route, options)
                if route != 'registry':
                    assert stageviz.session().stage().GetPrimAtPath('/Probe')
                self.results.append(dict(case=label, route=route, loader_exact=True))
        for suffix in ('.usd', '.usda', '.usdc'):
            folder = self.directory / ('hello' + suffix)
            folder.mkdir()
            inner = folder / folder.name
            fixture = Usd.Stage.CreateNew(str(inner))
            UsdGeom.Cube.Define(fixture, '/NativeProbe')
            fixture.GetRootLayer().Save()
            del fixture
            self.folders.append(folder)
            self.reset()
            self.drop([inner], 'dropOpen')
            assert stageviz.session().stage().GetPrimAtPath('/NativeProbe')
        self.snapshot('import_paths_files')

    def directories(self):
        core, gui, _, widgets = tb.qt()
        session = stageviz.session()
        self.reset()
        stageviz.command.new_prim('/World', 'Keep', 'Xform')
        self.wait()
        before = session.stage().GetRootLayer().ExportToString()
        selection = list(session.paths())
        loaded = len(self.loaded)
        options = len(self.option_calls)
        for folder in self.folders:
            assert folder.is_dir() and (folder / folder.name).is_file()
            for paths in ([folder], [folder / folder.name, folder]):
                mime = core.QMimeData()
                mime.setUrls([core.QUrl.fromLocalFile(str(path)) for path in paths])
                enter = gui.QDragEnterEvent(core.QPoint(25, 25), core.Qt.DropAction.CopyAction,
                    mime, core.Qt.MouseButton.LeftButton, core.Qt.KeyboardModifier.NoModifier)
                widgets.QApplication.sendEvent(tb.viewer(), enter)
                assert not enter.isAccepted(), 'directory drops must be rejected before the action menu'
                assert not tb.viewer().findChild(widgets.QMenu, 'fileDropMenu')
            assert not session.loadFromFile(str(folder), interactive=True)
            if folder.suffix == '.svpath':
                try:
                    stageviz.plugins.readFile(str(folder), interactive=True)
                except IsADirectoryError:
                    pass
                else:
                    raise AssertionError('directory must raise IsADirectoryError')
            assert session.stage().GetRootLayer().ExportToString() == before
            assert list(session.paths()) == selection
            assert stageviz.command.can_undo(), 'rejection preserves history'
        assert len(self.loaded) == loaded and len(self.option_calls) == options
        try:
            stageviz.plugins.readFile(str(self.directory / 'missing.svpath'))
        except FileNotFoundError:
            pass
        else:
            raise AssertionError('missing files retain FileNotFoundError')
        stageviz.command.undo()
        self.wait()
        assert not session.stage().GetPrimAtPath('/World/Keep')
        stageviz.command.redo()
        self.wait()
        assert session.stage().GetRootLayer().ExportToString() == before
        (self.directory / 'path_results.json').write_text(json.dumps(self.results, ensure_ascii=True, indent=2))
        self.snapshot('import_paths_directories')

    def cleanup(self):
        stageviz.plugins.unregisterFileFormat('Import path fixture')
        super().cleanup()


def run(disposable=False):
    test = ImportPathsTest(disposable)
    try:
        test.setup()
        test.exercise_files()
        test.directories()
        return True
    finally:
        test.cleanup()
