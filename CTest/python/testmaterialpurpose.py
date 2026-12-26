# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell
"""Switch composed material bindings independently in Storm and Hydra IPR."""

import gc
import os
from contextlib import ExitStack
from pathlib import Path
import runpy
import sys
from tempfile import TemporaryDirectory

import stageviz
from pxr import Usd, UsdGeom, UsdShade, Sdf

sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def make_stage(path):
    stage = Usd.Stage.CreateNew(str(path))
    parent = UsdGeom.Xform.Define(stage, '/World')
    UsdGeom.Cube.Define(stage, '/World/Subject')
    UsdGeom.Camera.Define(stage, '/Camera').AddTranslateOp().Set((0, 0, 8))
    binding = UsdShade.MaterialBindingAPI.Apply(parent.GetPrim())
    for label, purpose, rgb in (('Default', '', (0, 0, 1)), ('Preview', 'preview', (1, 0, 0)),
                                ('Full', 'full', (0, 1, 0))):
        material = UsdShade.Material.Define(stage, '/Looks/' + label)
        shader = UsdShade.Shader.Define(stage, str(material.GetPath()) + '/Surface')
        shader.CreateIdAttr('ND_standard_surface_surfaceshader')
        for key, value in (('base', 0), ('specular', 0), ('emission', 1)):
            shader.CreateInput(key, Sdf.ValueTypeNames.Float).Set(value)
        shader.CreateInput('emission_color', Sdf.ValueTypeNames.Color3f).Set(rgb)
        material.CreateSurfaceOutput('mtlx').ConnectToSource(shader.CreateOutput('out', Sdf.ValueTypeNames.Token))
        if purpose == 'preview':
            fallback = UsdShade.Shader.Define(stage, str(material.GetPath()) + '/Fallback')
            fallback.CreateIdAttr('UsdPreviewSurface')
            material.CreateSurfaceOutput().ConnectToSource(fallback.CreateOutput('surface', Sdf.ValueTypeNames.Token))
        assert binding.Bind(material, materialPurpose=purpose)
    stage.GetRootLayer().Save()


