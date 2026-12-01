"""Offline checks for public rate pagination and exclusive publication."""
import json
from argparse import ArgumentTypeError
from pathlib import Path
import runpy
import sys
import tempfile
import unittest
from unittest import mock


CAPTURE = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'tools/capture_octopus_rates.py'))


class CaptureTests(unittest.TestCase):
    def test_accepts_documented_dated_products(self):
        parse = CAPTURE['product_code']
        for code in ('AGILE-FLEX-22-11-25', 'AGILE-24-10-01', 'GO-VAR-22-10-14', 'VAR-22-11-01'):
            self.assertEqual(parse(code), code)
        for code in ('GO-VAR-23-02-29', 'INTELLI-VAR-22-10-14', 'GO-VAR-22-10-14/../', 'VAR-22-11-02'):
            with self.assertRaises(ArgumentTypeError):
                parse(code)

    def test_sequential_requests_keep_raw_price_tokens(self):
        capture_pages = CAPTURE['capture_pages']
        utc = CAPTURE['utc']
        first = {'count': 101, 'next': 'https://unrequested.invalid/', 'previous': None, 'results': [0] * 100}
        last = '{"count":101,"next":null,"previous":"elsewhere","results":[3.151e1]}'
        root = 'https://api.oegb-kraken.energy/v1/products/example/electricity-tariffs/example'
        begin, end = utc('2023-03-01T00:00:00Z'), utc('2023-03-02T00:00:00Z')
        with mock.patch.dict(capture_pages.__globals__, {'fetch_page': mock.Mock(side_effect=[json.dumps(first), last])}):
            page_fetch = capture_pages.__globals__['fetch_page']
            bundle = capture_pages(None, root, 'standard-unit-rates', begin, end, 150)
        self.assertIn(last, bundle)
        urls = [call.args[1] for call in page_fetch.call_args_list]
        self.assertEqual(len(urls), 2)
        for page, url in enumerate(urls, 1):
            self.assertTrue(url.startswith(root + '/standard-unit-rates/?'), url)
            self.assertTrue(url.endswith(f'&page_size=100&page={page}'), url)

    def test_flexible_publishes_only_with_complete_selected_coverage(self):
        begin, change, end = ('2024-03-30T00:00:00Z', '2024-03-31T00:00:00Z', '2024-03-31T23:00:00Z')
        selected, other = 'DIRECT_DEBIT', 'NON_DIRECT_DEBIT'

        def price(start, stop, payment):
            return dict(valid_from=start, valid_to=stop, payment_method=payment,
                        value_inc_vat=24.5, value_exc_vat=23.333333)

        def page(rows):
            return json.dumps(dict(count=len(rows), next=None, previous=None, results=rows),
                              separators=(',', ':'))

        units = [price(change, None, selected), price(begin, None, other), price(begin, change, selected)]
        fees = [price(begin, None, selected), price(begin, None, other)]
        overlap = [*units, price(begin, None, selected)]
        prefix, field, suffix = page(overlap).rpartition(f'"payment_method":"{selected}"')
        hidden_overlap = f'{prefix}{field},"payment_method":"{other}"{suffix}'
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for suffix, unit, standing, rejected in (
                ('valid', units, fees, None),
                ('overlap', overlap, fees, 'standard-unit-rates'),
                ('duplicate-payment', hidden_overlap, fees, 'standard-unit-rates'),
                ('gap', units[:-1], fees, 'standard-unit-rates'),
                ('fees', units, [*fees, price(change, None, selected)], 'standing-charges'),
                ('off-grid', [price(begin, '2024-03-31T00:01:00Z', selected),
                              price('2024-03-31T00:01:00Z', None, selected)], fees, 'standard-unit-rates'),
            ):
                output = root / f'{suffix}.json'
                main = CAPTURE['main']
                args = ['capture', '--product', 'VAR-22-11-01', '--region', 'C', '--payment-method', selected,
                        '--begin', begin, '--end', end, '--output', str(output)]
                with mock.patch.object(sys, 'argv', args), mock.patch.dict(main.__globals__, {
                    'build_opener': mock.Mock(),
                    'capture_pages': mock.Mock(side_effect=[unit if isinstance(unit, str) else page(unit),
                                                            page(standing)]),
                }):
                    if rejected is None:
                        main()
                        written = json.loads(output.read_bytes())
                        self.assertEqual(written['payment_method'], selected)
                        self.assertEqual(written['unit_rate_pages'][0]['results'], units)
                    else:
                        with mock.patch('sys.stderr') as stderr, self.assertRaises(SystemExit) as failed:
                            main()
                        self.assertEqual(failed.exception.code, 1)
                        self.assertIn(rejected, stderr.write.call_args.args[0])
                        self.assertFalse(output.exists())

    def test_failed_sync_cleans_staging_and_publication_preserves_existing_file(self):
        publish = CAPTURE['publish']
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / 'capture.json'
            with mock.patch('os.fsync', side_effect=OSError('fixture disk error')):
                with self.assertRaises(OSError):
                    publish(output, b'fixture')
            self.assertEqual(list(Path(directory).iterdir()), [])
            publish(output, b'fixture')
            with self.assertRaises(FileExistsError):
                publish(output, b'replacement')
            self.assertEqual(output.read_bytes(), b'fixture')
            self.assertEqual(list(Path(directory).iterdir()), [output])


if __name__ == '__main__':
    unittest.main()
