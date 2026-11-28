#!/usr/bin/env python3
"""Install, disable, and remove optional HD packs without downloading them twice."""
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
import tarfile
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
    plan = read_receipt(receipt)
    # Check the entire plan first; never overwrite edits made after installation.
    for entry in plan['files']:
        target = game / entry['target']
        current = digest(target) if target.exists() else None
        if current is not None and current not in (entry['installed'], entry['original']):
            raise RuntimeError(f'File changed since HD installation: {target}')
        if (entry['original'] is not None and current != entry['original']
                and digest(receipt / entry['backup']) != entry['original']):
            raise RuntimeError(f'Original backup does not match its receipt: {target}')
    for entry in reversed(plan['files']):
        target = game / entry['target']
        target.with_name(target.name + '.fl-hd-new').unlink(missing_ok=True)
        temporary = target.with_name(target.name + '.fl-restore')
        temporary.unlink(missing_ok=True)
        if entry['original'] is None:
            target.unlink(missing_ok=True)
        elif not target.exists() or digest(target) != entry['original']:
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(receipt / entry['backup'], temporary)
            temporary.replace(target)
    retire(receipt)


def retire(directory):
    # A completed transition is visible atomically, even if cleanup is interrupted.
    with tempfile.TemporaryDirectory(prefix='.fl-hd-retired-', dir=directory.parent) as retired:
        directory.rename(Path(retired) / 'pack')


def read_receipt(directory):
    return json.loads((directory / 'receipt.json').read_text())


def check_id(pack_id):
    if not re.fullmatch(r'[a-z0-9][a-z0-9-]*', pack_id):
        raise ValueError('Invalid pack ID')


def recover(game, state):
    for retired in sorted(state.glob('.fl-hd-retired-*')):
        shutil.rmtree(retired)
    for orphan in sorted(state.glob('.fl-hd-cache-*')):
        shutil.rmtree(orphan)
    for pending in sorted(state.glob('.pending-*')):
        if (pending / 'receipt.json').is_file():
            plan = read_receipt(pending)
            active = state / plan['id']
            if (plan.get('supplement') and active.is_dir()
                    and all(entry in read_receipt(active)['files'] for entry in plan['files'])):
                retire(pending)
            else:
                restore(game, pending)
        else:
            shutil.rmtree(pending)
    for disabling in sorted(state.glob('.disabling-*')):
        pack_id = disabling.name.removeprefix('.disabling-')
        check_id(pack_id)
        active = state / pack_id
        if active.exists():
            restore(game, active)
        disabling.rename(state / ('.cached-' + pack_id))


def disable_pack(game, pack_id):
    check_id(pack_id)
    with installation(game) as (game, state):
        recover(game, state)
        active = state / pack_id
        cached = state / ('.cached-' + pack_id)
        if cached.is_dir() and not active.exists():
            return
        if not active.is_dir():
            raise RuntimeError(f'Pack is not enabled: {pack_id}')
        plan = read_receipt(active)
        # A cache left after a completed enable may be discarded once the live
        # files are verified and a fresh disabled copy is ready.
        with tempfile.TemporaryDirectory(prefix='.fl-hd-cache-', dir=state) as directory:
            staged = Path(directory) / 'pack'
            staged.mkdir()
            for index, entry in enumerate(plan['files']):
                target = game / entry['target']
                payload = staged / str(index)
                shutil.copy2(target, payload)
                if digest(payload) != entry['installed']:
                    raise RuntimeError(f'File changed since HD installation: {target}')
            atomic_json(staged / 'receipt.json', plan)
            if cached.exists():
                retire(cached)
            staged.rename(state / ('.disabling-' + pack_id))
        recover(game, state)


def delete_cached_pack(game, pack_id):
    check_id(pack_id)
    with installation(game) as (game, state):
        recover(game, state)
        if (state / pack_id).exists():
            raise RuntimeError(f'Disable the pack before deleting it: {pack_id}')
        cached = state / ('.cached-' + pack_id)
        if cached.is_dir():
            retire(cached)


def remove_pack(game, pack_id):
    """Legacy CLI operation that uninstalls an enabled pack."""
    check_id(pack_id)
    with installation(game) as (game, state):
        recover(game, state)
        receipt = state / pack_id
        if not receipt.is_dir():
            raise RuntimeError(f'Pack is not installed: {pack_id}')
        restore(game, receipt)


