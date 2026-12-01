"""Exercise recurring declared supply cycles through the installed meter-bill command."""
from concurrent.futures import ThreadPoolExecutor
import copy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from test_meter_bill_named_cli import HOUR, SCOPE, plan, register, utc


UTC = {"kind": "utc", "fixed_offset_seconds": 0}


def main(cli):
    with tempfile.TemporaryDirectory(prefix="canary-declared-cycle-") as folder:
        root = Path(folder)
        tariff = root / "private schedule.json"
        meter = root / "private registers.json"
        csv = root / "private \u8868.csv"
        quoted_scope = 'synthetic, "section"'

        def write(path, data):
            path.write_text(json.dumps(data), encoding="ascii")

        def invoke(*args, cwd=root, error=None):
            result = subprocess.run([cli, "meter-bill", *map(str, args)], cwd=cwd,
                                    capture_output=True, text=True, timeout=15)
            assert all(value not in result.stdout + result.stderr for value in
                       (str(root), tariff.name, meter.name, csv.name, SCOPE, quoted_scope, "FORBIDDEN_DEVICE_SETUP")), result
            if error:
                assert result.returncode == 3 and not result.stdout and error in result.stderr, result
            else:
                assert result.returncode == 0 and result.stdout and not result.stderr, result
            return result.stdout

        def seed(directory, declaration, readings, closing):
            directory.mkdir()
            write(tariff, declaration)
            write(meter, readings)
            source = directory / "seed.cmr"
            report = invoke("--tariff", tariff, "--intervals", meter, "--as-of-utc-ms", closing,
                            "--save-review", source.name, cwd=directory)
            return source, report

        begin = utc("2024-01-01T00:00:00")
        end = utc("2024-02-01T00:00:00")
        following = utc("2024-03-01T00:00:00")
        monthly = {"monthly_day": 1, "clock": UTC}
        declaration = plan(begin, begin, end, UTC, monthly, following)
        declaration["schema_version"] = 2
        source, baseline = seed(root / "monthly", declaration, register([(begin, "10"), (end, "14")]), end)
        assert "Cycle estimate at closing 4.000000 USD" in baseline
        header = "scope,utc_ms,imported_kwh"

        def csv_rows(*points, newline="\n"):
            return newline.join((header, *(f"{SCOPE},{at},{quantity}" for at, quantity in points)))

        initial_csv = ("\ufeff" + csv_rows((begin, "10"), (end, "14"), newline="\r\n") + "\r\n").encode("utf-8")
        csv.write_bytes(initial_csv)
        csv_report = invoke("--tariff", tariff, "--intervals", csv, "--as-of-utc-ms", end,
                            "--save-review", "csv-seed.cmr")
        assert csv_report == baseline and csv.read_bytes() == initial_csv
        csv_seed = root / "csv-seed.cmr"
        assert initial_csv in csv_seed.read_bytes()
        for malformed, error in (
            (csv_rows((begin, "10"), (end, "14")).replace(f"{SCOPE},{end}", f"foreign,{end}"),
             "meter scope differs"),
            (csv_rows((begin + 1, "10"), (end, "14")), "saved opening time"),
            (csv_rows((begin, "10"), (begin, "14")), "strictly increase"),
            (csv_rows((begin, "10"), (end, "9.75")), "register decreased"),
            (csv_rows((begin, "10"), (end, "14.00")), "invalid meter register reading"),
            (csv_rows((begin, "10"), (end, "14,extra")), "invalid meter register CSV"),
            (csv_rows((begin, "10"), (end, "14")) + "\n\n", "invalid meter register CSV"),
            (csv_rows((begin, "10"), (end + 1, "14")), "after the review cutoff"),
        ):
            raw = malformed.encode("utf-8")
            csv.write_bytes(raw)
            invoke("--tariff", tariff, "--intervals", csv, "--as-of-utc-ms", end,
                   "--save-review", "invalid-csv.cmr", error=error)
            assert not (root / "invalid-csv.cmr").exists() and csv.read_bytes() == raw

        quoted = copy.deepcopy(declaration)
        quoted["opening"]["scope"] = quoted_scope
        write(tariff, quoted)
        quoted_rows = header + f'\n"synthetic, ""section""","{begin}","10"\n"synthetic, ""section""",{end},14'
        csv.write_text(quoted_rows, encoding="utf-8")
        assert invoke("--tariff", tariff, "--intervals", csv, "--as-of-utc-ms", end) == baseline
        csv.write_text(quoted_rows.replace('""section""', '"section"'), encoding="utf-8")
        invoke("--tariff", tariff, "--intervals", csv, "--as-of-utc-ms", end, error="invalid meter register CSV")
        write(tariff, declaration)

        csv.write_bytes(csv_rows((begin, "10"), (begin + HOUR, "11")).encode("utf-8"))
        invoke("--tariff", tariff, "--intervals", csv, "--as-of-utc-ms", begin + HOUR,
               "--save-review", "csv-prefix.cmr")
        write(meter, register([(begin, "10"), (begin + HOUR, "11"), (end, "14")]))
        extension = invoke("--extend-review", "csv-prefix.cmr", "--intervals", meter, "--as-of-utc-ms", end,
                           "--save-review", "json-extension.cmr")
        assert "Cycle estimate at closing 4.000000 USD" in extension
        assert invoke("--open-review", "json-extension.cmr") == extension

        csv.write_bytes(csv_rows((end, "13"), (following, "17")).encode("utf-8"))
        invoke("--next-cycle-review", csv_seed, "--intervals", csv, "--as-of-utc-ms", following,
               "--save-review", "wrong-csv-opening.cmr", error="opening registers differ")
        assert not (root / "wrong-csv-opening.cmr").exists()
        csv.write_bytes(csv_rows((end, "14"), (following, "17.12525")).encode("utf-8"))
        csv_next = invoke("--next-cycle-review", csv_seed, "--intervals", csv, "--as-of-utc-ms", following,
                          "--save-review", "csv-next.cmr")
        assert "Cycle estimate at closing 3.125250 USD" in csv_next
        csv.unlink()
        assert invoke("--open-review", csv_seed) == csv_report
        assert invoke("--open-review", "csv-next.cmr", "--previous-cycle", csv_seed) == csv_next

        original = source.read_bytes()
        digest = hashlib.sha256(original).hexdigest()
        invoke("--prepare-next-cycle", source, "--save-register", "opening.json")
        assert json.loads((root / "opening.json").read_text()) == register([(end, "14")])
        invoke("--prepare-next-cycle", source, "--save-tariff", "following.json")
        opening = json.loads((root / "following.json").read_text())["opening"]
        assert opening["key"] == "meter-next-" + digest
        assert (opening["cycle_begin_utc_ms"], opening["through_utc_ms"], opening["cycle_end_utc_ms"]
                ) == (end, end, following)
        assert opening["imported_kwh"] == opening["accrued_subtotal"] == "0"
        write(meter, register([(end, "14"), (following, "17")]))
        report = invoke("--next-cycle-review", source, "--intervals", meter, "--as-of-utc-ms", following,
                        "--save-review", "next.cmr")
        assert "Cycle estimate at closing 3.000000 USD" in report
        assert invoke("--open-review", "next.cmr", "--previous-cycle", source) == report
        write(meter, register([(end, "13"), (following, "17")]))
        invoke("--next-cycle-review", source, "--intervals", meter, "--as-of-utc-ms", following,
               "--save-review", "wrong-register.cmr", error="opening registers differ")
        assert not (root / "wrong-register.cmr").exists()
        assert source.read_bytes() == original

        following_stem = f"cycle-{following}"
        workspace = source.parent

        def next_plan(cutoff=following):
            return json.loads(invoke("--next-declared-plan", source.name, "--as-of-utc-ms", cutoff, cwd=workspace))

        before_plan = {path.name: path.read_bytes() for path in workspace.iterdir()}
        expected = dict(schema_version=1, status="awaiting_readings", begin_utc_ms=end, end_utc_ms=following,
                        as_of_utc_ms=following, predecessor_sha256=digest, readings_schema_version=2,
                        readings_json=following_stem + ".readings.json", readings_csv=following_stem + ".readings.csv",
                        rates_json=following_stem + ".declared-rates.json", archive=following_stem + ".cmr")
        assert next_plan(following - 1) == {**expected, "status": "awaiting_close", "as_of_utc_ms": following - 1}
        assert next_plan() == expected
        assert {path.name: path.read_bytes() for path in workspace.iterdir()} == before_plan
        invoke("--next-declared-plan", source, error="run the readings plan in the seed archive's workspace")
        inputs = workspace / (following_stem + ".readings.json")
        staged = register([(end, "14"), (following, "17")])
        stage_args = ("--stage-declared-readings", source.name, "--intervals")
        stage_lock = "meter-readings-stage.lock"
        write(meter, register([(end, "13"), (following, "17")]))
        invoke(*stage_args, meter, "--as-of-utc-ms", following - 1, cwd=workspace, error="has not closed")
        invoke(*stage_args, meter, "--as-of-utc-ms", following, cwd=workspace, error="opening registers differ")
        assert {path.name: path.read_bytes() for path in workspace.iterdir()} == before_plan
        write(inputs, register([(end, "13"), (following, "17")]))
        invoke("--next-declared-plan", source.name, "--as-of-utc-ms", following, cwd=workspace,
               error="opening registers differ")
        preserved = inputs.read_bytes()
        write(meter, staged)
        invoke(*stage_args, meter, "--as-of-utc-ms", following, cwd=workspace, error="already staged")
        assert inputs.read_bytes() == preserved
        inputs.unlink()
        csv_temporary = workspace / (following_stem + ".readings.csv.tmp")
        csv_temporary.write_bytes(b"previous staging output")
        invoke(*stage_args, meter, "--as-of-utc-ms", following, cwd=workspace, error="uncertain temporary output")
        assert csv_temporary.read_bytes() == b"previous staging output" and not inputs.exists()
        csv_temporary.unlink()
        staged_result = dict(schema_version=1, begin_utc_ms=end, end_utc_ms=following, as_of_utc_ms=following,
                             predecessor_sha256=digest, readings=inputs.name)
        assert json.loads(invoke(*stage_args, meter, "--as-of-utc-ms", following, cwd=workspace)) == staged_result
        assert inputs.read_bytes() == meter.read_bytes()
        assert next_plan() == {**expected, "status": "ready"}
        assert {path.name for path in workspace.iterdir()} == {*before_plan, inputs.name, stage_lock}
        assert "1 saved" in invoke("--roll-forward", source.name, "--as-of-utc-ms", following, cwd=workspace)
        successor = workspace / (following_stem + ".cmr")
        assert invoke("--open-review", successor, "--previous-cycle", source) == report
        later = next_plan()
        assert later["status"] == "awaiting_close" and later["begin_utc_ms"] == following
        assert later["end_utc_ms"] == utc("2024-04-01T00:00:00")
        assert later["predecessor_sha256"] == hashlib.sha256(successor.read_bytes()).hexdigest()
        assert "Estimated total 7.000000 USD" in invoke("--cycle-history", source.name, cwd=workspace)
        invoice = workspace / (following_stem + ".invoice.json")
        write(invoice, dict(schema_version=1, scope=SCOPE, currency="USD", decimal_places=2, rounding="half_even",
                            cycles=[dict(begin_utc_ms=end, end_utc_ms=following, supply_charge="3.01")]))
        assert "1 saved" in invoke("--reconcile-invoices", source.name, cwd=workspace)
        compared = workspace / (following_stem + ".compared.cmr")
        assert "3.01 USD" in invoke("--open-review", compared, "--previous-cycle", source)
        history = invoke("--cycle-history", source.name, "--with-invoices", cwd=workspace)
        assert "Supply invoice totals cover 1 of 2" in history and "3.01 USD" in history, history
        assert source.read_bytes() == original and successor.read_bytes() == (root / "next.cmr").read_bytes()
        assert json.loads(inputs.read_text()) == staged and invoice.exists()

        statement = ("scope,currency,statement,begin_utc_ms,end_utc_ms,decimal_places,rounding,amount\n"
                     f"{SCOPE},USD,supply,{end},{following},2,half_even,3.01\n").encode("ascii")
        json_invoice = invoice.read_bytes()
        invoice.unlink()
        compared.unlink()
        staged_invoice = invoice.with_suffix(".csv")
        staged_invoice.write_bytes(statement)
        assert "1 saved" in invoke("--reconcile-invoices", source.name, cwd=workspace)
        assert statement in compared.read_bytes()
        staged_invoice.unlink()
        assert "3.01 USD" in invoke("--open-review", compared, "--previous-cycle", source)
        assert "Supply invoice totals cover 1 of 2" in invoke("--cycle-history", source.name, "--with-invoices",
                                                               cwd=workspace)

        watched = root / "ordinary watch"
        watched.mkdir()
        watch_seed = watched / source.name
        watch_seed.write_bytes(original)
        watch_csv = csv_rows((end, "14"), (following, "17")).encode("ascii")
        watch_readings = watched / (following_stem + ".readings.csv")
        csv.write_bytes(watch_csv)
        simultaneous = root / "simultaneous stage"
        simultaneous.mkdir()
        (simultaneous / source.name).write_bytes(original)

        def stage_at_once(path):
            return subprocess.run([cli, "meter-bill", *stage_args, str(path), "--as-of-utc-ms", str(following)],
                                  cwd=simultaneous, capture_output=True, text=True, timeout=15)

        with ThreadPoolExecutor(max_workers=2) as threads:
            outcomes = list(threads.map(stage_at_once, (meter, csv)))
        assert sorted(outcome.returncode for outcome in outcomes) == [0, 3], outcomes
        files = list(simultaneous.glob("cycle-*.readings.*"))
        assert len(files) == 1
        assert files[0].read_bytes() == (watch_csv if files[0].suffix == ".csv" else meter.read_bytes())
        watch_invoice = watched / (following_stem + ".invoice.csv")
        competing = watched / invoice.name
        watch_readings.write_bytes(watch_csv)
        watch_invoice.write_bytes(statement)
        assert json.loads(invoke("--next-declared-plan", source.name, "--as-of-utc-ms", following, cwd=watched)) == {
            **expected, "status": "ready"}
        competing.write_bytes(json_invoice)
        options = ("--roll-forward", source.name, "--as-of-utc-ms", following)
        invoke("--next-declared-plan", source.name, "--as-of-utc-ms", following, cwd=watched,
               error="both JSON and CSV invoices")
        invoke(*options, cwd=watched, error="both JSON and CSV invoices")
        competing.unlink()
        watch_invoice.write_bytes(json_invoice)
        invoke(*options, cwd=watched, error="invalid staged invoice CSV")
        watch_invoice.unlink()
        competing.write_bytes(statement)
        invoke(*options, cwd=watched, error="stage invoice CSV content as a .invoice.csv file")
        competing.unlink()
        watch_readings.unlink()
        assert not list(watched.glob("cycle-*.cmr*"))
        watch_invoice.write_bytes(statement)
        log = watched / "watch.log"
        with log.open("wb") as output:
            watcher = subprocess.Popen([cli, "meter-bill", "--roll-forward", source.name,
                                        "--watch-every-seconds", "1"], cwd=watched, stdout=output,
                                       stderr=subprocess.STDOUT)
            try:
                def await_log(fragment):
                    deadline = time.monotonic() + 8
                    while time.monotonic() < deadline:
                        text = log.read_text(encoding="ascii")
                        if fragment in text:
                            return
                        assert watcher.poll() is None, text
                        time.sleep(0.025)
                    raise AssertionError(log.read_text(encoding="ascii"))

                await_log("waiting for complete meter readings")
                receipt = json.loads(invoke(*stage_args, csv, "--as-of-utc-ms", following, cwd=watched))
                assert receipt == {**staged_result, "readings": watch_readings.name}
                assert csv.read_bytes() == watch_readings.read_bytes() == watch_csv
                await_log("1 saved")
                current = watched / successor.name
                watched_bytes = current.read_bytes()
                assert watch_csv in watched_bytes and statement in watched_bytes
                watched_report = invoke("--open-review", current, "--previous-cycle", watch_seed)
                assert "Cycle estimate at closing 3.000000 USD" in watched_report and "3.01 USD" in watched_report
                current.rename(watched / "saved-by-test.cmr")
                assert watcher.wait(8) == 3 and "previously verified recurring archive" in log.read_text(encoding="ascii")
            finally:
                if watcher.poll() is None:
                    watcher.kill()
                    watcher.wait(5)
        assert watch_seed.read_bytes() == original
        assert (watched / "saved-by-test.cmr").read_bytes() == watched_bytes

        def verify_adjacent(source, readings, closes, expected, name, *extra):
            write(meter, readings)
            report = invoke("--next-cycle-review", source, "--intervals", meter, "--as-of-utc-ms", closes,
                            "--save-review", name, *extra)
            assert expected in report, report
            assert invoke("--open-review", name) == invoke("--open-review", name, "--previous-cycle", source) == report
            return report

        demand = plan(begin, begin, end, UTC, monthly, following)
        demand["schema_version"] = 10
        demand["demand_charge"] = dict(window_minutes=60, offset_minutes=0, published_utc_ms=begin,
                                       rate_per_kw="5", ratchet=dict(lookback_months=1, fraction="0.8"))
        demand["opening"].update(peak_demand_kw="0",
                                  demand_history=[dict(cycle_end_utc_ms=begin, peak_kw="10")])
        demand_seed, demand_report = seed(root / "supply demand", demand,
                                          register([(begin, "10"), (begin + HOUR, "14"), (end, "14")]), end)
        assert "Demand ratchet floor 8.000000 kW" in demand_report
        invoke("--prepare-next-cycle", demand_seed, "--save-tariff", "demand.json")
        demand_draft = json.loads((root / "demand.json").read_text())
        assert demand_draft["confirmed_utc"] == end // 1000
        assert demand_draft["opening"]["peak_demand_kw"] == "0"
        assert demand_draft["opening"]["demand_history"] == [dict(cycle_end_utc_ms=end, peak_kw="4")]
        inherited = verify_adjacent(demand_seed, register([(end, "14"), (end + HOUR, "16"), (following, "16")]),
                                    following, "Cycle estimate at closing 18.000000 USD", "demand.cmr")
        assert "Demand ratchet floor 3.200000 kW" in inherited

        bimonthly = {"bimonthly_start_month": 1, "bimonthly_day": 1, "clock": UTC}
        may = utc("2024-05-01")
        two = plan(begin, begin, following, UTC, bimonthly, may)
        two["schema_version"] = 6
        two["plan"]["tiers"] = "all_units"
        two["plan"]["revisions"][0].update(base_rate_per_kwh="0",
            bands=[dict(through_kwh="100", rate_per_kwh="0.1"), dict(through_kwh=None, rate_per_kwh="0.2")])
        two_seed, two_report = seed(root / "two-month", two, register([(begin, "0"), (following, "180")]), following)
        assert "Cycle estimate at closing 18.000000 USD" in two_report, two_report
        verify_adjacent(two_seed, register([(following, "180"), (may, "420")]),
                        may, "Cycle estimate at closing 48.000000 USD", "bimonthly.cmr")

        end_year, following_year = utc("2025-01-01"), utc("2026-01-01")
        annual = {"annual_month": 1, "annual_day": 1, "clock": UTC}
        year = plan(begin, begin, end_year, UTC, annual, following_year)
        year["schema_version"] = 5
        year["plan"]["tiers"] = "progressive"
        year["plan"]["revisions"][0].update(base_rate_per_kwh="0",
            bands=[dict(through_kwh="100", rate_per_kwh="0.1"), dict(through_kwh=None, rate_per_kwh="0.2")])
        year_seed, year_report = seed(root / "annual", year, register([(begin, "20"), (end_year, "170")]), end_year)
        assert "Cycle estimate at closing 20.000000 USD" in year_report, year_report
        verify_adjacent(year_seed, register([(end_year, "170"), (following_year, "290")]),
                        following_year, "Cycle estimate at closing 14.000000 USD", "annual.cmr")

        def paired(points):
            document = register([(at, imported) for at, imported, _ in points])
            document["schema_version"] = 7
            for row, (_, _, exported) in zip(document["register_readings"], points):
                row["exported_kwh"] = exported
            return document

        exporting = plan(begin, begin, end, UTC, monthly)
        exporting["schema_version"] = 14
        exporting["opening"].update(exported_kwh="0", accrued_export_payment="0")
        exporting["plan"]["export_payment"] = dict(dynamic=[
            dict(begin_utc_ms=begin, end_utc_ms=end, published_utc_ms=begin, rate_per_kwh="0.5"),
        ])
        export_seed, export_report = seed(root / "paired supply and export", exporting,
                                           paired([(begin, "10", "20"), (end, "14", "22")]), end)
        assert "Export payment to date 1.000000 USD" in export_report
        invoke("--prepare-next-cycle", export_seed, "--save-register", "paired-opening.json")
        assert json.loads((root / "paired-opening.json").read_text()) == paired([(end, "14", "22")])
        update = root / "renewal.json"
        new_import = dict(exporting["plan"]["revisions"][0], key="newly-reviewed-period", begin_utc_ms=end,
                          end_utc_ms=following, published_utc_ms=end, base_rate_per_kwh="2")
        new_export = dict(begin_utc_ms=end, end_utc_ms=following, published_utc_ms=end, rate_per_kwh="-0.5")
        write(update, dict(schema_version=2, previous_review_sha256=hashlib.sha256(export_seed.read_bytes()).hexdigest(),
                           confirmed_utc=end // 1000, revisions=[new_import], export_rates=[new_export]))
        paired_successor = paired([(end, "14", "22"), (following, "17", "24")])
        renewed = verify_adjacent(export_seed, paired_successor, following, "Cycle estimate at closing 6.000000 USD",
                                   "paired.cmr", "--declared-rates", update)
        assert "Export payment to date -1.000000 USD" in renewed
        assert update.read_bytes() in (root / "paired.cmr").read_bytes()
        paired_workspace = export_seed.parent
        write(paired_workspace / (following_stem + ".readings.json"), paired_successor)
        staged_update = paired_workspace / (following_stem + ".declared-rates.json")
        staged_update.write_bytes(update.read_bytes())
        assert "1 saved" in invoke("--roll-forward", export_seed.name, "--as-of-utc-ms", following,
                                   cwd=paired_workspace)
        assert (paired_workspace / (following_stem + ".cmr")).read_bytes() == (root / "paired.cmr").read_bytes()
        assert staged_update.read_bytes() == update.read_bytes()

        paired_csv = (f"scope,utc_ms,imported_kwh,exported_kwh\n{SCOPE},{end},14,22\n"
                      f"{SCOPE},{following},17,24").encode("ascii")
        csv.write_bytes(paired_csv)
        csv_report = invoke("--next-cycle-review", export_seed, "--intervals", csv, "--as-of-utc-ms", following,
                            "--declared-rates", update, "--save-review", "paired-csv.cmr")
        assert csv_report == renewed
        csv.write_bytes(paired_csv.replace(b",14,22", b",14,21"))
        invoke("--next-cycle-review", export_seed, "--intervals", csv, "--as-of-utc-ms", following,
               "--declared-rates", update, "--save-review", "wrong-paired-csv.cmr", error="opening registers differ")
        assert not (root / "wrong-paired-csv.cmr").exists()
        csv.unlink()

        csv_workspace = root / "paired CSV workspace"
        csv_workspace.mkdir()
        staged_seed = csv_workspace / export_seed.name
        staged_seed.write_bytes(export_seed.read_bytes())
        json_slot = csv_workspace / (following_stem + ".readings.json")
        csv_slot = csv_workspace / (following_stem + ".readings.csv")
        result_slot = csv_workspace / (following_stem + ".cmr")
        (csv_workspace / (following_stem + ".declared-rates.json")).write_bytes(update.read_bytes())
        write(json_slot, paired_successor)
        csv_slot.write_bytes(paired_csv)
        roll = ("--roll-forward", staged_seed.name, "--as-of-utc-ms", following)
        invoke(*roll, cwd=csv_workspace, error="both JSON and CSV")
        assert not result_slot.exists() and json_slot.exists() and csv_slot.read_bytes() == paired_csv
        json_slot.unlink()
        write(csv_slot, paired_successor)
        invoke(*roll, cwd=csv_workspace, error="invalid staged meter register CSV")
        assert not result_slot.exists()
        csv_slot.write_bytes(paired_csv)
        assert "1 saved" in invoke(*roll, cwd=csv_workspace)
        assert result_slot.read_bytes() == (root / "paired-csv.cmr").read_bytes()
        assert paired_csv in result_slot.read_bytes()
        csv_slot.unlink()
        assert invoke("--open-review", result_slot, "--previous-cycle", staged_seed) == csv_report
        assert "Estimated total 10.000000 USD" in invoke("--cycle-history", staged_seed.name, cwd=csv_workspace)

        explicit = plan(begin, begin, end, UTC)
        explicit["schema_version"] = 1
        explicit_seed, _ = seed(root / "explicit", explicit, register([(begin, "0"), (end, "1")]), end)
        invoke("--prepare-next-cycle", explicit_seed, "--save-tariff", "explicit.json", error="recurring supply reset")
        assert not (root / "explicit.json").exists()
        print("Declared recurring supply CLI: monthly, two-month, annual, watcher, invoice, ratchet and renewal passed")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
