# SPDX-License-Identifier: BSD-3-Clause
"""Save As preserves the logical document and live material graph presentation."""
import json
from pathlib import Path
import sys
import tempfile
import time

import stageviz
from pxr import Sdf, Usd, UsdGeom, UsdShade
from PySide6 import QtCore, QtWidgets

sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def run(disposable=False):
    assert disposable, 'requires a disposable app'
    directory = Path(tempfile.mkdtemp(prefix='stageviz-save-retarget-'))
    session = stageviz.session()
    assert session.newStage()
    session.setPreserveState(False)
    source = Usd.Stage.CreateInMemory()
    for index in range(2):
        path = '/Materials/Paint%d' % index
        material = UsdShade.Material.Define(source, path)
        shader = UsdShade.Shader.Define(source, path + '/Surface')
        shader.CreateIdAttr('ND_standard_surface_surfaceshader')
        constant = UsdShade.Shader.Define(source, path + '/Tint')
        constant.CreateIdAttr('ND_constant_color3')
        constant.CreateInput('value', Sdf.ValueTypeNames.Color3f).Set((.2, .5, .8))
        shader.CreateInput('base_color', Sdf.ValueTypeNames.Color3f).ConnectToSource(
            constant.CreateOutput('out', Sdf.ValueTypeNames.Color3f))
        material.CreateSurfaceOutput('mtlx').ConnectToSource(shader.CreateOutput('out', Sdf.ValueTypeNames.Token))
        cube = UsdGeom.Cube.Define(source, '/Cube%d' % index)
        cube.AddTranslateOp().Set((index * 3., 0, 0))
        UsdShade.MaterialBindingAPI.Apply(cube.GetPrim()).Bind(material)
    stageviz.command.merge_stage(source)
    assert tb.wait_for_commands()
    assert tb.trigger_action('materialEditor')

    def dialog():
        return next(w for w in QtWidgets.QApplication.topLevelWidgets()
                    if w.objectName() == 'materialDialog' and w.isVisible())

    assert tb.wait_until(lambda: any(w.objectName() == 'materialDialog' and w.isVisible()
                                    for w in QtWidgets.QApplication.topLevelWidgets()))
    # Retain Python-owned Qt roots while resolving native children.
    qt_roots = list(QtWidgets.QApplication.allWidgets())
    dialog().findChild(QtWidgets.QToolButton, 'follow').setChecked(False)

    def tabs():
        return next(w for w in dialog().findChildren(QtWidgets.QTabWidget)
                    if w.parentWidget().objectName() == 'graphWidget')

    def graph(index):
        return tabs().widget(index).findChild(QtWidgets.QGraphicsView)

    def nodes(index):
        return [item for item in graph(index).scene().items()
                if item.flags() & QtWidgets.QGraphicsItem.GraphicsItemFlag.ItemIsMovable]

    def prepare():
        listing = dialog().findChild(QtWidgets.QListWidget, 'list')
        assert tb.wait_until(lambda: listing.count() == 2)
        for row in range(2):
            listing.doubleClicked.emit(listing.model().index(row, 0))
        assert tb.wait_until(lambda: tabs().count() == 2 and all(len(nodes(i)) >= 2 for i in range(2)))
        for index in range(2):
            item = nodes(index)[0]
            item.setPos(item.pos() + QtCore.QPointF(123 + index * 30, 67))
            item.setSelected(True)
            del item
            graph(index).scale(1.25 + .1 * index, 1.25 + .1 * index)
        tabs().setCurrentIndex(0)
        session.selection().updatePaths(['/Cube1'])
        tb.process_events(200)

    def presentation():
        return dict(tabs=[dict(name=tabs().tabText(i), zoom=graph(i).transform().m11(),
                               scroll=[graph(i).horizontalScrollBar().value(), graph(i).verticalScrollBar().value()],
                               nodes=sorted([[round(n.pos().x(), 3), round(n.pos().y(), 3), n.isSelected()]
                                             for n in nodes(i)])) for i in range(tabs().count())],
                    current=tabs().currentIndex(), selection=session.paths(),
                    splitters=[s.sizes() for s in dialog().findChildren(QtWidgets.QSplitter)],
                    size=[dialog().width(), dialog().height()])

    records = []
    prepare()
    for index, name in enumerate(('first.usda', 'second.usdc', 'third.usda', 'converted.usdc', 'elsewhere/final.usdc')):
        if index == 3:
            # A separately opened typed USDA reader cannot become a Crate reader.
            assert session.load(str(directory / 'first.usda')) and tb.wait_for_commands()
            prepare()
        destination = directory / name
        destination.parent.mkdir(exist_ok=True)
        before = presentation()
        assert dialog().grab().save(str(directory / ('before-%d.png' % index)))
        previous = session.stage()
        root = previous.GetRootLayer()
        start = time.perf_counter()
        assert session.saveToFile(str(destination))
        assert (session.stage() == previous) == (index < 3), 'same-stage eligibility'
        if index < 3:
            assert session.stage().GetRootLayer() == root
        tb.process_events(350)
        assert presentation() == before, (name, before, presentation())
        assert not session.stage().GetRootLayer().dirty
        assert Path(session.filename()) == destination, (session.filename(), destination)
        assert session.stage().GetPrimAtPath('/Cube1')
        assert dialog().grab().save(str(directory / ('after-%d.png' % index)))
        assert tb.viewer().grab().save(str(directory / ('viewer-%d.png' % index)))
        tb.snapshot_qt_state(name)
        records.append(dict(name=name, stage_reused=session.stage() == previous,
                            elapsed_ms=(time.perf_counter() - start) * 1000, presentation=before))
    (directory / 'results.json').write_text(json.dumps(records, indent=2))
    assert qt_roots
    print('PASS: save retarget retains tabs, node layout, zoom and selection', directory)
