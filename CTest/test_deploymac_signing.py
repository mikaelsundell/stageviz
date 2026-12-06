#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Check main-bundle plugin entitlements without signing any real artifacts."""
import json
import os
from pathlib import Path
import plistlib
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    entitlements = ROOT / 'scripts/stageviz.entitlements'
    assert plistlib.loads(entitlements.read_bytes()) == {
        'com.apple.security.cs.disable-library-validation': True}
    with tempfile.TemporaryDirectory(prefix='stageviz-signing-') as directory:
        root = Path(directory)
        bundle = root / 'Fixture.app'
        (bundle / 'Contents').mkdir(parents=True)
        (bundle / 'Contents/fixture.bundle').write_text('Synthetic non-Mach-O candidate')
        prefix = root / 'sdk'
        prefix.mkdir()
        binaries = root / 'bin'
        binaries.mkdir()
        log = root / 'signing.json'
        signer = binaries / 'codesign'
        signer.write_text('#!/usr/bin/env python3\nimport json,os,sys\n'
                          'open(os.environ["STAGEVIZ_SIGN_TEST_LOG"], "w").write(json.dumps(sys.argv[1:]))\n')
        signer.chmod(0o755)
        environment = dict(os.environ, PATH=str(binaries) + os.pathsep + os.environ.get('PATH', ''),
                           STAGEVIZ_SIGN_TEST_LOG=str(log))
        for options in ([], ['--sign'], ['--sign', '--identity', 'Fixture identity']):
            completed = subprocess.run(['bash', str(ROOT / 'scripts/deploymac.sh'), '--bundle', str(bundle),
                            '--prefix', str(prefix), *options], env=environment,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            assert completed.returncode == 0, completed.stdout.decode(errors="replace")
            args = json.loads(log.read_text())
            assert args[-1] == str(bundle), args
            assert args[args.index('--entitlements') + 1] == str(entitlements), args
            if '--identity' in options:
                assert args[args.index('--sign') + 1] == 'Fixture identity', args
                assert args[args.index('--options') + 1] == 'runtime', args
    print('Deployment bundle signing applies third-party-plugin entitlements')


if __name__ == '__main__':
    main()
