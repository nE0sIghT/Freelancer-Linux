#!/usr/bin/env python3
"""Independent conversion expectations through the actual GNU UnRTF tool."""
import importlib.util
from pathlib import Path
import sys
import tempfile

spec = importlib.util.spec_from_file_location('generate_eula_text', sys.argv[1])
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
with tempfile.TemporaryDirectory(prefix='fl-eula-text-') as directory:
    fixture = Path(directory) / 'license.rtf'
    fixture.write_bytes(br"{\rtf1\ansi\ansicpg1252{\fonttbl{\f0 Arial;}}\f0 License caf\'e9 \u937?\par Second line}")
    text = module.convert(fixture, sys.argv[2])
    assert 'License café Ω' in text, repr(text)
    assert 'Second line' in text and '\n' in text
    assert 'font table' not in text and 'Arial' not in text
    fixture.write_bytes(br"{\rtf1\ansi{\fonttbl{\f0 Arial;}}\f0 Rocket \u-10179?\u-8576?}")
    assert '🚀' in module.convert(fixture, sys.argv[2])
    for invalid in (b'not RTF', br'{\rtf1\ansi}'):
        fixture.write_bytes(invalid)
        try:
            module.convert(fixture, sys.argv[2])
        except ValueError:
            pass
        else:
            raise AssertionError('invalid/empty license text accepted')
    original = module.convert(Path(sys.argv[3]), sys.argv[2])
    assert 'END-USER LICENSE AGREEMENT FOR FREELANCER' in original
    assert 'Microsoft Corporation' in original
    assert len(original) > 100000
    original.encode('utf-8')
print('Actual UnRTF conversion: Unicode, paragraphs, metadata, invalid input and original license OK')