def apply_staged(game, state, pack, staged, *, active_plan=None):
    pack_id = pack['id']
    pending = state / ('.pending-' + pack_id)
    pending.mkdir()
    plan = {'id': pack_id, 'repository': pack['repository'], 'commit': pack['commit'],
            'attribution': pack.get('attribution', ''), 'files': []}
    if active_plan is not None:
        plan['supplement'] = True
    first_backup = len(active_plan['files']) if active_plan is not None else 0
    try:
        # Save all originals before the first replacement, then journal the plan.
        for index, (payload, target, relative) in enumerate(staged, first_backup):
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
        if active_plan is None:
            pending.rename(state / pack_id)
        else:
            # Commit the extension only after the files and their originals exist.
            active = state / pack_id
            for entry in plan['files']:
                if entry['original'] is not None:
                    shutil.copy2(pending / entry['backup'], active / entry['backup'])
            atomic_json(active / 'receipt.json',
                        {**active_plan, 'files': active_plan['files'] + plan['files']})
    except BaseException:
        recover(game, state)
        raise
    if active_plan is not None:
        retire(pending)


def pack_items(game, pack):
    return [item for item in pack['files']
            if not (item.get('preserve_new_disc_logo') and (game / 'languages/ru').is_dir())]


def target_paths(game, pack, item):
    format = item.get('format', 'file')
    if format == 'frc':
        relative = Path(item['target'])
        if (relative.is_absolute() or '..' in relative.parts or
            len(relative.parts) != 2 or relative.parts[0] != 'RESOURCES' or
            relative.suffix != '.flres'):
            raise ValueError('FRC output must be a native RESOURCES/*.flres pack')
    elif format == 'file':
        relative = data_relative(item['target'])
    else:
        raise ValueError(f'Unknown pack file format: {format}')
    yield game, variant_path(game, relative)
    languages = game / 'languages'
    if format == 'file' and pack.get('localized_assets', False) and languages.is_dir():
        for root in languages.iterdir():
            if (root / 'DATA').is_dir():
                yield root, variant_path(root, relative)


def supplement_targets(game, pack, installed_targets):
    for item in pack_items(game, pack):
        if item.get('supplement'):
            for _, target in target_paths(game, pack, item):
                if target.relative_to(game).as_posix() not in installed_targets:
                    yield item, target


def stage_supplements(game, pack, missing, work, opener):
    payloads = {}
    for item, target in missing:
        path = item['path']
        if path not in payloads:
            payload = work / str(len(payloads))
            url = ('https://raw.githubusercontent.com/' + pack['repository'] + '/' +
                   pack['commit'] + '/' + quote(path, safe='/'))
            with opener(url, timeout=30) as response:
                read_pinned_file(response, payload, item, lambda size: None)
            payloads[path] = payload
        yield payloads[path], target, target.relative_to(game).as_posix()


def enable_cached(game, state, pack, cached, opener):
    plan = read_receipt(cached)
    for key in ('id', 'repository', 'commit'):
        if plan[key] != pack[key]:
            raise RuntimeError('Cached pack uses a different version. Delete it before downloading again.')
    expected_targets = {target.relative_to(game).as_posix()
                        for item in pack_items(game, pack)
                        for _, target in target_paths(game, pack, item)}
    installed_targets = {entry['target'] for entry in plan['files']}
    missing = list(supplement_targets(game, pack, installed_targets))
    if expected_targets != installed_targets | {target.relative_to(game).as_posix() for _, target in missing}:
        raise RuntimeError('Game or language layout changed. Delete the cached pack to download it again.')
    staged = []
    for index, entry in enumerate(plan['files']):
        target = game / entry['target']
        original = digest(target) if target.exists() else None
        if original != entry['original']:
            raise RuntimeError(f'Original file changed while the pack was disabled: {target}')
        payload = cached / str(index)
        if digest(payload) != entry['installed']:
            raise RuntimeError(f'Cached file does not match its receipt: {target}')
        staged.append((payload, target, entry['target']))
    with tempfile.TemporaryDirectory(prefix='.fl-hd-download-', dir=game) as directory:
        staged.extend(stage_supplements(game, pack, missing, Path(directory), opener))
        apply_staged(game, state, pack, staged)
    retire(cached)


def read_pinned_file(response, payload, item, report):
    remaining = item['size']
    blob = hashlib.sha1(f'blob {remaining}\0'.encode(), usedforsecurity=False)
    with payload.open('wb') as output:
        while chunk := response.read(min(1024 * 1024, remaining + 1)):
            remaining -= len(chunk)
            if remaining < 0:
                raise RuntimeError(f'Unexpected download size: {item["path"]}')
            output.write(chunk)
            blob.update(chunk)
            report(len(chunk))
    if remaining or blob.hexdigest() != item['blob']:
        raise RuntimeError(f'Download does not match the pinned pack: {item["path"]}')


def download_archive(pack, items, work, opener, report):
    pending = {item['path']: (index, item) for index, item in enumerate(items)}
    url = f'https://codeload.github.com/{pack["repository"]}/tar.gz/{pack["commit"]}'
    with opener(url, timeout=30) as response, tarfile.open(fileobj=response, mode='r|gz') as archive:
        for member in archive:
            path = member.name.partition('/')[2]
            if path not in pending:
                continue
            index, item = pending.pop(path)
            if not member.isfile() or member.size != item['size']:
                raise RuntimeError(f'Archive member does not match the pinned pack: {path}')
            with archive.extractfile(member) as source:
                read_pinned_file(source, work / str(index), item, report)
            if not pending:
                return
    if pending:
        raise RuntimeError(f'Archive is missing {len(pending)} pinned files')


