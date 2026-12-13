import os
import subprocess
import tempfile
import unittest
from unittest import mock

import pack


class Packing(unittest.TestCase):
    def test_both_packages_stage_wasapi_next_to_bass(self):
        with tempfile.TemporaryDirectory() as root, mock.patch.object(pack, 'copy') as copy, \
                mock.patch.object(pack, 'tracked', return_value=[]), \
                mock.patch.object(pack, 'personal_check'), mock.patch.object(pack, 'archive', side_effect=RuntimeError):
            with self.assertRaises(RuntimeError):
                pack.stage(root)
            copy.assert_any_call('app/build/bass.dll', root)
            copy.assert_any_call('app/build/basswasapi.dll', root)
            copy.assert_any_call('app/fonts/Figtree-Regular.ttf', os.path.join(root, 'fonts'))
            copy.assert_any_call('app/fonts/Figtree-Bold.ttf', os.path.join(root, 'fonts'))

    def test_tracked_files_with_odd_names_come_back_whole(self):
        with tempfile.TemporaryDirectory() as repo:
            os.makedirs(os.path.join(repo, 'engine'))
            names = ['café ñ.py', 'with space.py', 'plain.py']
            for name in names:
                open(os.path.join(repo, 'engine', name), 'w').close()
            subprocess.run(['git', '-C', repo, 'init', '-q'], check=True)
            subprocess.run(['git', '-C', repo, 'add', '-A'], check=True)
            self.assertEqual(sorted(pack.tracked(repo, 'engine')), sorted('engine/' + n for n in names))

    def test_tests_and_stress_tests_are_not_shipped(self):
        for name in ('test_art.py', 'stress_engine.py', 'sesame_server.py', 'voice_base.py', 'dj_voice_ref.wav', 'evaluate_taste.py'):
            self.assertFalse(pack.shipped(name), name)
        for name in ('taste.py', 'store.py', 'dj.py', 'djlines_bank.json'):
            self.assertTrue(pack.shipped(name), name)

    def test_site_packages_are_copied_and_put_on_the_import_path(self):
        with tempfile.TemporaryDirectory() as tmp:
            deps, root = os.path.join(tmp, 'deps'), os.path.join(tmp, 'Midnight')
            os.makedirs(os.path.join(root, 'python'))
            open(os.path.join(root, 'python', 'python313._pth'), 'w').close()
            for name in pack.SITE_PACKAGES:
                os.makedirs(os.path.join(deps, 'site-packages', name, '__pycache__'))
                open(os.path.join(deps, 'site-packages', name, 'x.py'), 'w').close()
                open(os.path.join(deps, 'site-packages', name, '__pycache__', 'x.pyc'), 'w').close()
            pack.add_site_packages(root, deps)
            self.assertTrue(os.path.isfile(os.path.join(root, 'python', 'site-packages', 'pykakasi', 'x.py')))
            self.assertFalse(os.path.exists(os.path.join(root, 'python', 'site-packages', 'pykakasi', '__pycache__')))
            self.assertIn('site-packages', open(os.path.join(root, 'python', 'python313._pth')).read().split())

    def test_a_missing_package_stops_the_build(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(SystemExit):
                pack.add_site_packages(tmp, tmp)

    def test_a_missing_inno_setup_stops_the_build(self):
        with mock.patch.dict(os.environ, {'ProgramFiles': 'nowhere', 'ProgramFiles(x86)': 'nowhere', 'LOCALAPPDATA': 'nowhere'}):
            with self.assertRaises(SystemExit):
                pack.inno_compiler()


if __name__ == '__main__':
    unittest.main()
