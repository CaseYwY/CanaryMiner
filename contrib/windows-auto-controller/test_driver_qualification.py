"""Replay startup of an existing Windows controller with synthetic GPU I/O."""

import argparse
from contextlib import ExitStack
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
from types import SimpleNamespace
from unittest import mock


CONTROLLER = None
GPU = "GPU-fixture"


class DriverQualificationTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="canary-driver-test-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.data = self.root / "data"
        self.auto = self.data / "auto"
        self.cache = self.auto / "driver-qualification.json"
        self.settings = {
            "gpu_uuid": GPU, "tested_driver": "610.88", "stop_temperature_c": 80,
            "refresh_seconds": 3600, "profiles": [
                {"core_mhz": 1800, "enabled": True},
                {"core_mhz": 2000, "enabled": True},
                {"core_mhz": 2000, "enabled": True},
                {"core_mhz": 1900, "enabled": False},
            ],
        }
        config = self.root / "config.json"
        self.write(config, {"devices": [GPU], "pools": ["kryptex.network"], "wallet": "synthetic"})
        self.args = SimpleNamespace(config=config, data_dir=self.data, headless=True, seconds=0)
        self.exe = self.root / "canary-miner.exe"
        self.exe.write_bytes(b"test binary identity")
        self.driver = "621.40"
        self.mode = "unlock"
        self.temperature = 51
        self.clock_offset = 5
        self.lease = mock.Mock(session="synthetic-session")
        self.lease.apply.side_effect = self.apply
        self.lease.start.side_effect = lambda: self.write(self.auto / "clock-request.json",
                                                        {"session": self.lease.session})
        self.poller = mock.Mock()
        self.poller.thread.start.side_effect = self.request_stop
        self.job = mock.Mock()
        self.subprocess = mock.Mock(wraps=subprocess)
        self.subprocess.run.side_effect = lambda *_, **__: SimpleNamespace(
            returncode=0, stdout=(self.driver + "\n").encode("ascii"))
        self.subprocess.Popen.side_effect = lambda *_, **__: self.process(0)
        patches = ExitStack()
        self.addCleanup(patches.close)
        patches.enter_context(mock.patch.multiple(CONTROLLER, HERE=self.root,
                                                  ClockLease=mock.Mock(return_value=self.lease),
                                                  MarketPoller=mock.Mock(return_value=self.poller),
                                                  subprocess=self.subprocess))
        patches.enter_context(mock.patch.multiple(CONTROLLER.safe, nvidia_smi_path=mock.Mock(return_value="fixture-smi"),
                                                  hidden_process_flags=mock.Mock(return_value=0),
                                                  gpu_sample=mock.Mock(side_effect=self.telemetry),
                                                  WorkerJob=mock.Mock(return_value=self.job)))

    @staticmethod
    def write(path, value):
        path.write_text(json.dumps(value), encoding="utf-8")

    @staticmethod
    def process(returncode):
        process = mock.MagicMock(returncode=returncode)
        process.__enter__.return_value = process
        process.poll.side_effect = [None, returncode, returncode]
        return process

    def apply(self, mode):
        self.mode = mode

    def telemetry(self, *_args, **_kwargs):
        clock = int(self.mode) - self.clock_offset if self.mode != "unlock" else 2400
        return {"rc": 0, "temperature": self.temperature, "core_mhz": clock, "utilization": 90}

    def request_stop(self):
        session = max((self.auto / "sessions").iterdir())
        (session / "STOP").touch()

    def run_controller(self):
        self.write(self.root / "auto-settings.json", self.settings)
        return CONTROLLER.run(self.args)

    def test_startup_qualifies_changed_driver_and_reuses_cache(self):
        self.assertEqual(self.run_controller(), 0)
        record = CONTROLLER.read_json(self.cache)
        self.assertEqual(record["driver"], "621.40")
        self.assertEqual(record["core_mhz"], [1800, 2000])
        self.assertEqual(self.subprocess.Popen.call_count, 2)
        command = self.subprocess.Popen.call_args.args[0]
        self.assertEqual(command[1:], ["selftest", "--devices", GPU, "--no-donation"])
        self.assertEqual(self.mode, "unlock")
        self.assertEqual(self.run_controller(), 0)
        self.assertEqual(self.subprocess.Popen.call_count, 2)
        self.driver = "622.10"
        self.assertEqual(self.run_controller(), 0)
        self.assertEqual(self.subprocess.Popen.call_count, 4)
        self.assertEqual(CONTROLLER.read_json(self.cache)["driver"], "622.10")

    def test_cache_is_scoped_to_gpu_clocks_and_binary(self):
        self.assertEqual(self.run_controller(), 0)
        self.settings["profiles"][0]["enabled"] = False
        self.assertEqual(self.run_controller(), 0)
        self.assertEqual(self.subprocess.Popen.call_count, 3)
        self.assertEqual(CONTROLLER.read_json(self.cache)["core_mhz"], [2000])
        self.exe.write_bytes(b"a different binary")
        self.assertEqual(self.run_controller(), 0)
        self.assertEqual(self.subprocess.Popen.call_count, 4)
        other = "GPU-new-fixture"
        self.settings["gpu_uuid"] = other
        self.write(self.args.config, {"devices": [other], "pools": ["kryptex.network"], "wallet": "synthetic"})
        self.assertEqual(self.run_controller(), 0)
        self.assertEqual(self.subprocess.Popen.call_count, 5)

    def test_legacy_disabled_profiles_and_string_clocks_are_supported(self):
        self.settings["profiles"][-1].pop("enabled")
        self.settings["profiles"][1]["core_mhz"] = "2000"
        self.assertEqual(self.run_controller(), 0)
        self.assertEqual(self.subprocess.Popen.call_count, 2)
        self.assertEqual(CONTROLLER.read_json(self.cache)["core_mhz"], [1800, 2000])

    def test_selftest_failure_prevents_startup_and_cache_publication(self):
        self.subprocess.Popen.side_effect = lambda *_, **__: self.process(5)
        self.assertEqual(self.run_controller(), 1)
        self.assertIn("1800 MHz", CONTROLLER.read_json(self.auto / "status.json")["error"])
        self.poller.thread.start.assert_not_called()
        self.assertFalse(self.cache.exists())
        self.assertEqual(self.mode, "unlock")

    def test_wrong_loaded_clock_prevents_cache_publication(self):
        self.clock_offset = 120
        self.assertEqual(self.run_controller(), 1)
        self.poller.thread.start.assert_not_called()
        self.assertFalse(self.cache.exists())
        self.assertEqual(self.mode, "unlock")

    def test_temperature_limit_prevents_starting_selftest(self):
        self.temperature = 80
        self.assertEqual(self.run_controller(), 1)
        self.subprocess.Popen.assert_not_called()
        self.assertFalse(self.cache.exists())
        self.assertEqual(self.mode, "unlock")

    def test_uncached_clocks_wait_for_game_exit(self):
        self.settings["game_processes"] = ["example-game.exe"]

        def game_running(*_args):
            self.subprocess.Popen.assert_not_called()
            self.request_stop()
            return True

        with mock.patch.object(CONTROLLER, "game_running", side_effect=game_running):
            self.assertEqual(self.run_controller(), 0)
        self.subprocess.Popen.assert_not_called()
        self.assertFalse(self.cache.exists())
        self.assertEqual(self.mode, "unlock")

    def test_stop_during_selftest_kills_child_without_publishing(self):
        process = self.process(None)

        def start_selftest(*_args, **_kwargs):
            self.request_stop()
            return process

        self.subprocess.Popen.side_effect = start_selftest
        self.assertEqual(self.run_controller(), 0)
        process.kill.assert_called_once_with()
        self.poller.thread.start.assert_not_called()
        self.assertFalse(self.cache.exists())
        self.assertEqual(self.mode, "unlock")

    def test_driver_change_during_qualification_is_never_published(self):
        self.subprocess.run.side_effect = [SimpleNamespace(returncode=0, stdout=b"621.40\n"),
                                           SimpleNamespace(returncode=0, stdout=b"622.10\n")]
        self.assertEqual(self.run_controller(), 1)
        self.assertIn("changed during", CONTROLLER.read_json(self.auto / "status.json")["error"])
        self.assertFalse(self.cache.exists())

    def test_stop_during_final_driver_read_is_never_published(self):
        read_driver = self.subprocess.run.side_effect

        def stop_on_second_read(*args, **kwargs):
            if self.subprocess.run.call_count == 2:
                self.request_stop()
            return read_driver(*args, **kwargs)

        self.subprocess.run.side_effect = stop_on_second_read
        self.assertEqual(self.run_controller(), 0)
        self.poller.thread.start.assert_not_called()
        self.assertFalse(self.cache.exists())

    def test_helper_exit_after_loaded_sample_is_never_published(self):
        self.settings["profiles"][1]["enabled"] = False
        self.settings["profiles"][2]["enabled"] = False
        self.lease.check.side_effect = [None, RuntimeError("Fixture helper exited")]
        self.assertEqual(self.run_controller(), 1)
        self.poller.thread.start.assert_not_called()
        self.assertFalse(self.cache.exists())


