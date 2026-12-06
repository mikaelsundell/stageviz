# SPDX-License-Identifier: BSD-3-Clause
"""Built-in HTTP compositions, texture bytes, authoring history and local Save As.

The external controller supplies STAGEVIZ_TEST_HTTP_ROOT. The HTTP origin must
not run on the embedded interpreter: synchronous Session loads hold its GIL.
"""
import json
import os
from pathlib import Path
import runpy
import tempfile

import stageviz
from pxr import Ar

_base = runpy.run_path(str(Path(__file__).with_name('testviewport.py')),
                      init_globals={'_VIEWPORT_AUTORUN': False})
tb = _base['tb']


def open_stage(disposable=False):
    assert disposable, 'HTTP suite replaces the active stage; use a disposable app'
    root = os.environ['STAGEVIZ_TEST_HTTP_ROOT']
    session = stageviz.session()
    directory = Path(tempfile.mkdtemp(prefix='stageviz-http-test-'))
    original_cache = session.httpCacheSettings()
    assert original_cache['temporary'] and Path(original_cache['directory']).is_dir()
    assert set(original_cache) == {'directory', 'temporary', 'maxBytes', 'maxAgeSeconds', 'usedBytes', 'files'}
    for options, exception in (({'maxBytes': -1}, ValueError), ({'maxAgeSeconds': -1}, ValueError),
                               ({'directory': 42}, TypeError), ({'directory': 'bad\x00path'}, ValueError), ({'maxBytes': 'bad'}, TypeError)):
        try:
            session.setHttpCacheSettings(**options)
        except exception:
            pass
        else:
            raise AssertionError('Invalid cache setting accepted: ' + str(options))
    cache_dir = directory / 'cache'
    assert session.setHttpCacheSettings(directory=str(cache_dir), maxBytes=2 * 1024**2, maxAgeSeconds=120)
    configured = session.httpCacheSettings()
    assert not configured['temporary'] and Path(configured['directory']).resolve() == cache_dir.resolve()
    assert configured['maxBytes'] == 2 * 1024**2 and configured['maxAgeSeconds'] == 120
    assert session.setHttpCacheSettings(None, None, None)
    assert session.httpCacheSettings() == configured
    uri = root + '/assets/world.usda?local=1'
    assert session.load(uri)
    stage = session.stage()
    assert session.filename() == uri
    assert stage.GetPrimAtPath('/World/Shape')
    assert stage.GetPrimAtPath('/World/Payload/Box')
    assert stage.GetPrimAtPath('/Base')
    assert not stage.GetCompositionErrors(), stage.GetCompositionErrors()
    layers = [layer.identifier for layer in stage.GetUsedLayers() if not layer.anonymous]
    assert len(layers) >= 4 and all(path.startswith(root) for path in layers), layers
    texture = stage.GetPrimAtPath('/World/Looks/Mat/Texture').GetAttribute('inputs:file').Get()
    assert texture.resolvedPath == root + '/assets/textures/check.png', texture
    asset = Ar.GetResolver().OpenAsset(Ar.GetResolver().Resolve(texture.resolvedPath))
    assert asset.GetSize() > 0
    assert session.httpCacheSettings()['usedBytes'] > 0
    assert session.httpCacheSettings()['files'] >= 4
    session.viewState().camera().frame(session.boundingBox())
    session.viewState().camera().distance(3.0)
    tb.process_events(300)
    (directory / 'qt-state.json').write_text(json.dumps(tb.snapshot_qt_state('HTTP composition'), indent=2))
    assert tb.viewer().grab().save(str(directory / 'viewer.png'))
    return dict(root=root, uri=uri, directory=str(directory), layers=layers, texture=texture.resolvedPath, cache=str(cache_dir))


def workflow(state):
    root, uri = state['root'], state['uri']
    directory = Path(state['directory'])
    layers, texture = state['layers'], state['texture']
    session = stageviz.session()
    assert not session.save(uri)
    assert session.save(str(directory / 'local.usda'))
    assert session.stage().GetPrimAtPath('/World/Shape')
    assert session.close()
    assert session.newStage()
    stageviz.command.new_reference('/World', 'Remote', uri)
    assert tb.wait_for_commands()
    assert session.stage().GetPrimAtPath('/World/Remote/Shape')
    stageviz.command.undo()
    assert tb.wait_for_commands()
    assert not session.stage().GetPrimAtPath('/World/Remote')
    stageviz.command.redo()
    assert tb.wait_for_commands()
    assert session.stage().GetPrimAtPath('/World/Remote/Shape')
    assert session.setHttpCacheSettings(maxAgeSeconds=30)
    stageviz.command.undo()
    assert tb.wait_for_commands()
    assert not session.stage().GetPrimAtPath('/World/Remote')
    stageviz.command.redo()
    assert tb.wait_for_commands()
    assert session.stage().GetPrimAtPath('/World/Remote/Shape')
    assert session.close()
    assert session.load(root + '/redirect.usda')
    assert session.stage().GetRootLayer().realPath == root + '/assets/world.usda?redirected=1'
    assert session.stage().GetPrimAtPath('/World/Shape')
    assert session.close()
    assert session.load(uri)
    assert session.stage().GetPrimAtPath('/World').GetAttribute('version').Get() == 1
    assert Ar.GetResolver().Resolve(root + '/mutate')
    assert session.reload()
    assert session.stage().GetPrimAtPath('/World').GetAttribute('version').Get() == 2
    assert session.close()
    assert session.newStage()
    before = session.stage().GetRootLayer().ExportToString()
    assert not session.load(root + '/missing.usda')
    assert session.stage().GetRootLayer().ExportToString() == before
    assert list(Path(state['cache']).glob('*.json')), 'persistent cache metadata written'
    assert session.setHttpCacheSettings(directory='')
    assert session.httpCacheSettings()['temporary']
    assert list(Path(state['cache']).glob('*.json')), 'fixed cache survives switching to temporary storage'
    assert session.clearHttpCache()
    print('HTTP_CHECKPOINT ' + json.dumps(dict(layers=layers, texture=texture,
                                              screenshot=str(directory / 'viewer.png'))))
    return True


def run(disposable=False):
    return workflow(open_stage(disposable))
