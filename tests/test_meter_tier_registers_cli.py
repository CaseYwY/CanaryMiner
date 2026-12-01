"""Review progressive time-of-use registers through the ordinary meter-bill command."""
from copy import deepcopy
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from test_meter_bill_named_cli import HOUR, SCOPE, calendar, interval, plan, register, utc


def register_tariffs(begin, start, end, following, peak, off_peak):
    clock = {"kind": "utc", "fixed_offset_seconds": 0}
    monthly = {"monthly_day": 1, "clock": clock}
    shared = plan(begin, start, end, clock, monthly, following)
    shared["schema_version"] = 2
    shared["plan"]["tiers"] = "progressive"
    calendar(shared, 22 * 60, 23 * 60)
    revision = shared["plan"]["revisions"][0]
    revision.update(charge_per_civil_day="0", base_rate_per_kwh="0", bands=[
        {"through_kwh": "100", "rate_per_kwh": "1"},
        {"through_kwh": None, "rate_per_kwh": "2"},
    ])
    revision["calendar"][0]["rate_per_kwh"] = "0"

    separate = deepcopy(shared)
    separate["schema_version"] = 21
    separate["plan"]["tier_registers"] = [peak, off_peak]
    separate_revision = separate["plan"]["revisions"][0]
    separate_revision["base_tier_register"] = off_peak
    separate_revision["calendar"][0]["tier_register"] = peak
    # A JSON object's key order does not determine statement register order.
    separate["opening"]["tier_register_kwh"] = {off_peak: "0", peak: "0"}
    return shared, separate


