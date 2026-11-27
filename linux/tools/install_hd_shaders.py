#!/usr/bin/env python3
"""Download the optional pinned HD shader preset into the user's graphics cache."""
import argparse
import configparser
import hashlib
import json
from pathlib import Path
import signal
import sys
import tempfile
from urllib.request import urlopen


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--destination', required=True, type=Path)
    args = parser.parse_args()
    def cancelled(signum, frame):
        raise SystemExit(130)
    signal.signal(signal.SIGTERM, cancelled)
    manifest = json.loads(Path(__file__).with_name('hd_shader_files.json').read_text())
    destination = args.destination.absolute()
    if (destination / 'vkBasalt.conf').is_file():
        return
    try:
        if destination.exists():
            raise RuntimeError(f'Incomplete shader installation: {destination}')
        destination.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='.hd-shaders-', dir=destination.parent) as directory:
            work = Path(directory)
            base = 'https://raw.githubusercontent.com/' + manifest['repository'] + '/' + manifest['commit'] + '/'
            items = [(item, manifest['directory'] + '/' + item['name'], item['name'])
                     for item in manifest['files']]
            items.append((manifest['preset'], manifest['preset']['path'], 'ReShadePreset.ini'))
            for item, remote, name in items:
                print(f'Downloading {name}', flush=True)
                with urlopen(base + remote, timeout=30) as response:
                    data = response.read(item['size'] + 1)
                if len(data) != item['size'] or hashlib.sha256(data).hexdigest() != item['sha256']:
                    raise RuntimeError(f'Download does not match the pinned shader: {name}')
                (work / name).write_bytes(data)
            # The HD preset sets lens dirt intensity to zero. Avoid an unused texture
            # download while retaining bloom and its eye-adaptation passes.
            (work / 'MagicBloom_native.fx').write_text('#define MAGICBLOOM_NODIRT 1\n#include "MagicBloom.fx"\n')
            (work / 'Deband_native.fx').write_text('#define BUFFER_COLOR_BIT_DEPTH 8\n#include "Deband.fx"\n')
            effects = ['Colourfulness', 'FakeHDR', 'MagicBloom', 'Tonemap', 'cas', 'Deband']
            config = ['effects = ' + ':'.join(effects),
                      'reshadeIncludePath = ' + str(destination),
                      'reshadeTexturePath = ' + str(destination)]
            for effect in effects:
                if effect == 'cas':
                    config.append('casSharpness = 0.8')
                    continue
                name = effect + '_native.fx' if effect in ('MagicBloom', 'Deband') else effect + '.fx'
                config.append(effect + ' = ' + str(destination / name))
            preset = configparser.ConfigParser()
            preset.optionxform = str
            # ReShade stores an unsectioned technique list before the uniform sections.
            text = (work / 'ReShadePreset.ini').read_text()
            preset.read_string('[Preset]\n' + text)
            for section in preset.sections():
                if section == 'Preset':
                    continue
                for name, value in preset[section].items():
                    # These vector values match the shaders' defaults; vkBasalt's
                    # configuration override currently handles scalar specialization.
                    if ',' not in value:
                        config.append(name + ' = ' + value)
            (work / 'vkBasalt.conf').write_text('\n'.join(config) + '\n')
            (work / 'SOURCE.txt').write_text(
                'Freelancer: HD Edition shader preset\n' +
                'https://github.com/' + manifest['repository'] + '/tree/' + manifest['commit'] + '\n' +
                'Original shader notices are preserved in every downloaded file.\n' +
                'Native wrappers omit zero-intensity lens dirt and specify 8-bit color.\n' +
                'CAS uses vkBasalt built-in AMD CAS at sharpness 0.8; this is an adapted preset.\n' +
                'Enabling this profile explicitly activates its six listed effects.\n')
            work.rename(destination)
        print('HD shader preset installed.', flush=True)
    except (OSError, RuntimeError, ValueError) as error:
        parser.exit(1, f'HD shader preset: {error}\n')


if __name__ == '__main__':
    main()
