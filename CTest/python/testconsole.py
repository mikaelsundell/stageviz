# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Check console file logging and UTF-8 text in the live console widget."""

from pathlib import Path
import os
import tempfile
import json
import sys

if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb
import stageviz
try:
    from PySide6 import QtOpenGLWidgets as _QtOpenGLWidgets
except ImportError:
    from PyQt6 import QtOpenGLWidgets as _QtOpenGLWidgets


def check_utf8_display():
    _, _, _, widgets = tb.qt()
    directory = Path(tempfile.mkdtemp(prefix="stageviz-console-utf8-"))
    path = directory / 'raw.log'
    state = tb.action_info('viewConsole')
    assert state is not None
    visible = state['checked']
    if not visible:
        assert tb.trigger_action('viewConsole')

    # This dialog is not rebuilt by the logging operations. Retain its parent
    # wrapper while inspecting the child editor, as in the other stable Qt tools.
    console = next(widget for widget in widgets.QApplication.topLevelWidgets()
                   if widget.metaObject().className() == 'stageviz::ConsoleDialog')
    log = console.findChild(widgets.QPlainTextEdit, 'log')
    assert log is not None

    def text():
        return log.toPlainText()

    expected = 'UTF8_SPLIT:r\u00e4ka_\u4e2d_\U0001f600:END'
    try:
        stageviz.setConsoleOutputFile(str(path), append=False)
        # Render after injection so font diagnostics cannot interleave with the test bytes.
        for byte in (expected + '\n').encode('utf-8'):
            os.write(1, bytes([byte]))
            # Switching the log drains the previous byte without relying on timing.
            stageviz.setConsoleOutputFile(str(path), append=True)
        stageviz.setConsoleOutputFile(None)
        matched = tb.wait_until(lambda: expected in text())
        (directory / 'display.json').write_text(json.dumps({'text': text(), 'expected': expected}, ensure_ascii=True))
        assert console.grab().save(str(directory / 'console.png'))
        assert matched, 'console display preserves split UTF-8 characters: ' + ascii(text()[-200:])
        assert (expected + '\n').encode('utf-8') in path.read_bytes()
        snapshot = tb.snapshot_qt_state('console_utf8', root=console)
        (directory / 'qt.json').write_text(json.dumps(snapshot, ensure_ascii=True, indent=2))
        assert tb.viewer().grab().save(str(directory / 'viewer.png'))
    finally:
        stageviz.setConsoleOutputFile(None)
        if not visible:
            assert tb.trigger_action('viewConsole')
    print('Console UTF-8 artifacts:', directory)


def run():
    assert stageviz.consoleOutputFile() is None, "do not replace an active user log"
    with tempfile.TemporaryDirectory(prefix="stageviz-console-") as directory:
        path = Path(directory) / "console.log"
        try:
            stageviz.setConsoleOutputFile(str(path), append=False)
            assert Path(stageviz.consoleOutputFile()) == path.absolute()
            os.write(1, b"native stdout marker\n")
            os.write(2, b"native stderr marker\n")
            try:
                stageviz.setConsoleOutputFile(str(Path(directory) / "missing" / "log.txt"))
            except OSError:
                pass
            else:
                raise AssertionError("invalid destination must raise OSError")
            assert Path(stageviz.consoleOutputFile()) == path.absolute()
            stageviz.setConsoleOutputFile(None)
            original = path.read_bytes()
            assert b"native stdout marker\n" in original and b"native stderr marker\n" in original
            os.write(1, b"console only marker\n")
            assert path.read_bytes() == original
            stageviz.setConsoleOutputFile(str(path))
            os.write(1, b"append marker\n")
            stageviz.setConsoleOutputFile(None)
            assert path.read_bytes() == original + b"append marker\n"
            stageviz.setConsoleOutputFile(str(path), append=False)
            os.write(1, b"replace marker\n")
            stageviz.setConsoleOutputFile(None)
            assert path.read_bytes() == b"replace marker\n"
            assert stageviz.consoleOutputFile() is None
        finally:
            stageviz.setConsoleOutputFile(None)
    check_utf8_display()
    print("PASS console file logging, native streams, stop, append, truncate, and failure recovery")
    return True