def main(cli):
    begin, end, following = map(utc, ("2024-01-01", "2024-02-01", "2024-03-01"))
    start, change = end - 2 * HOUR, end - HOUR
    peak, off_peak = "private-peak", "private-off-peak"
    shared, separate = register_tariffs(begin, start, end, following, peak, off_peak)
    points = [(start, "800"), (change, "860"), (end, "920")]
    with TemporaryDirectory(prefix="canary-tier-registers-") as folder:
        root = Path(folder)
        rates, meter = root / "private tariff.json", root / "private meter.json"
        checks = 0

        def save(path, value):
            path.write_text(json.dumps(value), encoding="ascii")

        def run(*args, error=None):
            nonlocal checks
            proc = subprocess.run([cli, "meter-bill", *map(str, args)], cwd=root,
                                  capture_output=True, text=True, timeout=15)
            assert all(private not in proc.stdout + proc.stderr for private in
                       (peak, off_peak, SCOPE, rates.name, meter.name, str(root), "FORBIDDEN_DEVICE_SETUP")), proc
            if error:
                assert proc.returncode == 3 and not proc.stdout and error in proc.stderr, proc
            else:
                assert proc.returncode == 0 and proc.stdout and not proc.stderr, proc
            checks += 1
            return proc.stdout

        def review(declaration, readings, cutoff, *extra, error=None):
            save(rates, declaration)
            save(meter, readings)
            return run("--tariff", rates, "--intervals", meter, "--as-of-utc-ms", cutoff, *extra, error=error)

        def balances(report, first, second):
            for number, quantity in enumerate((first, second), 1):
                assert f"Tier register {number} (declaration order): {quantity}.000000 kWh" in report, report

        loads = interval(start, end, "60000")
        legacy = review(shared, loads, end)
        assert "Cycle estimate at closing 140.000000 USD" in legacy and "Tier register " not in legacy
        result = review(separate, loads, end)
        balances(result, 60, 60)
        assert "Cycle estimate at closing 120.000000 USD" in result

        carried = deepcopy(separate)
        carried["opening"].update(imported_kwh="110", tier_register_kwh={off_peak: "20", peak: "90"})
        partial = review(carried, register([(start, "800"), (change, "820")]), change)
        balances(partial, 110, 20)
        assert "Provisional cycle estimate 30.000000 USD" in partial

        # Physical import deltas require a reading wherever positive usage changes register.
        review(separate, register([points[0], points[2]]), end, error="tier register boundary")
        zero = review(separate, register([(start, "800"), (end, "800")]), end)
        balances(zero, 0, 0)
        assert "Cycle estimate at closing 0.000000 USD" in zero
        earlier = review(separate, register(points[:2]), change, "--save-review", "prefix.cmr")
        balances(earlier, 60, 0)
        assert "Provisional cycle estimate 60.000000 USD" in earlier
        prefix = root / "prefix.cmr"
        original = prefix.read_bytes()
        save(meter, register(points))
        extended = run("--extend-review", prefix, "--intervals", meter, "--as-of-utc-ms", end,
                       "--save-review", "extended.cmr")
        assert sha256(original).hexdigest() in extended and prefix.read_bytes() == original
        balances(extended, 60, 60)
        assert "Cycle estimate at closing 120.000000 USD" in extended
        assert run("--open-review", "extended.cmr") == extended
        assert run("--open-review", prefix) == earlier

        # At the old cutoff the calendar row was not published. Its later appearance changes
        # the saved register balances although the prefix's dollar amount is still 60.
        late = deepcopy(separate)
        late["confirmed_utc"] = end // 1000
        late["plan"]["revisions"][0]["calendar"][0]["published_utc_ms"] = end
        before = review(late, register(points[:2]), change, "--save-review", "early.cmr")
        balances(before, 0, 60)
        assert "Provisional cycle estimate 60.000000 USD" in before
        after = review(late, register(points[:2]), end)
        balances(after, 60, 0)
        assert "Provisional cycle estimate 60.000000 USD" in after
        save(meter, register(points))
        run("--extend-review", "early.cmr", "--intervals", meter, "--as-of-utc-ms", end,
            "--save-review", "refused.cmr", error="new cutoff would change")
        assert not (root / "refused.cmr").exists()
        assert run("--open-review", "early.cmr") == before

        run("--prepare-next-cycle", "extended.cmr", "--save-tariff", "next.json")
        renewed = json.loads((root / "next.json").read_bytes())
        opening = renewed["opening"]
        assert renewed["schema_version"] == 21 and renewed["plan"]["tier_registers"] == [peak, off_peak]
        assert opening["tier_register_kwh"] == {peak: "0", off_peak: "0"} and opening["imported_kwh"] == "0"
        assert (opening["through_utc_ms"], opening["cycle_end_utc_ms"]) == (end, following)
        run("--prepare-next-cycle", "extended.cmr", "--save-register", "next-meter.json")
        assert json.loads((root / "next-meter.json").read_bytes()) == register([(end, "920")])
        save(meter, register([(end, "920"), (end + HOUR, "980"), (following, "980")]))
        successor = run("--next-cycle-review", "extended.cmr", "--intervals", meter, "--as-of-utc-ms", following,
                        "--save-review", "successor.cmr")
        balances(successor, 0, 60)
        assert "Cycle estimate at closing 60.000000 USD" in successor
        assert run("--open-review", "successor.cmr", "--previous-cycle", "extended.cmr") == successor

        expired = deepcopy(separate)
        expired["opening"]["through_utc_ms"] = begin
        previous_rate = expired["plan"]["revisions"][0]
        previous_rate["end_utc_ms"] = end
        review(expired, register([(begin, "800"), *points]), end, "--save-review", "expired.cmr")
        previous_digest = sha256((root / "expired.cmr").read_bytes()).hexdigest()
        next_readings = register([(end, "920"), (end + HOUR, "980"), (following, "980")])
        save(root / f"cycle-{following}.readings.json", next_readings)
        plan_args = ("--next-declared-plan", "expired.cmr", "--as-of-utc-ms", following)
        assert json.loads(run(*plan_args))["status"] == "awaiting_rates"
        next_rate = {**previous_rate, "key": "new-schedule", "begin_utc_ms": end, "end_utc_ms": following}
        update = {"schema_version": 1, "confirmed_utc": end // 1000, "previous_review_sha256": previous_digest,
                  "revisions": [next_rate]}
        update_file = root / f"cycle-{following}.declared-rates.json"
        save(update_file, update)
        assert json.loads(run(*plan_args))["status"] == "ready"
        run("--roll-forward", "expired.cmr", "--as-of-utc-ms", following)
        renewed_report = run("--open-review", f"cycle-{following}.cmr", "--previous-cycle", "expired.cmr")
        balances(renewed_report, 0, 60)
        assert "Cycle estimate at closing 60.000000 USD" in renewed_report

        for ids, opening_balances, base_key in (
            ([peak, peak], {peak: "0", off_peak: "0"}, off_peak),
            ([peak, off_peak], {peak: "0"}, off_peak),
            ([peak, off_peak], {peak: "0", off_peak: "1"}, off_peak),
            ([peak, off_peak], {peak: "0", off_peak: "0"}, "unknown"),
        ):
            invalid = deepcopy(separate)
            invalid["plan"]["tier_registers"] = ids
            invalid["opening"]["tier_register_kwh"] = opening_balances
            invalid["plan"]["revisions"][0]["base_tier_register"] = base_key
            review(invalid, loads, end, error="invalid")
        print(f"Independent tier registers passed {checks} ordinary meter-bill command cases.")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
