"""Open saved meter bills in the native idle and running Dashboard Settings terminals."""
import argparse
from contextlib import contextmanager
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import select
import struct
import subprocess
import tempfile
import time
from typing import NamedTuple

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
PREVIOUS_END = utc('2024-02-01')
CURRENT_END = utc('2024-03-01')
LINK_WARNING = b'The earlier file was not opened or verified.'
LINK_LINES = (
    f'Previous cycle verified: closed at {PREVIOUS_END} UTC ms'.encode(),
    b'Previous closing supply estimate 4.000000 USD',
    b'Cycle estimate at closing 3.125250 USD',
)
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


class CycleFiles(NamedTuple):
    current: Path
    previous: Path
    unrelated: Path
    damaged: Path


def save_successor(cli, directory, current, previous, readings):
    meter = directory / 'private next-register.json'
    meter.write_text(json.dumps(readings), encoding='ascii')
    result = subprocess.run([cli, 'meter-bill', '--next-cycle-review', previous.name,
                             '--intervals', meter.name, '--as-of-utc-ms', str(CURRENT_END),
                             '--save-review', current.name], cwd=directory, capture_output=True, timeout=10)
    assert result.returncode == 0 and not result.stderr, result
    meter.unlink()
    return result.stdout


def make_cycle_files(cli, directory):
    begin = utc('2023-12-01')
    first_end = utc('2024-01-01')
    declaration = plan(begin, begin, first_end, UTC_CLOCK,
                       {'monthly_day': 1, 'clock': UTC_CLOCK}, CURRENT_END)
    declaration['schema_version'] = 13
    declaration['restricted_credit'] = {
        'accrued_import_subtotal': '0',
        'lots': [{'expires_utc_ms': PREVIOUS_END + 1, 'amount': '11'}],
    }
    previous = directory / 'private-first.cmr'
    readings = register([(begin, '1'), (first_end, '10'), (PREVIOUS_END, '14')])
    report = save_bill(cli, directory, previous.name, PREVIOUS_END, declaration, readings)
    assert report.index(b'Cycle estimate at closing 9.000000 USD') < report.index(b'Cycle estimate at closing 4.000000 USD')
    assert report.index(b'Cash due after restricted credit 0.000000 USD') < report.index(b'Cash due after restricted credit 2.000000 USD')
    # A legitimate bill with the same period, consumption and closing amount must still fail the link check.
    unrelated = directory / 'private-alternate.cmr'
    declaration['source_reference'] = 'another local declaration'
    save_bill(cli, directory, unrelated.name, PREVIOUS_END, declaration, readings)
    current = directory / 'private-second.cmr'
    report = save_successor(cli, directory, current, previous,
                            register([(PREVIOUS_END, '14'), (CURRENT_END, '17.12525')]))
    assert LINK_LINES[2] in report, report
    damaged = directory / 'private-damaged.cmr'
    damaged.write_bytes(previous.read_bytes()[:-1])
    files = CycleFiles(current, previous, unrelated, damaged)
    for path in files:
        path.chmod(0o400)
    return files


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
                                               b' AUD', b'128.238', b'128.24', LINK_WARNING,
                                               b'Previous cycle verified', b'Previous closing supply estimate',
                                               str(PREVIOUS_END).encode(), str(CURRENT_END).encode())), screen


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
               b'QLD fixture clock', b'private-first', b'private-second', b'private-alternate', b'private-damaged',
               b'FORBIDDEN_DEVICE_SETUP')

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


