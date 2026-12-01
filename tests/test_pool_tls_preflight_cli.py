"""The standalone TLS check uses a fixed sibling and never enters normal miner setup."""
import ctypes
import json
import os
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import sys
import tempfile


def main(cli, mode, fixture, preferences, native=None):
    available = mode == 'on'
    assert available == (native is not None)
    suffix = '.exe' if os.name == 'nt' else ''
    worker_name = 'canary_pool_tls_stream_worker' + suffix
    with tempfile.TemporaryDirectory(prefix='canary-tls-preflight-') as directory:
        root = Path(directory)
        bundle = root / 'Miner 安装'
        bundle.mkdir()
        cli_path = bundle / ('canary-miner' + suffix)
        shutil.copy2(cli, cli_path)
        foreign_worker = root / worker_name
        shutil.copy2(fixture, foreign_worker)
        bundled_worker = bundle / worker_name

        # Ordinary startup reads preferences under state/ by default.
        state = root / 'state'
        state.mkdir()
        inputs = (root / 'config.json', state / 'pool-security-preferences.json',
                  state / 'runtime-preferences.json')
        for path in inputs:
            path.write_bytes(b'private malformed fixture')
        env = {**os.environ, 'PATH': str(root) + os.pathsep + os.environ.get('PATH', '')}

        def run(*args, code, message=b'', public_success=False):
            result = subprocess.run([cli_path, 'pool-tls-check', *args], cwd=root, env=env,
                                    capture_output=True, timeout=16)
            output = result.stdout if code == 0 else result.stderr
            assert result.returncode == code and message in output, result
            assert bool(result.stdout) == (code == 0), result
            assert (b'certificate and hostname verified' in result.stdout) == public_success
            assert not any(secret in output for secret in (b'private malformed', b'not-a-password',
                           b'echo.test', b'FORBIDDEN_DEVICE_SETUP', b'kryptex.network')), result
            return result

        def run_json(*args, code, status, reason):
            result = subprocess.run([cli_path, 'pool-tls-check', *args, '--json'], cwd=root, env=env,
                                    capture_output=True, timeout=16)
            assert result.returncode == code, result
            assert len(result.stdout.splitlines()) == 1, result
            assert json.loads(result.stdout) == dict(schema='canaryminer-pool-tls-check-v1',
                                                     status=status, reason=reason), result
            assert not any(secret in result.stdout + result.stderr for secret in
                           (b'private malformed', b'not-a-password', b'echo.test', b'kryptex.network',
                            b'FORBIDDEN_DEVICE_SETUP', b'private migration')), result
            return result

        def failed_output(spec, code, sink):
            result = subprocess.run([cli_path, 'pool-tls-check', '--pool', spec, '--json'],
                                    cwd=root, env=env, stdout=sink, stderr=subprocess.PIPE, timeout=16)
            assert result.returncode == code and b'could not write JSON result' in result.stderr, result

        help_result = run('--help', code=0, message=b'--pool stratum+ssl://')
        assert b'--pool kryptex-hk-tls' in help_result.stdout
        assert b'--config FILE [--json]' in help_result.stdout
        assert b'--config FILE --donation [--json]' in help_result.stdout
        for options in ([], ['--pool'], ['--help', '--pool', 'stratum+ssl://echo.test:443'],
                        ['--config'], ['--config', ''], ['--confi\uff47', str(inputs[0])],
                        ['--config', str(inputs[0]), '--pool', 'kryptex-tls'],
                        ['--donation'],
                        ['--pool', 'kryptex-hk-tls', '--donation'],
                        ['--config', str(inputs[0]), '--donation=true'],
                        ['--config', str(inputs[0]), '--donatio\uff4e'],
                        ['--config', str(inputs[0]), '--donation', '--donation'],
                        ['--config', str(inputs[0]), '--json', '--donation'],
                        ['--donation', '--config', str(inputs[0])],
                        ['--pool', 'stratum+tcp://echo.test:443'], ['--pool', 'kryptex'],
                        ['--pool', 'kryptex-hk'], ['--poo\uff4c', 'kryptex-hk-tls'],
                        ['--pool', 'herominers'], ['--pool', 'f2pool'], ['--pool', 'KRYPTEX-HK-TLS'],
                        ['--pool', 'kryptex-hk-tl\uff53'], ['--pool', 'unknown-tls'],
                        ['--pool', 'kryptex-hk-tls:8048'], ['--pool', 'kryptex-hk-tls', '--pool', 'kryptex-tls'],
                        ['--pool', 'stratum+ssl://127.0.0.1:443'],
                        ['--pool', 'stratum+ssl://0X7f.0.0.1:443'],
                        ['--pool', 'stratum+ssl://0x7f000001:443'],
                        ['--pool', 'stratum+ssl://[::1]:443'], ['--pool', 'stratum+ssl://echo.test:0443'],
                        ['--pool', 'stratum+ssl://echo.test:443/path'],
                        ['--pool', 'stratum+ssl://not-a-password@echo.test:443'],
                        ['--pool', 'stratum+ssl://echo.test:443', '--no-donation'],
                        ['--pool', 'stratum+ssl://echo.test:443', '--config', str(inputs[0])],
                        ['--pool', 'stratum+ssl://echo.test:443', '--wallet', 'not-a-password'],
                        ['--json', '--pool', 'kryptex-hk-tls'],
                        ['--pool', 'kryptex-hk-tls', '--json', '--json'],
                        ['--pool', 'kryptex-hk-tls', '--jso\uff4e'],
                        ['--poo\uff4c', 'kryptex-hk-tls', '--json'],
                        ['--confi\uff47', str(inputs[0]), '--json']):
            run(*options, code=2, message=b'pool-tls-check --help')
        for option, value in (('--pool', 'kryptex-hk-tls'), ('--config', str(inputs[0]))):
            spoofed = subprocess.run([cli_path, 'pool-tls-chec\uff4b', option, value, '--json'],
                                     cwd=root, env=env, capture_output=True, timeout=16)
            assert spoofed.returncode == 2 and spoofed.stderr and not spoofed.stdout, spoofed

        url = 'stratum+ssl://echo.test:443'
        run_json('--pool', 'stratum+ssl://not-a-password@echo.test:443',
                 code=2, status='invalid', reason='invalid_endpoint')
        full_device = Path('/dev/full')
        if os.name == 'posix' and full_device.is_char_device():
            with full_device.open('wb') as sink:
                failed_output('stratum+tcp://echo.test:443', 2, sink)
        if not available:
            shutil.copy2(foreign_worker, bundled_worker)
            run('--pool', url, code=3, message=b'runtime is unavailable')
            run('--pool', 'kryptex-hk-tls', code=3, message=b'runtime is unavailable')
            run('--pool', 'herominers-tls', code=3, message=b'runtime is unavailable')
            run('--pool', 'herominers-hk-tls', code=3, message=b'runtime is unavailable')
            run('--config', str(inputs[0]), code=3, message=b'runtime is unavailable')
            run_json('--pool', url, code=3, status='failed', reason='runtime_unavailable')
            run_json('--config', str(inputs[0]), code=3, status='failed', reason='runtime_unavailable')
            run_json('--config', str(inputs[0]), '--donation', code=3, status='failed', reason='runtime_unavailable')
            return

        # There is a genuine fixture in both the working directory and PATH.
        run('--pool', url, code=3, message=b'transport')
        shutil.copy2(foreign_worker, bundled_worker)
        run('--pool', 'stratum+ssl://ECHO.test:443', code=0, message=b'Connection closed.', public_success=True)
        run_json('--pool', url, code=0, status='verified', reason='none')
        if os.name == 'posix':
            if full_device.is_char_device():
                with full_device.open('wb') as sink:
                    failed_output(url, 1, sink)
            reader, writer = os.pipe()
            os.close(reader)
            try:
                failed_output(url, 1, writer)
            finally:
                os.close(writer)
        targets = (
            ('kryptex-tls', 'prl-us.kryptex.network', 8048),
            ('kryptex-hk-tls', 'prl-hk.kryptex.network', 8048),
            ('kryptex-global-tls', 'prl.kryptex.network', 8048),
            ('kryptex-eu-tls', 'prl-eu.kryptex.network', 8048),
            ('kryptex-br-tls', 'prl-br.kryptex.network', 8048),
            ('kryptex-sg-tls', 'prl-sg.kryptex.network', 8048),
            ('kryptex-ru-tls', 'prl-ru.kryptex.network', 8048),
            ('kryptex-ae-tls', 'prl-ae.kryptex.network', 8048),
            ('herominers-tls', 'us2.pearl.herominers.com', 1200),
            ('herominers-de-tls', 'de.pearl.herominers.com', 1200),
            ('herominers-fr-tls', 'fr.pearl.herominers.com', 1200),
            ('herominers-fi-tls', 'fi.pearl.herominers.com', 1200),
            ('herominers-ru-tls', 'ru.pearl.herominers.com', 1200),
            ('herominers-us-west-tls', 'us.pearl.herominers.com', 1200),
            ('herominers-us-south-tls', 'us3.pearl.herominers.com', 1200),
            ('herominers-br-tls', 'br.pearl.herominers.com', 1200),
            ('herominers-hk-tls', 'hk.pearl.herominers.com', 1200),
            ('herominers-jp-tls', 'jp.pearl.herominers.com', 1200),
            ('herominers-sg-tls', 'sg.pearl.herominers.com', 1200),
        )
        marker = bundle / 'preflight-target'
        for alias, host, port in targets:
            marker.write_bytes(b'')
            run('--pool', alias, code=0, message=b'Connection closed.', public_success=True)
            assert marker.read_text(encoding='ascii') == f'{host} {port} tls\n'
        marker.write_bytes(b'')
        run('--pool', 'kryptex-hk-tl\uff53', code=2, message=b'pool-tls-check --help')
        assert not marker.read_bytes()

        preferences_worker = bundle / ('canary_preferences_worker' + suffix)
        shutil.copy2(preferences, preferences_worker)
        supplied_config = root / 'private migration \U0001F9EA.json'
        supplied_state = root / 'test state'
        supplied_state.mkdir()
        saved = supplied_state / 'pool-security-preferences.json'
        document = dict(schema_version=1, donation=False, state_dir=supplied_state.name,
                        pools=['PRL-HK.KRYPTEX.NETWORK:7048'])
        tls = 'stratum+ssl://prl-hk.kryptex.network:8048'
        tcp = 'stratum+tcp://prl-hk.kryptex.network:7048'

        def configuration(**changes):
            supplied_config.write_text(json.dumps(dict(document, **changes)), encoding='ascii')

        def declaration(mode, tls_url=tls, fallback='', consent=False):
            saved.write_text(json.dumps(dict(schema_version=1, user_pools=[
                dict(mode=mode, tls_url=tls_url, plaintext_url=fallback, plaintext_consent=consent)],
                donation=dict(mode='unchanged', tls_url='', plaintext_url='', plaintext_consent=False))),
                encoding='ascii')

        def from_config(code, message, target=None, donation_args=()):
            marker.write_bytes(b'')
            before = {path: path.read_bytes() for path in (supplied_config, saved) if path.exists()}
            result = run('--config', str(supplied_config), *donation_args,
                         code=code, message=message, public_success=code == 0)
            assert supplied_config.name.encode('utf8') not in result.stdout + result.stderr
            assert {path: path.read_bytes() for path in (supplied_config, saved) if path.exists()} == before
            assert marker.read_text(encoding='ascii') == (target or '')
            assert set(supplied_state.iterdir()) == ({saved} if saved.exists() else set())

        configuration()
        from_config(3, b'donation is disabled', donation_args=('--donation',))
        run_json('--config', str(supplied_config), '--donation', code=3, status='failed', reason='donation_disabled')
        assert not marker.read_bytes()
        from_config(3, b'without a plaintext fallback')
        run_json('--config', str(supplied_config), code=3, status='failed', reason='strict_tls_required')
        assert not marker.read_bytes()
        declaration('strict_tls')
        from_config(0, b'Connection closed.', 'prl-hk.kryptex.network 8048 tls\n')
        before = supplied_config.read_bytes(), saved.read_bytes()
        marker.write_bytes(b'')
        run_json('--config', str(supplied_config), code=0, status='verified', reason='none')
        assert marker.read_bytes() == b'prl-hk.kryptex.network 8048 tls\n'
        assert (supplied_config.read_bytes(), saved.read_bytes()) == before
        configuration(pools=['kryptex-hk-tls'])
        from_config(0, b'Connection closed.', 'prl-hk.kryptex.network 8048 tls\n')
        declaration('strict_tls', 'stratum+ssl://prl-hk.kryptex.network:9948')
        from_config(3, b'endpoints conflict')
        configuration()
        declaration('strict_tls', 'stratum+ssl://prl-us.kryptex.network:8048')
        from_config(3, b'match the first pool DNS host')
        run_json('--config', str(supplied_config), code=3, status='failed', reason='policy')
        assert not marker.read_bytes()
        declaration('prefer_tls', tls, tcp, True)
        from_config(3, b'without a plaintext fallback')
        configuration(pools=['kryptex-hk-tls'])
        from_config(0, b'Connection closed.', 'prl-hk.kryptex.network 8048 tls\n')
        configuration(donation=True)
        from_config(3, b'donation:false')
        from_config(3, b'no qualified donation TLS peer', donation_args=('--donation',))
        run_json('--config', str(supplied_config), '--donation', code=3, status='failed', reason='donation_unqualified')
        assert not marker.read_bytes()
        saved_document = json.loads(saved.read_bytes())
        saved_document['donation'] = dict(mode='strict_tls', tls_url='stratum+ssl://echo.test:443',
                                           plaintext_url='', plaintext_consent=False)
        saved.write_text(json.dumps(saved_document), encoding='ascii')
        from_config(3, b'no qualified donation TLS peer', donation_args=('--donation',))
        saved_document['donation'] = dict(mode='unchanged', tls_url='', plaintext_url='', plaintext_consent=False)
        saved.write_text(json.dumps(saved_document), encoding='ascii')
        ordinary = subprocess.run([cli_path, 'run', '--config', str(supplied_config)],
                                  cwd=root, env=env, capture_output=True, timeout=16)
        assert ordinary.returncode == 3 and b'donation:false' in ordinary.stderr, ordinary
        assert not ordinary.stdout and b'FORBIDDEN_DEVICE_SETUP' not in ordinary.stderr
        assert not marker.read_bytes()
        saved.write_bytes(b'private malformed fixture')
        configuration()
        from_config(3, b'pool security declarations unavailable')
        run_json('--config', str(supplied_config), code=3, status='failed', reason='preferences_unavailable')
        run_json('--config', str(supplied_config), '--donation', code=3, status='failed', reason='preferences_unavailable')
        assert not marker.read_bytes()
        supplied_config.write_bytes(b'private malformed fixture')
        from_config(3, b'config unavailable or invalid')
        run_json('--config', str(supplied_config), code=3, status='failed', reason='invalid_config')
        run_json('--config', str(supplied_config), '--donation', code=3, status='failed', reason='invalid_config')
        assert not marker.read_bytes()

        saved.unlink()
        supplied_config.unlink()
        supplied_state.rmdir()
        marker.unlink()
        for host, reason in (('dns-fail.test', b'dns'), ('connect-fail.test', b'connect'),
                             ('verify-fail.test', b'verification'), ('wrong-mode.test', b'protocol')):
            run('--pool', f'stratum+ssl://{host}:443', code=3, message=b'pool-tls-check: ' + reason)
            run_json('--pool', f'stratum+ssl://{host}:443', code=3, status='failed', reason=reason.decode('ascii'))

        shutil.copy2(native, bundled_worker)
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as closed:
            closed.bind(('127.0.0.1', 0))
            port = closed.getsockname()[1]
            run('--pool', f'stratum+ssl://localhost:{port}', code=3, message=b'pool-tls-check: connect')

        for json_mode in (False, True):
            with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
                listener.bind(('127.0.0.1', 0))
                listener.listen(1)
                listener.settimeout(5)
                port = listener.getsockname()[1]
                can_signal = os.name != 'nt' or ctypes.windll.kernel32.GetConsoleCP() != 0
                flags = subprocess.CREATE_NEW_PROCESS_GROUP if os.name == 'nt' and can_signal else 0
                args = [cli_path, 'pool-tls-check', '--pool', f'stratum+ssl://localhost:{port}']
                if json_mode:
                    args.append('--json')
                with subprocess.Popen(args, cwd=root, env=env, creationflags=flags, stdout=subprocess.PIPE,
                                      stderr=subprocess.PIPE) as process:
                    try:
                        peer, _ = listener.accept()
                        with peer:
                            peer.settimeout(4)
                            with peer.makefile('rb') as wire:
                                header = wire.read(5)
                                assert len(header) == 5 and header[:2] == b'\x16\x03', header
                                size = int.from_bytes(header[3:], 'big')
                                assert 0 < size <= 16384 and len(wire.read(size)) == size
                            if can_signal:
                                process.send_signal(signal.CTRL_BREAK_EVENT if os.name == 'nt' else signal.SIGINT)
                            else:
                                peer.sendall(b'HTTP/1.0 400 Bad Request\r\n\r\n')
                            stdout, stderr = process.communicate(timeout=6)
                            if json_mode:
                                assert len(stdout.splitlines()) == 1, (stdout, stderr)
                                parsed = json.loads(stdout)
                                assert set(parsed) == {'schema', 'status', 'reason'}, parsed
                                assert parsed['schema'] == 'canaryminer-pool-tls-check-v1', parsed
                                assert parsed['status'] == ('cancelled' if can_signal else 'failed'), parsed
                                if can_signal:
                                    assert parsed['reason'] == 'cancelled', parsed
                                else:
                                    assert parsed['reason'] != 'none', parsed
                            else:
                                assert not stdout, stdout
                            if can_signal:
                                assert process.returncode == 130, (stdout, stderr)
                                if not json_mode:
                                    assert b'pool-tls-check: cancelled' in stderr, stderr
                                try:
                                    assert peer.recv(1) == b'', 'the installed worker must close its socket on cancel'
                                except ConnectionResetError:
                                    pass  # Abortive socket shutdown also proves the worker lost the connection.
                            else:
                                assert process.returncode == 3, (stdout, stderr)
                                if not json_mode:
                                    assert b'pool-tls-check:' in stderr, stderr
                    finally:
                        if process.poll() is None:
                            process.kill()
                            process.wait(timeout=5)
                listener.settimeout(0.1)
                try:
                    unexpected, _ = listener.accept()
                except socket.timeout:
                    pass
                else:
                    unexpected.close()
                    raise AssertionError('the check opened a second connection')

        assert set(root.rglob('*')) == {bundle, state, cli_path, foreign_worker, bundled_worker,
                                       preferences_worker, *inputs}
        for path in inputs:
            assert path.read_bytes() == b'private malformed fixture'


if __name__ == '__main__':
    main(*sys.argv[1:])
