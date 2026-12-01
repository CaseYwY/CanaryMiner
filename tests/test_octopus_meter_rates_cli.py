"""Review complete London civil months of public Octopus prices through the native CLI."""
import copy
import datetime as dt
from decimal import Decimal, ROUND_HALF_EVEN
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from test_meter_bill_named_cli import BUNDLE, HOUR, SCOPE, interval, named, plan, register, utc


PRODUCT = 'AGILE-FLEX-22-11-25'
GO_PRODUCT = 'GO-VAR-22-10-14'
FLEX_PRODUCT = 'VAR-22-11-01'
PAYMENT = 'DIRECT_DEBIT'
HALF_HOUR = HOUR // 2
BEGIN = utc('2023-03-01T00:00:00')
FEE_CHANGE = utc('2023-03-26T23:00:00')
END = utc('2023-03-31T23:00:00')
OBSERVED = END + HOUR
SLOTS = (END - BEGIN) // HALF_HOUR


def decimal_text(amount):
    return format(amount.normalize(), 'f')


def timestamp(instant):
    return dt.datetime.fromtimestamp(instant // 1000, dt.timezone.utc).isoformat().replace('+00:00', 'Z')


def row(begin, end, pence, payment=None):
    return {'valid_from': timestamp(begin), 'valid_to': timestamp(end) if end is not None else None,
            'value_inc_vat': pence, 'value_exc_vat': pence, 'payment_method': payment}


def pages(rows, size=100):
    return [
        {'count': len(rows), 'previous': 'previous' if i else None,
         'next': 'next' if i + size < len(rows) else None, 'results': rows[i:i + size]}
        for i in range(0, len(rows), size)
    ]


def inputs():
    document = plan(BEGIN, BEGIN, END, named('Europe/London'))
    document.update(confirmed_utc=BEGIN // 1000)
    document['plan'].update(territory='C', supplier='Octopus Energy', product=PRODUCT, currency='GBP',
                            rounding='meter_import_half_hour_kwh_half_even_2')
    document['plan']['revisions'][0].update(time_mode='dynamic', base_rate_per_kwh='0')
    prices = [i % 33 - 12 for i in range(SLOTS)]
    rows = [row(BEGIN + i * HALF_HOUR, BEGIN + (i + 1) * HALF_HOUR, price)
            for i, price in enumerate(prices)]
    rates = {
        'schema_version': 1, 'product_code': PRODUCT, 'tariff_code': f'E-1R-{PRODUCT}-C',
        'payment_method': PAYMENT, 'observed_utc_ms': OBSERVED,
        'unit_rate_pages': pages(list(reversed(rows))),
        'standing_charge_pages': pages([
            row(FEE_CHANGE, None, 43.125, PAYMENT),
            row(BEGIN - HOUR, None, 50, 'NON_DIRECT_DEBIT'),
            row(BEGIN - HOUR, FEE_CHANGE, 31.51, PAYMENT),
        ]),
    }
    physical = Decimal(0)
    billed = Decimal(0)
    usage_charge = Decimal(0)
    points = [(BEGIN, '20')]
    for i, price in enumerate(prices):
        delta = Decimal(('0.015', '0.025', '0.034', '0.005', '0')[i % 5])
        rounded = delta.quantize(Decimal('0.01'), rounding=ROUND_HALF_EVEN)
        physical += delta
        billed += rounded
        usage_charge += rounded * Decimal(price) / 100
        points.append((BEGIN + (i + 1) * HALF_HOUR, decimal_text(20 + physical)))
    standing = (26 * Decimal('31.51') + 5 * Decimal('43.125')) / 100
    return document, rates, register(points), physical, billed, usage_charge + standing


def flexible_inputs(snapshot):
    change = BEGIN + 14 * 24 * HOUR
    older = row(BEGIN - HOUR, change, 20.125, PAYMENT)
    older['value_exc_vat'] = 19.1667
    units = [row(change, None, 31.75, PAYMENT),
             row(BEGIN - HOUR, None, 47, 'NON_DIRECT_DEBIT'),
             older]
    capture = {**snapshot, 'product_code': FLEX_PRODUCT, 'tariff_code': f'E-1R-{FLEX_PRODUCT}-C',
               'unit_rate_pages': pages(units, 2)}
    return change, units, capture


def main(cli, bundle):
    assert SLOTS == 1486
    declaration, snapshot, readings, physical, billed, total = inputs()
    with tempfile.TemporaryDirectory(prefix='canary-agile-rates-') as tmp:
        root = Path(tmp)
        installed = root / 'installed'
        installed.mkdir()
        binary = Path(shutil.copy2(cli, installed / cli.name))
        shutil.copytree(bundle, installed / BUNDLE)
        tariff, meter, rate_file = [root / name for name in ('private tariff.json', 'private meter.json', 'private \u7535\u4ef7.json')]
        archive = root / 'march.cmr'

        def write(path, data):
            path.write_text(json.dumps(data, separators=(',', ':')), encoding='utf-8')

        def run(*args):
            result = subprocess.run([binary, 'meter-bill', *args], cwd=root, capture_output=True, text=True, timeout=15)
            for private in (tariff.name, meter.name, rate_file.name, SCOPE, str(installed)):
                assert private not in result.stdout + result.stderr, result
            return result

        def review(*args, cutoff=OBSERVED):
            return run('--tariff', tariff.name, '--intervals', meter.name,
                       '--octopus-rates', rate_file.name, '--as-of-utc-ms', str(cutoff), *args)

        def reject(result, reason):
            assert result.returncode == 3 and not result.stdout and reason in result.stderr, result

        def compare(base, mining, *extra, cutoff=OBSERVED):
            return run('--tariff', tariff.name, '--without-mining', base.name, '--with-mining', mining.name,
                       '--octopus-rates', rate_file.name, '--as-of-utc-ms', str(cutoff), *extra)

        write(tariff, declaration)
        write(meter, readings)
        write(rate_file, snapshot)
        scenario = root / 'private scenario.json'
        points = readings['register_readings']
        rows = [{'interval_start': timestamp(a['utc_ms']), 'interval_end': timestamp(b['utc_ms']),
                 'consumption': float(Decimal(b['imported_kwh']) - Decimal(a['imported_kwh']))}
                for a, b in zip(points, points[1:])]
        # At -12p, 0.015 and 0.025 bill equally. At -9p, increasing 0.005 to 0.015 bills 0.02 kWh more.
        rows[0]['consumption'] = 0.025
        rows[3]['consumption'] = 0.015
        bundle_input = dict(schema_version=3, scope=SCOPE, end_utc_ms=END, observed_utc_ms=OBSERVED,
                            consumption=rows)
        write(scenario, bundle_input)
        originals = {path: path.read_bytes() for path in (tariff, meter, rate_file, scenario)}
        delta = Decimal('-0.0018')
        for base, mining, base_total, mining_total, change in (
                (meter, scenario, total, total + delta, delta), (scenario, meter, total + delta, total, -delta)):
            result = compare(base, mining)
            assert result.returncode == 0 and not result.stderr, result
            for fragment in ('Historical Octopus Agile', f'Payment method: {PAYMENT}', f'Supply cycle [{BEGIN}, {END}) UTC ms',
                             f'Rates observed {OBSERVED}', f'Without mining: {base_total:.6f} GBP',
                             f'With mining: {mining_total:.6f} GBP', f'Incremental charge: {change:.6f} GBP',
                             'supplied cumulative import registers', 'supplied half-hour import bundle'):
                assert fragment in result.stdout, (fragment, result)
        assert all(path.read_bytes() == value for path, value in originals.items())
        late_confirmation = dict(declaration, confirmed_utc=OBSERVED // 1000 + 1)
        write(tariff, late_confirmation)
        single = review()
        compared = compare(meter, scenario)
        assert single.returncode == compared.returncode == 0, (single, compared)
        assert f'Cycle estimate at closing {total:.6f} GBP' in single.stdout
        assert f'Without mining: {total:.6f} GBP' in compared.stdout
        write(tariff, dict(declaration, confirmed_utc=253402300799))
        for refused in (review(), compare(meter, scenario)):
            reject(refused, 'local clock precedes the review')
        write(tariff, declaration)
        for extra in (('--cycles', '1'), ('--allow-public-rates',), ('--invoice', meter.name),
                      ('--save-review', 'unexpected.cmr')):
            result = compare(meter, scenario, *extra)
            assert result.returncode == 2 and not result.stdout, result
        assert not (root / 'unexpected.cmr').exists()
        reject(compare(meter, scenario, cutoff=END-1), 'complete elapsed supply cycle')
        reject(compare(meter, scenario, cutoff=253402300799999), 'invalid historical review cutoff')
        reject(compare(meter, scenario, cutoff=OBSERVED-1), 'rates observed after the review cutoff')
        for invalid, reason in ((dict(bundle_input, scope='other-meter'), 'scope'),
                                (dict(bundle_input, consumption=rows[1:]), 'without gaps'),
                                (dict(bundle_input, consumption=rows[:-1], end_utc_ms=END-HALF_HOUR), 'complete selected supply cycle'),
                                (dict(bundle_input, observed_utc_ms=OBSERVED+1), 'consumption observed after'),
                                (interval(BEGIN, END), 'requires half-hour import quantities'),
                                (register([(BEGIN, '0'), (END, '0')]), 'rounding')):
            write(scenario, invalid)
            reject(compare(meter, scenario), reason)
        scenario.unlink()
        encoded = rate_file.read_bytes()
        scientific = encoded.replace(b'"value_inc_vat":43.125', b'"value_inc_vat":4.3125E+1')
        scientific = scientific.replace(b'"value_exc_vat":31.51', b'"value_exc_vat":3151e-2')
        scientific = scientific.replace(b'"value_inc_vat":-12,', b'"value_inc_vat":-0.12e2,')
        assert scientific != encoded
        rate_file.write_bytes(scientific.ljust(2 * 1024 * 1024, b' '))
        original_inputs = [path.read_bytes() for path in (tariff, meter, rate_file)]
        result = review('--save-review', archive.name)
        assert result.returncode == 0 and not result.stderr, result
        for fragment in (f'{SLOTS} half-hour prices', f'Observed {OBSERVED} UTC ms', PAYMENT,
                         f'Imported usage {physical:.6f} kWh', f'Billed usage {billed:.6f} kWh',
                         f'Cycle estimate at closing {total:.6f} GBP'):
            assert fragment in result.stdout, (fragment, result)
        before = archive.read_bytes()
        assert len(before) > 2 * 1024 * 1024 and before.startswith(b'CANARY-METER-REVIEW-2\n')
        assert [path.read_bytes() for path in (tariff, meter, rate_file)] == original_inputs
        for path in (tariff, meter, rate_file):
            path.unlink()
        reopened = run('--open-review', archive.name)
        assert reopened.returncode == 0 and not reopened.stderr and reopened.stdout == result.stdout, reopened
        assert archive.read_bytes() == before

        # A recomputed checksum cannot hide a price change from exact replay.
        rehashed = before[:-65].replace(b'"value_inc_vat":4.3125E+1', b'"value_inc_vat":4.9125E+1')
        assert rehashed != before[:-65]
        archive.write_bytes(rehashed + hashlib.sha256(rehashed).hexdigest().encode('ascii') + b'\n')
        reject(run('--open-review', archive.name), 'saved review amounts differ')

        write(tariff, declaration)
        write(meter, readings)
        write(rate_file, snapshot)
        reject(review(cutoff=OBSERVED - 1), 'observed after the review cutoff')

        rate_file.write_bytes(encoded.replace(b'"value_inc_vat":43.125', b'"value_inc_vat":4e-19'))
        reject(review(), 'invalid or incomplete Octopus Agile rate pages')
        rate_file.write_bytes(encoded.ljust(2 * 1024 * 1024 + 1, b' '))
        reject(review(), 'rate file unavailable, empty, oversized')
        write(rate_file, {**snapshot, 'extra': True})
        reject(review(), 'invalid Octopus Agile rate file')

        identity = copy.deepcopy(snapshot)
        identity['tariff_code'] = f'E-1R-{PRODUCT}-D'
        write(rate_file, identity)
        reject(review('--save-review', 'refused.cmr'), 'invalid Octopus Agile rate identity')
        assert not (root / 'refused.cmr').exists()

        incomplete = copy.deepcopy(snapshot)
        incomplete['unit_rate_pages'].pop()
        write(rate_file, incomplete)
        reject(review(), 'invalid or incomplete Octopus Agile rate pages')

        overlapping = copy.deepcopy(snapshot)
        overlapping['unit_rate_pages'][0]['results'][0] = overlapping['unit_rate_pages'][0]['results'][1]
        write(rate_file, overlapping)
        reject(review(), 'cover every exact half hour once')

        midday = copy.deepcopy(snapshot)
        fees = midday['standing_charge_pages'][0]['results']
        fees[0]['valid_from'] = fees[2]['valid_to'] = timestamp(FEE_CHANGE + HALF_HOUR)
        write(rate_file, midday)
        reject(review(), 'complete, unambiguous London days')

        ambiguous = copy.deepcopy(snapshot)
        ambiguous['standing_charge_pages'][0]['results'][1]['payment_method'] = None
        write(rate_file, ambiguous)
        reject(review(), 'complete, unambiguous London days')

        write(rate_file, snapshot)
        manual = copy.deepcopy(declaration)
        manual['plan']['revisions'][0]['charge_per_civil_day'] = '0.1'
        write(tariff, manual)
        reject(review(), 'tariff declaration is unsuitable')

        write(tariff, declaration)
        rate_file.write_bytes(b'')
        reject(review(), 'rate file unavailable, empty')

        # Go prices can straddle both ends of the requested window and a London midnight.
        go = copy.deepcopy(declaration)
        go['plan']['product'] = GO_PRODUCT
        early = BEGIN + 5 * HOUR
        late = FEE_CHANGE + HALF_HOUR
        go_rows = [
            row(BEGIN - HALF_HOUR, early, 12.5),
            row(early, late, 36.25, PAYMENT),
            row(late, END + HOUR, 18),
            row(BEGIN, END, 99, 'NON_DIRECT_DEBIT'),
            row(BEGIN - 2 * HOUR, BEGIN - HOUR, 77),
        ]
        go_snapshot = {**snapshot, 'product_code': GO_PRODUCT, 'tariff_code': f'E-1R-{GO_PRODUCT}-C',
                       'unit_rate_pages': pages(list(reversed(go_rows)), 2)}
        points = readings['register_readings']
        usage_cost = Decimal(0)
        for left, right in zip(points, points[1:]):
            delta = Decimal(right['imported_kwh']) - Decimal(left['imported_kwh'])
            rounded = delta.quantize(Decimal('0.01'), rounding=ROUND_HALF_EVEN)
            start = left['utc_ms']
            pence = Decimal('12.5' if start < early else '36.25' if start < late else '18')
            usage_cost += rounded * pence / 100
        total = usage_cost + (26 * Decimal('31.51') + 5 * Decimal('43.125')) / 100
        write(tariff, go)
        write(meter, readings)
        write(rate_file, go_snapshot)
        comparison = compare(meter, meter)
        assert comparison.returncode == 0 and f'Without mining: {total:.6f} GBP' in comparison.stdout, comparison
        assert 'Incremental charge: 0.000000 GBP' in comparison.stdout
        saved = review('--save-review', 'go.cmr')
        assert saved.returncode == 0 and not saved.stderr, saved
        assert 'Octopus Go public rate snapshot' in saved.stdout and '3 published price intervals' in saved.stdout
        assert f'Cycle estimate at closing {total:.6f} GBP' in saved.stdout, saved
        invoice = root / 'go-charges.json'
        write(invoice, {'schema_version': 1, 'scope': SCOPE, 'currency': 'GBP', 'decimal_places': 2,
                        'rounding': 'half_even', 'cycles': [{'begin_utc_ms': BEGIN, 'end_utc_ms': END,
                            'supply_charge': str(total.quantize(Decimal('0.01'), rounding=ROUND_HALF_EVEN))}]})
        reconciled = review('--invoice', invoice.name, '--save-review', 'go-with-invoice.cmr')
        assert reconciled.returncode == 0 and not reconciled.stderr, reconciled
        assert 'Difference (calculated minus invoice) 0.00 GBP (match)' in reconciled.stdout
        appended = run('--open-review', 'go.cmr', '--invoice', invoice.name)
        assert appended.returncode == 0 and not appended.stderr and appended.stdout == reconciled.stdout, appended
        reject(review(cutoff=OBSERVED - 1), 'Octopus Go rates observed after the review cutoff')

        for gap_or_overlap in (-HALF_HOUR, HALF_HOUR):
            bad = copy.deepcopy(go_rows)
            bad[1]['valid_from'] = timestamp(early + gap_or_overlap)
            write(rate_file, {**go_snapshot, 'unit_rate_pages': pages(bad, 2)})
            reject(review(), 'Octopus Go energy rates must align to UTC half hours')

        off_grid = copy.deepcopy(go_rows)
        off_grid[0]['valid_to'] = off_grid[1]['valid_from'] = timestamp(early + HALF_HOUR // 2)
        write(rate_file, {**go_snapshot, 'unit_rate_pages': pages(off_grid)})
        reject(review(), 'Octopus Go energy rates must align to UTC half hours')
        write(rate_file, {**go_snapshot, 'tariff_code': f'E-1R-{GO_PRODUCT}-D'})
        reject(review(), 'invalid Octopus Go rate identity')
        for path in (tariff, meter, rate_file, invoice):
            path.unlink()
        restored = run('--open-review', 'go.cmr')
        assert restored.returncode == 0 and not restored.stderr and restored.stdout == saved.stdout, restored
        restored = run('--open-review', 'go-with-invoice.cmr')
        assert restored.returncode == 0 and not restored.stderr and restored.stdout == reconciled.stdout, restored
        change, flex_units, flex_snapshot = flexible_inputs(snapshot)
        flexible = copy.deepcopy(declaration)
        flexible['plan']['product'] = FLEX_PRODUCT
        write(tariff, flexible)
        write(meter, readings)
        for method, daily_fee in ((PAYMENT, 26 * Decimal('31.51') + 5 * Decimal('43.125')),
                                  ('NON_DIRECT_DEBIT', 31 * Decimal('50'))):
            write(rate_file, {**flex_snapshot, 'payment_method': method})
            energy_pence = Decimal(0)
            for left, right in zip(points, points[1:]):
                delta = Decimal(right['imported_kwh']) - Decimal(left['imported_kwh'])
                rounded = delta.quantize(Decimal('0.01'), rounding=ROUND_HALF_EVEN)
                rate = ('20.125' if left['utc_ms'] < change else '31.75') if method == PAYMENT else '47'
                energy_pence += rounded * Decimal(rate)
            flex_archive = method + '.cmr'
            expected_total = (energy_pence + daily_fee) / 100
            saved = review('--save-review', flex_archive)
            assert saved.returncode == 0 and not saved.stderr, saved
            assert f'Octopus Flexible public rate snapshot ({method})' in saved.stdout, saved
            count = 2 if method == PAYMENT else 1
            assert f'{count} published price intervals including VAT' in saved.stdout, saved
            assert f'Cycle estimate at closing {expected_total:.6f} GBP' in saved.stdout, saved
            comparison = compare(meter, meter)
            assert comparison.returncode == 0 and f'With mining: {expected_total:.6f} GBP' in comparison.stdout, comparison
            assert f'Payment method: {method}\n' in comparison.stdout, comparison
            opened = run('--open-review', flex_archive)
            assert opened.returncode == 0 and opened.stdout == saved.stdout and not opened.stderr, opened

        write(rate_file, flex_snapshot)
        reject(review(cutoff=OBSERVED - 1), 'Octopus Flexible rates observed after the review cutoff')
        write(rate_file, {**flex_snapshot, 'observed_utc_ms': END - 1})
        reject(review('--save-review', 'refused.cmr'), 'wholly observed rate window')
        assert not (root / 'refused.cmr').exists()
        for start in (change - HALF_HOUR, change + HALF_HOUR, change + HALF_HOUR // 2):
            bad = copy.deepcopy(flex_units)
            bad[0]['valid_from'] = timestamp(start)
            write(rate_file, {**flex_snapshot, 'unit_rate_pages': pages(bad, 2)})
            reject(review(), 'without gaps or overlaps')
        open_overlap = copy.deepcopy(flex_units)
        open_overlap[2]['valid_to'] = None
        write(rate_file, {**flex_snapshot, 'unit_rate_pages': pages(open_overlap, 2)})
        reject(review(), 'without gaps or overlaps')
        write(rate_file, {**flex_snapshot, 'unit_rate_pages': pages([flex_units[1]])})
        reject(review(), 'invalid or incomplete Octopus Flexible rate pages')
        write(rate_file, {**flex_snapshot, 'tariff_code': f'E-2R-{FLEX_PRODUCT}-C'})
        reject(review(), 'invalid Octopus Flexible rate identity')
        write(rate_file, flex_snapshot)
        flexible['plan']['product'] = 'VAR-22-11-02'
        write(tariff, flexible)
        reject(review(), 'tariff declaration is unsuitable')

        # A 25-hour London day has 50 half hours and one standing charge. The exact difference
        # rounds to zero even though the two displayed bills differ by one millionth of a pound.
        begin, end = utc('2023-10-28T23:00:00'), utc('2023-10-30T00:00:00')
        autumn = copy.deepcopy(go)
        autumn['confirmed_utc'] = begin // 1000
        autumn['opening'].update(cycle_begin_utc_ms=begin, through_utc_ms=begin, cycle_end_utc_ms=end)
        autumn['plan']['revisions'][0].update(begin_utc_ms=begin, end_utc_ms=end, published_utc_ms=begin)
        write(tariff, autumn)
        write(rate_file, {**go_snapshot, 'observed_utc_ms': end,
                          'unit_rate_pages': pages([row(begin, end, 0.004)]),
                          'standing_charge_pages': pages([row(begin, end, 25, PAYMENT)])})
        for path, quantity in ((meter, '0.01'), (scenario, '0.02')):
            write(path, register([(begin, '0')] + [(begin + n * HALF_HOUR, quantity) for n in range(1, 51)]))
        result = compare(meter, scenario, cutoff=end)
        assert result.returncode == 0 and not result.stderr, result
        for expected in ('Without mining: 0.250000 GBP', 'With mining: 0.250001 GBP', 'Incremental charge: 0.000000 GBP'):
            assert expected in result.stdout, result
    print('Historical load comparison: mixed inputs, signed difference before display rounding, both London clock changes')
    print('Octopus Flexible CLI: dated prices, both payment methods, observed bounds and archive replay')
    print(f'Octopus Agile CLI: {SLOTS} half hours, 31 London days, exact signed prices, standing changes, and archive replay')
    print('Octopus Go CLI: multi-hour price intervals, clipped bounds, standing change, exact bill and archive replay')


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
