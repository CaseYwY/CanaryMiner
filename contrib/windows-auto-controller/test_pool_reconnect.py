"""Replay worker output through a Windows controller without using a GPU or a pool."""

import argparse
from collections import deque
from contextlib import ExitStack
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
import threading
import time
from types import SimpleNamespace
import unittest
from unittest import mock


CONTROLLER = None
PROFILE = "normal-2000"
RETRY = {"event": "warn", "msg": "Pearl pool pool closed the TCP connection during mining.authorize - retrying in 5s"}


def stats(accepted, unit="T MAC/s"):
    return {"accepted": accepted, "rejected": 0, "rate": 124.26, "unit": unit, "uptime_s": 26062 + accepted}


class ReconnectTests(unittest.TestCase):
    def replay(self, entries, *, telemetry_fault=None, game=False, coexist=True, watts_at=None,
               temperature_at=None, force_at=()):
        controller = CONTROLLER
        now = 1000
        timeline = deque(entries)
        history = {}
        workers = []
        captures = []
        active = None
        stop = mock.Mock()
        stop.is_set.side_effect = lambda: not timeline and finished[0]
        finished = [False]
        clock = SimpleNamespace(monotonic=lambda: now, strftime=time.strftime, time=time.time)

        def wait(_seconds):
            nonlocal now
            previous = controller.read_json(data / "auto" / "status.json")
            history[now - 1000] = previous
            if not timeline:
                finished[0] = True
                return
            tick, row = timeline.popleft()
            now = 1000 + tick
            if tick in force_at:
                (Path(previous["session_dir"]) / "FORCE").write_text("resume\n", encoding="utf-8")
            if row and active is not None and active.poll() is None:
                active.stdout = io.BytesIO((json.dumps(row) + "\n").encode("utf-8"))
                captures[-1]._read()

        stop.wait.side_effect = wait

        def start_worker(*_args, **_kwargs):
            nonlocal active
            active = mock.Mock(pid=100 + len(workers))
            active.poll.return_value = None
            workers.append(active)
            return active

        def stop_worker(worker):
            worker.poll.return_value = 0

        capture_type = controller.safe.WorkerCapture

        def make_capture(worker, log):
            capture = capture_type(worker, log)
            capture.thread = mock.Mock()
            captures.append(capture)
            return capture

        def sample(*_args, **_kwargs):
            watts = watts_at(now - 1000) if watts_at else 110
            temperature = temperature_at(now - 1000) if temperature_at else 44
            return {"rc": int(now - 1000 == telemetry_fault), "temperature": temperature, "watts": watts}

        with tempfile.TemporaryDirectory(prefix="canary-reconnect-") as temporary, ExitStack() as patches:
            root = Path(temporary)
            data = root / "data"
            config = root / "config.json"
            controller.atomic_json(config, {"devices": ["GPU-fixture"], "wallet": "synthetic",
                                            "pools": ["kryptex.network"], "log": {}})
            controller.atomic_json(root / "auto-settings.json", {"gpu_uuid": "GPU-fixture", "refresh_seconds": 3600,
                                   "stop_temperature_c": 80, "restart_below_c": 55, "power_basis": "fixture",
                                   "game_processes": [], "game_policy": "coexist_trial" if game and coexist else "pause",
                                   "profiles": [{"id": PROFILE, "enabled": True,
                                                 "mode": "game" if game and coexist else "normal",
                                                 "core_mhz": 2000, "idle_ms": 0}]})
            lease = mock.Mock(session="synthetic-session")
            lease.start.side_effect = lambda: controller.atomic_json(data / "auto" / "clock-request.json",
                                                                    {"session": lease.session})
            patches.enter_context(mock.patch.multiple(controller, HERE=root, time=clock,
                                  threading=mock.Mock(wraps=threading, Event=mock.Mock(return_value=stop)),
                                  query_driver=mock.Mock(return_value="621.40"), qualify_driver=mock.Mock(return_value=True),
                                  ClockLease=mock.Mock(return_value=lease), game_running=mock.Mock(return_value=game),
                                  MarketPoller=mock.Mock(return_value=mock.Mock(snapshot=mock.Mock(return_value=(None, None, 0)))),
                                  subprocess=mock.Mock(Popen=start_worker, PIPE=-1, STDOUT=-2)))
            patches.enter_context(mock.patch.multiple(controller.safe, time=clock, stop_worker=stop_worker,
                                  nvidia_smi_path=mock.Mock(return_value="synthetic-smi"), WorkerCapture=make_capture,
                                  gpu_sample=sample, WorkerJob=mock.Mock(return_value=mock.Mock())))
            patches.enter_context(mock.patch.object(controller.economics, "choose", return_value=(PROFILE, "fixture", [])))
            exit_code = controller.run(SimpleNamespace(config=config, data_dir=data, seconds=0, headless=True))
        self.assertEqual(exit_code, 0)
        return history, workers

    def test_recorded_pool_outage_recovers_on_same_worker(self):
        waiting = {"event": "warn", "msg": "Pearl pool pool closed the TCP connection while waiting for work - retrying in 5s"}
        history, workers = self.replay([(320, stats(360)), (325, waiting), (333, stats(360)),
                                        *[(tick, RETRY) for tick in (344, 355, 366, 377, 389, 400, 411)],
                                        (422, stats(361))])
        self.assertEqual(history[411]["state"], "Pool reconnecting")
        self.assertEqual(history[411]["worker_pid"], history[333]["worker_pid"])
        self.assertIsNone(history[411]["stats"])
        self.assertEqual(history[422]["state"], "Mining")
        self.assertEqual(history[422]["stats"]["accepted"], 361)
        self.assertEqual(len(workers), 1)

    def test_unrelated_warning_does_not_prevent_bounded_recovery(self):
        unrelated = {"event": "warn", "msg": "pool share outcome UNKNOWN: no reply from the pool"}
        history, workers = self.replay([(330, stats(360)), (394, unrelated), (484, None), (490, stats(0))])
        self.assertEqual(history[394]["state"], "Cooldown")
        self.assertEqual(history[490]["state"], "Mining")
        self.assertEqual(len(workers), 2)

    def test_stalled_reconnect_expires_and_worker_is_replaced(self):
        history, workers = self.replay([(330, stats(360)), (386, RETRY), (447, None), (537, None)])
        self.assertEqual(history[386]["state"], "Pool reconnecting")
        self.assertEqual(history[447]["state"], "Cooldown")
        self.assertEqual(len(workers), 2)

    def test_temporary_transport_and_no_work_errors_count_as_retry_progress(self):
        for reason in ("DNS lookup failed for pool.invalid:1234", "TCP connection to pool.invalid:1234 failed",
                       "pool sent no correlated mining.authorize reply within 25 seconds",
                       "pool connected but sent no mining job within 8 seconds"):
            with self.subTest(reason=reason):
                warning = {"event": "warn", "msg": f"Pearl pool {reason} - retrying in 5s"}
                history, workers = self.replay([(330, stats(360)), (394, warning), (400, stats(361))])
                self.assertEqual(history[394]["state"], "Pool reconnecting")
                self.assertEqual(history[400]["state"], "Mining")
                self.assertEqual(len(workers), 1)

    def test_permanent_pool_errors_do_not_extend_reconnect_progress(self):
        for reason in ("pool refused the login: invalid account",
                       "pool exceeded the 64 KiB inbound message limit during mining.authorize"):
            with self.subTest(reason=reason):
                warning = {"event": "warn", "msg": f"Pearl pool {reason} - retrying in 5s"}
                history, workers = self.replay([(330, stats(360)), (387, RETRY), (394, warning), (400, warning),
                                                (484, None), (790, warning), (880, None), (1186, warning)])
                self.assertEqual(history[387]["state"], "Pool reconnecting")
                self.assertEqual(history[394]["state"], "Cooldown")
                self.assertEqual(history[790]["state"], "Cooldown")
                self.assertEqual(history[1186]["state"], "Fault")
                self.assertEqual(len(workers), 3)

    def test_gpu_telemetry_fault_takes_precedence_over_reconnect(self):
        history, workers = self.replay([(330, stats(360)), (400, RETRY)], telemetry_fault=400)
        self.assertEqual(history[400]["state"], "Fault")
        self.assertEqual(history[400]["detail"], "GPU telemetry lost; no automatic driver restart")
        self.assertIsNone(history[400]["worker_pid"])
        self.assertEqual(len(workers), 1)

    def test_three_consecutive_worker_stalls_latch_fault(self):
        history, workers = self.replay([(330, stats(360)), (394, None), (484, None), (790, None),
                                        (880, None), (1186, None), (1300, None)])
        self.assertEqual(history[790]["state"], "Cooldown")
        self.assertEqual(history[1186]["state"], "Fault")
        self.assertEqual(history[1300]["state"], "Fault")
        self.assertEqual(len(workers), 3)

    def test_new_stable_worker_resets_consecutive_failure_count(self):
        history, workers = self.replay([(330, stats(360)), (394, None), (484, None), (790, stats(1)),
                                        (854, None), (944, None), (1250, None), (1340, None)])
        self.assertEqual(history[790]["state"], "Mining")
        self.assertEqual(history[1250]["state"], "Cooldown")
        self.assertEqual(history[1340]["state"], "Mining")
        self.assertEqual(len(workers), 4)

    def test_reconnect_does_not_mix_idle_power_with_previous_game_rate(self):
        entries = ([(tick, stats(360 + tick)) for tick in range(5, 131, 5)]
                   + [(tick, RETRY) for tick in range(140, 231, 10)]
                   + [(tick, stats(360 + tick)) for tick in range(240, 366, 5)])
        history, workers = self.replay(entries, game=True,
                                       watts_at=lambda tick: 110 if tick < 140 else 10 if tick < 240 else 120)
        completed = history[130]["game_measurements"][PROFILE]
        self.assertAlmostEqual(completed["board_watts"], 110)
        self.assertEqual(history[230]["state"], "Pool reconnecting")
        self.assertEqual(history[230]["game_measurements"][PROFILE], completed)
        self.assertEqual(history[240]["state"], "Game coexist")
        self.assertEqual(history[240]["game_measurements"][PROFILE], completed)
        self.assertAlmostEqual(history[365]["game_measurements"][PROFILE]["board_watts"], 120)
        self.assertEqual(len(workers), 1)

    def test_force_resume_in_game_respects_worker_restart_cooldown(self):
        history, workers = self.replay([(5, None), (330, stats(360)), (394, None), (483, None), (484, None)],
                                       game=True, coexist=False, force_at=(5,))
        self.assertEqual(history[5]["state"], "Force resume")
        self.assertEqual(history[394]["state"], "Cooldown")
        self.assertEqual(history[483]["state"], "Cooldown")
        self.assertIsNone(history[483]["worker_pid"])
        self.assertEqual(history[484]["state"], "Force resume")
        self.assertNotEqual(history[484]["worker_pid"], history[5]["worker_pid"])
        self.assertEqual(len(workers), 2)

    def test_force_resume_in_game_cannot_override_cooling(self):
        history, workers = self.replay([(5, None), (20, stats(360)), (25, RETRY)],
                                       game=True, coexist=False, force_at=(5,),
                                       temperature_at=lambda tick: 80 if tick >= 25 else 44)
        self.assertEqual(history[5]["state"], "Force resume")
        self.assertEqual(history[25]["state"], "Cooling")
        self.assertIsNone(history[25]["worker_pid"])
        self.assertEqual(len(workers), 1)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install-dir", type=Path, required=True)
    options, remaining = parser.parse_known_args()
    source = options.install_dir.resolve(strict=True) / "auto_controller.py"
    spec = importlib.util.spec_from_file_location("canary_reconnect_controller", source)
    CONTROLLER = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(CONTROLLER)
    unittest.main(argv=[sys.argv[0], *remaining])
