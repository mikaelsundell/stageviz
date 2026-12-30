# SPDX-License-Identifier: BSD-3-Clause
"""Root edits and stage up-axis changes retain unrelated MaterialX shading."""
import json
from pathlib import Path
import sys
import tempfile

import stageviz
from pxr import Sdf, Usd, UsdGeom, UsdShade
from PySide6 import QtOpenGLWidgets

sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def run(disposable=False, operation=None, explicit=False):
    if operation is None:
        run(disposable, 'stage-up')
        for explicit in (False, True):
            for operation in ('delete', 'copy', 'instance', 'reorder', 'rename', 'rename-child'):
                run(disposable, operation, explicit)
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
    if operation != 'stage-up':
        for index in range(3):
            UsdGeom.Xform.Define(fixture, '/Root%d' % index).AddTranslateOp().Set((index * 3., -10., 0.))
            cube = UsdGeom.Cube.Define(fixture, '/Root%d/Mesh' % index)
            UsdShade.MaterialBindingAPI.Apply(cube.GetPrim()).Bind(
                UsdShade.Material.Get(fixture, '/Materials/Paint%d' % index))
    if explicit:
        fixture.GetRootLayer().rootPrimOrder = ['Root2', 'Root0', 'Root1', 'GeometryTests', 'Materials']
    stageviz.command.merge_stage(fixture)
    assert tb.wait_for_commands()
    if explicit:
        session.stage().GetRootLayer().rootPrimOrder = ['Root2', 'Root0', 'Root1', 'GeometryTests', 'Materials']
        if operation == 'rename-child':
            session.stage().GetPrimAtPath('/GeometryTests').SetChildrenReorder(['Bound1', 'Bound2', 'Bound0', 'Additions'])
    assert all(session.stage().GetPrimAtPath(path) for path in paths)
    assert session.stage().GetPrimAtPath('/GeometryTests/Additions')
    state = session.viewState()
    state.setSceneMaterialsEnabled(True)
    state.setMaterialMode(stageviz.MaterialAll)
    state.setGridEnabled(False)
    state.camera().setCameraUp(stageviz.CameraUpZ if operation == 'stage-up' else stageviz.CameraUpY)
    state.camera().setAxisYaw(0)
    state.camera().setAxisPitch(25 if operation == 'stage-up' else 0)
    state.camera().setAxisRoll(0)
    state.camera().frame(session.boundingBox(paths))
    session.selection().clear()
    viewport = tb.find_widget('imagingGLWidget', QtOpenGLWidgets.QOpenGLWidget)

    def settled():
        viewport.repaint()
        return bool(viewport.property('renderConverged'))

    assert tb.wait_until(settled, timeout=120)
    def has_material_colors(image):
        return all(any(image.pixelColor(x, y).getRgb()[channel] > 180
                       and image.pixelColor(x, y).getRgb()[(channel + 1) % 3] < 80
                       for y in range(image.height()) for x in range(image.width())) for channel in range(3))

    reference = viewport.grabFramebuffer().scaled(96, 64)
    assert tb.viewer().grab().save(str(directory / 'before.png'))
    assert has_material_colors(reference), ('bound materials are visibly colored', directory)
    region = [(x, y) for y in range(64) for x in range(96)
              if max(reference.pixelColor(x, y).getRgb()[:3]) - min(reference.pixelColor(x, y).getRgb()[:3]) > 120]
    assert region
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
        row = dict(action=label, frames=len(samples), pending=max(p for p, _ in samples))
        if operation == 'stage-up':
            # A change in camera orientation moves the colored pixels.
            row['all_frames_shaded'] = all(has_material_colors(image) for _, image in samples)
        else:
            row['max_pixel_error'] = max(
                sum(abs(reference.pixelColor(x, y).getRgb()[c] - image.pixelColor(x, y).getRgb()[c])
                    for x, y in region for c in range(3)) / (len(region) * 3)
                for _, image in samples)
        records.append(row)
        (directory / 'results.json').write_text(json.dumps(records, indent=2))
        for index, (_, image) in enumerate(samples):
            image.save(str(directory / ('%s-frame-%d.png' % (label,index))))
        assert tb.viewer().grab().save(str(directory / (label + '-current.png')))
        assert row['pending'] == 0, dict(row, evidence=str(directory))
        if operation == 'stage-up':
            assert row['all_frames_shaded'], dict(row, evidence=str(directory))
        else:
            assert row['max_pixel_error'] < .1, dict(row, evidence=str(directory))
        assert tb.viewer().grab().save(str(directory / (label + '.png')))
        tb.snapshot_qt_state(label)
        samples.clear()

    viewport.renderReady.connect(presented)
    records = []
    stage = session.stage()
    rename_source, rename_dest, renamed_mesh = (
        ('/GeometryTests/Bound1', '/GeometryTests/Renamed', '/GeometryTests/Renamed') if operation == 'rename-child'
        else ('/GeometryTests', '/Renamed', '/Renamed/Bound1'))
    def order():
        parent = stage.GetPrimAtPath('/GeometryTests') if operation == 'rename-child' else stage.GetPseudoRoot()
        return [str(p.GetPath()) for p in parent.GetAllChildren()]
    before = order()
    def apply():
        if operation == 'delete':
            stageviz.command.delete_paths(['/Root1'])
        elif operation == 'copy':
            stageviz.command.copy_paths(['/Root1'])
        elif operation == 'instance':
            stageviz.command.instance_paths(['/Root1'])
        elif operation in ('rename', 'rename-child'):
            stageviz.command.rename_path(rename_source, 'Renamed')
        else:
            stageviz.command.move_path(['/Root1'], '/', 0)
    try:
        recording = True
        if operation == 'stage-up':
            for label, action, axis, camera_axis, token in (
                    ('y-up', lambda: stageviz.command.set_stage_up(stageviz.StageUpY),
                     stageviz.StageUpY, stageviz.CameraUpY, UsdGeom.Tokens.y),
                    ('undo-y-up', stageviz.command.undo, stageviz.StageUpZ, stageviz.CameraUpZ, UsdGeom.Tokens.z),
                    ('redo-y-up', stageviz.command.redo, stageviz.StageUpY, stageviz.CameraUpY, UsdGeom.Tokens.y)):
                action()
                check(label)
                assert session.stageUp() == axis and UsdGeom.GetStageUpAxis(stage) == token
                assert state.camera().cameraUp() == camera_axis
                assert order() == before
            print('PASS stage up-axis material retention', directory)
            return
        apply(); check(operation)
        after = order()
        assert after != before
        if operation == 'delete':
            assert not stage.GetPrimAtPath('/Root1')
        elif operation == 'reorder':
            assert after[0] == '/Root1'
        elif operation in ('rename', 'rename-child'):
            assert after == [rename_dest if path == rename_source else path for path in before]
            assert not stage.GetPrimAtPath(rename_source)
            bound = UsdShade.MaterialBindingAPI(stage.GetPrimAtPath(renamed_mesh)).ComputeBoundMaterial()[0]
            assert str(bound.GetPath()) == '/Materials/Paint1', 'rename preserves binding'
        else:
            assert len(after) == len(before) + 1
            duplicate = next(path for path in after if path not in before)
            bound = UsdShade.MaterialBindingAPI(stage.GetPrimAtPath(duplicate + '/Mesh')).ComputeBoundMaterial()[0]
            assert str(bound.GetPath()) == '/Materials/Paint1', 'duplicate preserves binding'
        stageviz.command.undo(); check('undo-' + operation)
        assert order() == before, (operation, before, order())
        stageviz.command.redo(); check('redo-' + operation)
        assert order() == after
        stageviz.command.undo(); check('restore-' + operation)
        assert order() == before
        print('PASS root material updates', operation, explicit, directory)
    finally:
        recording = False
        viewport.renderReady.disconnect(presented)
