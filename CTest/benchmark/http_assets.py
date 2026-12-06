#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Manual HTTP asset integration checks in disposable Stageviz processes."""
import argparse
import json
from pathlib import Path
import sys
from urllib.parse import urlsplit

from mcp_runtime import DisposableStageviz


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', required=True)
    parser.add_argument('--configuration', default='Release')
    parser.add_argument('--output', required=True)
    parser.add_argument('--cache-directory', help='Optional persistent HTTP cache folder')
    parser.add_argument('--cache-max-mib', type=int, help='Optional cache body budget in MiB; zero is unlimited')
    parser.add_argument('--scene-materials', action='store_true', help='Render authored scene materials')
    parser.add_argument('urls', nargs='+', metavar='URL', help='HTTP or HTTPS USD asset URLs to check')
    args = parser.parse_args()
    if args.cache_max_mib is not None and args.cache_max_mib < 0:
        parser.error("--cache-max-mib must be nonnegative")
    for url in args.urls:
        try:
            parsed = urlsplit(url)
            valid = parsed.scheme in ('http', 'https') and bool(parsed.hostname)
        except ValueError:
            valid = False
        if not valid:
            parser.error("Each URL must use HTTP or HTTPS and include a host")
    output = Path(args.output).resolve()
    output.mkdir(parents=True, exist_ok=False)
    summary = []
    for index, url in enumerate(args.urls, start=1):
        name = 'asset-%03d' % index
        row = dict(name=name, url=url, passed=False)
        print('RUN', name, row['url'], flush=True)
        try:
            with DisposableStageviz(args.app, output / name, port=0, configuration=args.configuration) as app:
                if args.cache_directory is not None or args.cache_max_mib is not None:
                    options = dict(directory=args.cache_directory,
                                   maxBytes=args.cache_max_mib * 1024**2 if args.cache_max_mib is not None else None)
                    app.python("import stageviz; assert stageviz.session().setHttpCacheSettings(**%r)" % options)
                before = app.oracle()
                code = '''import json,sys
from pathlib import Path
import stageviz
from pxr import Ar, Sdf, UsdGeom, UsdShade
sys.path.insert(0, %r)
import testbench as tb
session = stageviz.session()
assert session.load(%r), 'Could not open HTTP asset'
stage = session.stage()
assert session.filename() == %r
errors = [str(error) for error in stage.GetCompositionErrors()]
layers = [dict(identifier=layer.identifier, resolved=layer.realPath) for layer in stage.GetUsedLayers() if not layer.anonymous]
prims = list(stage.Traverse())
textures = []
for prim in prims:
    if len(textures) >= 6:
        break
    for attribute in prim.GetAttributes():
        if attribute.GetTypeName() != Sdf.ValueTypeNames.Asset:
            continue
        value = attribute.Get()
        if not value or not value.path.lower().endswith(('.png','.jpg','.jpeg','.exr','.hdr')):
            continue
        resolved = Ar.GetResolver().Resolve(value.resolvedPath or value.path)
        asset = Ar.GetResolver().OpenAsset(resolved) if resolved else None
        textures.append(dict(attribute=str(attribute.GetPath()), authored=value.path, resolved=str(resolved), bytes=asset.GetSize() if asset else 0))
        if len(textures) >= 6:
            break
materials = []
bindings = []
for prim in prims:
    if prim.IsA(UsdShade.Material):
        material = UsdShade.Material(prim)
        surface = material.ComputeSurfaceSource('mtlx')[0]
        materials.append(dict(path=str(prim.GetPath()), materialx=str(surface.GetIdAttr().Get()) if surface else None,
                              baseColorSources=[str(path) for path in surface.GetPrim().GetAttribute('inputs:base_color').GetConnections()]
                              if surface and surface.GetPrim().HasAttribute('inputs:base_color') else []))
    if prim.IsA(UsdGeom.Boundable):
        material = UsdShade.MaterialBindingAPI(prim).ComputeBoundMaterial()[0]
        if material:
            bindings.append(dict(prim=str(prim.GetPath()), material=str(material.GetPath())))
report = dict(url=%r, prims=len(prims), layers=layers, errors=errors, textures=textures,
              materials=materials, bindings=bindings,
              geometry=sum(1 for prim in prims if prim.IsA(UsdGeom.Boundable)), cache=session.httpCacheSettings())
Path(%r).write_text(json.dumps(report, indent=2))
assert prims and report['geometry'] > 0, report
assert not errors, errors
assert all(item['bytes'] > 0 for item in textures), textures
view = session.viewState()
view.setSceneLightsEnabled(False)
view.setDefaultCameraLightEnabled(True)
view.setSceneMaterialsEnabled(%r)
view.camera().frame(session.boundingBox())
view.camera().distance(2.0)
tb.process_events(1500)
Path(%r).write_text(json.dumps(tb.snapshot_qt_state('HTTP asset'), indent=2))
image = tb.viewer().grab().toImage()
assert image.save(%r)
colors = dict(red=0, cyan=0)
for y in range(0, image.height(), 4):
    for x in range(0, image.width(), 4):
        color = image.pixelColor(x, y)
        r, g, b = color.red(), color.green(), color.blue()
        colors['red'] += r > 60 and r > 1.5 * g and r > 1.5 * b
        colors['cyan'] += b > 60 and b > 1.5 * r and g > 1.5 * r
Path(%r).write_text(json.dumps(colors, indent=2))
''' % (str(Path(__file__).resolve().parents[1] / 'python'), url, url, url,
       str(output / name / 'asset.json'), args.scene_materials,
       str(output / name / 'qt-state.json'), str(output / name / 'viewer.png'), str(output / name / 'render.json'))
                app.python(code, timeout=600)
                after = app.oracle()
                after['prims'] = app.tool('stageviz_list_prims', {'path': '/', 'maxDepth': 2, 'limit': 30})
                (output / name / 'oracle.json').write_text(json.dumps(dict(before=before, after=after), indent=2))
                row.update(json.loads((output / name / 'asset.json').read_text()))
                row['passed'] = True
        except Exception as error:
            row['error'] = str(error)
            if (output / name / 'asset.json').exists():
                row.update(json.loads((output / name / 'asset.json').read_text()))
            (output / name).mkdir(parents=True, exist_ok=True)
            (output / name / 'failure.txt').write_text(str(error))
        summary.append(row)
        (output / 'summary.json').write_text(json.dumps(summary, indent=2))
        print('PASS' if row['passed'] else 'FAIL', name,
              'prims=', row.get('prims'), 'layers=', len(row.get('layers', [])),
              'textures=', len(row.get('textures', [])), row.get('error', '')[:300], flush=True)
    assert all(row['passed'] for row in summary), [(r['name'], r.get('error', '')) for r in summary if not r['passed']]


if __name__ == '__main__':
    main()
