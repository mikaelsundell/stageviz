# SPDX-License-Identifier: BSD-3-Clause
"""MaterialX viewport preparation presents frames and preserves authored bindings."""
import json
from pathlib import Path
import sys
import tempfile

import stageviz
from pxr import Sdf, Usd, UsdGeom, UsdShade
from PySide6 import QtOpenGLWidgets, QtWidgets

sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def run(disposable=False):
    assert disposable, 'requires a disposable app'
    directory = Path(tempfile.mkdtemp(prefix='stageviz-material-preparation-'))
    filename = directory / 'materials.usda'
    fixture = Usd.Stage.CreateNew(str(filename))
    for index in range(5):
        path = '/Materials/Paint%d' % index
        material = UsdShade.Material.Define(fixture, path)
        shader = UsdShade.Shader.Define(fixture, path + '/Surface')
        shader.CreateIdAttr('ND_standard_surface_surfaceshader')
        shader.CreateInput('base_color', Sdf.ValueTypeNames.Color3f).Set((.1 + .2*index, .1, .6))
        material.CreateSurfaceOutput('mtlx').ConnectToSource(shader.CreateOutput('out', Sdf.ValueTypeNames.Token))
        if index < 4:
            cube = UsdGeom.Cube.Define(fixture, '/World/Cube%d' % index)
            cube.AddTranslateOp().Set((index*3, 0, 0))
            UsdShade.MaterialBindingAPI.Apply(cube.GetPrim()).Bind(material)
    assert fixture.GetRootLayer().Save()
    del fixture, cube, material, shader
    session = stageviz.session()
    viewport = tb.find_widget('imagingGLWidget', QtOpenGLWidgets.QOpenGLWidget)
    assert viewport is not None
    frames = []
    presentation = []

    def presented():
        pending = int(viewport.property('pendingMaterials') or 0)
        frames.append(pending)
        bar = tb.viewer().findChild(QtWidgets.QStatusBar, 'statusbar')
        assert bar is not None
        presentation.append((pending, bar.currentMessage().strip()))

    viewport.frameSwapped.connect(presented)
    try:
        assert session.load(str(filename)) and tb.wait_for_commands()
        assert tb.trigger_action('displayFrameAll')
        assert tb.wait_until(lambda: frames and viewport.property('renderConverged'), timeout=60)
        assert any(pending > 0 for pending in frames), frames
        assert frames[-1] == 0
        assert tb.viewer().findChild(QtWidgets.QLabel, 'renderStatus') is None
        assert all(not text.startswith('Render elapsed:') for pending, text in presentation if pending)
        original = session.stage().GetRootLayer().ExportToString()
        assert tb.viewer().grab().save(str(directory / 'prepared.png'))
        assert session.stage().GetRootLayer().ExportToString() == original
        stageviz.command.clear()

        def binding():
            prim = session.stage().GetPrimAtPath('/World/Cube0')
            return str(UsdShade.MaterialBindingAPI(prim).ComputeBoundMaterial()[0].GetPath())

        # Paint4 has not been used by the viewport before this assignment.
        stageviz.command.assign_material(['/World/Cube0'], '/Materials/Paint4')
        assert tb.wait_for_commands() and binding() == '/Materials/Paint4'
        stageviz.command.undo()
        assert tb.wait_for_commands() and binding() == '/Materials/Paint0'
        stageviz.command.redo()
        assert tb.wait_for_commands() and binding() == '/Materials/Paint4'
        assert tb.wait_until(lambda: viewport.property('renderConverged'), timeout=60)
        # Repeated visibility, population and activation changes must preserve
        # the material binding and the restored beauty image.
        def settled():
            viewport.repaint()
            return bool(viewport.property('renderConverged'))

        assert tb.wait_until(settled, timeout=60)
        def navigation_idle():
            viewport.repaint()
            return not viewport.property('interactiveNavigation')

        assert tb.wait_until(navigation_idle, timeout=10)
        camera = session.viewState().camera()
        distance = camera.cameraDistance()
        camera.setCameraDistance(distance * 1.1)
        assert viewport.property('interactiveNavigation'), 'camera movement retains navigation debounce'
        camera.setCameraDistance(distance)
        assert tb.wait_until(navigation_idle, timeout=10)
        assert tb.wait_until(settled, timeout=60)
        reference = viewport.grabFramebuffer().scaled(100, 80)
        for cycle in range(3):
            stageviz.command.hide_paths(['/World/Cube0'])
            assert tb.wait_for_commands()
            assert UsdGeom.Imageable(session.stage().GetPrimAtPath('/World/Cube0')).ComputeVisibility() == 'invisible'
            stageviz.command.show_paths(['/World/Cube0'])
            assert tb.wait_for_commands() and tb.wait_until(settled, timeout=60)
            stageviz.command.isolate_paths(['/World/Cube0'])
            assert tb.wait_for_commands() and tb.wait_until(settled, timeout=60)
            stageviz.command.isolate_paths([])
            assert tb.wait_for_commands() and tb.wait_until(settled, timeout=60)
            # There is no public active-state command binding; only this
            # disposable fixture is edited directly for activation coverage.
            assert session.stage().GetPrimAtPath('/World').SetActive(False)
            assert tb.wait_until(settled, timeout=60)
            assert not session.stage().GetPrimAtPath('/World/Cube0')
            assert not viewport.property('interactiveNavigation'), 'clipping-only changes are not navigation'
            assert session.stage().GetPrimAtPath('/World').SetActive(True)
            assert tb.wait_until(settled, timeout=60)
            assert not viewport.property('interactiveNavigation'), 'restored scene bounds do not delay warm preparation'
            assert binding() == '/Materials/Paint4'
            restored = viewport.grabFramebuffer().scaled(100, 80)
            error = sum(abs(reference.pixelColor(x, y).getRgb()[c] -
                            restored.pixelColor(x, y).getRgb()[c])
                        for y in range(80) for x in range(100) for c in range(3)) / (100*80*3)
            assert error < 1, (cycle, error)
        tb.snapshot_qt_state('material-cache-restored')
        # A capture requested during fresh preparation must render every material.
        assert session.load(str(filename)) and tb.wait_for_commands()
        assert tb.trigger_action('displayFrameAll')
        capture = stageviz.render().capture()
        assert set(capture.paths()) == {'/World/Cube%d' % index for index in range(4)}
        capture.save(str(directory / 'capture.png'))
        assert tb.wait_until(lambda: viewport.property('pendingMaterials') == 0, timeout=60)
        assert tb.wait_until(lambda: not tb.viewer().findChild(QtWidgets.QStatusBar, 'statusbar').currentMessage().strip().startswith('Preparing materials'))
        assert session.stage().GetRootLayer().ExportToString() == original
        (directory / 'frames.json').write_text(json.dumps(frames))
        (directory / 'render-status.json').write_text(json.dumps(presentation))
        tb.snapshot_qt_state('material-prepared')
        print('PASS: progressive MaterialX frames, convergence, capture and assignment undo/redo', directory)
    finally:
        viewport.frameSwapped.disconnect(presented)
