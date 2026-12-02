"""Actual idle CLI + inherited helper holds/commits, synthetic owned files only; no mining or device setup."""
import json
import os
from pathlib import Path
import select
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time


def main():
    if os.name != 'posix':
        raise SystemExit('POSIX PTY only; Windows checks the native bridge and compiled idle consumers')
    import fcntl
    import pty
    import termios
    cli, held_read, held_write, lost_ack, ordinary = [Path(p).resolve() for p in sys.argv[1:6]]
    cases = (('read-q', held_read), ('read-signal', held_read), ('write-q', held_write),
             ('lost-ack', lost_ack), ('missing-helper', None), ('malformed-ui', ordinary),
             ('market-refresh', ordinary), ('market-refresh-legacy', ordinary), ('economic-timing', ordinary), ('market-dns', ordinary),
             ('public-reward', ordinary))
    for name, helper in cases:
        with tempfile.TemporaryDirectory(prefix='canary-preferences-idle-') as directory:
            root = Path(directory)
            binary = root / 'idle-cli'
            shutil.copy2(cli, binary)
            if helper:
                shutil.copy2(helper, root / 'canary_preferences_worker')
            state = root / 'state'
            state.mkdir()
            config = root / 'config.json'
            original_config = json.dumps({'schema_version': 1, 'state_dir': str(state)})
            config.write_text(original_config)
            target = state / 'ui-preferences.json'
            invalid = '{"schema_version":99,"private":"fixture.private-original-must-stay-private"}'
            if name == 'malformed-ui':
                target.write_text(invalid)
            if name == 'market-refresh-legacy':
                runtime = state / 'runtime-preferences.json'
                legacy = dict(schema_version=1, work_wait_ms=7, history_enabled=False, economic_mode_requested=False,
                              public_tickers_requested=True, public_market_cloudflare_doh=True, public_reward_requested=True,
                              public_reward_refresh_seconds=600, public_quote_refresh_seconds=71, public_hour_refresh_seconds=92,
                              public_market_max_attempts=4, economic_market_refresh_seconds=800, economic_market_lookback_minutes=60)
                original_runtime = json.dumps(legacy, indent=1).encode()
                runtime.write_bytes(original_runtime)
                runtime.chmod(0o400)
            if name == 'public-reward':
                runtime = state / 'runtime-preferences.json'
                original_runtime = dict(schema_version=1, work_wait_ms=7, history_enabled=False,
                                        public_market_max_attempts=4, public_quote_refresh_seconds=71,
                                        public_market_max_observation_age_seconds=42)
                runtime.write_text(json.dumps(original_runtime))
            master, slave = pty.openpty()
            fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 30, 100, 0, 0))
            child = subprocess.Popen([str(binary), 'settings', '--config', str(config)], stdin=slave,
                                     stdout=slave, stderr=slave, start_new_session=True)
            os.close(slave)
            transcript = b''

            def wait(predicate):
                nonlocal transcript
                deadline = time.monotonic() + 8
                while not predicate():
                    assert time.monotonic() < deadline, name + ': actual idle preference phase deadline'
                    ready, _, _ = select.select([master], [], [], .03)
                    if ready:
                        try:
                            chunk = os.read(master, 65536)
                        except OSError:
                            assert predicate(), name + ': terminal closed before expected state'
                            break
                        assert chunk, name + ': unexpected terminal EOF'
                        transcript += chunk

            try:
                if name == 'market-refresh':
                    runtime = state / 'runtime-preferences.json'
                    wait(lambda: b'CanaryMiner / Settings' in transcript)
                    transcript = b''
                    os.write(master, b'\x1b[C' * 3 + b'\t' + b'\x1b[B' * 3 + b'\r')
                    wait(lambda: b'CanaryMiner / Market refresh' in transcript)
                    assert b'Latest 60 s' in transcript and b'1h feeds 60 s' in transcript
                    transcript = b''
                    os.write(master, b'\r37\r\t\r180\r\t\t\r17\rv')
                    wait(lambda: b'Latest refresh 60 -> 37 s' in transcript and b'1h refresh 60 -> 180 s' in transcript
                         and b'Maximum observation age 120 -> 17 s' in transcript)
                    assert not runtime.exists()
                    os.write(master, b'\r')
                    wait(lambda: b'Refresh saved.' in transcript)
                    assert json.loads(runtime.read_text()) == dict(schema_version=1, work_wait_ms=0, history_enabled=True,
                        public_quote_refresh_seconds=37, public_hour_refresh_seconds=180, public_market_max_observation_age_seconds=17)
                    transcript = b''
                    os.write(master, b'\x1b')
                    wait(lambda: b'CanaryMiner / Settings' in transcript)
                    transcript = b''
                    os.write(master, b'\r')
                    wait(lambda: b'Latest 37 s' in transcript and b'1h feeds 180 s' in transcript
                         and b'Maximum observation age 17 s' in transcript)
                    os.write(master, b'q')
                    child.wait(timeout=4)
                    assert child.returncode == 0 and not target.exists()
                elif name == 'market-refresh-legacy':
                    wait(lambda: b'CanaryMiner / Settings' in transcript)
                    transcript = b''
                    os.write(master, b'\x1b[C' * 3 + b'\t' + b'\x1b[B' * 3 + b'\r')
                    wait(lambda: b'Maximum observation age 120 s' in transcript)
                    assert b'Latest 71 s' in transcript and b'1h feeds 92 s' in transcript and b'Attempts per cycle 4' in transcript
                    os.write(master, b'q')
                    child.wait(timeout=4)
                    assert child.returncode == 0 and runtime.read_bytes() == original_runtime
                    assert not (state / 'runtime-preferences.json.lock').exists()
                elif name == 'economic-timing':
                    runtime = state / 'runtime-preferences.json'
                    wait(lambda: b'CanaryMiner / Settings' in transcript)
                    transcript = b''
                    os.write(master, b'\x1b[C' * 3 + b'\t' + b'\x1b[B' * 4 + b'\r')
                    wait(lambda: b'CanaryMiner / Economic market timing' in transcript)
                    assert b'Refresh 3600 s' in transcript and b'Lookback 480 min' in transcript
                    transcript = b''
                    os.write(master, b'\r59\r')
                    wait(lambda: b'Enter 60 to 86400 s.' in transcript)
                    assert not runtime.exists()
                    transcript = b''
                    os.write(master, b'\x1b')
                    wait(lambda: b'> Refresh 3600 s' in transcript)
                    transcript = b''
                    os.write(master, b'\r75\r\t\r61\rv')
                    wait(lambda: b'Economic refresh 3600 -> 75 s' in transcript and
                                 b'Economic lookback 480 -> 61 min' in transcript)
                    assert not runtime.exists()
                    os.write(master, b'\r')
                    wait(lambda: b'Timing saved.' in transcript)
                    assert json.loads(runtime.read_text()) == dict(schema_version=1, work_wait_ms=0, history_enabled=True,
                        economic_market_refresh_seconds=75, economic_market_lookback_minutes=61)
                    transcript = b''
                    os.write(master, b'\x1b')
                    wait(lambda: b'CanaryMiner / Settings' in transcript)
                    transcript = b''
                    os.write(master, b'\r')
                    wait(lambda: b'Refresh 75 s' in transcript and b'Lookback 61 min' in transcript)
                    os.write(master, b'q')
                    child.wait(timeout=4)
                    assert child.returncode == 0 and not target.exists()
                elif name == 'market-dns':
                    runtime = state / 'runtime-preferences.json'
                    wait(lambda: b'CanaryMiner / Settings' in transcript)
                    transcript = b''
                    os.write(master, b'\x1b[C' * 3 + b'\t' + b'\x1b[B' * 5 + b'\r')
                    wait(lambda: b'CanaryMiner / Market DNS' in transcript and b'> System DNS' in transcript)
                    transcript = b''
                    os.write(master, b' v')
                    wait(lambda: b'System DNS -> Cloudflare DoH' in transcript)
                    assert not runtime.exists()
                    os.write(master, b'\r')
                    wait(lambda: b'Market DNS saved.' in transcript)
                    assert json.loads(runtime.read_text()) == dict(schema_version=1, work_wait_ms=0, history_enabled=True,
                                                                   public_market_cloudflare_doh=True)
                    transcript = b''
                    os.write(master, b'\x1b')
                    wait(lambda: b'CanaryMiner / Settings' in transcript)
                    transcript = b''
                    os.write(master, b'\r')
                    wait(lambda: b'> Cloudflare DoH' in transcript)
                    transcript = b''
                    os.write(master, b' v')
                    wait(lambda: b'Cloudflare DoH -> System DNS' in transcript)
                    os.write(master, b'\r')
                    wait(lambda: b'Market DNS saved.' in transcript)
                    assert json.loads(runtime.read_text()) == dict(schema_version=1, work_wait_ms=0, history_enabled=True)
                    os.write(master, b'q')
                    child.wait(timeout=4)
                    assert child.returncode == 0 and not target.exists()
                elif name == 'public-reward':
                    wait(lambda: b'CanaryMiner / Settings' in transcript)
                    transcript = b''
                    os.write(master, b'\x1b[C' * 3 + b'\t' + b'\x1b[B' * 6 + b'\r')
                    wait(lambda: b'CanaryMiner / Pearl block subsidy' in transcript and b'Request [off]' in transcript)
                    assert b'Refresh 300 s' in transcript and b'--allow-public-reward' in transcript and b'--no-market' in transcript
                    assert b'Maximum observation age 120 s' in transcript
                    transcript = b''
                    os.write(master, b' \t\r59\r')
                    wait(lambda: b'Enter 60 to 86400 s.' in transcript)
                    transcript = b''
                    os.write(master, b'\x1b')
                    wait(lambda: b'> Refresh 300 s' in transcript)
                    transcript = b''
                    os.write(master, b'\r61\r\t\r410\rv')
                    wait(lambda: b'Request off -> on' in transcript and b'Refresh 300 -> 61 s' in transcript
                         and b'Maximum observation age 120 -> 410 s' in transcript)
                    assert runtime.read_text() == json.dumps(original_runtime)
                    os.write(master, b'\r')
                    wait(lambda: b'Subsidy saved.' in transcript)
                    assert json.loads(runtime.read_text()) == dict(original_runtime, public_reward_requested=True,
                                                                   public_reward_refresh_seconds=61,
                                                                   public_reward_max_observation_age_seconds=410)
                    transcript = b''
                    os.write(master, b'\x1b')
                    wait(lambda: b'CanaryMiner / Settings' in transcript)
                    transcript = b''
                    os.write(master, b'\r')
                    wait(lambda: b'> Request [on]' in transcript and b'Refresh 61 s' in transcript
                         and b'Maximum observation age 410 s' in transcript)
                    os.write(master, b'q')
                    child.wait(timeout=4)
                    assert child.returncode == 0 and not target.exists()
                elif name in ('missing-helper', 'malformed-ui'):
                    wait(lambda: child.poll() is not None)
                    assert child.returncode == 3
                    assert (b'Startup configuration unavailable' if name == 'missing-helper' else b'Idle preference inspection refused') in transcript
                    assert target.read_text() == invalid if name == 'malformed-ui' else not target.exists()
                    assert b'fixture.private-original-must-stay-private' not in transcript
                else:
                    if name.startswith('read-'):
                        marker = state / 'ui-preferences.json.fixture-load-held'
                        wait(lambda: marker.exists() and b'Preferences PENDING' in transcript)
                        assert b'CanaryMiner / Settings' not in transcript and not target.exists()
                    else:
                        wait(lambda: b'CanaryMiner / Settings' in transcript)
                        transcript = b''
                        os.write(master, b'\t v\r')
                        if name == 'write-q':
                            marker = state / 'ui-preferences.json.fixture-save-held'
                            wait(lambda: marker.exists() and b'Preferences PENDING' in transcript)
                            assert not target.exists()
                        else:
                            wait(lambda: b'Preferences UNKNOWN' in transcript)
                            assert target.is_file() and json.loads(target.read_text())['refresh_ms'] == 1000
                            assert b'hide_worker' not in transcript
                        assert b'Saved.' not in transcript
                    began = time.monotonic()
                    if name == 'read-signal':
                        child.send_signal(signal.SIGINT)
                    else:
                        os.write(master, b'q')
                    child.wait(timeout=4)
                    assert child.returncode == 0 and time.monotonic() - began < 3
                    if name != 'lost-ack':
                        assert not target.exists(), name + ': a held read/write must not create a preference'
                assert config.read_text() == original_config
                assert b'FORBIDDEN_DEVICE_SETUP' not in transcript
                assert not (state / 'fixture-worker-starts.txt').exists()
                for other in ('runtime-preferences.json', 'game-preferences.json', 'pool-security-preferences.json',
                              'language-preferences.json', 'manual-market-preferences.json',
                              'electricity-preferences.json', 'tariff-declaration.json'):
                    if name in ('market-refresh', 'market-refresh-legacy', 'economic-timing', 'market-dns', 'public-reward') and other == 'runtime-preferences.json':
                        continue
                    assert not (state / other).exists(), name + ': unrelated preference was written'
            finally:
                if child.poll() is None:
                    child.send_signal(signal.SIGTERM)
                    try:
                        child.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        child.kill()
                        child.wait(timeout=3)
                os.close(master)
    print('preferences_idle_terminal: six idle ownership cases plus market intervals/expiry, read-only v1 migration, DNS, economic timing and block subsidy')


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('assertions require non-optimized Python')
    main()
