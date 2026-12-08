import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


class Branding(unittest.TestCase):
    def test_docs_and_scripts_avoid_spotify_trademark(self):
        for rel in ('DESIGN.md', 'tools/live_plays.ps1', 'plugin/build.bat'):
            with open(os.path.join(ROOT, rel), encoding='utf-8') as f:
                text = f.read()
            self.assertNotIn('spotify', text.lower(), rel)


if __name__ == '__main__':
    unittest.main()
