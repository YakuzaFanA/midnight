import io
import json
import os
import tempfile
import unittest
from contextlib import redirect_stdout
from unittest import mock

import evaluate_taste


class EvaluateTaste(unittest.TestCase):
    def test_load_plays_sorts_chronologically_and_skips_bad_lines(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'plays.jsonl')
            with open(path, 'w', encoding='utf-8') as f:
                f.write(json.dumps({'path': 'b.flac', 'duration': 200, 'listened': 190, 'at': 200}) + '\n')
                f.write('not json\n')
                f.write(json.dumps({'path': '', 'duration': 200, 'listened': 10, 'at': 150}) + '\n')
                f.write(json.dumps({'path': 'neg.flac', 'duration': 200, 'listened': -1, 'at': 150}) + '\n')
                f.write(json.dumps({'path': 'a.flac', 'duration': 200, 'listened': 190, 'at': 100}) + '\n')
            plays = evaluate_taste.load_plays(path)
            self.assertEqual([p['path'] for p in plays], ['a.flac', 'b.flac'])

    def test_build_catalog_is_independent_of_play_order(self):
        p1 = {'path': 'C:\\Music\\x.flac', 'title': 'X', 'artist': 'A', 'album': '', 'genre': 'ambient', 'bpm': 70.0, 'duration': 200.0, 'listened': 190.0, 'at': 10.0}
        p2 = {'path': 'C:\\Music\\y.flac', 'title': 'Y', 'artist': 'B', 'album': '', 'genre': 'rock', 'bpm': 140.0, 'duration': 200.0, 'listened': 190.0, 'at': 20.0}
        self.assertEqual(
            [t['id'] for t in evaluate_taste.build_catalog([p1, p2])],
            [t['id'] for t in evaluate_taste.build_catalog([p2, p1])],
        )

    def test_evaluate_replays_in_time_order_and_reports_versions(self):
        base = 1_000_000_000
        plays = []
        for i in range(6):
            plays.append({'path': f'C:\\Music\\noise_{i}.flac', 'title': f'N{i}', 'artist': f'NA{i}', 'album': '', 'genre': 'pop', 'bpm': 120.0, 'duration': 200.0, 'listened': 5.0, 'at': float(base + i)})
        plays.append({'path': 'C:\\Music\\target.flac', 'title': 'SecretTitle', 'artist': 'TargetArt', 'album': '', 'genre': 'ambient', 'bpm': 72.0, 'duration': 200.0, 'listened': 195.0, 'at': float(base + 100)})
        plays.append({'path': 'C:\\Music\\other.flac', 'title': 'Other', 'artist': 'OtherArt', 'album': '', 'genre': 'ambient', 'bpm': 72.0, 'duration': 200.0, 'listened': 195.0, 'at': float(base - 40 * 86400)})
        plays.append({'path': 'C:\\Music\\target.flac', 'title': 'SecretTitle', 'artist': 'TargetArt', 'album': '', 'genre': 'ambient', 'bpm': 72.0, 'duration': 200.0, 'listened': 25.0, 'at': float(base + 10)})
        plays.append({'path': 'C:\\Music\\target.flac', 'title': 'SecretTitle', 'artist': 'TargetArt', 'album': '', 'genre': 'ambient', 'bpm': 72.0, 'duration': 200.0, 'listened': 195.0, 'at': float(base + 500)})

        plays_sorted = sorted(plays, key=lambda p: p['at'])
        report = evaluate_taste.evaluate(plays_sorted, cutoffs=(1, 3, 5))
        self.assertEqual(report['events'], len(plays_sorted))
        self.assertEqual(set(report['versions']), {'old_v1', 'new_v2'})
        self.assertEqual(report['versions']['old_v1']['trials'], 3)
        self.assertEqual(report['versions']['new_v2']['trials'], 3)
        self.assertGreaterEqual(report['versions']['new_v2']['mrr'], report['versions']['old_v1']['mrr'])

    def test_main_prints_summary_without_paths_or_titles(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'plays.jsonl')
            with open(path, 'w', encoding='utf-8') as f:
                f.write(json.dumps({'path': 'C:\\Secret\\Song.flac', 'title': 'HiddenTitle', 'artist': 'HiddenArt', 'genre': 'ambient', 'bpm': 70, 'duration': 200, 'listened': 190, 'at': 100}) + '\n')
            buf = io.StringIO()
            with mock.patch('sys.argv', ['evaluate_taste.py', path]), redirect_stdout(buf):
                evaluate_taste.main()
            out = buf.getvalue()
            self.assertIn('old_v1:', out)
            self.assertIn('new_v2:', out)
            for sensitive in ('Secret', 'Song.flac', 'HiddenTitle', 'HiddenArt'):
                self.assertNotIn(sensitive, out)


if __name__ == '__main__':
    unittest.main()
