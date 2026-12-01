"""Check multi-cycle forecasts through the offline meter-bill CLI."""
from copy import deepcopy
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from test_meter_bill_named_cli import HOUR, SCOPE, interval, plan, utc
from test_meter_demand_cli import UTC, modeled
from test_meter_export_cli import export_tariff, net_power
from test_meter_restricted_credit_cli import credit_tariff


def main(cli):
    begin, close, end, year_end = map(utc, ("2024-01-01", "2024-02-01", "2024-03-01", "2025-01-01"))
    start = close - HOUR
    monthly = {"monthly_day": 1, "clock": UTC}
    credit = credit_tariff(begin, start, close, [(end + 1, "10")], UTC, monthly, end)

    with TemporaryDirectory(prefix="canary-forecast-") as directory:
        root = Path(directory)
        tariff, baseline, mining = (root / f"private-{name}.json" for name in ("plan", "baseline", "mining"))
        args = ("--tariff", tariff, "--without-mining", baseline, "--with-mining", mining, "--as-of-utc-ms", start)
        checks = 0

        def store(policy, without, with_load):
            for path, document in ((tariff, policy), (baseline, without), (mining, with_load)):
                path.write_text(json.dumps(document, separators=(",", ":")), encoding="ascii")

        def snapshot():
            return {p.relative_to(root): p.read_bytes() if p.is_file() else None for p in root.rglob("*")}

        def run(options, code=0, reason=None, timeout=15):
            nonlocal checks
            before = snapshot()
            result = subprocess.run([cli, "meter-bill", *map(str, options)], cwd=root, capture_output=True,
                                    text=True, encoding="utf-8", errors="replace", timeout=timeout)
            assert snapshot() == before, result
            assert all(value not in result.stdout + result.stderr for value in
                       (root.name, "private-", SCOPE, credit["source_reference"], "FORBIDDEN_DEVICE_SETUP")), result
            assert result.returncode == code, result
            if code:
                assert result.stderr and not result.stdout, result
                if reason:
                    assert reason in result.stderr, result
                assert all(label not in result.stderr for label in
                           ("Without mining:", "With mining:", "Incremental charge:")), result
            else:
                assert result.stdout and not result.stderr, result
            checks += 1
            return result.stdout

        def expect(report, amounts, horizon_end, cycles, horizon_start=start):
            lines = report.splitlines()
            labels = ("Without mining:", "With mining:", "Incremental charge:")
            assert [line for line in lines if line.startswith(labels)] == [
                f"{label} {amount} USD" for label, amount in zip(labels, amounts)], report
            assert f"[{horizon_start}, {horizon_end})" in report, report
            if cycles > 1:
                assert f"Supply cycles: {cycles}" in lines, report
                assert sum(line.startswith("Cycle ") for line in lines) == cycles, report
            else:
                assert not any(line.startswith(("Supply cycles:", "Cycle ")) for line in lines), report

        first_base, first_mining = interval(start, close, "5000"), interval(start, close, "15000")
        store(credit, first_base, first_mining)
        one = run(args)
        expect(one, (0, 5, 5), close, 1)
        assert run((*args, "--cycles", 1)) == one

        # A $10 credit survives both closes. January uses $5 vs $10, leaving $5 vs $0 for February.
        # February imports 10 kWh in each profile, with different row boundaries.
        base = modeled((start, close + 2 * HOUR, "5000"), (close + 2 * HOUR, end, "0"))
        added = modeled((start, close, "15000"), (close, close + HOUR, "4000"),
                        (close + HOUR, close + 2 * HOUR, "6000"), (close + 2 * HOUR, end, "0"))
        two = (*args, "--cycles", 2)
        store(credit, base, added)
        report = run(two)
        expect(report, (5, 15, 10), end, 2)
        assert [line for line in report.splitlines() if line.startswith("Cycle ")] == [
            f"Cycle 1 [{start}, {close}): without mining 0 USD, with mining 5 USD",
            f"Cycle 2 [{close}, {end}): without mining 5 USD, with mining 10 USD",
        ], report
        store(credit, added, base)
        expect(run(two), (15, 5, -10), end, 2)

        # January's opening includes its cycle fee. The February reset posts the next fee.
        flat = plan(begin, start, close, UTC, monthly, year_end)
        flat["schema_version"] = 2
        flat["opening"].update(imported_kwh="7", accrued_subtotal="9")
        flat["plan"]["cycle_charge"] = "2"
        smooth = interval(start, end, "1000")
        segmented = modeled((start, close, "1000"), (close, close + HOUR, "1000"), (close + HOUR, end, "1000"))
        store(flat, smooth, segmented)
        # One January hour, 696 February hours, and the $2 February fee.
        expect(run(two), (699, 699, 0), end, 2)

        # A single export row crosses the reset. The other profile buys 1 kWh in January only.
        export = export_tariff(begin, close, UTC, monthly, end)
        export["opening"]["through_utc_ms"] = start
        store(export, net_power((start, end, "-1000")), net_power((start, close, "1000"), (close, end, "0")))
        expect(run(two), (-697, 3, 700), end, 2)

        # Each displayed cycle rounds $0.0000004 to zero. The two exact amounts sum to $0.0000008.
        small = plan(begin, start, close, UTC, monthly, end)
        small["schema_version"] = 2
        small["plan"]["revisions"][0]["base_rate_per_kwh"] = "0.0004"
        store(small, modeled((start, close + HOUR, "1"), (close + HOUR, end, "0")),
              modeled((start, close + HOUR, "2"), (close + HOUR, end, "0")))
        expect(run(two), ("0.000001", "0.000002", "0.000001"), end, 2)

        quiet = interval(start, year_end, "0")
        store(flat, quiet, quiet)
        expect(run((*args, "--cycles", 12)), (22, 22, 0), year_end, 12)

        for bad in (
            interval(start, close),
            interval(start, end - 1),
            interval(start, end + 1),
            modeled((start, close + HOUR, "1000"), (close + HOUR + 1, end, "1000")),
            modeled((start, close + HOUR, "1000"), (close + HOUR - 1, end, "1000")),
        ):
            store(flat, smooth, bad)
            run(two, 3)
            store(flat, bad, smooth)
            run(two, 3)

        explicit = plan(begin, start, close, UTC, "explicit_cycle_only", end)
        explicit["schema_version"] = 1
        store(explicit, first_base, first_mining)
        expect(run((*args, "--cycles", 1)), (5, 15, 10), close, 1)
        store(explicit, smooth, smooth)
        run(two, 3, reason="saved tariff does not define all requested supply cycles")

        first_only = deepcopy(flat)
        first_rate = first_only["plan"]["revisions"][0]
        first_rate["end_utc_ms"] = close
        store(first_only, smooth, smooth)
        run(two, 3, reason="cycle 2:")
        # The new declaration becomes available when the second rate is published and confirmed.
        published = start + 1000
        first_only["confirmed_utc"] = published // 1000
        first_only["plan"]["revisions"].append(dict(first_rate, key="synthetic-feb-rate", begin_utc_ms=close,
                                                     end_utc_ms=end, published_utc_ms=published))
        store(first_only, smooth, smooth)
        run((*args[:-1], published - 1, "--cycles", 2), 3, reason="not known at the decision time")
        expect(run((*args[:-1], published, "--cycles", 2)), (699, 699, 0), end, 2)

        for invalid in ("0", "13", "-1", "+2", "02", "1.5", "2x", "99999999999999999999"):
            run((*args, "--cycles", invalid), 2)
        run((*args, "--cycles"), 2)
        run((*two, "--cycles", "2"), 2)
        run(("--tariff", tariff, "--intervals", baseline, "--as-of-utc-ms", start, "--cycles", "1"), 2)

        # A leap year's 8,784 hourly rows exceed the ordinary 8,192-row limit.
        def curve(left, right, count, watts):
            step = (right - left) // count
            return modeled(*((left + i * step, right if i == count - 1 else left + (i + 1) * step, watts)
                             for i in range(count)))

        whole_year = plan(begin, begin, close, UTC, monthly, year_end)
        whole_year["schema_version"] = 2
        annual = (*args[:-1], begin, "--cycles", 12)
        hourly = curve(begin, year_end, 8784, "1000")
        capped = curve(begin, year_end, 18432, "2000")
        store(whole_year, hourly, capped)
        file_limit = 1792 * 1024
        original = mining.read_bytes()
        assert len(original) < file_limit
        mining.write_bytes(original.ljust(file_limit, b" "))
        expect(run(annual, timeout=60), (8784, 17568, 8784), year_end, 12, begin)
        with mining.open("ab") as stream:
            stream.write(b" ")
        run(annual, 3, timeout=60)
        store(whole_year, curve(begin, year_end, 18433, "1000"), capped)
        run(annual, 3, timeout=60)
        store(whole_year, curve(begin, close, 8193, "1000"), interval(begin, close))
        run((*args[:-1], begin, "--cycles", 1), 3)
        print(f"Multi-cycle profiles passed {checks} ordinary meter-bill command cases.")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