def run(disposable=False):
    assert disposable
    session = stageviz.session()
    with ExitStack() as stack:
        directory = stack.enter_context(TemporaryDirectory(prefix='stageviz-material-purpose-'))
        path = Path(directory) / 'purposes.usda'
        make_stage(path)
        assert session.load(str(path)) and tb.wait_for_commands()
        state = session.viewState()
        state.camera().frame(session.boundingBox())
        state.setColorView('Raw')
        state.setExposure(0)
        state.setGamma(1)
        stage = session.stage()
        baseline = stage.GetRootLayer().ExportToString()

        def display():
            frame = stageviz.render().capture()
            width, height = frame.size()
            x, y = width // 2, height // 2
            assert frame.pathAt(x, y) == '/World/Subject'
            start = (y * width + x) * 4
            return tuple(frame.rgba()[start:start+3])

        expected = {'default': (0, 0, 255), 'preview': (255, 0, 0), 'full': (0, 255, 0)}
        assert state.materialPurpose() == 'preview'
        for purpose in ('preview', 'full', 'default', 'preview'):
            state.setMaterialPurpose(purpose)
            rgb = expected[purpose]
            assert tb.wait_until(lambda: display() == rgb, timeout=15), (purpose, display(), rgb)
            assert stage.GetRootLayer().ExportToString() == baseline
        assert tb.viewer().grab().save(str(Path(directory) / 'viewport.png'))

        core, _, test, widgets = tb.qt()
        assert tb.trigger_action('materialEditor')
        editor = tb.find_widget('materialDialog')
        icons = editor.findChild(widgets.QListWidget, 'icons')
        item = next(icons.item(i) for i in range(icons.count()) if icons.item(i).text() == 'Preview')
        assert item.data(core.Qt.ItemDataRole.UserRole + 2) == 2
        icons.scrollToItem(item)
        test.QTest.mouseDClick(icons.viewport(), core.Qt.MouseButton.LeftButton, pos=icons.visualItemRect(item).center())
        assert tb.wait_until(lambda: tb.widget_visible('network', widgets.QComboBox, editor))
        network = editor.findChild(widgets.QComboBox, 'network')
        assert {network.itemData(i) for i in range(1, network.count())} == {'outputs:surface', 'outputs:mtlx:surface'}
        network.setCurrentIndex(network.findData('outputs:mtlx:surface'))
        assert network.currentData() == 'outputs:mtlx:surface'
        graph = editor.findChild(widgets.QGraphicsView, 'graph')
        names = {node.text() for node in graph.scene().items()
                 if isinstance(node, widgets.QGraphicsSimpleTextItem) and node.isVisible()}
        assert 'Surface' in names and 'Fallback' not in names, names
        assert editor.grab().save(str(Path(directory) / 'material-networks.png'))
        editor.hide()

        subject, parent = '/World/Subject', '/World'
        binding = UsdShade.MaterialBindingAPI(stage.GetPrimAtPath(subject))

        def resolved(purpose):
            material, relationship = binding.ComputeBoundMaterial(materialPurpose=purpose)
            return material.GetPath(), relationship.GetPrim().GetPath()

        assert resolved('preview') == ('/Looks/Preview', parent)
        stageviz.command.assign_material([subject], '/Looks/Default', 'preview')
        assert tb.wait_for_commands()
        assert resolved('preview') == ('/Looks/Default', subject)
        assert resolved('full') == ('/Looks/Full', parent)
        stageviz.command.undo()
        assert tb.wait_for_commands() and stage.GetRootLayer().ExportToString() == baseline
        stageviz.command.redo()
        assert tb.wait_for_commands() and resolved('preview') == ('/Looks/Default', subject)
        stageviz.command.clear_relationships([subject + '.material:binding:preview'])
        assert tb.wait_for_commands() and resolved('preview') == ('/Looks/Preview', parent)
        assert resolved('full') == ('/Looks/Full', parent)

        plugins = []
        if os.environ.get('STAGEVIZ_TEST_HYDRA_RENDERER'):
            plugins.append(os.environ['STAGEVIZ_TEST_HYDRA_RENDERER'])
        if os.environ.get('STAGEVIZ_TEST_PRMAN_XPU'):
            plugins.append('HdPrmanXpuLoaderRendererPlugin')
        if plugins and os.name == 'nt' and os.environ.get('RMANTREE'):
            runtime = Path(os.environ['RMANTREE'])
            for name in ('bin', 'lib'):
                stack.enter_context(os.add_dll_directory(str(runtime / name)))
        for plugin in plugins:
            renderer = stageviz.HydraRenderer(plugin)
            try:
                try:
                    renderer.set_purposes('auto', True, True, True)
                except ValueError:
                    pass
                else:
                    raise AssertionError('Auto is no longer a selectable material purpose')
                for purpose in (None, 'preview', 'default', 'full'):
                    if purpose is not None:
                        renderer.set_purposes(purpose, True, True, True)

                    def converged():
                        try:
                            frame = renderer.render_frame(64, 64, True, 'color', 'rgb', '/Camera', '', 4, 8)
                        except RuntimeError as error:
                            raise AssertionError((plugin, purpose, str(error))) from error
                        if frame is None or not frame[3]:
                            return False
                        return tuple(renderer.sample_pixel(32, 32)[1]) == expected[purpose or 'full']

                    assert tb.wait_until(converged, timeout=120), (plugin, purpose, renderer.sample_pixel(32, 32))
                    assert state.materialPurpose() == 'preview' and display() == expected['preview']
            finally:
                renderer.close()
            print('PASS', plugin, 'independent material purposes')
        if plugins and os.environ.get('RMANTREE'):
            script = Path(__file__).resolve().parents[2] / 'support/prman/prmanipr.py'
            ipr = runpy.run_path(str(script))['_stageviz_renderman_preview']
            assert ipr is not None
            try:
                gc.collect()
                ipr._width.setValue(64)
                ipr._height.setValue(64)
                assert tb.wait_until(lambda: ipr._renderer is not None and ipr._save.isEnabled(), timeout=30), (
                    ipr._render_message
                )
                button = ipr.findChild(widgets.QToolButton, 'renderManPurposes')
                assert button and button.isVisible()

                actions = button.menu().actions()
                assert [action.text() for action in actions] == [
                    'Purposes', 'Default', 'Render', 'Proxy', 'Guide', '',
                    'Material purposes', 'Default', 'Preview', 'Full']
                assert not actions[6].isEnabled() and all(a.menu() is None for a in actions)
                assert state.iprMaterialPurpose() == 'full' and actions[-1].isChecked()
                preview = next(a for a in actions if a.objectName() == 'renderManMaterialPurpose_preview')
                preview.trigger()
                assert button.isChecked() and state.iprMaterialPurpose() == 'preview'
                assert preview.isChecked() and sum(a.isChecked() for a in actions[7:]) == 1
                assert state.materialPurpose() == 'preview'
                actions[4].trigger()
                assert not ipr._geometry_purposes[0] and state.showGuides()
                assert ipr.grab().save(str(Path(directory) / 'ipr.png'))
            finally:
                ipr.close()
        del stage, binding
        assert session.newStage() and tb.wait_for_commands()
    print('PASS Storm material purpose, inheritance, assignment, undo, redo and clear')
