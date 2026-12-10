# SPDX-License-Identifier: BSD-3-Clause
"""Equivalent saves retain textured render objects without a framebuffer handoff."""
import json
import math
from collections import Counter
from pathlib import Path
import sys
import tempfile
import time

import stageviz
from pxr import Sdf, Usd, UsdGeom, UsdShade
from PySide6 import QtGui, QtOpenGLWidgets

sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def run(disposable=False, material_count=6, as_sublayer=False):
    assert disposable, 'requires a disposable app'
    directory = Path(tempfile.mkdtemp(prefix='stageviz-material-save-'))
    texture = directory / 'checker.png'
    image = QtGui.QImage(16, 16, QtGui.QImage.Format.Format_RGB32)
    for y in range(16):
        for x in range(16):
            image.setPixelColor(x, y, QtGui.QColor('#dddddd' if (x // 4 + y // 4) % 2 else '#333333'))
    assert image.save(str(texture))
    session = stageviz.session()
    assert session.newStage()
    session.setPreserveState(False)
    source = Usd.Stage.CreateInMemory()
    paths = []
    columns = max(3, math.ceil(math.sqrt(material_count)))
    rows = math.ceil(material_count / columns)
    for index in range(material_count):
        material_path = '/SaveTests/Materials/Paint%d' % index
        material = UsdShade.Material.Define(source, material_path)
        shader = UsdShade.Shader.Define(source, material_path + '/Surface')
        shader.CreateIdAttr('ND_standard_surface_surfaceshader')
        shader.CreateInput('base', Sdf.ValueTypeNames.Float).Set(0.)
        shader.CreateInput('specular', Sdf.ValueTypeNames.Float).Set(0.)
        shader.CreateInput('emission', Sdf.ValueTypeNames.Float).Set(1.)
        image_shader = UsdShade.Shader.Define(source, material_path + '/Image')
        image_shader.CreateIdAttr('ND_image_color3')
        image_shader.CreateInput('file', Sdf.ValueTypeNames.Asset).Set(Sdf.AssetPath(str(texture)))
        image_shader.CreateInput('default', Sdf.ValueTypeNames.Color3f).Set((1., 0., 1.))
        shader.CreateInput('emission_color', Sdf.ValueTypeNames.Color3f).ConnectToSource(
            image_shader.CreateOutput('out', Sdf.ValueTypeNames.Color3f))
        shader.CreateInput('emission', Sdf.ValueTypeNames.Float).Set(.4 + .1 * (index % 6))
        material.CreateSurfaceOutput('mtlx').ConnectToSource(shader.CreateOutput('out', Sdf.ValueTypeNames.Token))
        path = '/SaveTests/Mesh%d' % index
        mesh = UsdGeom.Mesh.Define(source, path)
        mesh.CreatePointsAttr([(-1, -1, 0), (1, -1, 0), (1, 1, 0), (-1, 1, 0)])
        mesh.CreateFaceVertexCountsAttr([4])
        mesh.CreateFaceVertexIndicesAttr([0, 1, 2, 3])
        mesh.CreateSubdivisionSchemeAttr('none')
        mesh.CreateNormalsAttr([(0, 0, 1)] * 4)
        mesh.SetNormalsInterpolation('vertex')
        UsdGeom.PrimvarsAPI(mesh).CreatePrimvar('st', Sdf.ValueTypeNames.TexCoord2fArray, 'faceVarying').Set(
            [(0, 0), (1, 0), (1, 1), (0, 1)])
        mesh.AddTranslateOp().Set(((index % columns - (columns - 1) / 2) * 2.5,
                                     (index // columns - (rows - 1) / 2) * 2.5, 0))
        UsdShade.MaterialBindingAPI.Apply(mesh.GetPrim()).Bind(material)
        paths.append(path)
    if as_sublayer:
        library = directory / 'library.usda'
        assert source.GetRootLayer().Export(str(library))
        stageviz.command.add_sublayer(str(library))
    else:
        stageviz.command.merge_stage(source)
    assert tb.wait_for_commands()
    assert session.stage().GetRootLayer().anonymous
    state = session.viewState()
    state.setSceneMaterialsEnabled(True)
    state.setMaterialMode(stageviz.MaterialAll)
    state.setGridEnabled(False)
    state.setSceneStatsEnabled(False)
    state.setPerformanceStatsEnabled(False)
    state.camera().setAxisYaw(0)
    state.camera().setCameraUp(stageviz.CameraUpY)
    state.camera().setAxisPitch(0)
    state.camera().setAxisRoll(0)
    state.camera().frame(session.boundingBox(paths))
    session.selection().clear()
    viewport = tb.find_widget('imagingGLWidget', QtOpenGLWidgets.QOpenGLWidget)
    assert viewport is not None

    def settled():
        viewport.repaint()
        return bool(viewport.property('renderConverged')) and not viewport.property('stageHandoffPending')

    assert tb.wait_until(settled, timeout=120)
    reference = viewport.grabFramebuffer().scaled(160, 120)
    colors = Counter(reference.pixelColor(x, y).getRgb()[:3] for y in range(120) for x in range(160))
    assert sum(count > 50 and max(rgb) - min(rgb) <= 2 for rgb, count in colors.items()) >= 8, (
        'checker textures must be visibly rendered', colors.most_common(12))
    assert tb.viewer().grab().save(str(directory / 'before.png'))
    original_behavior = viewport.updateBehavior()
    records = []
    pending_frames = []
    sampled_images = []
    failures = []
    recording = False
    reading = False

    def error(image):
        small = image.scaled(160, 120)
        return sum(abs(reference.pixelColor(x, y).getRgb()[c] - small.pixelColor(x, y).getRgb()[c])
                   for y in range(120) for x in range(160) for c in range(3)) / (160 * 120 * 3)

    def presented(elapsed):
        nonlocal reading
        if not recording or reading:
            return
        reading = True
        try:
            pending_frames.append(dict(pending=int(viewport.property('pendingMaterials') or 0)))
            sampled_images.append(viewport.grabFramebuffer().scaled(160, 120))
        except Exception as exc:
            failures.append(str(exc))
        finally:
            reading = False

    viewport.renderReady.connect(presented)
    try:
        for name in ('first.usda', 'second.usdc', 'converted.usdc', 'isolated.usdc', 'full.usdc'):
            if name == 'converted.usdc':
                assert session.load(str(directory / 'first.usda')) and tb.wait_for_commands()
                state.camera().setCameraUp(stageviz.CameraUpY)
                state.camera().setAxisYaw(0)
                state.camera().setAxisPitch(0)
                state.camera().setAxisRoll(0)
                state.camera().frame(session.boundingBox(paths))
                assert tb.wait_until(settled, timeout=120)
                reference = viewport.grabFramebuffer().scaled(160, 120)
            elif name in ('isolated.usdc', 'full.usdc'):
                session.setMask(paths[:3] if name == 'isolated.usdc' else [])
                assert tb.wait_until(settled, timeout=120)
                reference = viewport.grabFramebuffer().scaled(160, 120)
            destination = directory / name
            pending_frames = []
            sampled_images = []
            recording = True
            start = time.perf_counter()
            wall_start = time.time() * 1000
            previous_stage = session.stage()
            previous_root = previous_stage.GetRootLayer()
            if name == 'first.usda':
                assert session.saveToFile(str(destination))
            else:
                assert session.saveLayerAs(session.stage().GetRootLayer().identifier, str(destination))
            dispatch_ms = (time.perf_counter() - start) * 1000
            if name == 'converted.usdc' or (as_sublayer and name in ('first.usda', 'second.usdc')):
                assert session.stage() != previous_stage, 'typed codec conversion replaces the stage'
            else:
                assert session.stage() == previous_stage, 'compatible save must retain the stage'
                assert session.stage().GetRootLayer() == previous_root
            assert Path(session.filename()) == destination, (session.filename(), destination)
            assert state.camera().cameraUp() == stageviz.CameraUpY, 'saving must preserve camera orientation'
            assert viewport.property('stageHandoffPending') is None, 'temporary buffer removed'
            immediate = viewport.grabFramebuffer().scaled(160, 120)
            first_frame_ms = (time.perf_counter() - start) * 1000
            assert tb.wait_until(settled, timeout=120)
            recording = False
            elapsed_ms = (time.perf_counter() - start) * 1000
            wall_end = time.time() * 1000
            for row, image in zip(pending_frames, sampled_images):
                row['image_error'] = error(image)
            assert error(immediate) < .1, 'immediate save shading changed'
            assert pending_frames and not failures, (pending_frames, failures)
            assert all(row['image_error'] < .1 and row['pending'] == 0 for row in pending_frames), pending_frames
            assert error(viewport.grabFramebuffer()) < .1, 'saved material shading changed'
            assert viewport.updateBehavior() == original_behavior
            for index, path in enumerate(paths):
                prim = session.stage().GetPrimAtPath(path)
                assert str(UsdShade.MaterialBindingAPI(prim).ComputeBoundMaterial()[0].GetPath()) == (
                    '/SaveTests/Materials/Paint%d' % index)
            records.append(dict(name=name, elapsed_ms=elapsed_ms, save_dispatch_ms=dispatch_ms, first_frame_ms=first_frame_ms, start_wall_ms=wall_start,
                                end_wall_ms=wall_end, pending_frames=list(pending_frames)))
            (directory / 'results.json').write_text(json.dumps(records, indent=2))
            assert tb.viewer().grab().save(str(directory / (name + '.png')))
            tb.snapshot_qt_state(name)
            stage = session.stage()
            assert session.saveToFile(str(destination)) and session.stage() == stage
            assert not viewport.property('stageHandoffPending'), 'ordinary save must not rebuild presentation'
        assert not session.saveToFile('') and not viewport.property('stageHandoffPending')
        # A normal document load must not inherit Save As presentation state.
        assert session.load(str(directory / 'first.usda')) and tb.wait_for_commands()
        assert not viewport.property('stageHandoffPending')
        assert tb.wait_until(settled, timeout=120)
        assert all(session.stage().GetPrimAtPath(path) for path in paths)
        (directory / 'results.json').write_text(json.dumps(records, indent=2))
        print('PASS: textured MaterialX saves preserve every frame without re-preparing materials', directory)
    finally:
        viewport.renderReady.disconnect(presented)
