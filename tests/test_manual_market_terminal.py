"""Actual POSIX native settings/supervisor PTY, synthetic offline prices and inert workers only."""
import json
import os
from pathlib import Path
import select
import struct
import subprocess
import sys
import tempfile
import time


def main():
    if os.name != "posix":
        raise SystemExit("POSIX PTY only; Windows uses native state/store/renderer tests")
    import fcntl
    import pty
    import termios
    if len(sys.argv) != 3:
        raise SystemExit("usage: test_manual_market_terminal.py CLI SUPERVISOR|--readiness-only|--retry-only")
    cli = str(Path(sys.argv[1]).resolve(strict=True))
    checks = 0
    with tempfile.TemporaryDirectory(prefix="canary-manual-market-") as directory:
        root = Path(directory)
        state = root / "state"
        config = root / "config.json"
        config.write_text(json.dumps({"schema_version": 1, "state_dir": str(state)}), encoding="utf8")
        file = state / "manual-market-preferences.json"
        ui_file = state / "ui-preferences.json"
        runtime_file = state / "runtime-preferences.json"
        count = state / "fixture-worker-starts.txt"

        def session(command, work):
            nonlocal checks
            master, slave = pty.openpty()
            fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 60, 120, 0, 0))
            child = subprocess.Popen(command, stdin=slave, stdout=slave, stderr=slave, start_new_session=True)
            os.close(slave)
            transcript = b""
            market_opened = False

            def until(needle, fresh=False):
                nonlocal transcript
                if fresh:
                    transcript = b""
                deadline = time.monotonic() + 8
                while needle not in transcript:
                    if time.monotonic() > deadline:
                        raise AssertionError(f"native terminal did not show {needle!r}")
                    readable, _, _ = select.select([master], [], [], 0.1)
                    if readable:
                        try:
                            data = os.read(master, 65536)
                        except OSError:
                            raise AssertionError("terminal closed before expected manual-market state") from None
                        if not data:
                            raise AssertionError("terminal EOF before expected manual-market state")
                        transcript += data
                return transcript

            def send(data):
                os.write(master, data)

            def open_market():
                nonlocal market_opened
                send((b"" if market_opened else b"\x1b[C" * 3) + b"\t\r")
                until(b"Manual/offline market", True)
                market_opened = True  # parent settings intentionally retains its last selected group

            try:
                work(send, until, open_market)
                child.wait(timeout=5)
                assert child.returncode == 0 and b"FORBIDDEN_DEVICE_SETUP" not in transcript
                checks += 1
            finally:
                if child.poll() is None:
                    child.kill()
                    child.wait(timeout=5)
                os.close(master)

        def open_refresh(send, until):
            until(b"CanaryMiner / Settings")
            send(b"\x1b[C" * 3 + b"\t" + b"\x1b[B" * 3 + b"\r")
            until(b"CanaryMiner / Market refresh", True)

        retry_state = root / "retry-state"
        retry_config = root / "retry-config.json"
        retry_config.write_text(json.dumps({"schema_version": 1, "state_dir": str(retry_state)}), encoding="utf8")
        retry_file = retry_state / "runtime-preferences.json"
        attempt_key = "public_market_max_attempts"
        defaults = {"schema_version": 1, "work_wait_ms": 0, "history_enabled": True}
        idle = [cli, "settings", "--config", str(retry_config)]

        def set_attempts(send, until, _):
            open_refresh(send, until)
            until(b"Attempts per cycle 3")
            send(b"\t\t")
            for invalid in (b"0", b"6"):
                send(b"\r" + invalid + b"\r")
                until(b"Enter 1 to 5.", True)
                send(b"\x1b")
                until(b"> Attempts per cycle 3", True)
                assert not retry_file.exists()
            send(b"\r1\rv")
            until(b"Attempts per cycle 3 -> 1", True)
            send(b"\x1b")
            until(b"> Attempts per cycle 1", True)
            send(b"\x1b")
            until(b"Unsaved runtime defaults", True)
            send(b"d")
            until(b"CanaryMiner / Settings", True)
            assert not retry_file.exists()
            send(b"\r")
            until(b"Attempts per cycle 3", True)
            send(b"\t\t\r5\rv")
            until(b"Attempts per cycle 3 -> 5", True)
            until(b"Applies to the next explicit mining session.")
            assert not retry_file.exists()
            send(b"\r")
            until(b"Refresh saved.", True)
            assert json.loads(retry_file.read_text()) == {**defaults, attempt_key: 5}
            send(b"q")

        def restore_default(send, until, _):
            open_refresh(send, until)
            until(b"Attempts per cycle 5")
            send(b"\t\t\r3\rv")
            until(b"Attempts per cycle 5 -> 3", True)
            assert json.loads(retry_file.read_text()) == {**defaults, attempt_key: 5}
            send(b"\r")
            until(b"Refresh saved.", True)
            assert json.loads(retry_file.read_text()) == defaults
            send(b"q")

        if sys.argv[2] != "--readiness-only":
            session(idle, set_attempts)
            session(idle, restore_default)
            assert not (retry_state / "ui-preferences.json").exists()
            assert not (retry_state / "fixture-worker-starts.txt").exists()
        if sys.argv[2] == "--retry-only":
            print("Installed Market refresh: range refusals, discarded review, confirmed 3 -> 5, fresh process read 5, restored default")
            return

        version = subprocess.run([cli, "--version"], check=True, capture_output=True, timeout=5).stdout
        build_status = b"HTTPS build on" if b"public-https=opt-in" in version else b"HTTPS build off"
        redirected = subprocess.run([cli, "settings", "--no-market", "--config", str(config)], capture_output=True, timeout=5)
        assert redirected.returncode == 2 and not file.exists()
        checks += 1

        def readiness(send, until, _):
            nonlocal checks
            until(b"CanaryMiner / Settings")
            send(b"\x1b[C" * 3 + b"\t\x1b[B\r")
            gate = until(b"CLI: --no-market", True)
            assert b"Gate PEARL_USDT" in gate and b"Ticker uses receipt time." in gate and build_status in gate
            for pair, role in (
                (b"Kraken USDTUSD", b"Latest USD FX"),
                (b"MEXC PEARLUSDT", b"1h Pearl closes"),
                (b"Coinbase USDT-USD", b"1h USD FX closes"),
                (b"Kraken USDTUSD", b"1h USD FX fallback"),
                (b"Pearl Blockbook", b"Next block subsidy"),
            ):
                send(b"\t")
                assert pair in until(role, True)
                checks += 1
            send(b"\x1b[Z")
            assert b"Kraken USDTUSD" in until(b"1h USD FX fallback", True)
            assert not any(path.exists() for path in (file, ui_file, runtime_file, count))
            checks += 3
            send(b"q")

        session([cli, "settings", "--no-market", "--config", str(config)], readiness)
        if sys.argv[2] == "--readiness-only":
            print(f"Installed public feed readiness: {checks} checks; six roles, CLI suppression, no preference writes")
            return
        supervisor = str(Path(sys.argv[2]).resolve(strict=True))

        def frozen_attempts(send, until, _):
            until(b"all local 2")
            send(b"s")
            open_refresh(send, until)
            until(b"Session attempts per cycle 3")
            until(b"--no-market")
            send(b"\t\t\r1\rv")
            until(b"Attempts per cycle 3 -> 1", True)
            send(b"\r")
            until(b"Refresh saved.", True)
            until(b"Session attempts per cycle 3")
            assert json.loads(retry_file.read_text()) == {**defaults, attempt_key: 1}
            assert (retry_state / "fixture-worker-starts.txt").read_text().splitlines() == ["start"]
            send(b"q")

        def next_attempts(send, until, _):
            until(b"all local 4")
            send(b"s")
            open_refresh(send, until)
            until(b"Session attempts per cycle 1")
            until(b"--no-market")
            send(b"q")

        suppressed = [supervisor, "--manual-no-market-session-test", str(retry_state)]
        session(suppressed, frozen_attempts)
        session(suppressed, next_attempts)

        def setup(send, until, _):
            nonlocal checks
            until(b"CanaryMiner / Settings")
            # Keep a separate unsaved UI draft while reviewing/saving the offline file.
            send(b"\t " + b"\x1b[C" * 3 + b"\r")
            until(b"Manual/offline market", True)
            send(b" \t\rq\r")
            until(b"positive decimal", True)
            send(b"\x1b")
            until(b"> PRL price (USDT/PRL)", True)  # wait for resolved lone-Esc/browse, not the shared editor heading
            send(b"\r2.5000\r\tn\t \t\r0.8\r\tn\t\r60\r")
            until(b"Validity seconds: 60", True)
            send(b"v")
            until(b"Review manual-market-preferences.json", True)
            assert not file.exists() and not ui_file.exists() and not runtime_file.exists()
            send(b"\r")
            until(b"Saved.", True)
            saved = json.loads(file.read_text())
            assert saved["enabled"] and saved["fx_enabled"] and saved["prl_usdt"] == "2.5" and saved["usdt_usd"] == "0.8"
            assert 0 < saved["prl_as_of_utc"] <= saved["confirmed_utc"] <= int(time.time())
            assert saved["fx_as_of_utc"] > 0 and saved["validity_seconds"] == 60
            assert not count.exists() and not ui_file.exists() and not runtime_file.exists()
            checks += 4
            send(b"\x1b")
            until(b"CanaryMiner / Settings", True)
            send(b"\x1b")
            until(b"Unsaved changes", True)
            send(b"d")

        session([cli, "settings", "--config", str(config)], setup)
        original = json.loads(file.read_text())

        def live(send, until, open_market):
            nonlocal checks
            until(b"MANUAL/OFFLINE PRICE REFERENCES")
            displayed = until(b"2.00000000 USD/PRL")
            until(b"all local 2")  # child has started and its synthetic stats/history observation is ready
            assert b"1h equal-time mean: N/A" in until(b"1h equal-time mean: N/A")
            assert b"PRODUCTION AND REFERENCE VALUATION" not in displayed and b"Estimated net" not in displayed
            starts_before = count.read_text().splitlines()
            assert starts_before == ["start"]
            send(b"s")
            until(b"CanaryMiner / Settings", True)
            open_market()
            # Save a changed validity without touching either reference timestamp.
            send(b"\t" * 6 + b"\r120\rv\r")
            until(b"Saved.", True)
            saved = json.loads(file.read_text())
            assert saved["validity_seconds"] == 120
            assert saved["prl_as_of_utc"] == original["prl_as_of_utc"] and saved["fx_as_of_utc"] == original["fx_as_of_utc"]
            send(b"\x1b")
            until(b"CanaryMiner / Settings", True)
            send(b"\x1b")
            until(b"MANUAL/OFFLINE PRICE REFERENCES", True)
            assert count.read_text().splitlines() == starts_before
            checks += 5
            # Turn the reference display off live, not mining or history collection.
            send(b"s")
            until(b"CanaryMiner / Settings", True)
            open_market()
            send(b" v\r")
            until(b"Saved.", True)
            send(b"\x1b")
            until(b"CanaryMiner / Settings", True)
            send(b"\x1b")
            main = until(b"[S]", True)
            assert b"MANUAL/OFFLINE" not in main and not json.loads(file.read_text())["enabled"]
            assert count.read_text().splitlines() == starts_before
            checks += 2
            send(b"q")

        session([supervisor, "--dashboard-session-test", str(state)], live)
        # A persisted enabled source is suppressed by the one-session CLI override, not rewritten.
        saved = json.loads(file.read_text())
        saved["enabled"] = True
        saved["prl_as_of_utc"] = saved["fx_as_of_utc"] = saved["confirmed_utc"] = int(time.time())
        file.write_text(json.dumps(saved), encoding="utf8")

        def overridden(send, until, open_market):
            nonlocal checks
            main = until(b"[S]")
            assert b"MANUAL/OFFLINE" not in main
            send(b"s")
            until(b"CanaryMiner / Settings", True)
            open_market()
            until(b"--no-market", True)
            send(b"v\r")
            until(b"Saved; --no-market", True)
            assert json.loads(file.read_text())["enabled"]
            checks += 2
            send(b"q")

        session([supervisor, "--manual-no-market-session-test", str(state)], overridden)
        assert not ui_file.exists() and not runtime_file.exists()
        assert len(count.read_text().splitlines()) == 2
        assert not list(state.glob("*credit*"))
        checks += 3
    print(f"manual-market PTY: {checks} checks; idle/save/restart-free live display/CLI override passed")


if __name__ == "__main__":
    main()
