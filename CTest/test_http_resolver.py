#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Drive native HTTP tests against a local origin outside the Qt process."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from http_fixture import HttpFixture
sys.path.insert(0, str(Path(__file__).parent / 'benchmark'))
from mcp_runtime import qt_runtime_environment


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--native', required=True)
    parser.add_argument('--configuration', required=True)
    args = parser.parse_args()
    with HttpFixture() as server, tempfile.TemporaryDirectory(prefix="stageviz-cache-test-") as cache_dir:
        environment = qt_runtime_environment(os.environ, args.configuration)
        environment['STAGEVIZ_TEST_HTTP_ROOT'] = server.url
        environment['STAGEVIZ_TEST_HTTP_CACHE'] = cache_dir
        for case in ('http_resolver_api', 'http_cache_api', 'http_cache_reuse_api'):
            completed = subprocess.run([args.native, case], env=environment,
                                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
            assert completed.returncode == 0, case + '\n' + completed.stdout.decode(errors='replace')
        persistent = [r for r in server.requests if r['path'] == '/persist.bin']
        assert len(persistent) == 2 and persistent[0]['conditional'] is None and persistent[1]['conditional'], persistent
        corrupt = [r for r in server.requests if r['path'] == '/corrupt.bin']
        assert len(corrupt) == 2 and all(r['conditional'] is None for r in corrupt), corrupt
        revalidated = [r for r in server.requests if r['path'] == '/revalidate.bin']
        assert len(revalidated) == 3 and all(r['conditional'] for r in revalidated[1:]), revalidated
        concurrent = [r for r in server.requests if r['path'] == '/concurrent.bin']
        assert len(concurrent) == 1, concurrent
        assert any(r['conditional'] for r in server.requests), server.requests
        assert any(r['path'].startswith('/assets/world.usda') for r in server.requests)
    print('Native HTTP identifiers, redirects, reads, caching, concurrency and failures passed')


if __name__ == '__main__':
    main()
