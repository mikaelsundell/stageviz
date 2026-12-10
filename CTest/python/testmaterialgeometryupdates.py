# SPDX-License-Identifier: BSD-3-Clause
"""Adding unrelated primitives must not restart existing MaterialX preparation."""
import json
from pathlib import Path
import sys
import tempfile

import stageviz
from pxr import Sdf, Usd, UsdGeom, UsdShade
from PySide6 import QtOpenGLWidgets

sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def run(disposable=False, root_level=None):
    if root_level is None:
        run(disposable=disposable, root_level=False)
        run(disposable=disposable, root_level=True)
        return
    assert disposable, 'requires a disposable app'
    directory = Path(tempfile.mkdtemp(prefix='stageviz-material-geometry-'))
    session = stageviz.session()
    assert session.newStage()
    session.setPreserveState(False)
    fixture = Usd.Stage.CreateInMemory()
    paths = []
    for index, color in enumerate(((1., 0., 0.), (0., 1., 0.), (0., 0., 1.))):
        material = UsdShade.Material.Define(fixture, '/Materials/Paint%d' % index)
        shader = UsdShade.Shader.Define(fixture, str(material.GetPath()) + '/Surface')
        shader.CreateIdAttr('ND_standard_surface_surfaceshader')
        for name, value in (('base', 0.), ('specular', 0.), ('emission', 1.)):
            shader.CreateInput(name, Sdf.ValueTypeNames.Float).Set(value)
        shader.CreateInput('emission_color', Sdf.ValueTypeNames.Color3f).Set(color)
        material.CreateSurfaceOutput('mtlx').ConnectToSource(shader.CreateOutput('out', Sdf.ValueTypeNames.Token))
        path = '/GeometryTests/Bound%d' % index
        cube = UsdGeom.Cube.Define(fixture, path)
        cube.AddTranslateOp().Set(((index - 1) * 3., 0, 0))
        UsdShade.MaterialBindingAPI.Apply(cube.GetPrim()).Bind(material)
        paths.append(path)
    # Draw new geometry below the existing objects, then compare the existing
    # objects' colored pixels independently of the newly visible geometry.
    UsdGeom.Xform.Define(fixture, '/GeometryTests/Additions').AddTranslateOp().Set((0., -4., 0))
    stageviz.command.merge_stage(fixture)
    assert tb.wait_for_commands()
    assert all(session.stage().GetPrimAtPath(path) for path in paths)
    assert session.stage().GetPrimAtPath('/GeometryTests/Additions')
    state = session.viewState()
    state.setSceneMaterialsEnabled(True)
    state.setMaterialMode(stageviz.MaterialAll)
    state.setGridEnabled(False)
    state.camera().setCameraUp(stageviz.CameraUpY)
    state.camera().setAxisYaw(0)
    state.camera().setAxisPitch(0)
    state.camera().setAxisRoll(0)
    state.camera().frame(session.boundingBox(paths))
    session.selection().clear()
    viewport = tb.find_widget('imagingGLWidget', QtOpenGLWidgets.QOpenGLWidget)

    def settled():
        viewport.repaint()
        return bool(viewport.property('renderConverged'))

    assert tb.wait_until(settled, timeout=120)
    reference = viewport.grabFramebuffer().scaled(96, 64)
    assert all(any(reference.pixelColor(x, y).getRgb()[channel] > 180
                   and reference.pixelColor(x, y).getRgb()[(channel + 1) % 3] < 80
                   for y in range(64) for x in range(96)) for channel in range(3)), 'bound materials are visibly colored'
    region = [(x, y) for y in range(64) for x in range(96)
              if max(reference.pixelColor(x, y).getRgb()[:3]) - min(reference.pixelColor(x, y).getRgb()[:3]) > 120]
    assert region
    assert tb.viewer().grab().save(str(directory / 'before.png'))
    samples = []
    reading = False
    recording = False

    def presented(elapsed):
        nonlocal reading
        if not recording or reading:
            return
        reading = True
        try:
            samples.append((int(viewport.property('pendingMaterials') or 0), viewport.grabFramebuffer().scaled(96, 64)))
        finally:
            reading = False

    def check(label):
        assert tb.wait_for_commands() and tb.wait_until(settled, timeout=120)
        assert samples, label
        errors = [sum(abs(reference.pixelColor(x, y).getRgb()[c] - image.pixelColor(x, y).getRgb()[c])
                      for x, y in region for c in range(3)) / (len(region) * 3)
                  for pending, image in samples]
        row = dict(action=label, frames=len(samples), pending=max(p for p, image in samples), max_pixel_error=max(errors))
        records.append(row)
        (directory / 'results.json').write_text(json.dumps(records, indent=2))
        assert row['pending'] == 0 and (root_level or row['max_pixel_error'] < .1), row
        assert tb.viewer().grab().save(str(directory / (label + '.png')))
        tb.snapshot_qt_state(label)
        samples.clear()

    viewport.renderReady.connect(presented)
    records = []
    try:
        for shape in ('Plane', 'Sphere', 'Cube', 'Mesh'):
            recording = True
            parent = '/' if root_level else '/GeometryTests/Additions'
            path = ('/' if root_level else parent + '/') + shape
            if shape == 'Mesh':
                stageviz.command.new_mesh(parent, shape)
            else:
                stageviz.command.new_prim(parent, shape, shape)
            check('add-' + shape)
            assert session.stage().GetPrimAtPath(path)
            if not root_level:
                assert path in stageviz.render().capturePaths(False), 'new primitive is visible'
            samples.clear()
            stageviz.command.undo()
            check('undo-' + shape)
            assert not session.stage().GetPrimAtPath(path)
            stageviz.command.redo()
            check('redo-' + shape)
            assert session.stage().GetPrimAtPath(path)
            recording = False
        print('PASS: existing MaterialX shading survives primitive additions, undo and redo', directory)
    finally:
        viewport.renderReady.disconnect(presented)
