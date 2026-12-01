"""Compare complete modeled meter loads through the ordinary offline meter-bill command."""
from copy import deepcopy
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from test_meter_apparent_cli import paired as apparent_registers, samples, tariff as apparent_tariff
from test_meter_bill_named_cli import HOUR, SCOPE, interval, plan, register, utc
from test_meter_demand_cli import UTC, modeled
from test_meter_export_cli import export_tariff, net_power, paired as export_registers
from test_meter_restricted_credit_cli import credit_tariff
from test_meter_tier_registers_cli import register_tariffs


def main(cli):
    begin, end, following = map(utc, ("2024-01-01", "2024-02-01", "2024-03-01"))
    start, change = end - 2 * HOUR, end - HOUR
    peak, off_peak = "private-peak", "private-off-peak"
    _, separate = register_tariffs(begin, start, end, following, peak, off_peak)
    baseline = interval(start, end, "60000")
    mining = modeled((start, change, "120000"), (change, end, "60000"))

    with TemporaryDirectory(prefix="canary-load-comparison-") as folder:
        root = Path(folder)
        tariff, base_file, mining_file = (root / f"private-file-{name}.json" for name in ("电价", "家庭", "加矿机"))
        options = ("--tariff", tariff, "--without-mining", base_file, "--with-mining", mining_file,
                   "--as-of-utc-ms", start)
        private = (str(root), root.name, "private-file-", SCOPE, peak, off_peak, "synthetic-supplier",
                   "synthetic-territory", "synthetic-combined", "synthetic-opening", "synthetic-change",
                   separate["source_reference"], "FORBIDDEN_DEVICE_SETUP")
        checks = 0

        def store(path, value):
            if isinstance(value, bytes):
                path.write_bytes(value)
            else:
                path.write_text(json.dumps(value), encoding="ascii")

        def snapshot():
            return {p.relative_to(root): p.read_bytes() if p.is_file() else None for p in root.rglob("*")}

        def run(args, code):
            nonlocal checks
            before = snapshot()
            result = subprocess.run([cli, "meter-bill", *map(str, args)], cwd=root, capture_output=True,
                                    text=True, encoding="utf-8", errors="replace", timeout=15)
            assert snapshot() == before, result
            assert all(value not in result.stdout + result.stderr for value in private), result
            assert result.returncode == code, result
            if code:
                assert result.stderr and not result.stdout, result
            else:
                assert result.stdout and not result.stderr, result
            checks += 1
            return result

        def compare(declaration, base, added, expected=None, *, cutoff=start, reason=None):
            for path, value in ((tariff, declaration), (base_file, base), (mining_file, added)):
                store(path, value)
            result = run((*options[:-1], cutoff), 3 if expected is None else 0)
            if reason:
                assert reason in result.stderr, result
            if expected is not None:
                currency = declaration["plan"]["currency"]
                lines = [line for line in result.stdout.splitlines()
                         if line.startswith(("Without mining:", "With mining:", "Incremental charge:"))]
                assert lines == [f"{label}: {amount} {currency}" for label, amount in zip(
                    ("Without mining", "With mining", "Incremental charge"), expected)], result.stdout

        help_text = run(("--help",), 0).stdout
        assert "Load forecast: both modeled power files" in help_text
        assert "Historical comparison: add --octopus-rates FILE" in help_text

        # The baseline spans both registers in one row. Mining crosses only the peak threshold.
        compare(separate, baseline, mining, (120, 200, 80))
        compare(separate, mining, baseline, (200, 120, -80))
        split = modeled((start, change, "60000"), (change, end, "60000"))
        compare(separate, split, baseline, (120, 120, 0))

        # Both scenarios inherit the register balances. The remaining charges exclude the accrued $11.
        carried = deepcopy(separate)
        carried["opening"].update(imported_kwh="110", accrued_subtotal="11",
                                  tier_register_kwh={peak: "90", off_peak: "20"})
        compare(carried, baseline, mining, (170, 290, 120))

        # The historical decision cannot use a declaration confirmed after it.
        late = deepcopy(separate)
        late["confirmed_utc"] = start // 1000 + 1
        revision = late["plan"]["revisions"][0]
        revision["calendar"][0]["published_utc_ms"] = start + 1000
        unknown = "tariff declaration, opening or rate was not known at the decision time"
        compare(late, baseline, mining, reason=unknown)
        compare(late, baseline, mining, (120, 200, 80), cutoff=start + 1000)
        compare(separate, baseline, mining, cutoff=start - 1, reason=unknown)
        compare(separate, baseline, mining, cutoff=253402300799999, reason="invalid decision time")

        apparent = apparent_tariff(start, change, minutes=60)
        low_va = samples((start, change, "8000", {"power_factor": "0.8"}))
        high_va = samples((start, change, "12000", {"average_va": "15000"}))
        compare(apparent, low_va, high_va, (58, 87, 29))
        compare(apparent, low_va, interval(start, change))
        compare(apparent, apparent_registers((start, "0", "0"), (change, "8", "10")), high_va,
                reason="modeled power intervals")

        export = export_tariff(start, change)
        sell = net_power((start, change, "-2000"))
        buy = net_power((start, change, "1000"))
        compare(export, sell, buy, (-2, 3, 5))
        compare(export, sell, export_registers((start, "0", "0"), (change, "1", "0")),
                reason="modeled power intervals")

        credit = credit_tariff(start, start, change, [(end, "20")])
        credit["plan"]["cycle_charge"] = "5"
        compare(credit, interval(start, change, "10000"), interval(start, change, "30000"), (5, 15, 10))
        credit["confirmed_utc"] = begin // 1000
        credit["plan"]["revisions"][0]["published_utc_ms"] = begin
        compare(credit, interval(start, change, "10000"), interval(start, change, "30000"),
                cutoff=start - 1, reason=unknown)

        # A small rate makes both displayed totals round alike. Subtract the exact charges first.
        small = plan(start, start, change, UTC)
        small["schema_version"] = 1
        small["plan"]["revisions"][0]["base_rate_per_kwh"] = "0.0006"
        compare(small, interval(start, change, "1"), interval(start, change, "2"),
                ("0.000001", "0.000001", "0.000001"))
        # A clean cycle opening and already published rate allow a decision before the cycle.
        small["confirmed_utc"] = begin // 1000
        small["plan"]["currency"] = "EUR"
        small["plan"]["revisions"][0]["published_utc_ms"] = begin
        compare(small, interval(start, change, "10000"), interval(start, change, "15000"),
                ("0.006", "0.009", "0.003"), cutoff=start - 1)

        for bad, reason in (
            ({**baseline, "scope": "other-" + SCOPE}, "scope"),
            (interval(start + 1, end), "gap or overlap"), (interval(start - 1, end), "gap or overlap"),
            (interval(start, end - 1), "complete remainder"), (interval(start, end + 1), "past the end"),
            (modeled((start, change, "1"), (change + 1, end, "1")), "gap or overlap"),
            (modeled((start, change, "1"), (change - 1, end, "1")), "gap or overlap"),
            (interval(start, end, "-1"), "invalid meter interval"),
            (register([(start, "5"), (end, "125")]), "modeled power intervals"),
            (f"scope,utc_ms,imported_kwh\n{SCOPE},{start},5\n{SCOPE},{end},125\n".encode("ascii"),
             "modeled power intervals"),
            ({**baseline, "schema_version": 8}, "invalid interval"), (b'{"schema_version":', "invalid interval"),
        ):
            compare(separate, baseline, bad, reason=reason)
        compare(separate, interval(start, end - 1), mining)
        invalid_tariff = deepcopy(separate)
        del invalid_tariff["opening"]["tier_register_kwh"][peak]
        compare(invalid_tariff, baseline, mining)

        for path, value in ((tariff, separate), (base_file, baseline), (mining_file, mining)):
            store(path, value)
        for index in range(0, len(options), 2):
            run(options[:index] + options[index + 2:], 2)
            run(options + options[index:index + 2], 2)
        for extra in (("--intervals", mining_file), ("--invoice", mining_file), ("--prepaid", mining_file),
                      ("--octopus-rates", tariff, "--cycles", "1"), ("--allow-public-rates",), ("--open-review", tariff),
                      ("--save-review", "private-file-out.cmr"), ("--save-tariff", "private-file-out.json"),
                      ("--roll-forward", base_file), ("--confirm-electricity-import",), ("--pool", "private-file-pool")):
            run(options + extra, 2)
        run(options + ("--octopus-rates", tariff), 3)  # This declared-power tariff cannot price a historical Octopus cycle.
        for bad in ("0", "-1", "1.5", "private-file-cutoff"):
            run((*options[:-1], bad), 2)
        base_file.unlink()
        run(options, 3)
        print(f"Meter load comparison passed {checks} ordinary meter-bill command cases.")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
