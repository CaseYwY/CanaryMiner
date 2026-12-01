"""Open saved meter bills in the native idle and running Dashboard Settings terminals."""
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import select
import struct
import subprocess
import tempfile
import time

from test_meter_bill_archive_cli import END, HOUR, frames, pack
from test_meter_bill_named_cli import SCOPE, interval, plan, register, utc


TITLE = b'Saved meter bill'
ENTER_PATH = b'[Enter] Enter archive path'
HIDDEN = b'Private report hidden'
READY = b'Verified report ready'
REFUSED = b'Could not verify the saved meter bill'
ROW = b'Open saved meter bill'
FRAME_END = b'\x1b[K\x1b[J'
ANSI = re.compile(rb'\x1b\[[0-9;?]*[A-Za-z]')
CUTOFF = END + 2 * HOUR
UTC_CLOCK = {'kind': 'utc', 'fixed_offset_seconds': 0}
REPORT_LINES = (
    f'Review cutoff {CUTOFF} UTC ms'.encode(),
    f'Reviewed interval range [{END-HOUR}, {END}) UTC ms'.encode(),
    b'Imported usage 1.000000 kWh',
    b'Cycle estimate at closing 0.375000 USD',
    f'Reviewed interval range [{END}, {END+2*HOUR}) UTC ms'.encode(),
    b'Imported usage 2.000000 kWh',
    b'Provisional cycle estimate 0.750000 USD',
)
INVOICE_LINES = (
    b'Cycle estimate at closing 102.307440 USD',
    b'Invoice supply charge 102.37 USD',
    b'Calculated at invoice precision 102.31 USD',
    b'Difference (calculated minus invoice) -0.06 USD (mismatch)',
)
SUPPLIER_LINES = (
    b'Imported usage 100.000000 kWh',
    b'Cycle estimate at closing 128.238000 AUD',
    b'Invoice supply charge 128.24 AUD',
    b'Calculated at invoice precision 128.24 AUD',
    b'Difference (calculated minus invoice) 0.00 AUD (match)',
)


def save_bill(cli, directory, name, cutoff, declaration, readings, invoice=None):
    inputs = {'tariff': declaration, 'intervals': readings}
    if invoice is not None:
        inputs['invoice'] = invoice
    args = [cli, 'meter-bill', '--as-of-utc-ms', str(cutoff), '--save-review', name]
    files = []
    for option, document in inputs.items():
        path = directory / f'private {option}.json'
        path.write_text(json.dumps(document), encoding='ascii')
        args.extend(['--' + option, path.name])
        files.append(path)
    saved = subprocess.run(args, cwd=directory, capture_output=True, timeout=10)
    assert saved.returncode == 0 and not saved.stderr, saved.stderr
    for path in files:
        path.unlink()
    return saved.stdout


def make_archives(cli, directory):
    declaration = plan(utc('2024-03-01'), END-HOUR, END, UTC_CLOCK,
                       {'monthly_day': 1, 'clock': UTC_CLOCK}, utc('2024-05-01'))
    declaration['schema_version'] = 2
    declaration['plan']['revisions'][0]['base_rate_per_kwh'] = '0.375'
    output = directory / 'meter.cmr'
    report = save_bill(cli, directory, output.name, CUTOFF, declaration, interval(END-HOUR, CUTOFF))
    assert all(line in report for line in REPORT_LINES)

    archive = output.rename(directory / 'quiet meter bill.cmr')
    original = archive.read_bytes()
    truncated = directory / 'truncated quiet bill.cmr'
    truncated.write_bytes(original[:-1])
    cutoff, (rates, intervals, exact) = frames(original)
    rows = [json.loads(row) for row in exact.splitlines()]
    assert len(rows) == 2 and rows[0][10] is not None

    def encode_rows():
        return b''.join(json.dumps(row, separators=(',', ':')).encode() + b'\n' for row in rows)

    assert encode_rows() == exact
    # A one-unit alteration to the unrounded closing amount is invisible at display precision.
    rows[0][10] = str(int(rows[0][10]) + 1)
    forged = directory / 'rehashed quiet bill.cmr'
    forged.write_bytes(pack(cutoff, [rates, intervals, encode_rows()]))
    for path in (archive, truncated, forged):
        path.chmod(0o400)
    return archive, truncated, forged


