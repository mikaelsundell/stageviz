# SPDX-License-Identifier: BSD-3-Clause
"""Deterministic external HTTP origin for native and embedded resolver tests."""
from collections import Counter
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import struct
import threading
import time
from urllib.parse import urlsplit
import zlib


class HttpFixture:
    def __init__(self):
        self.requests = []
        self.lock = threading.Lock()
        self.version = 1
        fixture = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_GET(self):
                path = urlsplit(self.path).path
                with fixture.lock:
                    fixture.requests.append(dict(path=self.path, conditional=self.headers.get('If-None-Match')))
                if path in ('/redirect', '/redirect.usda'):
                    self.send_response(302)
                    self.send_header('Location', '/assets/world.usda?redirected=1')
                    self.end_headers()
                    return
                if path == '/loop':
                    self.send_response(302)
                    self.send_header('Location', '/loop')
                    self.end_headers()
                    return
                if path == '/partial':
                    self.send_response(200)
                    self.send_header('Content-Length', '1024')
                    self.end_headers()
                    self.wfile.write(b'incomplete')
                    return
                if path == '/mutate':
                    fixture.version += 1
                if path == '/slow.bin':
                    time.sleep(.2)
                content = fixture.content(path)
                if content is None:
                    self.send_error(404)
                    return
                etag = '"fixture-%d"' % fixture.version
                if self.headers.get('If-None-Match') == etag:
                    self.send_response(304)
                    self.end_headers()
                    return
                self.send_response(200)
                self.send_header('Content-Length', str(len(content)))
                self.send_header('ETag', etag)
                self.send_header('Cache-Control', 'no-cache, no-store' if path == '/nostore.bin' else
                                 'max-age="0"' if path == '/revalidate.bin' else 'max-age=60')
                self.end_headers()
                try:
                    self.wfile.write(content)
                except (BrokenPipeError, ConnectionResetError):
                    pass

        self.server = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        self.server.daemon_threads = True
        self.url = 'http://127.0.0.1:%d' % self.server.server_port
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)

    def content(self, path):
        if path in ('/data.bin', '/concurrent.bin', '/slow.bin', '/second.bin', '/lru_a.bin', '/lru_b.bin', '/lru_c.bin', '/corrupt.bin', '/persist.bin', '/nostore.bin', '/revalidate.bin'):
            return bytes(range(256)) * 1024
        if path == '/mutate':
            return b'updated'
        if path == '/assets/world.usda':
            return ('''#usda 1.0
(defaultPrim = "World"
 upAxis = "Z"
 subLayers = [@../layers/base.usda@])
def Xform "World" (
 references = @models/component.usda@</Component>
) {
 def Xform "Payload" (payload = @%s/payload.usda@</Payload>) {
  double3 xformOp:translate = (3,0,0)
  uniform token[] xformOpOrder = ["xformOp:translate"]
 }
 custom int version = %d
}
''' % (self.url, self.version)).encode()
        if path == '/layers/base.usda':
            return b'#usda 1.0\ndef Xform "Base" {}\n'
        if path == '/payload.usda':
            return b'#usda 1.0\ndef Xform "Payload" {\n def Cube "Box" {}\n}\n'
        if path == '/assets/models/component.usda':
            return b'''#usda 1.0
(defaultPrim = "Component")
def Xform "Component" {
 def Mesh "Shape" (prepend apiSchemas = ["MaterialBindingAPI"]) {
  int[] faceVertexCounts = [4]
  int[] faceVertexIndices = [0,1,2,3]
  point3f[] points = [(-1,-1,0),(1,-1,0),(1,1,0),(-1,1,0)]
  texCoord2f[] primvars:st = [(0,0),(1,0),(1,1),(0,1)] (interpolation = "vertex")
  rel material:binding = </Component/Looks/Mat>
 }
 def Scope "Looks" {
  def Material "Mat" {
   token outputs:surface.connect = </Component/Looks/Mat/Surface.outputs:surface>
   def Shader "Surface" {
    uniform token info:id = "UsdPreviewSurface"
    color3f inputs:diffuseColor.connect = </Component/Looks/Mat/Texture.outputs:rgb>
    token outputs:surface
   }
   def Shader "Texture" {
    uniform token info:id = "UsdUVTexture"
    asset inputs:file = @../textures/check.png@
    float2 inputs:st.connect = </Component/Looks/Mat/UV.outputs:result>
    float3 outputs:rgb
   }
   def Shader "UV" {
    uniform token info:id = "UsdPrimvarReader_float2"
    token inputs:varname = "st"
    float2 outputs:result
   }
  }
 }
}
'''
        if path == '/assets/textures/check.png':
            def chunk(kind, data):
                return struct.pack('!I', len(data)) + kind + data + struct.pack('!I', zlib.crc32(kind + data))
            raw = b''.join(b'\x00' + b''.join(bytes((230, 60, 30) if (x + y) % 2 else (30, 180, 230))
                                            for x in range(8)) for y in range(8))
            return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('!2I5B', 8, 8, 8, 2, 0, 0, 0))
                    + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))
        return None

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *args):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join(timeout=3)

    def save_requests(self, filename):
        Path(filename).write_text(json.dumps(self.requests, indent=2))
