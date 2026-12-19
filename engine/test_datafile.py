import os
import tempfile
import unittest
from unittest import mock

import datafile


class DatafileTest(unittest.TestCase):
    def test_write_text_and_write_json_retry_replace_on_permission_error(self):
        real_replace = os.replace
        with tempfile.TemporaryDirectory() as folder:
            text_path = os.path.join(folder, 'sample.txt')
            attempts = {'n': 0}

            def flaky_replace(src, dst):
                attempts['n'] += 1
                if attempts['n'] <= 3:
                    raise PermissionError('reader holds file')
                return real_replace(src, dst)

            with mock.patch('os.replace', side_effect=flaky_replace), mock.patch('time.sleep') as sleep:
                datafile.write_text(text_path, 'hello')
            with open(text_path, encoding='utf-8') as f:
                self.assertEqual(f.read(), 'hello')
            self.assertEqual(attempts['n'], 4)
            self.assertEqual(sleep.call_args_list, [mock.call(0.05)] * 3)

            json_path = os.path.join(folder, 'sample.json')
            attempts['n'] = 0
            with mock.patch('os.replace', side_effect=flaky_replace), mock.patch('time.sleep') as sleep:
                datafile.write_json(json_path, {'k': 'v'})
            self.assertEqual(datafile.read_json(json_path), {'k': 'v'})
            self.assertEqual(attempts['n'], 4)
            self.assertEqual(sleep.call_args_list, [mock.call(0.05)] * 3)

    def test_a_second_damaged_file_does_not_erase_the_first_copy(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'queue.json')
            for text in ('{broken', '[1, 2]', 'also not json'):
                with open(path, 'w', encoding='utf-8') as f:
                    f.write(text)
                self.assertEqual(datafile.read_json_kept(path), {})
                self.assertFalse(os.path.exists(path))
            kept = sorted(n for n in os.listdir(folder) if n.startswith('queue.json.damaged'))
            self.assertEqual(len(kept), 3)
            with open(os.path.join(folder, 'queue.json.damaged'), encoding='utf-8') as f:
                self.assertEqual(f.read(), '{broken')

    def test_replace_with_retry_gives_up_after_limit_and_write_text_cleans_up(self):
        with tempfile.TemporaryDirectory() as folder:
            src = os.path.join(folder, 'src.tmp')
            dst = os.path.join(folder, 'dst.txt')
            with open(src, 'w', encoding='utf-8') as f:
                f.write('new')
            with open(dst, 'w', encoding='utf-8') as f:
                f.write('old')

            with mock.patch('os.replace', side_effect=PermissionError('still locked')) as repl, \
                    mock.patch('time.sleep') as sleep:
                with self.assertRaises(PermissionError):
                    datafile.replace_with_retry(src, dst)
            self.assertEqual(repl.call_count, 20)
            self.assertEqual(sleep.call_args_list, [mock.call(0.05)] * 19)

            os.unlink(src)
            with mock.patch('os.replace', side_effect=PermissionError('still locked')) as repl, \
                    mock.patch('time.sleep') as sleep:
                with self.assertRaises(PermissionError):
                    datafile.write_text(dst, 'never')
            self.assertEqual(repl.call_count, 20)
            self.assertEqual(sleep.call_count, 19)
            self.assertEqual(os.listdir(folder), ['dst.txt'])
            with open(dst, encoding='utf-8') as f:
                self.assertEqual(f.read(), 'old')

            with mock.patch('os.replace', side_effect=FileNotFoundError('gone')) as repl, \
                    mock.patch('time.sleep') as sleep:
                with self.assertRaises(FileNotFoundError):
                    datafile.replace_with_retry(src, dst)
            self.assertEqual(repl.call_count, 1)
            sleep.assert_not_called()


class LockTest(unittest.TestCase):
    def age(self, path, seconds):
        old = __import__('time').time() - seconds
        os.utime(path, (old, old))

    def test_a_slow_writer_keeps_its_lock_past_the_stale_age(self):
        with tempfile.TemporaryDirectory() as folder:
            lock = os.path.join(folder, 'x.lock')
            with datafile.file_lock(lock) as first:
                self.age(lock, 120)
                with datafile.file_lock(lock, wait=0.1) as second:
                    self.assertTrue(first)
                    self.assertFalse(second)
                self.assertTrue(os.path.exists(lock))

    def test_a_lock_left_by_a_process_that_is_gone_is_taken(self):
        import subprocess
        import sys
        done = subprocess.run([sys.executable, '-c', 'import os; print(os.getpid())'], capture_output=True, text=True)
        with tempfile.TemporaryDirectory() as folder:
            lock = os.path.join(folder, 'x.lock')
            with open(lock, 'w', encoding='ascii') as f:
                f.write(done.stdout.strip())
            self.age(lock, 120)
            with datafile.file_lock(lock, wait=0.1) as taken:
                self.assertTrue(taken)

    def test_a_very_old_lock_is_taken_even_from_a_running_process(self):
        with tempfile.TemporaryDirectory() as folder:
            lock = os.path.join(folder, 'x.lock')
            with open(lock, 'w', encoding='ascii') as f:
                f.write(str(os.getpid()))
            self.age(lock, datafile.LOCK_STALE_SECONDS * datafile.OWNER_GRACE + 10)
            with datafile.file_lock(lock, wait=0.1) as taken:
                self.assertTrue(taken)


if __name__ == '__main__':
    unittest.main()
