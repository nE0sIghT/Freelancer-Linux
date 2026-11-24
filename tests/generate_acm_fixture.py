"""Generate a synthetic mono MP3; no game assets are needed or embedded."""
import math
from pathlib import Path
import struct
import subprocess
import sys
import wave

encoder, destination = sys.argv[1:]
destination = Path(destination)
source = destination.with_suffix('.wav')
with wave.open(str(source), 'wb') as stream:
    stream.setparams((1, 2, 22050, 0, 'NONE', 'not compressed'))
    stream.writeframes(b''.join(struct.pack('<h', round(
        15000 * math.sin(2 * math.pi * 337 * index / 22050)))
        for index in range(22050)))
# Omit Xing/LAME information frames so this tests the untrimmed ACM boundary.
subprocess.run([encoder, '--silent', '-t', '-m', 'm', '-b', '64',
                str(source), str(destination)], check=True)
