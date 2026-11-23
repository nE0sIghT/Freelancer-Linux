#!/usr/bin/env python3
import os
from pathlib import Path
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory(prefix='fl-license-errors-') as directory:
    root = Path(directory)
    environment = dict(os.environ, XDG_CONFIG_HOME=str(root / 'profile'))
    for index, payload in enumerate((None, b'', b'\xff', b'text\0hidden', b'\xed\xa0\x80')):
        document = root / f'license-{index}.txt'
        if payload is not None:
            document.write_bytes(payload)
        result = subprocess.run([sys.argv[1], str(document)], env=environment,
                                capture_output=True, text=True, timeout=5)
        assert result.returncode == 2, (index, result.returncode, result.stdout, result.stderr)
        assert not (root / 'profile/freelancer/license.ini').exists()
print('License errors: missing/empty/invalid UTF-8/NUL/surrogate inputs never record consent')
