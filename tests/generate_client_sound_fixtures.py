"""Wrap the existing independent LAME fixtures for original client sound tests."""
from pathlib import Path
import shutil
import struct
import sys

mono, stereo, destination = map(Path, sys.argv[1:])
destination.mkdir(parents=True, exist_ok=True)
for source, channels, name in [(mono, 1, 'acm_mono'), (stereo, 2, 'acm_stereo')]:
    shutil.copyfile(source.with_suffix('.wav'), destination / (name + '.wav'))
    mp3 = source.read_bytes()
    fmt = struct.pack('<HHIIHHH', 0x55, channels, 22050, 8000 * channels, 1, 0, 12)
    fmt += struct.pack('<HIHHH', 1, 2, 208 * channels, 1, 0)
    chunks = b'fmt ' + struct.pack('<I', len(fmt)) + fmt
    chunks += b'data' + struct.pack('<I', len(mp3)) + mp3 + (b'\0' if len(mp3) % 2 else b'')
    (destination / (name + '_mp3.wav')).write_bytes(
        b'RIFF' + struct.pack('<I', 4 + len(chunks)) + b'WAVE' + chunks)

cases = [('client_pcm_mono', 'acm_mono.wav', False),
         ('client_mp3_mono', 'acm_mono_mp3.wav', False),
         ('client_mp3_stereo', 'acm_stereo_mp3.wav', False),
         ('client_spatial_mono', 'acm_mono.wav', False),
         ('client_stream_pcm_mono', 'acm_mono.wav', True),
         ('client_stream_mp3_stereo', 'acm_stereo_mp3.wav', True)]
text = ''
for nickname, filename, streaming in cases:
    text += f'[Sound]\nnickname = {nickname}\nfile = {filename}\ntype = normal\n'
    text += 'streamer = true\n\n' if streaming else 'range = 10, 15000\n\n'
(destination / 'sound_arch.ini').write_text(text)