def check_worker_frames(cli, root, bills):
    pid = str(os.getpid()).encode('ascii')
    current, previous = os.fsencode(bills.current), os.fsencode(bills.previous)
    single = b'CM-METER-OPEN-1\n' + pid + b'\n'
    paired = b'CM-METER-OPEN-2\n' + pid + b'\n'

    def request(wire):
        response = subprocess.run([cli, '--local-task-v1'], input=wire, cwd=root, capture_output=True, timeout=10)
        assert response.returncode == 0 and not response.stderr, response
        assert os.fsencode(root) not in response.stdout and SCOPE.encode() not in response.stdout
        return response.stdout

    assert LINK_WARNING in request(single + current)
    verified = request(paired + current + b'\n' + previous)
    assert verified.startswith(b'CM-METER-REPORT-1\n') and all(line in verified for line in LINK_LINES)
    # The predecessor spans two settled cycles. Only its last closing belongs to this link.
    assert [line for line in verified.splitlines() if line.startswith(b'Previous closing supply estimate')] == [LINK_LINES[1]]
    assert [line for line in verified.splitlines() if line.startswith(b'Previous cash due')] == [
        b'Previous cash due after restricted credit 2.000000 USD']
    assert b'Previous net electricity cost after export payment' not in verified
    assert LINK_WARNING not in verified
    for malformed in (single + current + b'\n' + previous, paired + current,
                      paired + current + b'\n', paired + current + b'\n' + current,
                      paired + current + b'\n' + previous + b'\nextra',
                      paired + current + b'\n' + b'a' * 4097,
                      paired + current + b'\n' + previous.replace(b'.cmr', b'\0.cmr')):
        assert request(malformed) == b'CM-METER-UNAVAILABLE-1\n'

    with tempfile.TemporaryDirectory(prefix='canary-link-replay-') as scratch:
        original = bills.previous.read_bytes()
        cutoff, (tariff, intervals, exact) = frames(original)
        rows = [json.loads(row) for row in exact.splitlines()]
        assert len(rows) == 2 and rows[-1][10] is not None
        rows[-1][10] = str(int(rows[-1][10]) + 1)
        altered = b''.join(json.dumps(row, separators=(',', ':')).encode() + b'\n' for row in rows)
        damaged = Path(scratch) / 'earlier.cmr'
        damaged.write_bytes(pack(cutoff, [tariff, intervals, altered]))
        # Rebind both the declared opening key and the link to the exact changed predecessor.
        old_hash = sha256(original).hexdigest().encode()
        new_hash = sha256(damaged.read_bytes()).hexdigest().encode()
        body = bills.current.read_bytes()[:-65]
        assert body.count(old_hash) == 2 and b'meter-next-' + old_hash in body
        body = body.replace(old_hash, new_hash)
        rebound = Path(scratch) / 'following.cmr'
        rebound.write_bytes(body + sha256(body).hexdigest().encode() + b'\n')
        unpaired = request(single + os.fsencode(rebound))
        assert LINK_LINES[2] in unpaired and LINK_WARNING in unpaired
        checked = subprocess.run([cli, 'meter-bill', '--open-review', rebound, '--previous-cycle', damaged],
                                 cwd=root, capture_output=True, timeout=10)
        assert checked.returncode == 3 and not checked.stdout
        assert b'saved review amounts differ from the recalculated amounts' in checked.stderr, checked.stderr
        assert request(paired + os.fsencode(rebound) + b'\n' + os.fsencode(damaged)) == b'CM-METER-UNAVAILABLE-1\n'

        from test_meter_export_cli import export_tariff, paired as export_registers
        directory = Path(scratch)
        begin = utc('2024-01-01')
        export_plan = export_tariff(begin, PREVIOUS_END, reset={'monthly_day': 1, 'clock': UTC_CLOCK},
                                    rates_end=CURRENT_END)
        old_export, new_export = directory / 'old-export.cmr', directory / 'new-export.cmr'
        old_report = save_bill(cli, directory, old_export.name, PREVIOUS_END, export_plan,
                               export_registers((begin, '0', '0'), (PREVIOUS_END, '4', '2.5')))
        assert b'Net electricity cost at closing 9.500000 USD' in old_report
        save_successor(cli, directory, new_export, old_export,
                       export_registers((PREVIOUS_END, '4', '2.5'), (CURRENT_END, '7', '5')))
        verified = request(paired + os.fsencode(new_export) + b'\n' + os.fsencode(old_export))
        assert b'Previous closing supply estimate 12.000000 USD' in verified
        assert b'Previous net electricity cost after export payment 9.500000 USD' in verified
        assert b'Previous cash due after restricted credit' not in verified


def check_linked_report(send, expect):
    expect(READY, HIDDEN, private_frames=True)
    send(b'i')
    screen = expect(*LINK_LINES)
    assert LINK_WARNING not in screen
    send(b'i')
    assert_hidden(expect(READY, HIDDEN))


