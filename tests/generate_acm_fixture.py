"""Generate a synthetic mono MP3; no game assets are needed or embedded."""
import math
from pathlib import Path
import struct
import subprocess
import sys
import wave

encoder, destination, *mode = sys.argv[1:]
if mode not in ([], ['stereo']):
    raise ValueError('Expected optional stereo mode')
channels = 2 if mode else 1
destination = Path(destination)
source = destination.with_suffix('.wav')
with wave.open(str(source), 'wb') as stream:
    stream.setparams((channels, 2, 22050, 0, 'NONE', 'not compressed'))
    frames = []
    for index in range(22050):
        left = round(15000 * math.sin(2 * math.pi * 337 * index / 22050))
        if channels == 2:
            right = round(8000 * math.sin(2 * math.pi * 941 * index / 22050))
            frames.append(struct.pack('<hh', left, right))
        else:
            frames.append(struct.pack('<h', left))
    stream.writeframes(b''.join(frames))
# Omit Xing/LAME information frames so this tests the untrimmed ACM boundary.
subprocess.run([encoder, '--silent', '-t', '-m', 's' if channels == 2 else 'm',
                '-b', '128' if channels == 2 else '64',
                str(source), str(destination)], check=True)
