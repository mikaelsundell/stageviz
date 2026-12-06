# SPDX-License-Identifier: BSD-3-Clause
"""Small original scenes with nested USD compositions and textured MaterialX."""
import struct
import zlib

from http_fixture import HttpFixture


class SyntheticHttpFixture(HttpFixture):
    scenes = ('grid', 'room', 'warehouse', 'robot')

    def content(self, path):
        if not path.startswith('/synthetic/'):
            return super().content(path)
        if path == '/synthetic/layers/settings.usda':
            return b'#usda 1.0\n(upAxis = "Y"\n metersPerUnit = 1)\ndef Scope "Settings" {}\n'
        if path == '/synthetic/geometry/box.usda':
            return b'''#usda 1.0
(defaultPrim = "Geometry")
def Mesh "Geometry" {
 int[] faceVertexCounts = [4,4,4,4,4,4]
 int[] faceVertexIndices = [0,3,2,1,4,5,6,7,0,1,5,4,3,7,6,2,0,4,7,3,1,2,6,5]
 point3f[] points = [(-1,-1,-1),(1,-1,-1),(1,1,-1),(-1,1,-1),(-1,-1,1),(1,-1,1),(1,1,1),(-1,1,1)]
 texCoord2f[] primvars:st = [(0,0),(1,0),(1,1),(0,1),(0,0),(1,0),(1,1),(0,1),(0,0),(1,0),(1,1),(0,1),(0,0),(1,0),(1,1),(0,1),(0,0),(1,0),(1,1),(0,1),(0,0),(1,0),(1,1),(0,1)] (interpolation = "faceVarying")
 uniform bool doubleSided = true
 uniform token subdivisionScheme = "none"
}
'''
        if path == '/synthetic/materials/paint.usda':
            return b'''#usda 1.0
(defaultPrim = "Material")
def Material "Material" {
 token outputs:mtlx:surface.connect = </Material/Surface.outputs:out>
 def Shader "Surface" {
  uniform token info:id = "ND_standard_surface_surfaceshader"
  float inputs:base = 1
  color3f inputs:base_color.connect = </Material/Image.outputs:out>
  float inputs:specular_roughness = 0.6
  token outputs:out
 }
 def Shader "Image" {
  uniform token info:id = "ND_image_color3"
  asset inputs:file = @../textures/check.png@
  float2 inputs:texcoord.connect = </Material/Texcoord.outputs:out>
  color3f outputs:out
 }
 def Shader "Texcoord" {
  uniform token info:id = "ND_texcoord_vector2"
  int inputs:index = 0
  float2 outputs:out
 }
}
'''
        if path == '/synthetic/textures/check.png':
            def chunk(kind, data):
                return struct.pack('!I', len(data)) + kind + data + struct.pack('!I', zlib.crc32(kind + data))
            # Large contrasting quadrants remain visible after texture filtering.
            raw = b''.join(b'\x00' + b''.join(bytes((230, 35, 20) if (x // 16 + y // 16) % 2
                                                  else (20, 170, 230))
                                             for x in range(32)) for y in range(32))
            return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('!2I5B', 32, 32, 8, 2, 0, 0, 0))
                    + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))
        if path == '/synthetic/models/part.usda':
            return b'''#usda 1.0
(defaultPrim = "Part")
def Xform "Part" {
 def Mesh "Body" (
  prepend apiSchemas = ["MaterialBindingAPI"]
  references = @../geometry/box.usda@</Geometry>
 ) {
  rel material:binding = </Part/Looks/Paint>
 }
 def Scope "Looks" {
  def Material "Paint" (references = @../materials/paint.usda@</Material>) {}
 }
}
'''
        if path == '/synthetic/modules/pair.usda':
            return b'''#usda 1.0
(defaultPrim = "Pair")
def Xform "Pair" {
 def Xform "Left" (references = @../models/part.usda@</Part>) {
  double3 xformOp:translate = (-1.1,0,0)
  uniform token[] xformOpOrder = ["xformOp:translate"]
 }
 def Xform "Right" (payload = @../models/part.usda@</Part>) {
  double3 xformOp:translate = (1.1,0,0)
  uniform token[] xformOpOrder = ["xformOp:translate"]
 }
}
'''
        for scene in self.scenes:
            if path != '/synthetic/scenes/%s.usda' % scene:
                continue
            # Different small arrangements exercise repeated dependencies without
            # reproducing any third-party geometry or material content.
            layouts = {
                'grid': [((0, 0, 0), (1, .05, 2))],
                'room': [((0, 0, 0), (1, .05, 2)),
                         ((0, 2, -2), (1, 2, .05)),
                         ((-2.2, 2, 0), (.05, 2, 2))],
                'warehouse': [((x * 4.5, y * 2.2, 0), (1, 1, 1))
                              for x in range(3) for y in range(2)],
                'robot': [((0, 0, 0), (.5, .2, .7)),
                          ((0, 1.3, 0), (.5, 1, .4)),
                          ((0, 2.8, 0), (.3, .4, .4))],
            }
            text = '''#usda 1.0
(defaultPrim = "World"
 upAxis = "Y"
 metersPerUnit = 1
 subLayers = [@../layers/settings.usda@])
def Xform "World" {
'''
            for index, ((x, y, z), scale) in enumerate(layouts[scene]):
                # Alternate relative references and explicit HTTP payloads.
                arc = ('references = @../modules/pair.usda@' if index % 2 == 0 else
                       'payload = @%s/synthetic/modules/pair.usda@' % self.url)
                text += ''' def Xform "Module%d" (%s</Pair>) {
  double3 xformOp:translate = (%s,%s,%s)
  float3 xformOp:scale = %s
  uniform token[] xformOpOrder = ["xformOp:translate", "xformOp:scale"]
 }
''' % (index, arc, x, y, z, scale)
            return (text + '}\n').encode()
        return None