def make_compared_archive(cli, directory):
    begin = utc('2024-03-01')
    declaration = plan(begin, begin, END, UTC_CLOCK)
    declaration['schema_version'] = 1
    declaration['plan']['revisions'][0]['base_rate_per_kwh'] = '0.13751'
    invoice = {'schema_version': 1, 'scope': SCOPE, 'currency': 'USD', 'decimal_places': 2,
               'rounding': 'half_even', 'cycles': [
                   {'begin_utc_ms': begin, 'end_utc_ms': END, 'supply_charge': '102.37'}]}
    output = directory / 'compared.cmr'
    report = save_bill(cli, directory, output.name, END, declaration, interval(begin, END), invoice)
    assert all(line in report for line in INVOICE_LINES)
    output.chmod(0o400)
    return output


def make_supplier_archive(cli, root):
    # Momentum Energy, NSW/SA/QLD bill explainer, pp. 1-2 (2023):
    # https://www.momentumenergy.com.au/docs/default-source/default-document-library/bill-explainer-nsw-sa-qld.pdf
    # Both rates include GST. The sample prints 100 kWh and 90 charged days,
    # giving 100 * 0.292380 + 90 * 1.100000 = 128.238 AUD before rounding.
    # Use Queensland civil midnights (+10) for its date-only inclusive period.
    begin = utc('2023-01-19') - 10 * HOUR
    end = utc('2023-04-19') - 10 * HOUR
    clock = {'kind': 'fixed_standard', 'fixed_offset_seconds': 10 * 3600}
    declaration = plan(begin, begin, end, clock)
    # The sample supplies no tariff publication timestamp. Introduce its rates
    # at the fixture's retrospective review cutoff, after the stated due date.
    cutoff = utc('2023-10-04')
    declaration.update(schema_version=1, country='AU', confirmed_utc=cutoff // 1000,
                       source_reference='Momentum Energy public sample bill, 2023, page 2')
    declaration['plan'].update(territory='QLD fixture clock', supplier='Momentum Energy',
                               product='Smile Power Flexi sample', currency='AUD')
    declaration['plan']['revisions'][0].update(
        published_utc_ms=cutoff, base_rate_per_kwh='0.29238', charge_per_civil_day='1.1')
    readings = register([(begin, '0'), (end, '100')])
    # 128.24 is the amount printed on both pages. This non-tie does not
    # identify the supplier's rounding rule. Half-even is a fixture choice.
    invoice = {'schema_version': 1, 'scope': SCOPE, 'currency': 'AUD', 'decimal_places': 2,
               'rounding': 'half_even', 'cycles': [
                   {'begin_utc_ms': begin, 'end_utc_ms': end, 'supply_charge': '128.24'}]}
    archive = root / 'supplier-sample.cmr'
    report = save_bill(cli, root, archive.name, cutoff, declaration, readings, invoice)
    for expected in SUPPLIER_LINES:
        assert expected in report, (expected, report)
    archive.chmod(0o400)
    return archive


def snapshot(directory):
    return {p.relative_to(directory): (p.stat().st_mtime_ns, p.stat().st_mode, p.read_bytes() if p.is_file() else None)
            for p in (directory, *directory.rglob('*'))}


def assert_hidden(screen):
    assert not any(item in screen for item in (b' USD', b' kWh', b'Review cutoff ', b'Reviewed interval range',
                                               b'0.375000', b'0.750000', str(CUTOFF).encode(),
                                               b'102.307440', b'102.37', b'102.31', b'-0.06',
                                               b' AUD', b'128.238', b'128.24')), screen


