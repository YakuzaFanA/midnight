import os
import tempfile
import unittest
from unittest import mock

import pack


class Packing(unittest.TestCase):
    def test_every_dll_goes_in_bin_and_no_python_is_packed(self):
        with tempfile.TemporaryDirectory() as root, mock.patch.object(pack, 'copy') as copy, \
                mock.patch.object(pack, 'build_engine', return_value='built.dll'), \
                mock.patch.object(pack, 'rust_licences', return_value=''), \
                mock.patch.object(pack, 'personal_check'), mock.patch.object(pack, 'archive', side_effect=RuntimeError):
            os.makedirs(os.path.join(root, 'licenses'))  # copy is mocked, so nothing makes it
            with self.assertRaises(RuntimeError):
                pack.stage(root)
            programs = os.path.join(root, 'bin')
            copy.assert_any_call('built.dll', programs)
            for call in copy.call_args_list:
                source, folder = call.args
                if source.endswith('.dll'):
                    self.assertEqual(folder, programs, source)
                self.assertFalse(source.startswith('engine/'), source)
            copy.assert_any_call('app/fonts/Figtree-Regular.ttf', os.path.join(root, 'fonts'))

    def test_a_missing_inno_setup_stops_the_build(self):
        with mock.patch.dict(os.environ, {'ProgramFiles': 'nowhere', 'ProgramFiles(x86)': 'nowhere', 'LOCALAPPDATA': 'nowhere'}):
            with self.assertRaises(SystemExit):
                pack.inno_compiler()


if __name__ == '__main__':
    unittest.main()
