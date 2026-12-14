"""Unit checks for the Phase 6.4 supervisor (no Godot required)."""
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from run import DIAGNOSTIC, Rotating, RunClock, minimum_free_gib, rss


class RunClockTest(unittest.TestCase):
    @patch("run.sys.platform", "linux")
    @patch("run.time")
    def test_prior_suspend_and_delayed_reads_do_not_fail(self, clock):
        clock.monotonic_ns.side_effect = [10_000_000_000, 17_000_000_000]
        clock.clock_gettime_ns.side_effect = [100_000_000_000, 105_000_000_000]
        run = RunClock()
        run.check()
        self.assertEqual(run.suspend_ns, 0)
        self.assertEqual(run.wall_s, 5)
        clock.clock_gettime_ns.assert_called_with(clock.CLOCK_BOOTTIME)

    @patch("run.sys.platform", "linux")
    @patch("run.time")
    def test_resume_within_watchdog_interval(self, clock):
        clock.monotonic_ns.side_effect = [0, 100_000_000]
        clock.clock_gettime_ns.side_effect = [0, 3_100_000_000]
        run = RunClock()
        with self.assertRaisesRegex(RuntimeError, "^system_suspend$"):
            run.check()
        self.assertEqual(run.suspend_ns, 3_000_000_000)
        self.assertEqual(run.wall_s, 3.1)

    @patch("run.sys.platform", "linux")
    @patch("run.time")
    def test_suspend_threshold_is_cumulative(self, clock):
        clock.monotonic_ns.side_effect = [0, 100_000_000, 200_000_000]
        clock.clock_gettime_ns.side_effect = [0, 100_500_000, 201_000_000]
        run = RunClock()
        run.check()
        with self.assertRaisesRegex(RuntimeError, "^system_suspend$"):
            run.check()
        self.assertEqual(run.suspend_ns, 1_000_000)

    @patch("run.sys.platform", "linux")
    @patch("run.time")
    def test_missing_linux_clock_fails_preflight(self, clock):
        del clock.CLOCK_BOOTTIME
        with self.assertRaisesRegex(RuntimeError, "CLOCK_BOOTTIME"):
            RunClock()

    @patch("run.sys.platform", "win32")
    @patch("run.time")
    def test_windows_uses_monotonic_only(self, clock):
        clock.monotonic_ns.side_effect = [0, 5_000_000_000]
        run = RunClock()
        run.check()
        self.assertIsNone(run.suspend_ns)
        self.assertEqual(run.wall_s, 5)
        clock.clock_gettime_ns.assert_not_called()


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
