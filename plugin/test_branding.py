import os
import subprocess
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

OLD_LC = 'a' + 'imp'
OLD_UC = 'A' + 'IMP'
OLD_TC = 'A' + 'imp'


def old(template):
    return template.replace('{l}', OLD_LC).replace('{u}', OLD_UC).replace('{t}', OLD_TC)


class Branding(unittest.TestCase):
    def assert_absent_in_cpp(self, forbidden, files=None):
        for folder in ('app', 'plugin'):
            base = os.path.join(ROOT, folder)
            for name in os.listdir(base):
                if not name.endswith(('.h', '.cpp')):
                    continue
                rel = f'{folder}/{name}'
                if files is not None and rel not in files:
                    continue
                with open(os.path.join(base, name), encoding='utf-8') as f:
                    text = f.read()
                for symbol in forbidden:
                    self.assertFalse(symbol in text, f'{rel} still contains {symbol}')

    def test_docs_and_scripts_avoid_spotify_trademark(self):
        for rel in ('DESIGN.md', 'plugin/build.bat'):
            with open(os.path.join(ROOT, rel), encoding='utf-8') as f:
                text = f.read()
            self.assertNotIn('spotify', text.lower(), rel)

    def test_no_dead_old_plugin_code(self):
        self.assert_absent_in_cpp(tuple(old(t) for t in (
            'Open{t}Settings',
            'setting_{l}_rect',
            'Minimize{t}MainWindow',
            '{l}_playlists.txt',
            '{l}.midnight.home',
            '{u}PluginGetHeader',
        )))

    def test_no_old_model_or_text_types(self):
        self.assert_absent_in_cpp(tuple(old(t) for t in (
            'I{u}ObjectList',
            'I{u}PropertyList',
            'I{u}FileInfo',
            'I{u}Playlist',
            'I{u}PlaylistItem',
            'I{u}PlaylistQueue',
            'I{u}ServicePlayer',
            'I{u}ServicePlaylistManager',
            '{u}_FILEINFO_PROPID_',
            '{u}_PLAYLISTITEM_PROPID_',
            '{u}_PLAYLIST_PROPID_',
            '{u}_PLAYER_PROPID_',
            '{u}_PLAYLIST_ADD_FLAGS_',
            '{u}_PLAYER_STATE_',
            'IID_I{u}String',
            'NewString',
            'NewObjectList',
            'I{u}String',
        )))

    def test_no_old_host_or_window_interfaces(self):
        self.assert_absent_in_cpp(tuple(old(t) for t in (
            'apiCore.h',
            'apiGUI.h',
            'apiMenu.h',
            'apiMessages.h',
            'apiActions.h',
            'app_service.h',
            'IMidnightApp',
            'I{u}Core',
            'I{u}UIForm',
            'I{u}UIPaintBox',
            'I{u}ServiceUI',
            'I{u}ServiceMenuManager',
            'I{u}ServiceMessageDispatcher',
            'I{u}MessageHook',
            'I{u}ActionEvent',
            'I{u}MenuItem',
            '{u}UI_',
            'T{u}UI',
            '{u}_MSG_',
            '{u}_MES_',
            '{u}_MPH_',
            '{u}_MENUID_',
        )))

    def test_no_sdk_include_or_old_player_mentions_left(self):
        allowed_files = {'plugin/data_dir.h', 'app/test_player.cpp'}
        allowed_fallback = f'{OLD_LC}-spotify'
        tracked = subprocess.check_output(['git', '-C', ROOT, 'ls-files', '-z']).split(b'\x00')
        leftovers = []
        for raw in tracked:
            if not raw:
                continue
            rel = raw.decode('utf-8')
            path = os.path.join(ROOT, rel)
            if rel == 'README.md':  # the owner's own words about how the app started; only the public repo has this file
                continue
            if not os.path.isfile(path):
                continue
            with open(path, 'rb') as f:
                data = f.read()
            if b'\x00' in data:
                continue
            for lineno, line in enumerate(data.decode('utf-8', errors='replace').splitlines(), 1):
                lower = line.lower()
                if OLD_LC not in lower:
                    continue
                if rel in allowed_files and OLD_LC not in lower.replace(allowed_fallback, ''):
                    continue
                leftovers.append(f'{rel}:{lineno}: {line.strip()}')
        self.assertEqual(leftovers, [], '\n'.join(leftovers))


if __name__ == '__main__':
    unittest.main()
