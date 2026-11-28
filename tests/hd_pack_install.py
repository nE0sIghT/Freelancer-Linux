"""Functional pack install/restore fixtures, without game DATA or network."""
import hashlib
import io
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'linux/tools'))
from install_hd_pack import disable_pack, install_pack, remove_pack


class PackInstall(unittest.TestCase):
    def setUp(self):
        self.work = tempfile.TemporaryDirectory()
        self.game = Path(self.work.name)
        self.addCleanup(self.work.cleanup)
        (self.game / 'data/images').mkdir(parents=True)
        (self.game / 'data/images/a.txm').write_bytes(b'original')
        (self.game / 'languages/ru/DATA/images').mkdir(parents=True)
        (self.game / 'languages/ru/DATA/images/a.txm').write_bytes(b'original-ru')
        self.pack = {'id': 'fixture', 'repository': 'example/pack', 'commit': '0' * 40,
                     'localized_assets': True, 'files': []}
        for name, content in [('a.txm', b'new-a'), ('b.txm', b'new-b')]:
            blob = hashlib.sha1(f'blob {len(content)}\0'.encode() + content, usedforsecurity=False).hexdigest()
            self.pack['files'].append({'path': name, 'target': 'DATA/IMAGES/' + name,
                                       'size': len(content), 'blob': blob})
        self.content = {'a.txm': b'new-a', 'b.txm': b'new-b'}

    def open(self, url, timeout):
        return io.BytesIO(self.content[url.rsplit('/', 1)[-1]])

    def assert_original(self):
        self.assertEqual((self.game / 'data/images/a.txm').read_bytes(), b'original')
        self.assertEqual((self.game / 'languages/ru/DATA/images/a.txm').read_bytes(), b'original-ru')
        self.assertFalse((self.game / 'data/images/b.txm').exists())
        self.assertFalse((self.game / 'languages/ru/DATA/images/b.txm').exists())

    def test_install_and_restore_localized_assets(self):
        install_pack(self.game, self.pack, opener=self.open)
        self.assertEqual((self.game / 'data/images/a.txm').read_bytes(), b'new-a')
        self.assertEqual((self.game / 'languages/ru/DATA/images/a.txm').read_bytes(), b'new-a')
        remove_pack(self.game, 'fixture')
        self.assert_original()

    def test_failed_download_leaves_originals(self):
        def incomplete(url, timeout):
            return io.BytesIO(b'')
        with self.assertRaises(RuntimeError):
            install_pack(self.game, self.pack, opener=incomplete)
        self.assert_original()
        self.assertEqual(list(self.game.glob('.fl-hd-download-*')), [])

    def test_failed_second_replacement_rolls_back_first(self):
        replace = Path.replace
        count = 0
        def fail_once(path, target):
            nonlocal count
            if path.name.endswith('.fl-hd-new'):
                count += 1
                if count == 2:
                    raise OSError('fixture: destination write failed')
            return replace(path, target)
        with patch.object(Path, 'replace', fail_once):
            with self.assertRaises(OSError):
                install_pack(self.game, self.pack, opener=self.open)
        self.assert_original()
        self.assertFalse(list(self.game.rglob('*.fl-hd-new')))
        self.assertFalse(list((self.game / '.freelancer-hd').glob('.pending-*')))

    def test_next_operation_recovers_interrupted_install(self):
        install_pack(self.game, self.pack, opener=self.open)
        state = self.game / '.freelancer-hd'
        (state / 'fixture').rename(state / '.pending-fixture')
        other = dict(self.pack, id='second', files=self.pack['files'][1:])
        install_pack(self.game, other, opener=self.open)
        self.assertEqual((self.game / 'data/images/a.txm').read_bytes(), b'original')
        self.assertEqual((self.game / 'languages/ru/DATA/images/a.txm').read_bytes(), b'original-ru')
        self.assertFalse((state / '.pending-fixture').exists())
        remove_pack(self.game, 'second')
        self.assert_original()

    def test_overlapping_pack_requires_disabling_active_pack(self):
        install_pack(self.game, self.pack, opener=self.open)
        other = dict(self.pack, id='second')
        with self.assertRaisesRegex(RuntimeError, 'Disable the overlapping pack'):
            install_pack(self.game, other, opener=self.open)
        self.assertEqual((self.game / 'data/images/a.txm').read_bytes(), b'new-a')
        disable_pack(self.game, 'fixture')
        self.assert_original()
        install_pack(self.game, other, opener=self.open)
        remove_pack(self.game, 'second')
        self.assert_original()
        install_pack(self.game, self.pack, opener=self.open)
        remove_pack(self.game, 'fixture')
        self.assert_original()


if __name__ == '__main__':
    unittest.main()
