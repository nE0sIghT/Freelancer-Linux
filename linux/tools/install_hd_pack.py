#!/usr/bin/env python3
"""Install optional DATA packs with receipts and restoration of original files."""
import argparse
from contextlib import contextmanager
import fcntl
import hashlib
import json
import os
import re
from pathlib import Path, PurePosixPath
import shutil
import signal
import sys
import subprocess
import tempfile
from urllib.parse import quote
from urllib.request import urlopen


def atomic_json(path, value):
    temporary = path.with_suffix('.tmp')
    with temporary.open('w') as stream:
        json.dump(value, stream, indent=2)
        stream.write('\n')
        stream.flush()
        os.fsync(stream.fileno())
    temporary.replace(path)


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def variant_path(root, relative):
    for part in relative.parts:
        candidate = root / part
        if root.is_dir() and not candidate.exists():
            candidate = next((p for p in root.iterdir() if p.name.lower() == part.lower()), candidate)
        root = candidate
    return root


def data_relative(value):
    path = PurePosixPath(value)
    if path.is_absolute() or not path.parts or '..' in path.parts or path.parts[0].lower() != 'data':
        raise ValueError(f'Expected an installation-relative DATA path: {value}')
    return Path(*path.parts)


@contextmanager
def installation(game):
    game = Path(game).resolve(strict=True)
    if not variant_path(game, Path('DATA')).is_dir():
        raise RuntimeError(f'Game DATA is unavailable: {game}')
    state = game / '.freelancer-hd'
    state.mkdir(exist_ok=True)
    with (state / 'lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield game, state


def restore(game, receipt):
    plan = json.loads((receipt / 'receipt.json').read_text())
    # Check the entire plan first; never overwrite edits made after installation.
    for entry in plan['files']:
        target = game / entry['target']
        if target.exists() and digest(target) not in (entry['installed'], entry['original']):
            raise RuntimeError(f'File changed since HD installation: {target}')
    for entry in reversed(plan['files']):
        target = game / entry['target']
        target.with_name(target.name + '.fl-hd-new').unlink(missing_ok=True)
        if entry['original'] is None:
            target.unlink(missing_ok=True)
        elif not target.exists() or digest(target) != entry['original']:
            target.parent.mkdir(parents=True, exist_ok=True)
            temporary = target.with_name(target.name + '.fl-restore')
            shutil.copy2(receipt / entry['backup'], temporary)
            temporary.replace(target)
    shutil.rmtree(receipt)


def remove_pack(game, pack_id):
    with installation(game) as (game, state):
        if not re.fullmatch(r'[a-z0-9][a-z0-9-]*', pack_id):
            raise ValueError('Invalid pack ID')
        receipt = state / pack_id
        if not receipt.is_dir():
            raise RuntimeError(f'Pack is not installed: {pack_id}')
        restore(game, receipt)


def install_pack(game, pack, *, opener=urlopen, progress=lambda done, total: None):
    with installation(game) as (game, state):
        pack_id = pack['id']
        if not re.fullmatch(r'[a-z0-9][a-z0-9-]*', pack_id):
            raise ValueError('Invalid pack ID')
        receipt = state / pack_id
        if receipt.exists():
            raise RuntimeError(f'Remove the existing pack before reinstalling: {pack_id}')
        # Recover only our unfinished transactions, under the same installation lock.
        for pending in sorted(state.glob('.pending-*')):
            if (pending / 'receipt.json').is_file():
                restore(game, pending)
            else:
                shutil.rmtree(pending)
        items = [item for item in pack['files']
                 if not (item.get('preserve_new_disc_logo') and (game / 'languages/ru').is_dir())]
        total = sum(item['size'] for item in items)
        done = 0
        with tempfile.TemporaryDirectory(prefix='.fl-hd-download-', dir=game) as directory:
            work = Path(directory)
            staged = []
            targets = set()
            for index, item in enumerate(items):
                format = item.get('format', 'file')
                if format not in ('file', 'frc'):
                    raise ValueError(f'Unknown pack file format: {format}')
                if format == 'frc':
                    relative = Path(item['target'])
                    if (relative.is_absolute() or '..' in relative.parts or
                        len(relative.parts) != 2 or relative.parts[0] != 'RESOURCES' or
                        relative.suffix != '.flres'):
                        raise ValueError('FRC output must be a native RESOURCES/*.flres pack')
                else:
                    relative = data_relative(item['target'])
                payload = work / str(index)
                url = ('https://raw.githubusercontent.com/' + pack['repository'] + '/' +
                       pack['commit'] + '/' + quote(item['path'], safe='/'))
                remaining = item['size']
                blob = hashlib.sha1(f'blob {remaining}\0'.encode(), usedforsecurity=False)
                with opener(url, timeout=30) as response, payload.open('wb') as output:
                    while chunk := response.read(min(1024 * 1024, remaining + 1)):
                        remaining -= len(chunk)
                        if remaining < 0:
                            raise RuntimeError(f'Unexpected download size: {item["path"]}')
                        output.write(chunk)
                        blob.update(chunk)
                        done += len(chunk)
                        progress(done, total)
                if remaining or blob.hexdigest() != item['blob']:
                    raise RuntimeError(f'Download does not match the pinned pack: {item["path"]}')
                roots = [game]
                if format != 'frc' and pack.get('localized_assets', False):
                    languages = game / 'languages'
                    if languages.is_dir():
                        roots.extend(p for p in languages.iterdir() if (p / 'DATA').is_dir())
                for root in roots:
                    target = variant_path(root, relative)
                    target_key = target.relative_to(game).as_posix()
                    if target_key.lower() in targets:
                        raise RuntimeError(f'Duplicate target in pack: {target_key}')
                    targets.add(target_key.lower())
                    selected = payload
                    if format == 'frc':
                        if not target.is_file():
                            raise RuntimeError(f'Original English resource pack is unavailable: {target}')
                        selected = work / f'{index}-converted.flres'
                        converter = Path(__file__).with_name('frc2flres.py')
                        subprocess.run([sys.executable, converter, payload, selected,
                                        '--original', target, '--expect-module',
                                        str(item['module_index'])], check=True)
                    if root != game and item.get('preserve_localized_audio'):
                        if not target.is_file():
                            raise RuntimeError(f'Original localized intro is unavailable: {target}')
                        selected = work / f'{index}-{root.name}-localized.wmv'
                        helper = Path(__file__).resolve().parent.parent / 'bin/remux-intro'
                        subprocess.run([helper, payload, target, selected], check=True)
                    staged.append((selected, target, target_key))
            pending = state / ('.pending-' + pack_id)
            pending.mkdir()
            plan = {'id': pack_id, 'repository': pack['repository'], 'commit': pack['commit'],
                    'attribution': pack.get('attribution', ''), 'files': []}
            try:
                # Save all originals before the first replacement, then journal the plan.
                for index, (payload, target, relative) in enumerate(staged):
                    backup = str(index)
                    original = digest(target) if target.exists() else None
                    if original is not None:
                        shutil.copy2(target, pending / backup)
                    plan['files'].append({'target': relative, 'backup': backup,
                                          'original': original, 'installed': digest(payload)})
                atomic_json(pending / 'receipt.json', plan)
                for payload, target, relative in staged:
                    target.parent.mkdir(parents=True, exist_ok=True)
                    temporary = target.with_name(target.name + '.fl-hd-new')
                    shutil.copy2(payload, temporary)
                    temporary.replace(target)
                pending.rename(receipt)
            except BaseException:
                if (pending / 'receipt.json').is_file():
                    restore(game, pending)
                elif pending.exists():
                    shutil.rmtree(pending)
                raise
        progress(total, total)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--catalog', type=Path, default=Path(__file__).with_name('hd_packs.json'))
    operation = parser.add_mutually_exclusive_group(required=True)
    operation.add_argument('--install')
    operation.add_argument('--remove')
    args = parser.parse_args()
    def cancelled(signum, frame):
        raise SystemExit(130)
    signal.signal(signal.SIGTERM, cancelled)
    try:
        if args.remove:
            remove_pack(args.game, args.remove)
        else:
            catalog = json.loads(args.catalog.read_text())
            pack = next((p for p in catalog['packs'] if p['id'] == args.install), None)
            if pack is None:
                raise ValueError(f'Unknown pack: {args.install}')
            install_pack(args.game, pack, progress=lambda n, total: print(f'PROGRESS {n} {total}', flush=True))
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f'HD pack installation: {error}\n')


if __name__ == '__main__':
    main()