def check_link_entry(send, expect, bills):
    send(b'o')
    expect(b'Archive path', b'Path hidden (0 characters)', private_frames=True)
    send(os.fsencode(bills.current) + b'\r')
    expect(READY, HIDDEN, private_frames=True)
    send(b'i')
    single = expect(LINK_WARNING, LINK_LINES[2])
    assert LINK_LINES[0] not in single and LINK_LINES[1] not in single
    send(b'p')
    assert_hidden(expect(b'Previous archive path', b'Path hidden (0 characters)'))
    previous_path = os.fsencode(bills.previous)
    send(previous_path)
    masked = f'Path hidden ({len(previous_path)} characters)'.encode()
    expect(masked, private_frames=True)
    send(b'\x1b')
    expect(TITLE, b'[Enter] Verify selected archive', private_frames=True)
    send(b'p')
    expect(b'Previous archive path', b'Path hidden (0 characters)', private_frames=True)
    send(previous_path + b'\r')
    check_linked_report(send, expect)


def check_entry(cli, root, config, archive, truncated, forged, compared, supplier, bills):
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
        check_link_entry(send, expect, bills)
        for invalid in (bills.unrelated, bills.damaged):
            send(b'p')
            expect(b'Previous archive path', private_frames=True)
            submit(invalid)
            expect(REFUSED, private_frames=True)
            send(b'i')
            expect(REFUSED, private_frames=True)


def check_preselected(cli, root, config, archive, bills):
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
    # Preselection keeps both private paths hidden; only Enter performs the explicit linked verification.
    for current, previous, verify, valid in (
            (bills.current, bills.previous, False, True),
            (bills.current, bills.previous, True, True),
            (bills.previous, bills.unrelated, True, False)):
        with terminal([cli, 'settings', '--config', config, '--meter-review', current,
                       '--previous-cycle', previous], root) as (send, expect):
            expect(TITLE, b'Selected archive paths are hidden', b'[Enter] Verify both archives', private_frames=True)
            if verify:
                send(b'\r')
                if valid:
                    check_linked_report(send, expect)
                else:
                    expect(REFUSED, private_frames=True)
            send(b'\x1b')
            assert_hidden(expect(b'CanaryMiner / Settings', ROW))
        assert snapshot(root) == before


def check_dashboard(cli, fixture, root, state, archive, forged, bills):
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
        check_link_entry(send, expect, bills)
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
        bills = make_cycle_files(cli, root)
        if args.dashboard_fixture:
            check_dashboard(cli, args.dashboard_fixture.resolve(strict=True), root, state, archive, forged, bills)
            print('saved meter bill Dashboard PTY passed: ready and refusal without another key, '
                  'two-cycle amounts revealed, running Dashboard restored, files preserved; previous bill verified')
            return
        config = root / 'config.json'
        config.write_text(json.dumps({'schema_version': 1, 'state_dir': str(state)}), encoding='ascii')
        compared = make_compared_archive(cli, root)
        supplier = make_supplier_archive(cli, root)
        before = snapshot(root)
        check_entry(cli, root, config, archive, truncated, forged, compared, supplier, bills)
        assert snapshot(root) == before
        if args.host_options:
            check_worker_frames(cli, root, bills)
            for bad in (['settings', '--meter-review'],
                        ['settings', '--meter-review', '--no-energy'],
                        ['settings', '--meter-review', '--help'],
                        ['settings', '--meter-review', archive, '--meter-review', archive],
                        ['settings', '--meter-review', archive, '--intervals', archive],
                        ['settings', '--previous-cycle', bills.previous],
                        ['settings', '--meter-review', bills.current, '--previous-cycle'],
                        ['settings', '--meter-review', bills.current,
                         '--previous-cycle', bills.previous, '--previous-cycle', bills.unrelated],
                        ['status', '--meter-review', archive]):
                result = subprocess.run([cli, *bad], cwd=root, capture_output=True, timeout=10)
                assert result.returncode == 2 and result.stderr and not result.stdout
                forbidden = (archive.name.encode(), b'private-first', b'private-second', b'private-alternate',
                             b'FORBIDDEN_DEVICE_SETUP', b'interactive terminal')
                assert not any(value in result.stderr for value in forbidden), result.stderr
            assert snapshot(root) == before
        check_preselected(cli, root, config, archive, bills)
    print('saved meter bill Settings PTY passed: masked entry, exact two-cycle report, invoice difference, '
          'Momentum Energy public sample matched at 128.24 AUD, '
          'Unicode preselection, cancel/reopen, corruption and rehashed amount refused, files preserved; '
          'linked previous closing verified and invalid predecessors refused')


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('assertions require non-optimized Python')
    main()
