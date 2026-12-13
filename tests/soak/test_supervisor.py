"""Unit checks for the Phase 6.4 supervisor (no Godot required)."""
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from run import DIAGNOSTIC, Rotating, minimum_free_gib, rss


class SupervisorTest(unittest.TestCase):
    def test_disk_reserve(self):
        for platform, runner, expected in (
            ("win32", None, 30),
            ("win32", "self-hosted", 30),
            ("win32", "github-hosted", 2),
            ("linux", None, 2),
            ("linux", "github-hosted", 2),
        ):
            env = {"RUNNER_ENVIRONMENT": runner} if runner else {}
            with self.subTest(platform=platform, runner=runner), \
                    patch("sys.platform", platform), patch.dict("os.environ", env, clear=True):
                self.assertEqual(minimum_free_gib(), expected)

    def test_rotation_is_bounded_and_keeps_most_recent(self):
        with tempfile.TemporaryDirectory() as name:
            directory = Path(name)
            path = directory / "godot.log"
            log = Rotating(path, limit=4, keep=2)
            for i in range(20):
                log.write(f"{i:03d}\n".encode())
            log.close()
            self.assertEqual({p.name: p.read_text() for p in directory.iterdir()}, {
                "godot.log": "019\n", "godot.log.1": "018\n", "godot.log.2": "017\n"
            })

    def test_diagnostics(self):
        for line in (b"SCRIPT ERROR: Parse Error", b"ERROR: 2 RID allocations of type leaked",
                     b"WARNING: ObjectDB instances leaked at exit",
                     b"ERROR: 1 resources still in use at exit",
                     b"WARNING: 4 objects leaked"):
            self.assertIsNotNone(DIAGNOSTIC.search(line), line)
        self.assertIsNone(DIAGNOSTIC.search(b'BRIDGE_SOAK {"errors":0,"event":"sample"}'))

    def test_current_process_rss(self):
        import os
        self.assertGreater(rss(os.getpid()), 0)


if __name__ == "__main__":
    unittest.main()
