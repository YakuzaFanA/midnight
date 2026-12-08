import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


class Branding(unittest.TestCase):
    def test_docs_and_scripts_avoid_spotify_trademark(self):
        for rel in ('DESIGN.md', 'tools/live_plays.ps1', 'plugin/build.bat', 'plugin/Install plugin.bat'):
            with open(os.path.join(ROOT, rel), encoding='utf-8') as f:
                text = f.read()
            cleaned = text.replace('aimp_spotify', '')  # the AIMP plugin's old file name, removed by its installer
            self.assertNotIn('spotify', cleaned.lower(), rel)


if __name__ == '__main__':
    unittest.main()