class ClockAcknowledgementTests(unittest.TestCase):
    def setUp(self):
        self.lease = object.__new__(CONTROLLER.ClockLease)
        self.lease.session = "synthetic-session"
        self.lease.directory = Path("unused-synthetic-directory")
        self.lease.mode = "unlock"
        self.lease.heartbeat = mock.Mock()
        self.current = dict(session=self.lease.session, mode="unlock", success=True,
                            error="", updated_at=time.time())

    def test_terminal_or_wrong_mode_status_is_not_a_heartbeat(self):
        for changes in (dict(mode="2000"), dict(error="helper exiting; reset rc=0")):
            with self.subTest(changes=changes), mock.patch.object(CONTROLLER, "read_json", return_value=self.current | changes):
                with self.assertRaisesRegex(RuntimeError, "heartbeat failed"):
                    self.lease.check()

    def test_apply_rejects_terminal_unlock_ack(self):
        terminal = self.current | {"error": "helper exiting; reset rc=0"}
        with mock.patch.object(CONTROLLER, "read_json", return_value=terminal):
            with self.assertRaisesRegex(RuntimeError, "helper exiting"):
                self.lease.apply("unlock")

    def test_apply_waits_for_current_ack_instead_of_accepting_future_ack(self):
        future = self.current | {"updated_at": time.time() + 60}
        with mock.patch.object(CONTROLLER.time, "sleep"), mock.patch.object(
                CONTROLLER, "read_json", side_effect=[future, self.current]) as read:
            self.lease.apply("unlock")
        self.assertEqual(read.call_count, 2)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--install-dir", type=Path, required=True)
    options, remaining = parser.parse_known_args()
    sys.dont_write_bytecode = True
    source = options.install_dir.resolve() / "auto_controller.py"
    spec = importlib.util.spec_from_file_location("canary_controller_under_test", source)
    CONTROLLER = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(CONTROLLER)
    unittest.main(argv=[sys.argv[0], *remaining])