@contextmanager
def terminal(command, root):
    import fcntl
    import pty
    import termios

    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 48, 120, 0, 0))

    def own_terminal():
        os.setsid()
        fcntl.ioctl(0, termios.TIOCSCTTY, 0)

    try:
        child = subprocess.Popen(command, cwd=root,
                                 stdin=slave, stdout=slave, stderr=slave, preexec_fn=own_terminal)
    finally:
        os.close(slave)
    pending = bytearray()
    private = (os.fsencode(root), b'quiet meter', b'truncated quiet', b'rehashed quiet',
               '账单'.encode(), SCOPE.encode(), b'private tariff', b'private intervals', b'private invoice',
               b'compared.cmr', b'supplier-sample.cmr', b'Momentum Energy', b'Smile Power Flexi sample',
               b'QLD fixture clock', b'FORBIDDEN_DEVICE_SETUP')

    def expect(*labels, private_frames=False):
        deadline = time.monotonic() + 10
        last = b''
        while time.monotonic() < deadline:
            if FRAME_END not in pending:
                if not select.select([master], [], [], max(0, deadline - time.monotonic()))[0]:
                    break
                try:
                    data = os.read(master, 65536)
                except OSError:
                    data = b''
                assert data, f'Settings closed before {labels!r}: {last!r}'
                pending.extend(data)
                continue
            end = pending.index(FRAME_END) + len(FRAME_END)
            last = ANSI.sub(b'', bytes(pending[:end]))
            del pending[:end]
            assert not any(value in last for value in private), 'Private path, input or device setup in terminal'
            if private_frames:
                assert_hidden(last)
            if all(label in last for label in labels):
                return last
        raise AssertionError(f'Settings did not show {labels!r}: {last!r}')

    def send(keys):
        assert os.write(master, keys) == len(keys)

    try:
        yield send, expect
        send(b'q')
        assert child.wait(timeout=5) == 0
    finally:
        if child.poll() is None:
            child.kill()
            child.wait(timeout=5)
        os.close(master)


def open_archive_page(send, expect):
    expect(b'CanaryMiner / Settings')
    send(b'\x1b[C' * 2 + b'\t' + b'\x1b[B' * 5)
    expect(ROW)
    send(b'\r')
    expect(TITLE, ENTER_PATH)


def check_entry(cli, root, config, archive, truncated, forged, compared, supplier):
    with terminal([cli, 'settings', '--config', config], root) as (send, expect):
        open_archive_page(send, expect)

        def edit(key):
            send(key)
            expect(b'Archive path', b'Path hidden (0 characters)', private_frames=True)

        def submit(path):
            send(os.fsencode(path) + b'\r')

        edit(b'\r')
        send(os.fsencode(archive))
        expect(f'Path hidden ({len(os.fsencode(archive))} characters)'.encode(), private_frames=True)
        send(b'\x1b')
        expect(TITLE, ENTER_PATH, private_frames=True)
        edit(b'\r')
        submit(archive)
        expect(READY, HIDDEN, private_frames=True)
        send(b'i')
        expect(*REPORT_LINES)
        send(b'i')
        assert_hidden(expect(READY, HIDDEN))

        send(b'\x1b')
        expect(b'CanaryMiner / Settings', ROW, private_frames=True)
        send(b'\r')
        expect(TITLE, ENTER_PATH, private_frames=True)
        edit(b'\r')
        submit(archive)
        expect(READY, HIDDEN, private_frames=True)
        for invalid in (truncated, forged):
            edit(b'o')
            submit(invalid)
            expect(REFUSED, private_frames=True)
            send(b'i')
            expect(REFUSED, private_frames=True)
        for path, lines in ((compared, INVOICE_LINES), (supplier, SUPPLIER_LINES)):
            edit(b'o')
            submit(path)
            expect(READY, HIDDEN, private_frames=True)
            send(b'i')
            expect(*lines)
            send(b'i')
            assert_hidden(expect(READY, HIDDEN))


