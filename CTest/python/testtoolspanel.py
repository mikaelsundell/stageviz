# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell
"""View > Tools controls playback and every manipulator status page."""
from pathlib import Path
import runpy

import stageviz
from pxr import Sdf, Usd, UsdGeom, UsdShade

_base = runpy.run_path(str(Path(__file__).with_name('testviewport.py')),
                      init_globals={'_VIEWPORT_AUTORUN': False})
tb = _base['tb']


class ToolsPanelTest(_base['ViewportTest']):
    def action(self):
        return tb.viewer().findChild(tb.qt()[1].QAction, 'viewTools')

    def panel(self):
        return tb.viewer().findChild(tb.qt()[3].QStackedWidget, 'panelWidget')

    def setup(self):
        assert self.disposable
        self.original_filename = stageviz.session().filename()
        self.original_selection = list(stageviz.session().paths())
        self.original_tools = self.action().isChecked()
        assert stageviz.session().newStage()
        stageviz.command.new_prim('/World', 'Cube', 'Cube')
        assert tb.wait_for_commands()
        self.usd_before = stageviz.session().stage().GetRootLayer().ExportToString()
        stageviz.session().viewState().camera().frame(stageviz.session().boundingBox())

    def hidden(self):
        assert tb.wait_until(lambda: self.panel().isHidden() and not self.panel().isVisible())
        assert not self.action().isChecked()
        _, _, _, widgets = tb.qt()
        timeline = tb.find_widget('timelineControls', widgets.QWidget)
        values = tb.find_widget('valueX', widgets.QDoubleSpinBox)
        assert not timeline.isVisible() and not values.isVisible()

    def exercise(self):
        _, gui, _, _ = tb.qt()
        assert self.action().text() == 'Tools' and self.action().isCheckable()
        assert tb.viewer().findChild(gui.QAction, 'viewPlayback') is None
        for mode in ('Select', 'Move', 'Rotate', 'Scale'):
            self.action().setChecked(True)
            self.activate_mode(mode)
            stageviz.command.select_paths(['/World/Cube'])
            assert tb.wait_for_commands()
            expected = 0 if mode == 'Select' else 1
            assert tb.wait_until(lambda: self.panel().isVisible() and self.panel().currentIndex() == expected)
            shown_height = self.viewport().height()
            panel_height = self.panel().height()
            self.snapshot('tools_' + mode + '_shown')
            self.action().setChecked(False)
            self.hidden()
            assert self.viewport().height() >= shown_height + panel_height - 2, 'hidden panel releases its layout space'
            self.snapshot('tools_' + mode + '_hidden')
            stageviz.command.select_paths([])
            assert tb.wait_for_commands()
            self.hidden()
            self.activate_mode('Select')
            self.hidden()
            self.activate_mode('Move')
            stageviz.command.select_paths(['/World/Cube'])
            assert tb.wait_for_commands()
            self.hidden()
        assert stageviz.session().stage().GetRootLayer().ExportToString() == self.usd_before
        self.action().setChecked(True)
        assert tb.wait_until(lambda: self.panel().isVisible() and self.panel().currentIndex() == 1)
        self.snapshot('tools_restored_manipulator')

    def color_sampler(self):
        core, _, test, widgets = tb.qt()
        button = tb.viewer().findChild(widgets.QToolButton, 'viewportSampleTool')
        select = tb.viewer().findChild(widgets.QToolButton, 'select')
        pivot = tb.viewer().findChild(widgets.QToolButton, 'pivot')
        undo = tb.viewer().findChild(widgets.QToolButton, 'undo')
        assert pivot.geometry().bottom() < button.geometry().top() < button.geometry().bottom() < undo.geometry().top()
        assert button.toolTip() == 'Sample', button.toolTip()
        linear_cells = [tb.find_widget(f'viewportSampleLinear{channel}', widgets.QLabel) for channel in 'RGBA']
        display_cells = [tb.find_widget(f'viewportSampleDisplay{channel}', widgets.QLabel) for channel in 'RGB']
        swatch = tb.find_widget('viewportSampleSwatch', widgets.QToolButton)
        position = tb.find_widget('viewportSamplePosition', widgets.QLabel)
        render_widget = tb.viewer().findChild(widgets.QWidget, 'renderWidget')
        timeline = tb.viewer().findChild(widgets.QWidget, 'timelineControls')
        frame_range = timeline.findChild(widgets.QLineEdit, 'range')
        state = stageviz.session().viewState()
        original = (state.backgroundColor(), state.colorView(), state.exposure(), state.gamma(), self.action().isChecked())
        original_selection = list(stageviz.session().paths())
        original_occlusion = state.ambientOcclusionEnabled()
        mouse = core.Qt.MouseButton
        try:
            state.setAmbientOcclusionEnabled(False)
            stageviz.command.select_paths([])
            assert tb.wait_for_commands() and not stageviz.session().paths()
            state.setBackgroundColor((128 / 255, 64 / 255, 192 / 255))
            state.setColorView('Un-tone-mapped')
            state.setExposure(0)
            state.setGamma(1)
            self.action().setChecked(False)
            self.viewport().setFocus()
            test.QTest.keyClick(self.viewport(), core.Qt.Key.Key_S)
            assert button.isChecked() and self.panel().isVisible()
            assert self.panel().currentWidget().objectName() == 'sampleToolPage'
            assert not swatch.isVisible()

            point = core.QPoint(12, 12)
            selection = list(stageviz.session().paths())
            test.QTest.mouseClick(self.viewport(), mouse.LeftButton, pos=point)
            assert tb.wait_until(swatch.isVisible), linear_cells[0].text()
            linear = tuple(cell.text() for cell in linear_cells)
            display = tuple(cell.text() for cell in display_cells)
            values = [core.QLocale().toDouble(number)[0] for number in linear]
            assert all(abs(a - b) < 0.003 for a, b in zip(values, (0.21586, 0.05127, 0.52712))), linear
            assert all(len(value.rsplit(core.QLocale().decimalPoint(), 1)[-1]) == 8 for value in linear), linear
            assert all(cell.minimumWidth() == cell.maximumWidth() for cell in linear_cells + display_cells)
            assert len({cell.width() for cell in linear_cells}) == len({cell.width() for cell in display_cells}) == 1
            assert all(cell.height() == frame_range.height() for cell in linear_cells + display_cells)
            assert display_cells[0].width() - display_cells[0].fontMetrics().horizontalAdvance('255') >= 20
            assert linear_cells[0].width() < linear_cells[0].fontMetrics().horizontalAdvance(
                core.QLocale().toString(-9.99999999e-45, 'e', 8)) + 10
            readout_boxes = [cell.geometry() for cell in linear_cells + display_cells]
            rgb = self.swatch_rgb(swatch)
            assert all(abs(a - b) <= 2 for a, b in zip(rgb, (128, 64, 192))), (rgb, display)
            assert tuple(map(int, display)) == rgb, display
            assert position.isVisible() and list(stageviz.session().paths()) == selection

            clipboard = widgets.QApplication.clipboard()
            original_mime = clipboard.mimeData()
            saved_mime = core.QMimeData()
            if original_mime is not None:
                for mime_type in original_mime.formats():
                    saved_mime.setData(mime_type, original_mime.data(mime_type))
            copied = (f'{position.text()}   Linear   R {linear[0]}   G {linear[1]}   B {linear[2]}   A {linear[3]}'
                      f'   ·   Display   R {display[0]}   G {display[1]}   B {display[2]}')
            try:
                test.QTest.mouseClick(swatch, mouse.LeftButton)
                assert clipboard.text() == copied, clipboard.text()
            finally:
                if clipboard.text() == copied:
                    clipboard.setMimeData(saved_mime)

            start_position = position.text()
            end_point = point + core.QPoint(18, 8)
            test.QTest.mousePress(self.viewport(), mouse.LeftButton, pos=point)
            try:
                test.QTest.mouseMove(self.viewport(), end_point)
                assert tb.wait_until(lambda: position.text() != start_position), position.text()
            finally:
                test.QTest.mouseRelease(self.viewport(), mouse.LeftButton, pos=end_point)

            state.setColorView('Raw')
            assert tb.wait_until(lambda: tuple(cell.text() for cell in display_cells) != display)
            assert tuple(cell.text() for cell in linear_cells) == linear
            assert [cell.geometry() for cell in linear_cells + display_cells] == readout_boxes
            raw_rgb = self.swatch_rgb(swatch)
            assert all(abs(a - b) <= 2 for a, b in zip(raw_rgb, (55, 13, 134))), raw_rgb
            self.snapshot('tools_color_sampler')

            original_maximum = render_widget.maximumWidth()
            try:
                render_widget.setMaximumWidth(520)
                assert tb.wait_until(lambda: self.panel().height() > 2 * frame_range.height())
                for cell in linear_cells + display_cells:
                    assert cell.height() == frame_range.height()
                    origin = cell.mapTo(self.panel(), core.QPoint())
                    assert self.panel().rect().contains(core.QRect(origin, cell.size()))
                self.snapshot('tools_color_sampler_narrow')
            finally:
                render_widget.setMaximumWidth(original_maximum)

            test.QTest.mouseClick(self.viewport(), mouse.RightButton, pos=point)
            assert not button.isChecked() and self.panel().isHidden()
            stageviz.command.select_paths(original_selection)
            assert tb.wait_for_commands()
            self.action().setChecked(True)
            test.QTest.mouseClick(button, mouse.LeftButton)
            test.QTest.keyClick(self.viewport(), core.Qt.Key.Key_Escape)
            assert not button.isChecked() and select.isChecked()
            assert self.panel().currentWidget().objectName() == 'timelinePage'
            for mode in ('Move', 'Rotate', 'Scale'):
                self.activate_mode(mode)
                self.viewport().setFocus()
                test.QTest.keyClick(self.viewport(), core.Qt.Key.Key_Escape)
                assert select.isChecked() and self.panel().currentWidget().objectName() == 'timelinePage', mode
            test.QTest.mouseClick(pivot, mouse.LeftButton)
            assert pivot.isChecked() and not select.isChecked()
            self.viewport().setFocus()
            test.QTest.keyClick(self.viewport(), core.Qt.Key.Key_Escape)
            assert not pivot.isChecked() and select.isChecked()
            assert stageviz.session().stage().GetRootLayer().ExportToString() == self.usd_before
            self.sample_highlight(button, linear_cells[0], swatch)
        finally:
            button.setChecked(False)
            state.setAmbientOcclusionEnabled(original_occlusion)
            if list(stageviz.session().paths()) != original_selection:
                stageviz.command.select_paths(original_selection)
                assert tb.wait_for_commands()
            state.setBackgroundColor(original[0])
            state.setColorView(original[1])
            state.setExposure(original[2])
            state.setGamma(original[3])
            self.action().setChecked(original[4])

    def sample_highlight(self, button, label, swatch):
        core, _, test, _ = tb.qt()
        path = self.directory / 'sampler-highlight.usda'
        fixture = Usd.Stage.CreateNew(str(path))
        cube = UsdGeom.Cube.Define(fixture, '/Cube')
        material = UsdShade.Material.Define(fixture, '/Material')
        shader = UsdShade.Shader.Define(fixture, '/Material/Surface')
        shader.CreateIdAttr('ND_standard_surface_surfaceshader')
        shader.CreateInput('base', Sdf.ValueTypeNames.Float).Set(0)
        shader.CreateInput('specular', Sdf.ValueTypeNames.Float).Set(0)
        shader.CreateInput('emission', Sdf.ValueTypeNames.Float).Set(1)
        shader.CreateInput('emission_color', Sdf.ValueTypeNames.Color3f).Set((4, 0.5, 0.125))
        material.CreateSurfaceOutput('mtlx').ConnectToSource(shader.CreateOutput('out', Sdf.ValueTypeNames.Token))
        UsdShade.MaterialBindingAPI.Apply(cube.GetPrim()).Bind(material)
        fixture.GetRootLayer().Save()
        del fixture, cube, material, shader

        session = stageviz.session()
        assert session.load(str(path)) and tb.wait_for_commands()
        assert not session.paths()
        state = session.viewState()
        state.camera().frame(session.boundingBox())
        state.setColorView('Raw')
        state.setExposure(0)
        state.setGamma(1)
        test.QTest.mouseClick(button, core.Qt.MouseButton.LeftButton)
        viewport = self.viewport()
        test.QTest.mouseClick(viewport, core.Qt.MouseButton.LeftButton, pos=viewport.rect().center())

        def red():
            return core.QLocale().toDouble(label.text())[0]

        assert tb.wait_until(lambda: swatch.isVisible() and abs(red() - 4.0) < 0.03), label.text()
        assert self.swatch_rgb(swatch)[0] == 255, label.text()
        self.snapshot('tools_color_sampler_hdr')

    @staticmethod
    def swatch_rgb(swatch):
        pixmap = swatch.icon().pixmap(swatch.iconSize())
        return pixmap.toImage().pixelColor(pixmap.rect().center()).getRgb()[:3]

    def cleanup(self):
        self.action().setChecked(self.original_tools)
        super().cleanup()


def run(disposable=False):
    test = ToolsPanelTest(disposable=disposable)
    try:
        test.setup()
        test.exercise()
        test.color_sampler()
    finally:
        test.cleanup()
