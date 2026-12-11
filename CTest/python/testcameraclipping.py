# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell
"""Edited scene bounds follow front-view tumbling without reframing the camera."""
from pathlib import Path
import json
import runpy
import statistics
import time

import stageviz
from pxr import Gf, Usd, UsdGeom

_base = runpy.run_path(str(Path(__file__).with_name('testviewport.py')),
                      init_globals={'_VIEWPORT_AUTORUN': False})
tb = _base['tb']


class CameraClippingTest(_base['ViewportTest']):
    paths = ['/World/Left', '/World/Right']

    def setup(self):
        assert self.disposable
        self.original_filename = stageviz.session().filename()
        self.original_selection = list(stageviz.session().paths())
        self.fixture = self.directory / 'clipping.usda'
        stage = Usd.Stage.CreateNew(str(self.fixture))
        UsdGeom.SetStageUpAxis(stage, UsdGeom.Tokens.z)
        for path,x in zip(self.paths,(-20,20)):
            sphere = UsdGeom.Sphere.Define(stage,path)
            sphere.GetRadiusAttr().Set(3)
            sphere.AddTranslateOp().Set(Gf.Vec3d(x,0,0))
        stage.GetRootLayer().Save()
        del sphere, stage
        assert stageviz.session().load(str(self.fixture)) and tb.wait_for_commands()
        camera = stageviz.session().viewState().camera()
        camera.setBoundingBox(stageviz.session().boundingBox())
        camera.setFov(40)
        camera.setAspectRatio(1.5)
        camera.setAspectRatioLocked(True)
        camera.setCameraDistance(350)
        camera.setCameraView(stageviz.CameraViewFront)
        self.frame_bounds = camera.boundingBox()
        self.focus = camera.focusPoint()
        self.distance = camera.cameraDistance()
        self.check('initial-front')

    def check(self,label):
        tb.process_events(100)
        capture = stageviz.render().capture()
        actual = set(capture.paths())
        assert actual == set(self.paths), (label,actual)
        self.snapshot(label)
        print('CLIPPING_CHECKPOINT',json.dumps({'paths':sorted(actual), 'focus':stageviz.session().viewState().camera().focusPoint()}))

    def move_and_tumble(self):
        camera = stageviz.session().viewState().camera()
        def matrix(x):
            return tuple(tuple(row) for row in Gf.Matrix4d(1).SetTranslate(Gf.Vec3d(x,0,0)))
        stageviz.command.set_transforms(['/World/Right'],[matrix(20)],[matrix(-100)])
        assert tb.wait_for_commands()
        assert camera.boundingBox()==self.frame_bounds
        assert camera.focusPoint()==self.focus and camera.cameraDistance()==self.distance
        assert stageviz.session().boundingBox()[0][0] <= -103
        self.check('expanded-front')
        for index,delta in enumerate((15,15,15,15,-30,-30)):
            camera.tumble(delta,0)
            self.check('tumble-'+str(index))
        stageviz.command.undo()
        assert tb.wait_for_commands()
        self.check('move-undone')
        stageviz.command.redo()
        assert tb.wait_for_commands()
        self.check('move-redone')
        assert camera.focusPoint()==self.focus and camera.cameraDistance()==self.distance

    def animation(self):
        fixture = self.directory / 'animated-clipping.usda'
        stage = Usd.Stage.CreateNew(str(fixture))
        UsdGeom.SetStageUpAxis(stage, UsdGeom.Tokens.y)
        stage.SetStartTimeCode(0)
        stage.SetEndTimeCode(48)
        for path, x in zip(self.paths, (-3, 3)):
            sphere = UsdGeom.Sphere.Define(stage, path)
            sphere.GetRadiusAttr().Set(1.5)
            translate = sphere.AddTranslateOp()
            translate.Set(Gf.Vec3d(x, 0, 0))
            for frame, z in ((0, 0), (24, -60), (48, 0)):
                translate.Set(Gf.Vec3d(x, 0, z), frame)
        stage.GetRootLayer().Save()
        del translate, sphere, stage
        assert stageviz.session().load(str(fixture)) and tb.wait_for_commands()
        tb.process_events(100)
        camera = stageviz.session().viewState().camera()
        camera.setCameraUp(stageviz.CameraUpY)
        camera.setProjectionMode(stageviz.ProjectionFieldOfView)
        camera.setAxisYaw(0)
        camera.setAxisPitch(0)
        camera.setAxisRoll(0)
        camera.setFocusPoint(0, 0, 0)
        camera.setCameraDistance(12)
        camera.setNearClipping(1)
        camera.setFarClipping(2000000)
        framing = camera.boundingBox()
        _, _, _, QtWidgets = tb.qt()
        timeline = tb.viewer().findChild(QtWidgets.QWidget, 'timelineControls')
        frame_control = timeline.findChild(QtWidgets.QSpinBox, 'frame')
        assert frame_control is not None
        assert tb.wait_until(lambda: not self.viewport().property('interactiveNavigation')), 'camera setup settles'
        for frame in (0, 12, 24, 48, 24, 0):
            frame_control.setValue(frame)
            self.check('animation-' + str(frame))
            diagnostics = stageviz.render().inspectPrim(self.paths[0])
            assert diagnostics['timeCode'] == frame
            view = Gf.Matrix4d(*[v for row in diagnostics['camera']['view'] for v in row])
            bounds = UsdGeom.BBoxCache(Usd.TimeCode(frame),
                                      [UsdGeom.Tokens.default_]).ComputeWorldBound(
                                          stageviz.session().stage().GetPseudoRoot()).ComputeAlignedRange()
            near, far = diagnostics['camera']['clippingRange']
            for corner in range(8):
                depth = -view.Transform(bounds.GetCorner(corner))[2]
                assert near <= depth <= far, (frame, near, depth, far)
            assert camera.boundingBox() == framing
            assert camera.focusPoint() == (0, 0, 0) and camera.cameraDistance() == 12
            assert not self.viewport().property('interactiveNavigation'), 'clipping updates are not navigation'

        # Measure synchronous timeline dispatch after warming the USD cache.
        # This includes lighting/selection invalidation as well as clipping,
        # but excludes queued rendering; no machine-specific pass threshold.
        timings = []
        for sweep in range(4):
            for frame in range(49):
                start = time.perf_counter()
                frame_control.setValue(frame)
                elapsed = (time.perf_counter() - start) * 1000
                if sweep:
                    timings.append(elapsed)
        frame_control.setValue(0)
        self.check('animation-loop-restored')
        print('ANIMATION_FRAME_DISPATCH_MS', json.dumps({
            'median': statistics.median(timings), 'max': max(timings), 'samples': len(timings)}))
        play = timeline.findChild(QtWidgets.QToolButton, 'play')
        assert play is not None and not play.isChecked()
        play.click()
        try:
            assert tb.wait_until(lambda: frame_control.value() >= 3, timeout=3.0), 'playback advances the timeline'
        finally:
            if play.isChecked():
                play.click()
        self.check('animation-playback-paused')
        frame_control.setValue(0)