def check_preselected(cli, root, config, archive):
    archive = archive.rename(root / '季度账单 q.cmr')
    before = snapshot(root)
    for verify in (False, True):
        with terminal([cli, 'settings', '--meter-review', archive, '--config', config], root) as (send, expect):
            expect(TITLE, b'Selected archive path is hidden', b'[Enter] Verify selected archive',
                   private_frames=True)
            if verify:
                send(b'\r')
                expect(READY, HIDDEN, private_frames=True)
                send(b'i')
                expect(*REPORT_LINES)
            send(b'\x1b')
            assert_hidden(expect(b'CanaryMiner / Settings', ROW))
        assert snapshot(root) == before


def check_dashboard(cli, fixture, root, state, archive, forged):
    (state / 'runtime-preferences.json').write_text(json.dumps(
        {'schema_version': 1, 'work_wait_ms': 0, 'history_enabled': False}), encoding='ascii')
    command = [fixture, '--meter-archive-session-test', state, cli]
    with terminal(command, root) as (send, expect):
        expect(b'GPU 0: worker started', b'Donation', b'999')  # The fixture publishes 999 donation shares.
        assert (state / 'fixture-worker-starts.txt').read_text().splitlines() == ['start']
        before = snapshot(root)
        send(b's')
        open_archive_page(send, expect)
        for key, path, result in ((b'\r', archive, READY), (b'o', forged, REFUSED)):
            send(key)
            expect(b'Path hidden (0 characters)')
            send(os.fsencode(path) + b'\r')
            # No further key may be needed to publish either verification result.
            screen = expect(result, private_frames=True)
            if result == READY:
                assert HIDDEN in screen
                send(b'i')
                expect(*REPORT_LINES)
                send(b'i')
                assert_hidden(expect(READY, HIDDEN))
        send(b'\x1b')
        expect(b'CanaryMiner / Settings', ROW)
        send(b'\x1b')
        expect(b'[M] Main', b'GPU 0: worker started')
    assert snapshot(root) == before


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cli', type=Path, help='built or installed CLI, with its ordinary sibling helpers')
    parser.add_argument('--host-options', action='store_true', help='check invalid arguments on the CPU test host')
    parser.add_argument('--dashboard-fixture', type=Path, help='run only the CPU supervisor Dashboard case')
    args = parser.parse_args()
    cli = args.cli.resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix='canary-archive-pty-') as name:
        root = Path(name)
        state = root / 'state'
        state.mkdir()
        archive, truncated, forged = make_archives(cli, root)
        if args.dashboard_fixture:
            check_dashboard(cli, args.dashboard_fixture.resolve(strict=True), root, state, archive, forged)
            print('saved meter bill Dashboard PTY passed: ready and refusal without another key, '
                  'two-cycle amounts revealed, running Dashboard restored, files preserved')
            return
        config = root / 'config.json'
        config.write_text(json.dumps({'schema_version': 1, 'state_dir': str(state)}), encoding='ascii')
        compared = make_compared_archive(cli, root)
        supplier = make_supplier_archive(cli, root)
        before = snapshot(root)
        check_entry(cli, root, config, archive, truncated, forged, compared, supplier)
        assert snapshot(root) == before
        if args.host_options:
            for bad in (['settings', '--meter-review'],
                        ['settings', '--meter-review', '--no-energy'],
                        ['settings', '--meter-review', '--help'],
                        ['settings', '--meter-review', archive, '--meter-review', archive],
                        ['settings', '--meter-review', archive, '--intervals', archive],
                        ['status', '--meter-review', archive]):
                result = subprocess.run([cli, *bad], cwd=root, capture_output=True, timeout=10)
                assert result.returncode == 2 and result.stderr and not result.stdout
                forbidden = (archive.name.encode(), b'FORBIDDEN_DEVICE_SETUP', b'interactive terminal')
                assert not any(value in result.stderr for value in forbidden), result.stderr
            assert snapshot(root) == before
        check_preselected(cli, root, config, archive)
    print('saved meter bill Settings PTY passed: masked entry, exact two-cycle report, invoice difference, '
          'Momentum Energy public sample matched at 128.24 AUD, '
          'Unicode preselection, cancel/reopen, corruption and rehashed amount refused, files preserved')


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('assertions require non-optimized Python')
    main()
