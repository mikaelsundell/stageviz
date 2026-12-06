#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Exercise the URL integration CLI against original local MaterialX scenes."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from synthetic_http_fixture import SyntheticHttpFixture


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', required=True)
    parser.add_argument('--configuration', required=True)
    parser.add_argument('--output', help='New directory for screenshots and reports')
    args = parser.parse_args()
    output = Path(args.output) if args.output else Path(tempfile.mkdtemp(prefix='stageviz-http-assets-')) / 'evidence'
    with SyntheticHttpFixture() as server:
        urls = [server.url + '/synthetic/scenes/%s.usda' % scene for scene in server.scenes]
        command = [sys.executable, str(Path(__file__).parent / 'benchmark' / 'http_assets.py'),
                   '--app', args.app, '--configuration', args.configuration,
                   '--output', str(output), '--scene-materials', *urls]
        result = subprocess.run(command, timeout=240)
        assert result.returncode == 0, 'HTTP integration failed; evidence: ' + str(output)
        for index, scene in enumerate(server.scenes, start=1):
            directory = output / ('asset-%03d' % index)
            report = json.loads((directory / 'asset.json').read_text())
            expected_modules = dict(grid=1, room=3, warehouse=6, robot=3)[scene]
            oracle = json.loads((directory / 'oracle.json').read_text())['after']
            info = json.loads(oracle['stageviz_get_stage_info']['result']['content'][0]['text'])
            assert info['loaded'] and info['filename'] == urls[index - 1], info
            assert info['rootLayer'] == urls[index - 1] and info['stageUp'] == 'Y', info
            prims = json.loads(oracle['prims']['result']['content'][0]['text'])
            assert not prims['truncated'], prims
            paths = {prim['path'] for prim in prims['prims']}
            for module in range(expected_modules):
                for suffix in ('', '/Left', '/Right'):
                    assert '/World/Module%d%s' % (module, suffix) in paths, paths
            assert report['geometry'] == 2 * expected_modules, report
            assert len(report['layers']) == 6, report
            assert all(layer['identifier'].startswith(server.url) for layer in report['layers']), report
            assert len(report['bindings']) == report['geometry'], report
            assert len(report['materials']) == report['geometry'], report
            for material in report['materials']:
                assert material['materialx'] == 'ND_standard_surface_surfaceshader', material
                assert material['baseColorSources'] == [material['path'] + '/Image.outputs:out'], material
            assert report['textures'] and all(texture['bytes'] > 0 and
                                             texture['resolved'] == server.url + '/synthetic/textures/check.png'
                                             for texture in report['textures']), report
            colors = json.loads((directory / 'render.json').read_text())
            assert colors['red'] > 10 and colors['cyan'] > 10, (scene, colors)
        server.save_requests(output / 'requests.json')
        requested = {request['path'] for request in server.requests}
        for dependency in ('layers/settings.usda', 'modules/pair.usda', 'models/part.usda',
                           'geometry/box.usda', 'materials/paint.usda', 'textures/check.png'):
            assert '/synthetic/' + dependency in requested, requested
    print('PASS: nested HTTP compositions, MaterialX, texture bytes and rendered colors; evidence:', output)


if __name__ == '__main__':
    main()
