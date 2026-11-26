#!/usr/bin/env python3
"""Run the actual client preflight without assets, EULA, a window or a renderer."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

source = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix='fl-client-data-') as temporary:
    root = Path(temporary)
    runtime = root / 'runtime' / 'bin'
    runtime.mkdir(parents=True)
    executable = runtime / 'freelancer'
    shutil.copy2(source, executable)
    cwd = root / 'other working directory'
    cwd.mkdir()
    data = root / 'asset library Ω'
    marker = data / 'characters' / 'animations' / 'facialmale.anm'
    marker.parent.mkdir(parents=True)
    marker.write_bytes(b'synthetic availability marker; not an ANM decoder fixture')
    ini = runtime / 'freelancer.ini'
    ini.write_text('[Freelancer]\ndata path = ../../asset library Ω\n', encoding='utf-8')
    env = dict(os.environ)
    env.pop('FREELANCER_DATA', None)
    env['XDG_CONFIG_HOME'] = str(root / 'isolated-config')
    env['XDG_DATA_HOME'] = str(root / 'isolated-data')
    env['XDG_DATA_DIRS'] = str(root / 'isolated-system')

    def run(arguments, status, expected, overrides=None):
        current = dict(env)
        if overrides:
            current.update(overrides)
        result = subprocess.run([str(executable), *arguments], cwd=cwd, env=current,
                                capture_output=True, text=True, timeout=10)
        if result.returncode != status or expected not in result.stdout + result.stderr:
            raise AssertionError((arguments, result.returncode, result.stdout, result.stderr))
        print(f'OK {arguments!r} -> {status}', flush=True)
        return result

    checked = run(['--check-data'], 0, str(data.resolve()))
    assert 'game startup not performed' in checked.stdout
    run(['--check-data'], 2, 'DATA directory not found',
        {'FREELANCER_DATA': str(root / 'absent')})
    run(['--data', str(data), '--check-data'], 0, str(data.resolve()),
        {'FREELANCER_DATA': str(root / 'absent')})
    run(['--check-data'], 0, str(data.resolve()), {'FREELANCER_DATA': '../asset library Ω'})
    ini.write_text('[Freelancer]\ndata path = missing configured directory\n')
    run(['--check-data', '--data', '../asset library Ω'], 0, str(data.resolve()))
    run(['--check-data', f'--data={data}'], 0, str(data.resolve()))
    run(['--data'], 2, '--data requires')
    run(['--data=', '--check-data'], 2, 'override is empty')
    run(['--check-data'], 2, 'DATA directory not found')
    alias = root / 'symlink to assets'
    alias.symlink_to(data, target_is_directory=True)
    run(['--data', str(alias), '--check-data'], 0, str(data.resolve()))
    # Keep the legacy fixed path field bounded, rather than truncating an
    # override or altering shared object layouts just to accommodate it.
    deep = root
    for i in range(7):
        deep = deep / ('long-directory-' + str(i) + '-' + 'x' * 25)
    deep.mkdir(parents=True)
    run(['--data', str(deep), '--check-data'], 2, '259-byte engine limit')
    ini.write_text('[Freelancer]\ndata path = ' + 'x' * 300 + '\n')
    run(['--check-data'], 2, 'configuration capacity')
    ini.write_text('[Freelancer]\ndata path = ..\\DATA\n')
    system = Path(env['XDG_DATA_DIRS']) / 'freelancer/game/DATA'
    user = Path(env['XDG_DATA_HOME']) / 'freelancer/game/DATA'
    for candidate in (system, user):
        candidate_marker = candidate / 'characters/animations/facialmale.anm'
        candidate_marker.parent.mkdir(parents=True)
        candidate_marker.write_bytes(b'synthetic marker')
        run(['--check-data'], 0, str(candidate))
    run(['--check-data', '--data', str(data)], 0, str(data.resolve()))
    marker.unlink()
    run(['--data', str(data), '--check-data'], 2, 'startup marker is missing')