def check_pack_overlap(game, state, items, pack, *, ignore=None):
    targets = {target.relative_to(game).as_posix().lower()
               for item in items for _, target in target_paths(game, pack, item)}
    for active in state.iterdir():
        if active.name == ignore or active.name.startswith('.') or not (active / 'receipt.json').is_file():
            continue
        if any(entry['target'].lower() in targets for entry in read_receipt(active)['files']):
            raise RuntimeError(f'Disable the overlapping pack before enabling this one: {active.name}')


def install_pack(game, pack, *, opener=urlopen, progress=lambda done, total: None):
    pack_id = pack['id']
    check_id(pack_id)
    with installation(game) as (game, state):
        recover(game, state)
        if (state / pack_id).exists():
            raise RuntimeError(f'Disable the existing pack before reinstalling: {pack_id}')
        items = pack_items(game, pack)
        check_pack_overlap(game, state, items, pack)
        cached = state / ('.cached-' + pack_id)
        if cached.is_dir():
            enable_cached(game, state, pack, cached, opener)
            return
        total = sum(item['size'] for item in items)
        done = 0

        def report(size):
            nonlocal done
            done += size
            progress(done, total)

        with tempfile.TemporaryDirectory(prefix='.fl-hd-download-', dir=game) as directory:
            work = Path(directory)
            from_archive = pack.get('download_archive', False)
            if from_archive:
                download_archive(pack, items, work, opener, report)
            staged = []
            targets = set()
            for index, item in enumerate(items):
                format = item.get('format', 'file')
                paths = list(target_paths(game, pack, item))
                payload = work / str(index)
                if not from_archive:
                    url = ('https://raw.githubusercontent.com/' + pack['repository'] + '/' +
                           pack['commit'] + '/' + quote(item['path'], safe='/'))
                    with opener(url, timeout=30) as response:
                        read_pinned_file(response, payload, item, report)
                for root, target in paths:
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
            apply_staged(game, state, pack, staged)
        progress(total, total)


def repair_installed_packs(game, catalog, *, opener=urlopen):
    with installation(game) as (game, state):
        recover(game, state)
        for pack in catalog['packs']:
            if not any(item.get('supplement') for item in pack['files']):
                continue
            active = state / pack['id']
            if not (active / 'receipt.json').is_file():
                continue
            plan = read_receipt(active)
            if any(plan[key] != pack[key] for key in ('id', 'repository', 'commit')):
                continue
            installed_targets = {entry['target'] for entry in plan['files']}
            missing = list(supplement_targets(game, pack, installed_targets))
            if not missing:
                continue
            # Only extend a receipt for the same installation and language layout.
            expected = {target.relative_to(game).as_posix() for item in pack_items(game, pack)
                        for _, target in target_paths(game, pack, item)}
            if expected != installed_targets | {target.relative_to(game).as_posix() for _, target in missing}:
                raise RuntimeError(f'Game or language layout changed for {pack["id"]}.')
            check_pack_overlap(game, state, [item for item, _ in missing], pack, ignore=pack['id'])
            with tempfile.TemporaryDirectory(prefix='.fl-hd-download-', dir=game) as directory:
                staged = list(stage_supplements(game, pack, missing, Path(directory), opener))
                apply_staged(game, state, pack, staged, active_plan=plan)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--catalog', type=Path, default=Path(__file__).with_name('hd_packs.json'))
    operation = parser.add_mutually_exclusive_group(required=True)
    operation.add_argument('--install')
    operation.add_argument('--remove')
    operation.add_argument('--disable')
    operation.add_argument('--delete-cache')
    operation.add_argument('--recover', action='store_true')
    args = parser.parse_args()
    def cancelled(signum, frame):
        raise SystemExit(130)
    signal.signal(signal.SIGTERM, cancelled)
    try:
        if args.recover:
            repair_installed_packs(args.game, json.loads(args.catalog.read_text()))
        elif args.disable:
            disable_pack(args.game, args.disable)
        elif args.delete_cache:
            delete_cached_pack(args.game, args.delete_cache)
        elif args.remove:
            remove_pack(args.game, args.remove)
        else:
            catalog = json.loads(args.catalog.read_text())
            pack = next((p for p in catalog['packs'] if p['id'] == args.install), None)
            if pack is None:
                raise ValueError(f'Unknown pack: {args.install}')
            install_pack(args.game, pack, progress=lambda n, total: print(f'PROGRESS {n} {total}', flush=True))
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError, tarfile.TarError) as error:
        parser.exit(1, f'HD pack installation: {error}\n')


if __name__ == '__main__':
    main()
