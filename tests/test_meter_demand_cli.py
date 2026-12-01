"""Demand-window and peak-charge coverage through the ordinary meter-bill entry point."""
import copy
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import time

from test_meter_bill_named_cli import BUNDLE, HOUR, SCOPE, named, plan, register, utc

MINUTE = 60000
UTC = {"kind": "utc", "fixed_offset_seconds": 0}


def declaration(begin, end, clock=UTC, reset="explicit_cycle_only", rates_end=None, minutes=15):
    value = plan(begin, begin, end, clock, reset, rates_end)
    value["schema_version"] = 9
    value["demand_charge"] = {
        "window_minutes": minutes, "offset_minutes": 0, "published_utc_ms": begin, "rate_per_kw": "5",
    }
    value["opening"]["peak_demand_kw"] = "0"
    return value


def modeled(*intervals):
    return {"schema_version": 1, "scope": SCOPE, "intervals": [
        {"begin_utc_ms": a, "end_utc_ms": b, "average_watts": power} for a, b, power in intervals
    ]}

def eligible(begin, end, weekdays=127, months=4095, date=None, included=True):
    return dict(begin_minute=begin, end_minute=end, weekday_mask=weekdays, month_mask=months,
                date=date, eligible=included)

def concurrent(value, second_rule):
    value = copy.deepcopy(value)
    value["schema_version"] = 18
    value["demand_charges"] = [
        {"key": "private-facility", "rule": value.pop("demand_charge")},
        {"key": "private-time", "rule": copy.deepcopy(second_rule)},
    ]
    value["opening"]["demand_peaks"] = [
        {"key": "private-facility", "peak": value["opening"].pop("peak_demand_kw")},
        {"key": "private-time", "peak": "0"},
    ]
    return value

def main(cli, bundle=None, clock_fixture=None):
    with TemporaryDirectory(prefix="canary-demand-meter-") as directory:
        root = Path(directory)
        if bundle:
            installed = root / "installed \u03a9"
            installed.mkdir()
            cli = Path(shutil.copy2(cli, installed / cli.name))
            shutil.copytree(bundle, installed / BUNDLE)
        tariff, meter = root / "private tariff.json", root / "private meter.json"
        checks = 0

        def write(path, doc):
            path.write_text(json.dumps(doc), encoding="ascii")

        def run(*args, error=None, cwd=root, env=None):
            nonlocal checks
            result = subprocess.run([cli, "meter-bill", *map(str, args)], cwd=cwd,
                                    capture_output=True, text=True, timeout=20, env=env)
            assert all(x not in result.stdout + result.stderr for x in (SCOPE, tariff.name, meter.name))
            if error:
                assert result.returncode == 3 and not result.stdout and error in result.stderr, result
            else:
                assert result.returncode == 0 and result.stdout and not result.stderr, result
            checks += 1
            return result.stdout

        def review(policy, source, cutoff, archive=None, error=None):
            write(tariff, policy)
            write(meter, source)
            args = ["--tariff", tariff, "--intervals", meter, "--as-of-utc-ms", cutoff]
            if archive:
                args += ["--save-review", archive]
            return run(*args, error=error)

        def totals(text, peak, amount):
            assert f"Peak demand {peak} kW" in text, text
            assert f"Cycle estimate at closing {amount} USD" in text, text

        def prepare(source, option, output, error=None):
            result = run("--prepare-next-cycle", source, option, output, error=error)
            return result if error else json.loads((root / output).read_text(encoding="ascii"))

        def continue_cycle(source, readings, cutoff, output, error=None, extra=()):
            write(meter, readings)
            return run("--next-cycle-review", source, "--intervals", meter, "--as-of-utc-ms", cutoff,
                       "--save-review", output, *extra, error=error)

        if bundle:
            # Repeated local 01:00 hours remain distinct UTC demand windows, with one cycle-wide peak.
            begin = utc("2024-11-03T04:00:00")
            end = begin + 4 * HOUR
            policy = declaration(begin, end, named("America/New_York"), minutes=60)
            readings = register([(begin, "0"), (begin + HOUR, "1"), (begin + 2 * HOUR, "5"),
                                 (begin + 3 * HOUR, "13"), (end, "13")])
            report = review(policy, readings, end, archive="named.cmr")
            totals(report, "8.000000", "53.000000")
            assert "Reviewed IANA time database 2026e" in report
            assert run("--open-review", "named.cmr") == report
            both = concurrent(policy, dict(policy["demand_charge"], rate_per_kw="3",
                                           eligible_periods=[eligible(60, 120)]))
            report = review(both, readings, end, archive="concurrent-fold.cmr")
            totals(report, "8.000000", "77.000000")
            assert "Combined demand charge before subtotal multiplier 64.000000 USD" in report
            assert run("--open-review", "concurrent-fold.cmr") == report
            policy["schema_version"] = 17
            policy["demand_charge"]["eligible_periods"] = [eligible(60, 120)]
            # Both occurrences of 01:00 are eligible. The following local hour is excluded.
            folded = register([(begin, "0"), (begin + HOUR, "1"), (begin + 2 * HOUR, "5"),
                               (begin + 3 * HOUR, "13"), (end, "40")])
            report = review(policy, folded, end, archive="fold.cmr")
            totals(report, "8.000000", "80.000000")
            assert run("--open-review", "fold.cmr") == report

            spring = utc("2024-03-10T06:00:00")
            spring_end = spring + 2 * HOUR
            policy = declaration(spring, spring_end, named("America/New_York"), minutes=60)
            policy["schema_version"] = 17
            policy["demand_charge"]["eligible_periods"] = [eligible(120, 180)]
            # The complete local 02:00 hour does not exist.
            totals(review(policy, register([(spring, "0"), (spring_end, "30")]), spring_end),
                   "0.000000", "30.000000")
            policy["demand_charge"]["eligible_periods"] = [eligible(120, 210)]
            review(policy, modeled((spring, spring_end, "4000")), spring_end, error="saved tariff declaration")

            start = utc("2024-11-01T03:00:00")
            month_close, finish = start + HOUR, start + 2 * HOUR
            independent = declaration(start, finish, minutes=60)
            independent.update(schema_version=20, demand_reset_policy=dict(monthly_day=1, clock=named("America/New_York")))
            independent["opening"].update(peak_demand_kw="3", demand_billing=dict(
                imported_kwh="3", posted_subtotal="0", time_database_version="2026e"))
            readings = register([(start, "0"), (month_close, "0"), (finish, "2")])
            report = review(independent, readings, finish, archive="independent-named.cmr")
            assert "Reviewed IANA time database 2026e" in report
            assert f"Open demand month [{month_close}, " in report
            assert "Open-month peak demand 2.000000 kW" in report
            assert "Cycle estimate at closing 17.000000 USD" in report
            assert run("--open-review", "independent-named.cmr") == report

            october, november, december = (utc(f"2024-{month}-15") for month in ("10", "11", "12"))
            oct_begin = utc("2024-10-01T04:00:00")
            nov_begin = utc("2024-11-01T04:00:00")
            dec_begin = utc("2024-12-01T05:00:00")
            daylight = declaration(october, november, reset=dict(monthly_day=15, clock=UTC),
                                   rates_end=december, minutes=60)
            daylight.update(schema_version=20, demand_reset_policy=independent["demand_reset_policy"])
            daylight["demand_charge"]["ratchet"] = dict(lookback_months=1, fraction="0.5")
            daylight["opening"].update(
                peak_demand_kw="3", demand_history=[dict(cycle_end_utc_ms=oct_begin, peak_kw="4")],
                demand_billing=dict(imported_kwh="3", posted_subtotal="0", time_database_version="2026e"),
            )
            first_rows = register([(october, "0"), (nov_begin, "0"), (november - HOUR, "0"), (november, "2")])
            review(daylight, first_rows, november, archive="named-prior.cmr")
            daylight_next = prepare("named-prior.cmr", "--save-tariff", "named-next.json")
            assert daylight_next["opening"]["demand_billing"]["time_database_version"] == "2026e"
            assert daylight_next["opening"]["demand_history"] == [dict(cycle_end_utc_ms=nov_begin, peak_kw="3")]
            report = review(daylight_next, register([(november, "2"), (dec_begin, "2"), (december, "2")]), december)
            assert "Cycle estimate at closing 10.000000 USD" in report and f"Open demand month [{dec_begin}, " in report
            direct = continue_cycle("named-prior.cmr", register([(november, "2"), (dec_begin, "2"),
                                                                 (december, "2")]), december, "named-following.cmr")
            assert direct[direct.index("\nCycle 1 "):] == report[report.index("\nCycle 1 "):]
            assert run("--open-review", "named-following.cmr", "--previous-cycle", "named-prior.cmr") == direct
        else:
            begin = utc("2024-01-01")
            cut, end = begin + 5 * MINUTE, begin + 15 * MINUTE
            policy = declaration(begin, end)
            power = modeled((begin, cut, "12000"), (cut, end, "0"))
            use = register([(begin, "0"), (cut, "1"), (end, "1")])
            expected = review(policy, power, end, archive="demand.cmr")
            totals(expected, "4.000000", "21.000000")
            assert "Imported usage 1.000000 kWh" in expected
            assert "Demand charge before subtotal multiplier 20.000000 USD" in expected
            tariff.unlink()
            meter.unlink()
            assert run("--open-review", "demand.cmr") == expected
            totals(review(policy, use, end), "4.000000", "21.000000")

            short = declaration(begin, end, minutes=5)
            totals(review(short, power, end), "12.000000", "61.000000")
            totals(review(short, use, end), "12.000000", "61.000000")
            boundary = "demand requires complete aligned windows"
            review(short, register([(begin, "0"), (end, "1")]), end, error=boundary)
            review(policy, modeled((begin, cut, "12000")), cut, error=boundary)

            shifted = declaration(begin + MINUTE, end + MINUTE)
            shifted["demand_charge"]["offset_minutes"] = 1
            totals(review(shifted, register([(begin + MINUTE, "0"), (end + MINUTE, "1")]), end + MINUTE),
                   "4.000000", "21.000000")
            shifted["demand_charge"]["offset_minutes"] = 0
            review(shifted, register([(begin + MINUTE, "0"), (end + MINUTE, "1")]), end + MINUTE,
                   error="saved tariff declaration")

            # Billing quantity rounding must not change the physical peak.
            halfway, rounded_end = begin + HOUR // 2, begin + HOUR
            rounded = declaration(begin, rounded_end, minutes=30)
            rounded["plan"]["rounding"] = "meter_import_half_hour_kwh_half_even_2"
            report = review(rounded, register([(begin, "0"), (halfway, "0.005"), (rounded_end, "0.02")]),
                            rounded_end)
            totals(report, "0.030000", "0.170000")
            assert "Billed usage 0.020000 kWh" in report

            # Contracted capacity charges once per cycle. Only peak demand above it uses the excess rate.
            contracted = declaration(begin, rounded_end, minutes=30)
            contracted["schema_version"] = 19
            contracted["demand_charge"].update(rate_per_kw="4", contracted_capacity=dict(capacity="10", rate_per_unit="2"))
            steps = [(begin, "0"), (halfway, "4"), (rounded_end, "10")]
            prefix = review(contracted, register(steps[:2]), halfway, archive="capacity-prefix.cmr")
            assert "Provisional cycle estimate 24.000000 USD" in prefix
            assert "Excess demand fee 0.000000 USD" in prefix
            prefix_bytes = (root / "capacity-prefix.cmr").read_bytes()
            write(meter, register(steps))
            extended = run("--extend-review", "capacity-prefix.cmr", "--intervals", meter,
                           "--as-of-utc-ms", rounded_end, "--save-review", "capacity-final.cmr")
            totals(extended, "12.000000", "38.000000")
            assert "Contracted capacity 10.000000 kW" in extended
            assert "Contracted capacity fee 20.000000 USD" in extended and "Excess demand fee 8.000000 USD" in extended
            assert run("--open-review", "capacity-final.cmr") == extended
            assert (root / "capacity-prefix.cmr").read_bytes() == prefix_bytes
            totals(review(contracted, register([(begin, "0"), (rounded_end, "0")]), rounded_end),
                   "0.000000", "20.000000")
            review({**contracted, "schema_version": 9}, register(steps), rounded_end, error="saved tariff declaration")

            taxed_capacity = copy.deepcopy(contracted)
            taxed_capacity["opening"].update(through_utc_ms=halfway, imported_kwh="4",
                                              accrued_subtotal="4", peak_demand_kw="8",
                                              tax_bases=dict(energy="4", daily_fee="0", cycle_fee="0",
                                                             demand="20", billed_kwh="0"))
            taxed_capacity["plan"]["tax_periods"] = [dict(
                begin_utc_ms=begin, end_utc_ms=rounded_end, published_utc_ms=begin,
                rules=[dict(key="demand-tax", kind="fraction", rate="0.1", components=["demand"],
                            included_in=[], prior_taxes=[])])]
            totals(review(taxed_capacity, register(steps[1:]), rounded_end), "12.000000", "40.800000")
            taxed_capacity["opening"]["tax_bases"]["demand"] = "0"
            review(taxed_capacity, register(steps[1:]), rounded_end, error="saved tariff declaration")

            mixed_capacity = concurrent(contracted, dict(window_minutes=30, offset_minutes=0,
                                                        published_utc_ms=begin, rate_per_kw="1"))
            mixed_capacity["schema_version"] = 19
            totals(review(mixed_capacity, register(steps), rounded_end), "12.000000", "50.000000")
            apparent_capacity = copy.deepcopy(contracted)
            rule = apparent_capacity["demand_charge"]
            rule["rate_per_kva"] = rule.pop("rate_per_kw")
            rule["power_factor_va_places"] = None
            apparent_capacity["opening"]["peak_demand_kva"] = apparent_capacity["opening"].pop("peak_demand_kw")
            paired = modeled((begin, halfway, "8000"), (halfway, rounded_end, "12000"))
            paired["schema_version"] = 4
            for row, va in zip(paired["intervals"], ("11000", "15000")):
                row["average_va"] = va
            report = review(apparent_capacity, paired, rounded_end)
            assert "Contracted capacity 10.000000 kVA" in report and "Cycle estimate at closing 50.000000 USD" in report

            jan, feb, mar = (utc(f"2024-{month}-01T00:00:00") for month in ("01", "02", "03"))
            recurring_capacity = declaration(jan, feb, reset=dict(monthly_day=1, clock=UTC), rates_end=mar, minutes=30)
            recurring_capacity["schema_version"] = 19
            recurring_capacity["demand_charge"]["contracted_capacity"] = dict(capacity="10", rate_per_unit="2")
            report = review(recurring_capacity, register([(jan, "0"), (feb, "0"), (mar, "0")]), mar)
            assert report.count("Cycle estimate at closing 20.000000 USD") == 2, report
            history_capacity = declaration(feb, mar, reset=dict(monthly_day=1, clock=UTC), minutes=30)
            history_capacity["schema_version"] = 19
            history_capacity["demand_charge"].update(rate_per_kw="4",
                contracted_capacity=dict(capacity="10", rate_per_unit="2"),
                ratchet=dict(lookback_months=1, fraction="0.75"))
            history_capacity["opening"]["demand_history"] = [dict(cycle_end_utc_ms=feb, peak_kw="20")]
            report = review(history_capacity, register([(feb, "0"), (mar, "0")]), mar)
            totals(report, "0.000000", "40.000000")
            assert "Billable demand 15.000000 kW" in report and "Excess demand fee 20.000000 USD" in report

            jan15, feb15, mar15 = (utc(f"2024-{month}-15T00:00:00") for month in ("01", "02", "03"))
            jan_close, feb_close = (utc(day) for day in ("2024-01-31T23:00:00", "2024-02-29T23:00:00"))
            independent = declaration(jan15, feb15, reset=dict(monthly_day=15, clock=UTC), rates_end=mar15, minutes=30)
            independent.update(schema_version=20, demand_reset_policy=dict(
                monthly_day=1, clock=dict(kind="fixed_standard", fixed_offset_seconds=3600)))
            independent["demand_charge"].update(rate_per_kw="4",
                contracted_capacity=dict(capacity="10", rate_per_unit="2"))
            independent["opening"].update(peak_demand_kw="12", demand_billing=dict(
                imported_kwh="6", posted_subtotal="0", time_database_version="explicit-fixed-clock"))
            before_close = jan_close - HOUR
            monthly_steps = [(jan15, "0"), (before_close, "0"), (jan_close, "0"), (feb15 - HOUR // 2, "0"),
                             (feb15, "8"), (feb_close, "8"), (mar15, "8")]
            report = review(independent, register(monthly_steps[:2]), before_close)
            assert "Posted demand fees in this supply cycle 0.000000 USD" in report
            assert "Open-month peak demand 12.000000 kW" in report
            partial = review(independent, register(monthly_steps[:3]), jan_close, archive="independent-prefix.cmr")
            assert "Provisional cycle estimate 28.000000 USD" in partial
            assert "Open-month peak demand 0.000000 kW" in partial
            assert run("--open-review", "independent-prefix.cmr") == partial
            original = (root / "independent-prefix.cmr").read_bytes()
            report = review(independent, register(monthly_steps), mar15)
            assert "Posted demand fees in this supply cycle 28.000000 USD" in report
            assert "Cycle estimate at closing 36.000000 USD" in report
            assert "Open-month peak demand 16.000000 kW" in report
            assert "Posted demand fees in this supply cycle 44.000000 USD" in report
            assert "Cycle estimate at closing 44.000000 USD" in report
            extended = run("--extend-review", "independent-prefix.cmr", "--intervals", meter,
                           "--as-of-utc-ms", mar15, "--save-review", "independent-extended.cmr")
            predecessor = f"Extends verified meter coverage through {jan_close} UTC ms "
            assert sum(line.startswith(predecessor) for line in extended.splitlines()) == 1
            assert [line for line in extended.splitlines() if not line.startswith(predecessor)] == report.splitlines()
            assert run("--open-review", "independent-extended.cmr") == extended
            assert (root / "independent-prefix.cmr").read_bytes() == original

            first = "independent-first.cmr"
            review(independent, register(monthly_steps[:5]), feb15, archive=first)
            first_bytes = (root / first).read_bytes()
            tariff_name = "following-tariff.json"
            following = prepare(first, "--save-tariff", tariff_name)
            next_opening = following["opening"]
            assert following["plan"] == independent["plan"]
            assert following["confirmed_utc"] == independent["confirmed_utc"]
            assert next_opening["key"] == "meter-next-" + hashlib.sha256(first_bytes).hexdigest()
            assert next_opening["cycle_begin_utc_ms"] == next_opening["through_utc_ms"] == feb15
            assert next_opening["cycle_end_utc_ms"] == mar15
            assert next_opening["imported_kwh"] == next_opening["accrued_subtotal"] == "0"
            assert next_opening["demand_billing"]["imported_kwh"] == "8"
            assert next_opening["demand_billing"]["posted_subtotal"] == "0"
            assert next_opening["peak_demand_kw"] == "16"
            register_seed = prepare(first, "--save-register", "following-register.json")
            assert register_seed == register(monthly_steps[4:5])
            register_seed["register_readings"].extend(register(monthly_steps[5:])["register_readings"])
            second = review(following, register_seed, mar15, archive="independent-second.cmr")
            first_next_cycle = report[report.index("\nCycle 2 "):].replace("\nCycle 2 ", "\nCycle 1 ", 1)
            assert second[second.index("\nCycle 1 "):] == first_next_cycle
            assert run("--open-review", "independent-second.cmr") == second

            direct_output = "direct-next.cmr"
            direct = continue_cycle(first, register_seed, mar15, direct_output)
            assert direct[direct.index("\nCycle 1 "):] == first_next_cycle
            assert f"Previous declared supply cycle closed at {feb15}" in direct
            assert hashlib.sha256(first_bytes).hexdigest() in direct
            assert run("--open-review", direct_output) == direct
            assert run("--open-review", direct_output, "--previous-cycle", first) == direct
            run("--open-review", direct_output, "--previous-cycle", "independent-prefix.cmr",
                error="checksum differs")
            saved = (root / direct_output).read_bytes()
            assert saved.startswith(b"CANARY-METER-REVIEW-7\n")
            continue_cycle(first, register_seed, mar15, direct_output, error="existing archive was preserved")
            assert (root / direct_output).read_bytes() == saved

            expired_policy = copy.deepcopy(independent)
            old_rate = expired_policy["plan"]["revisions"][0]
            old_rate["end_utc_ms"] = feb15
            expired_seed = root / "expired-schedule.cmr"
            review(expired_policy, register(monthly_steps[:5]), feb15, archive=expired_seed.name)
            expired_bytes = expired_seed.read_bytes()
            update_path = root / "private renewed rates.json"
            new_rate = dict(old_rate, key="synthetic-next-rate", begin_utc_ms=feb15, end_utc_ms=mar15,
                            published_utc_ms=feb15, base_rate_per_kwh="3")
            update = dict(schema_version=1, previous_review_sha256=hashlib.sha256(expired_bytes).hexdigest(),
                          confirmed_utc=feb15 // 1000, revisions=[new_rate])
            write(update_path, update)
            next_registers = register([(feb15, "8"), (feb15 + HOUR // 2, "10"),
                                       (feb_close, "10"), (mar15, "10")])
            continue_cycle(expired_seed, next_registers, mar15, "unpriced-next.cmr",
                           error="do not cover the next supply cycle")
            renewed = continue_cycle(expired_seed, next_registers, mar15, "priced-next.cmr",
                                     extra=("--declared-rates", update_path))
            assert "Posted demand fees in this supply cycle 44.000000 USD" in renewed
            assert "Cycle estimate at closing 50.000000 USD" in renewed
            assert run("--open-review", "priced-next.cmr", "--previous-cycle", expired_seed) == renewed
            assert expired_seed.read_bytes() == expired_bytes
            renewed_bytes = (root / "priced-next.cmr").read_bytes()
            assert renewed_bytes.startswith(b"CANARY-METER-REVIEW-9\n")
            assert update_path.read_bytes() in renewed_bytes
            body = renewed_bytes[:-65]
            source_part = str(len(update_path.read_bytes())).encode("ascii") + b"\n" + update_path.read_bytes()
            edited = body.replace(b"\n1\n1\n" + source_part, b"\n1\n2\n" + source_part, 1)
            assert edited != body and len(edited) == len(body)
            (root / "changed-retired-count.cmr").write_bytes(edited + hashlib.sha256(edited).hexdigest().encode("ascii") + b"\n")
            assert run("--open-review", "changed-retired-count.cmr") == renewed
            run("--open-review", "changed-retired-count.cmr", "--previous-cycle", expired_seed,
                error="saved retired rate count differs from the previous schedule")
            altered_source = body.replace(b'"base_rate_per_kwh": "3"', b'"base_rate_per_kwh": "4"', 1)
            assert altered_source != body and len(altered_source) == len(body)
            (root / "changed-rate-source.cmr").write_bytes(
                altered_source + hashlib.sha256(altered_source).hexdigest().encode("ascii") + b"\n")
            run("--open-review", "changed-rate-source.cmr",
                error="saved declared rate update differs from the reviewed rate schedule")

            run("--prepare-next-cycle", expired_seed, "--save-tariff", "renewed-tariff.json",
                "--declared-rates", update_path)
            prepared = json.loads((root / "renewed-tariff.json").read_bytes())
            assert prepared["plan"]["revisions"] == [new_rate]
            assert prepared["opening"]["peak_demand_kw"] == "16"
            assert prepared["opening"]["demand_billing"]["imported_kwh"] == "8"
            assert prepared["confirmed_utc"] == update["confirmed_utc"]
            # The prior format keeps both rates, including a row wholly before the new cycle.
            prepared["plan"]["revisions"].insert(0, old_rate)
            legacy_tariff = json.dumps(prepared, separators=(",", ":")).encode("ascii") + b"\n"
            _, saved_cutoff, length, parts = body.split(b"\n", 3)
            legacy_tail = parts[int(length):].replace(b"\n1\n1\n" + source_part, b"\n1\n" + source_part, 1)
            legacy_body = (b"CANARY-METER-REVIEW-8\n" + saved_cutoff + b"\n" +
                           str(len(legacy_tariff)).encode("ascii") + b"\n" + legacy_tariff + legacy_tail)
            (root / "legacy-renewed-rates.cmr").write_bytes(
                legacy_body + hashlib.sha256(legacy_body).hexdigest().encode("ascii") + b"\n")
            assert run("--open-review", "legacy-renewed-rates.cmr", "--previous-cycle", expired_seed) == renewed
            for changes, revision_changes, problem in (
                ({"previous_review_sha256": "0" * 64}, {}, "different previous review"),
                ({"confirmed_utc": mar15 // 1000 + 1}, {}, "outside the review cutoff"),
                ({}, {"begin_utc_ms": feb15 - MINUTE}, "contiguously"),
                ({}, {"begin_utc_ms": feb15 + MINUTE}, "contiguously"),
                ({}, {"end_utc_ms": mar15 - MINUTE}, "do not cover the next supply cycle"),
                ({}, {"end_utc_ms": mar15 + MINUTE}, "contiguously"),
                ({}, {"published_utc_ms": feb15 + MINUTE}, "invalid or unpublished"),
                ({}, {"key": old_rate["key"]}, "key matches a preceding rate revision"),
            ):
                write(update_path, dict(update, **changes, revisions=[dict(new_rate, **revision_changes)]))
                continue_cycle(expired_seed, next_registers, mar15, "refused-renewal.cmr",
                               error=problem, extra=("--declared-rates", update_path))
                assert not (root / "refused-renewal.cmr").exists()
            write(update_path, update)

            effective = utc("2024-02-20T00:00:00")
            midcycle_policy = copy.deepcopy(expired_policy)
            midcycle_policy["plan"]["revisions"][0]["end_utc_ms"] = effective
            midcycle_seed = root / "partial-next-schedule.cmr"
            review(midcycle_policy, register(monthly_steps[:5]), feb15, archive=midcycle_seed.name)
            write(update_path, dict(update, previous_review_sha256=hashlib.sha256(midcycle_seed.read_bytes()).hexdigest(),
                                    confirmed_utc=effective // 1000, revisions=[dict(
                                        new_rate, begin_utc_ms=effective, published_utc_ms=effective)]))
            before_and_after = register([(feb15, "8"), (feb15 + HOUR // 2, "10"), (effective, "10"),
                                         (effective + HOUR // 2, "11"), (feb_close, "11"), (mar15, "11")])
            report = continue_cycle(midcycle_seed, before_and_after, mar15, "midcycle-renewal.cmr",
                                    extra=("--declared-rates", update_path))
            assert "Cycle estimate at closing 49.000000 USD" in report
            assert (root / "midcycle-renewal.cmr").read_bytes().startswith(b"CANARY-METER-REVIEW-8\n")
            assert run("--open-review", "midcycle-renewal.cmr", "--previous-cycle", midcycle_seed) == report
            historical_policy = copy.deepcopy(expired_policy)
            historical_policy["demand_charge"]["ratchet"] = dict(lookback_months=1, fraction="0.5")
            historical_policy["opening"]["demand_history"] = [dict(
                cycle_end_utc_ms=utc("2023-12-31T23:00:00"), peak_kw="12")]
            history_seed = root / "expired-schedule-with-floor.cmr"
            review(historical_policy, register(monthly_steps[:5]), feb15, archive=history_seed.name)
            confirmed = utc("2024-01-20T00:00:00")
            write(update_path, dict(update, previous_review_sha256=hashlib.sha256(history_seed.read_bytes()).hexdigest(),
                                    confirmed_utc=confirmed // 1000, revisions=[dict(new_rate, published_utc_ms=confirmed)]))
            report = continue_cycle(history_seed, next_registers, mar15, "renewed-with-floor.cmr",
                                    extra=("--declared-rates", update_path))
            renewed_floor = (root / "renewed-with-floor.cmr").read_bytes()
            assert update_path.read_bytes() in renewed_floor
            assert f'"confirmed_utc":{jan_close // 1000}'.encode("ascii") in renewed_floor
            assert run("--open-review", "renewed-with-floor.cmr", "--previous-cycle", history_seed) == report
            progressive_policy = copy.deepcopy(expired_policy)
            progressive_policy["plan"]["tiers"] = "progressive"
            progressive_policy["plan"]["revisions"][0]["bands"] = [
                dict(through_kwh="10", rate_per_kwh="0.1"), dict(through_kwh=None, rate_per_kwh="0.2")]
            progressive_seed = root / "expired-progressive-schedule.cmr"
            review(progressive_policy, register(monthly_steps[:5]), feb15, archive=progressive_seed.name)
            progressive_update = dict(update, previous_review_sha256=hashlib.sha256(
                progressive_seed.read_bytes()).hexdigest())
            for threshold, problem in (("1", "cannot change import tier thresholds"),
                                       ("10.00", "do not cover the next supply cycle"), ("10", None)):
                write(update_path, dict(progressive_update, revisions=[dict(new_rate, bands=[
                    dict(through_kwh=threshold, rate_per_kwh="0.25"), dict(through_kwh=None, rate_per_kwh="0.5")])]))
                report = continue_cycle(progressive_seed, next_registers, mar15, "progressive-next.cmr",
                                        extra=("--declared-rates", update_path), error=problem)
                if problem:
                    assert not (root / "progressive-next.cmr").exists()
                else:
                    assert "Cycle estimate at closing 50.500000 USD" in report
                    assert run("--open-review", "progressive-next.cmr", "--previous-cycle", progressive_seed) == report
            all_units = copy.deepcopy(expired_policy)
            all_units["plan"]["tiers"] = "all_units"
            all_units["plan"]["revisions"][0]["bands"] = [dict(through_kwh=None, rate_per_kwh="0.1")]
            all_units_seed = root / "all-units-expired-schedule.cmr"
            review(all_units, register(monthly_steps[:5]), feb15, archive=all_units_seed.name)
            write(update_path, dict(update, previous_review_sha256=hashlib.sha256(all_units_seed.read_bytes()).hexdigest()))
            continue_cycle(all_units_seed, next_registers, mar15, "all-units-renewal.cmr",
                           error="all-units tariffs require a single rate revision",
                           extra=("--declared-rates", update_path))
            at_capacity = copy.deepcopy(expired_policy)
            at_capacity["plan"]["revisions"] = [
                dict(old_rate, key=f"synthetic-rate-{number}", begin_utc_ms=jan15 + number * 24 * HOUR,
                     end_utc_ms=jan15 + (number + 1) * 24 * HOUR if number < 15 else feb15)
                for number in range(16)
            ]
            capacity_seed = root / "expired-schedule-at-capacity.cmr"
            review(at_capacity, register(monthly_steps[:5]), feb15, archive=capacity_seed.name)
            capacity_bytes = capacity_seed.read_bytes()
            capacity_update = dict(update, previous_review_sha256=hashlib.sha256(capacity_bytes).hexdigest())
            write(update_path, capacity_update)
            recycled = continue_cycle(capacity_seed, next_registers, mar15, "rolled-rate-window.cmr",
                                      extra=("--declared-rates", update_path))
            assert "Cycle estimate at closing 50.000000 USD" in recycled
            assert run("--open-review", "rolled-rate-window.cmr", "--previous-cycle", capacity_seed) == recycled
            assert capacity_seed.read_bytes() == capacity_bytes
            over_capacity = copy.deepcopy(at_capacity)
            over_capacity["plan"]["revisions"] = [
                dict(old_rate, key=f"synthetic-active-{number}",
                     begin_utc_ms=jan15 if number == 0 else feb15 + number * 24 * HOUR,
                     end_utc_ms=feb15 + (number + 1) * 24 * HOUR)
                for number in range(16)
            ]
            active_seed = root / "active-schedule-at-capacity.cmr"
            review(over_capacity, register(monthly_steps[:5]), feb15, archive=active_seed.name)
            active_bytes = active_seed.read_bytes()
            write(update_path, dict(update, previous_review_sha256=hashlib.sha256(active_bytes).hexdigest(),
                                    revisions=[dict(new_rate, begin_utc_ms=feb15 + 16 * 24 * HOUR)]))
            continue_cycle(active_seed, next_registers, mar15, "too-many-rates.cmr",
                           error="exceed the tariff revision limit", extra=("--declared-rates", update_path))
            capacity_dir = root / "full rate schedule watch"
            capacity_dir.mkdir()
            (capacity_dir / "seed.cmr").write_bytes(active_bytes)
            (capacity_dir / f"cycle-{mar15}.readings.json").write_bytes(meter.read_bytes())
            run("--roll-forward", "seed.cmr", "--watch-every-seconds", "1", cwd=capacity_dir,
                error="reached its rate revision limit")
            assert not (capacity_dir / f"cycle-{mar15}.cmr").exists()
            split_clock = dict(kind="fixed_standard", fixed_offset_seconds=-6 * 3600)
            split_open, split_close, split_next = (instant + 6 * HOUR for instant in (jan15, feb15, mar15))
            split_policy = copy.deepcopy(expired_policy)
            split_policy["reset_policy"].update(clock=split_clock, daily_fee_allocation="prorate_by_cycle_minutes")
            split_policy["opening"].update(cycle_begin_utc_ms=split_open, cycle_end_utc_ms=split_close,
                                           through_utc_ms=split_open)
            early = dict(old_rate, begin_utc_ms=jan15, end_utc_ms=feb15, charge_per_civil_day="2")
            midnight = dict(old_rate, key="split-midnight", begin_utc_ms=feb15, end_utc_ms=split_close,
                            charge_per_civil_day="4")
            split_policy["plan"]["revisions"] = [early, midnight]
            split_seed = root / "split-midnight-seed.cmr"
            review(split_policy, register([(split_open, "0"), (split_close, "0")]),
                   split_close, archive=split_seed.name)
            split_update = dict(new_rate, key="split-next", begin_utc_ms=split_close, end_utc_ms=split_next,
                                charge_per_civil_day="8")
            write(update_path, dict(update, previous_review_sha256=hashlib.sha256(split_seed.read_bytes()).hexdigest(),
                                    revisions=[split_update]))
            run("--prepare-next-cycle", split_seed, "--save-tariff", "split-midnight-tariff.json",
                "--declared-rates", update_path)
            split_draft = json.loads((root / "split-midnight-tariff.json").read_bytes())
            assert split_draft["plan"]["revisions"] == [midnight, split_update]
            split_report = continue_cycle(split_seed, register([(split_close, "0"), (split_next, "0")]),
                                          split_next, "split-midnight-next.cmr", extra=("--declared-rates", update_path))
            assert "Cycle estimate at closing 249.000000 USD" in split_report
            assert run("--open-review", "split-midnight-next.cmr", "--previous-cycle", split_seed) == split_report
            write(update_path, update)

            renewal_workspace = root / "renewal-workspace"
            renewal_workspace.mkdir()
            shutil.copyfile(expired_seed, renewal_workspace / "seed.cmr")
            renewal_stem = f"cycle-{mar15}"
            staged_readings = renewal_workspace / (renewal_stem + ".readings.json")
            if clock_fixture:
                unstaged = root / "private-unstaged-readings.json"
                write(unstaged, next_registers)
                stop_at_sync = dict(os.environ, LD_PRELOAD=str(clock_fixture),
                                    CANARY_TEST_STOP_AND_FAIL_DIRECTORY_SYNC=str(renewal_workspace))
                run("--stage-declared-readings", "seed.cmr", "--intervals", unstaged, "--as-of-utc-ms", mar15,
                    cwd=renewal_workspace, env=stop_at_sync, error="readings staging publication or cleanup is uncertain")
                assert staged_readings.read_bytes() == unstaged.read_bytes()
                assert not staged_readings.with_suffix(".json.tmp").exists()
            else:
                write(staged_readings, next_registers)
            staged_rates = renewal_workspace / (renewal_stem + ".declared-rates.json")
            plan_args = ("--next-declared-plan", "seed.cmr", "--as-of-utc-ms", mar15)
            rate_plan = json.loads(run(*plan_args, cwd=renewal_workspace))
            assert rate_plan["status"] == "awaiting_rates" and rate_plan["rates_json"] == staged_rates.name
            assert rate_plan["predecessor_sha256"] == hashlib.sha256(expired_bytes).hexdigest()
            assert not (renewal_workspace / "meter-billing.lock").exists()
            write(staged_rates, update)
            assert json.loads(run(*plan_args, cwd=renewal_workspace)) == {**rate_plan, "status": "ready"}
            assert not (renewal_workspace / (renewal_stem + ".cmr")).exists()
            if clock_fixture:
                interleaved = root / "stage-reader-interleaving"
                interleaved.mkdir()
                shutil.copyfile(expired_seed, interleaved / "seed.cmr")
                shutil.copyfile(staged_rates, interleaved / staged_rates.name)
                input_slot = interleaved / staged_readings.name
                gate = input_slot.with_suffix(".json.hold")
                gate.touch()
                fixture = dict(os.environ, LD_PRELOAD=str(clock_fixture))
                writer_env = dict(fixture, CANARY_TEST_STAGE_PAUSE_UNLINK=str(input_slot))
                reader_env = dict(fixture, CANARY_TEST_STAGE_RESUME_ON_READ=str(input_slot))
                writer = subprocess.Popen([cli, "meter-bill", "--stage-declared-readings", "seed.cmr", "--intervals",
                                           unstaged, "--as-of-utc-ms", str(mar15)], cwd=interleaved, env=writer_env,
                                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
                try:
                    deadline = time.monotonic() + 5
                    while not input_slot.exists() and writer.poll() is None and time.monotonic() < deadline:
                        time.sleep(0.01)
                    assert input_slot.exists()
                    assert "0 verified, 1 saved" in run("--roll-forward", "seed.cmr", "--as-of-utc-ms", mar15,
                                                       cwd=interleaved, env=reader_env)
                finally:
                    gate.unlink(missing_ok=True)
                    stdout, stderr = writer.communicate(timeout=10)
                assert writer.returncode == 0 and not stderr, (stdout, stderr)
                assert input_slot.read_bytes() == unstaged.read_bytes()
                assert not input_slot.with_suffix(".json.tmp").exists()
                unstaged.unlink()

                successor = renewal_workspace / (renewal_stem + ".cmr")
                held_successor = successor.with_suffix(".cmr.held")
                candidate = (root / "priced-next.cmr").read_bytes()
                held_successor.write_bytes(candidate)
                publishing = dict(os.environ, LD_PRELOAD=str(clock_fixture),
                                  CANARY_TEST_PUBLISH_ON_INVOICE_INPUT=str(staged_rates),
                                  CANARY_TEST_PUBLISH_SUCCESSOR_ON_INVOICE=str(successor))
                run(*plan_args, cwd=renewal_workspace, env=publishing,
                    error="the recurring archive chain changed during planning")
                assert successor.read_bytes() == candidate and not held_successor.exists()
                assert not (renewal_workspace / "meter-billing.lock").exists()
                assert not successor.with_suffix(".cmr.tmp").exists()
                successor.unlink()
                replacement = dict(update, revisions=[dict(new_rate, base_rate_per_kwh="5")])
                held = staged_rates.with_suffix(".json.held")
                write(held, replacement)
                temporary = renewal_workspace / (renewal_stem + ".cmr.tmp")
                env = dict(os.environ, LD_PRELOAD=str(clock_fixture),
                           CANARY_TEST_ARCHIVE_TEMP_ON_FSYNC=str(temporary),
                           CANARY_TEST_REPLACE_STAGED_ON_FSYNC=str(staged_rates))
                run("--roll-forward", "seed.cmr", "--as-of-utc-ms", mar15, cwd=renewal_workspace,
                    env=env, error="staged declared rates changed before archive publication")
                assert json.loads(staged_rates.read_bytes()) == replacement
                assert not temporary.exists() and not (renewal_workspace / (renewal_stem + ".cmr")).exists()
                write(staged_rates, update)
            assert "0 verified, 1 saved" in run("--roll-forward", "seed.cmr", "--as-of-utc-ms", mar15,
                                              cwd=renewal_workspace)
            staged_rates.unlink()
            assert run("--open-review", renewal_stem + ".cmr", "--previous-cycle", "seed.cmr",
                       cwd=renewal_workspace) == renewed
            history = run("--cycle-history", "seed.cmr", cwd=renewal_workspace)
            assert "2 verified cycles" in history
            assert (renewal_workspace / "seed.cmr").read_bytes() == expired_bytes
            renewed_slot = renewal_workspace / (renewal_stem + ".cmr")
            saved_renewal = renewed_slot.read_bytes()
            april_close = utc("2024-04-15T00:00:00")
            april_slot = renewal_workspace / f"cycle-{april_close}.cmr"
            write(april_slot.with_suffix(".readings.json"), register([(mar15, "10"), (april_close, "10")]))
            april_rates = april_slot.with_suffix(".declared-rates.json")
            write(april_rates, dict(update, previous_review_sha256=hashlib.sha256(saved_renewal).hexdigest(),
                                   confirmed_utc=mar15 // 1000, revisions=[dict(new_rate, key="synthetic-april",
                                       begin_utc_ms=mar15, end_utc_ms=april_close, published_utc_ms=mar15)]))
            write(april_slot.with_suffix(".invoice.json"),
                  dict(schema_version=1, scope=SCOPE, currency="USD", decimal_places=2, rounding="half_even",
                       cycles=[dict(begin_utc_ms=mar15, end_utc_ms=april_close, supply_charge="20")]))
            assert "1 verified, 1 saved" in run("--roll-forward", "seed.cmr", "--as-of-utc-ms", april_close,
                                              cwd=renewal_workspace)
            april_rates.unlink()
            assert april_slot.read_bytes().startswith(b"CANARY-METER-REVIEW-9\n")
            april_review = run("--open-review", april_slot, "--previous-cycle", renewed_slot, cwd=renewal_workspace)
            assert "Cycle estimate at closing 20.000000 USD" in april_review and "(match)" in april_review
            assert "3 verified cycles" in run("--cycle-history", "seed.cmr", "--with-invoices", cwd=renewal_workspace)
            assert renewed_slot.read_bytes() == saved_renewal

            late_invoice = root / "late-invoice.json"
            write(late_invoice, dict(schema_version=1, scope=SCOPE, currency="USD", decimal_places=2,
                                     rounding="half_even", cycles=[dict(begin_utc_ms=feb15, end_utc_ms=mar15,
                                                                         supply_charge="44")]))
            invoiced = run("--open-review", direct_output, "--invoice", late_invoice,
                           "--save-review", "direct-invoice.cmr", "--previous-cycle", first)
            assert "(match)" in invoiced
            assert run("--open-review", "direct-invoice.cmr", "--previous-cycle", first) == invoiced
            assert (root / direct_output).read_bytes() == saved

            # A shift preserves every interval difference. Recompute the archive checksum
            # to exercise the predecessor boundary check rather than the checksum guard.
            shifted = register([(at, "9") for at, _ in monthly_steps[4:]])
            position = saved.index(b"\n", saved.index(b"\n") + 1) + 1
            end_of_length = saved.index(b"\n", position)
            position = end_of_length + 1 + int(saved[position:end_of_length])
            end_of_length = saved.index(b"\n", position)
            end_of_readings = end_of_length + 1 + int(saved[position:end_of_length])
            shifted_bytes = json.dumps(shifted).encode("ascii")
            rewritten = (saved[:position] + str(len(shifted_bytes)).encode("ascii") + b"\n" +
                         shifted_bytes + saved[end_of_readings:-65])
            (root / "shifted-review.cmr").write_bytes(rewritten + hashlib.sha256(rewritten).hexdigest().encode() + b"\n")
            run("--open-review", "shifted-review.cmr", error="opening registers differ")

            workspace = root / "declared workspace"
            workspace.mkdir()
            apr15, may15 = utc("2024-04-15"), utc("2024-05-15")
            recurring = copy.deepcopy(independent)
            recurring["plan"]["revisions"][0]["end_utc_ms"] = may15
            write(tariff, recurring)
            write(meter, register(monthly_steps[:5]))
            run("--tariff", tariff, "--intervals", meter, "--as-of-utc-ms", feb15,
                "--save-review", "seed.cmr", cwd=workspace)
            seed = workspace / "seed.cmr"
            seed_bytes = seed.read_bytes()
            history_args = ("--cycle-history", seed.name)
            roll_args = ("--roll-forward", seed.name)
            # A history read, including an empty successor chain, never takes a write lease.
            assert "1 verified cycle)" in run(*history_args, cwd=workspace)
            assert sorted(item.name for item in workspace.iterdir()) == ["seed.cmr"]
            assert "Invoice reviews available for 0 of 1" in run(*history_args, "--with-invoices", cwd=workspace)
            run(*roll_args, "--confirm-electricity-import", cwd=workspace, error="requires an Octopus cycle")
            run("--roll-forward", seed, error="in the seed archive's workspace")
            assert not (root / "meter-billing.lock").exists()
            assert "waiting for the cycle to close" in run(*roll_args, "--as-of-utc-ms", feb15, cwd=workspace)
            assert f"Next closing {mar15} UTC ms" in run(*roll_args, cwd=workspace)
            second_stem, third_stem = (f"cycle-{date}" for date in (mar15, apr15))
            second_archive = workspace / (second_stem + ".cmr")
            third_archive = workspace / (third_stem + ".cmr")
            second_inputs = workspace / (second_stem + ".readings.json")
            third_inputs = workspace / (third_stem + ".readings.json")
            write(second_inputs, shifted)
            run(*roll_args, cwd=workspace, error="opening registers differ")
            assert not second_archive.exists()
            write(second_inputs, register_seed)
            shutil.copyfile(late_invoice, workspace / (second_stem + ".invoice.json"))
            write(third_inputs, register([(mar15, "8"), (apr15 - HOUR, "8")]))
            run(*roll_args, "--as-of-utc-ms", apr15, cwd=workspace, error="complete readings for exactly one")
            assert second_archive.is_file() and not third_archive.exists()
            second_bytes = second_archive.read_bytes()
            invoiced = run("--open-review", second_archive, "--previous-cycle", seed, cwd=workspace)
            assert "(match)" in invoiced
            write(third_inputs, register([(mar15, "8"), (apr15, "8")]))
            resumed = run(*roll_args, "--as-of-utc-ms", apr15, cwd=workspace)
            assert "1 verified, 1 saved" in resumed
            assert run("--open-review", third_archive, "--previous-cycle", second_archive,
                       cwd=workspace).count("Cycle estimate at closing 20.000000 USD") == 1
            assert seed.read_bytes() == seed_bytes and second_archive.read_bytes() == second_bytes
            history = run(*history_args, cwd=workspace)
            assert "3 verified cycles)" in history
            assert f"[{feb15}, {mar15}) UTC ms: 44.000000 USD (archived invoice comparison)" in history
            assert "Estimated total 100.000000 USD" in history
            assert "2 verified, 0 saved" in run(*roll_args, cwd=workspace)

            invoice_history_args = (*history_args, "--with-invoices")
            reconcile = ("--reconcile-invoices", seed.name)
            seed_invoice_doc = dict(schema_version=1, scope=SCOPE, currency="USD", decimal_places=2,
                                    rounding="half_even", cycles=[dict(begin_utc_ms=jan15, end_utc_ms=feb15,
                                                                        supply_charge="35")])
            third_invoice_doc = dict(seed_invoice_doc, cycles=[dict(begin_utc_ms=mar15, end_utc_ms=apr15,
                                                                      supply_charge="21")])
            seed_invoice_staged = workspace / f"cycle-{feb15}.invoice.json"
            third_invoice_staged = workspace / (third_stem + ".invoice.json")
            seed_comparison = workspace / f"cycle-{feb15}.compared.cmr"
            third_comparison = workspace / (third_stem + ".compared.cmr")
            staged_future = workspace / f"cycle-{may15}.invoice.json"
            write(seed_invoice_staged, seed_invoice_doc)
            write(third_invoice_staged, {})
            write(staged_future, third_invoice_doc)
            read_only = run(*invoice_history_args, cwd=workspace)
            assert "Invoice reviews available for 1 of 3" in read_only
            assert not seed_comparison.exists()
            third_bytes = third_archive.read_bytes()
            run(*reconcile, cwd=workspace, error="invoice")
            assert seed_comparison.is_file() and not third_comparison.exists()
            write(third_invoice_staged, third_invoice_doc)
            assert "1 saved, 2 already compared, 0 without a staged invoice" in run(*reconcile, cwd=workspace)
            assert "0 saved, 3 already compared" in run(*reconcile, cwd=workspace)
            assert seed.read_bytes() == seed_bytes and second_archive.read_bytes() == second_bytes
            assert third_archive.read_bytes() == third_bytes
            assert not (workspace / (second_stem + ".compared.cmr")).exists()
            assert staged_future.exists() and not (workspace / f"cycle-{may15}.compared.cmr").exists()
            staged_future.unlink()
            assert "Previous declared supply cycle closed" in run(
                "--open-review", third_comparison, "--previous-cycle", second_archive, cwd=workspace)
            with_invoices = run(*invoice_history_args, cwd=workspace)
            assert "Invoice reviews available for 3 of 3" in with_invoices
            assert "Supply invoice totals cover 3 of 3" in with_invoices
            assert "Stated supply charges total 100.00 USD" in with_invoices
            assert "Total difference (calculated minus invoice) 0.00 USD" in with_invoices
            assert "Calculated above invoice: 1 cycle, 1.00 USD total" in with_invoices
            assert "Calculated below invoice: 1 cycle, 1.00 USD total" in with_invoices
            assert "(late invoice comparison)" in with_invoices
            write(third_invoice_staged, seed_invoice_doc)
            run(*reconcile, cwd=workspace, error="staged invoice differs")
            write(third_invoice_staged, third_invoice_doc)

            # The altered comparison has valid quantities and checksum, but a different predecessor cutoff.
            comparison_bytes = third_comparison.read_bytes()
            record = f"{apr15}\n{mar15}\n{hashlib.sha256(second_bytes).hexdigest()}\n".encode("ascii")
            changed_record = f"{apr15 - 1}\n{mar15}\n{hashlib.sha256(second_bytes).hexdigest()}\n".encode("ascii")
            assert comparison_bytes.count(record) == 1
            body = comparison_bytes[:-65].replace(record, changed_record)
            third_comparison.write_bytes(body + hashlib.sha256(body).hexdigest().encode("ascii") + b"\n")
            run("--open-review", third_comparison, cwd=workspace)
            run(*invoice_history_args, cwd=workspace, error="does not match the original cycle inputs")
            run(*reconcile, cwd=workspace, error="does not match the original cycle inputs")
            third_comparison.write_bytes(comparison_bytes)
            tmp_comparison = third_comparison.with_suffix(".cmr.tmp")
            tmp_comparison.write_bytes(comparison_bytes)
            run(*invoice_history_args, cwd=workspace, error="invoice review has uncertain temporary output")
            run(*reconcile, cwd=workspace, error="invoice review has uncertain temporary output")
            assert tmp_comparison.read_bytes() == comparison_bytes
            tmp_comparison.unlink()

            if clock_fixture:
                batching = root / "declared invoice batch"
                batching.mkdir()
                for archive, data in ((seed, seed_bytes), (second_archive, second_bytes), (third_archive, third_bytes),
                                      (seed_comparison, seed_comparison.read_bytes())):
                    (batching / archive.name).write_bytes(data)
                first_input = batching / seed_invoice_staged.name
                last_input = batching / third_invoice_staged.name
                output = batching / third_comparison.name
                temporary = output.with_suffix(".cmr.tmp")
                replacement = json.dumps(third_invoice_doc).encode("ascii")
                write(last_input, third_invoice_doc)
                env = dict(os.environ, LD_PRELOAD=str(clock_fixture),
                           CANARY_TEST_ARCHIVE_TEMP_ON_FSYNC=str(temporary),
                           CANARY_TEST_REPLACE_STAGED_ON_FSYNC=str(first_input))
                write(first_input, seed_invoice_doc)
                for _ in range(2):
                    first_input.with_suffix(".json.held").write_bytes(replacement)
                    run(*reconcile, cwd=batching, env=env, error="staged invoice changed before comparison publication")
                    assert first_input.read_bytes() == replacement
                    assert not output.exists() and not temporary.exists()
                    assert (batching / seed_comparison.name).read_bytes() == seed_comparison.read_bytes()
                    first_input.unlink()

            concurrent_temp = second_archive.with_suffix(".cmr.tmp")
            concurrent_temp.write_bytes(second_bytes)
            run(*history_args, cwd=workspace, error="uncertain temporary output")
            run(*roll_args, cwd=workspace, error="uncertain temporary output")
            assert concurrent_temp.read_bytes() == second_bytes
            concurrent_temp.unlink()
            alias = second_archive.with_name(second_archive.name.upper())
            if not alias.exists():
                alias.write_bytes(seed_bytes)
                run(*history_args, cwd=workspace, error="conflicts with the verified chain")
                run(*roll_args, cwd=workspace, error="conflicts with the verified chain")
                alias.unlink()

                pending_workspace = root / "declared pending alias"
                pending_workspace.mkdir()
                (pending_workspace / seed.name).write_bytes(seed_bytes)
                write(pending_workspace / second_inputs.name, register_seed)
                aliased_temp = pending_workspace / concurrent_temp.name.upper()
                aliased_temp.write_bytes(second_bytes)
                run(*history_args, cwd=pending_workspace, error="uncertain temporary output")
                run(*roll_args, cwd=pending_workspace, error="uncertain temporary output")
                assert aliased_temp.read_bytes() == second_bytes
                assert not (pending_workspace / second_archive.name).exists()

            if clock_fixture:
                next_stem = f"cycle-{may15}"
                next_readings = workspace / (next_stem + ".readings.json")
                write(next_readings, register([(apr15, "8"), (may15, "8")]))
                dropping_middle = dict(os.environ, LD_PRELOAD=str(clock_fixture),
                                       CANARY_TEST_REMOVE_COMPARISON_ON_READINGS=str(next_readings),
                                       CANARY_TEST_COMPARISON_TO_REMOVE=str(second_archive))
                run(*roll_args, cwd=workspace, env=dropping_middle, error="changed or disappeared during review")
                assert not (workspace / (next_stem + ".cmr")).exists()
                assert not (workspace / (next_stem + ".cmr.tmp")).exists()
                second_archive.with_suffix(".cmr.held").rename(second_archive)
                next_readings.unlink()

                clock_workspace = root / "declared cutoff"
                clock_workspace.mkdir()
                (clock_workspace / seed.name).write_bytes(seed_bytes)
                write(clock_workspace / second_inputs.name, register_seed)
                clocked_temp = clock_workspace / concurrent_temp.name
                clocked = dict(os.environ, LD_PRELOAD=str(clock_fixture),
                               CANARY_TEST_SUCCESSOR_CUTOFF_MS=str(mar15 + 10000))
                just_before = dict(clocked, CANARY_TEST_SUCCESSOR_CUTOFF_MS=str(mar15),
                                   CANARY_TEST_SUCCESSOR_CLOCK_ADVANCE="1")
                assert "waiting for the cycle to close" in run(*roll_args, cwd=clock_workspace, env=just_before)
                assert not (clock_workspace / second_archive.name).exists()
                run(*roll_args, cwd=clock_workspace,
                    env=dict(clocked, CANARY_TEST_COMPARISON_CLOCK_REGRESSION="1"), error="local clock changed")
                run(*roll_args, cwd=clock_workspace,
                    env=dict(clocked, CANARY_TEST_ARCHIVE_TEMP_ON_FSYNC=str(clocked_temp)),
                    error="local clock changed before archive publication")
                assert not (clock_workspace / second_archive.name).exists() and not clocked_temp.exists()

                staged_invoice = clock_workspace / (second_stem + ".invoice.json")
                shutil.copyfile(late_invoice, staged_invoice)
                canonical_seed = clock_workspace / f"cycle-{feb15}.cmr"
                canonical_seed.with_suffix(".cmr.held").write_bytes(second_bytes)
                run(*roll_args, cwd=clock_workspace,
                    env=dict(clocked, CANARY_TEST_PUBLISH_ON_INVOICE_INPUT=str(staged_invoice),
                             CANARY_TEST_PUBLISH_SUCCESSOR_ON_INVOICE=str(canonical_seed)),
                    error="conflicts with the verified chain")
                assert canonical_seed.read_bytes() == second_bytes
                assert not (clock_workspace / second_archive.name).exists() and not clocked_temp.exists()
                canonical_seed.unlink()
                other_case = clock_workspace / second_archive.name.upper()
                other_case.with_suffix(other_case.suffix + ".held").write_bytes(second_bytes)
                run(*roll_args, cwd=clock_workspace,
                    env=dict(clocked, CANARY_TEST_PUBLISH_ON_INVOICE_INPUT=str(staged_invoice),
                             CANARY_TEST_PUBLISH_SUCCESSOR_ON_INVOICE=str(other_case)),
                    error="conflicting successor appeared")
                assert other_case.read_bytes() == second_bytes
                assert not (clock_workspace / second_archive.name).exists() and not clocked_temp.exists()
                other_case.unlink()
                later = clock_workspace / third_archive.name
                later.with_suffix(".cmr.held").write_bytes(third_archive.read_bytes())
                run(*roll_args, cwd=clock_workspace,
                    env=dict(clocked, CANARY_TEST_PUBLISH_ON_INVOICE_INPUT=str(staged_invoice),
                             CANARY_TEST_PUBLISH_SUCCESSOR_ON_INVOICE=str(later)),
                    error="conflicting successor appeared")
                assert later.is_file() and not (clock_workspace / second_archive.name).exists()
                assert not clocked_temp.exists()

                changing_inputs = root / "declared input changes"
                changing_inputs.mkdir()
                (changing_inputs / seed.name).write_bytes(seed_bytes)
                updating_readings = changing_inputs / second_inputs.name
                arriving_invoice = changing_inputs / staged_invoice.name
                writing_temp = changing_inputs / clocked_temp.name
                archive_target = changing_inputs / second_archive.name
                write(updating_readings, register_seed)
                fixture = dict(os.environ, LD_PRELOAD=str(clock_fixture),
                               CANARY_TEST_ARCHIVE_TEMP_ON_FSYNC=str(writing_temp))
                for staged, replacement, problem in (
                    (arriving_invoice, late_invoice.read_bytes(), "staged invoice changed"),
                    (updating_readings, json.dumps(shifted).encode("ascii"), "staged meter readings changed"),
                ):
                    (staged.parent / (staged.name + ".held")).write_bytes(replacement)
                    run(*roll_args, cwd=changing_inputs, error=problem,
                        env=dict(fixture, CANARY_TEST_REPLACE_STAGED_ON_FSYNC=str(staged)))
                    assert staged.read_bytes() == replacement
                    assert not archive_target.exists() and not writing_temp.exists()
                write(updating_readings, register_seed)
                arriving_invoice.rename(arriving_invoice.with_suffix(".json.held"))
                run(*roll_args, cwd=changing_inputs, error="staged invoice changed",
                    env=dict(fixture, CANARY_TEST_REPLACE_STAGED_ON_FSYNC=str(arriving_invoice),
                             CANARY_TEST_CHAIN_READ_AFTER_FSYNC=str(changing_inputs / seed.name)))
                assert arriving_invoice.read_bytes() == late_invoice.read_bytes()
                assert not archive_target.exists() and not writing_temp.exists()

                # A second producer publishes JSON during the last open of the selected CSV.
                csv = updating_readings.with_suffix(".csv")
                rows = register_seed["register_readings"]
                csv_bytes = ("scope,utc_ms,imported_kwh\n" +
                             "".join(f"{SCOPE},{row['utc_ms']},{row['imported_kwh']}\n" for row in rows)).encode("ascii")
                csv.write_bytes(csv_bytes)
                updating_readings.rename(updating_readings.with_suffix(".json.held"))
                run(*roll_args, cwd=changing_inputs, error="staged meter readings changed",
                    env=dict(fixture, CANARY_TEST_REPLACE_STAGED_ON_FSYNC=str(updating_readings),
                             CANARY_TEST_CHAIN_READ_AFTER_FSYNC=str(csv)))
                assert updating_readings.is_file() and csv.read_bytes() == csv_bytes
                assert not archive_target.exists() and not writing_temp.exists()

                updating_readings.unlink()
                revised_invoice = json.loads(late_invoice.read_bytes())
                revised_invoice["cycles"][0]["supply_charge"] = "99"
                write(arriving_invoice.with_suffix(".json.held"), revised_invoice)
                run(*roll_args, cwd=changing_inputs, error="staged invoice changed",
                    env=dict(fixture, CANARY_TEST_REPLACE_STAGED_ON_FSYNC=str(arriving_invoice),
                             CANARY_TEST_CHAIN_READ_AFTER_FSYNC=str(csv)))
                assert json.loads(arriving_invoice.read_bytes()) == revised_invoice
                assert csv.read_bytes() == csv_bytes and not archive_target.exists() and not writing_temp.exists()
                arriving_invoice.write_bytes(late_invoice.read_bytes())

                # Replace the selected pathname while its previous file is still being read.
                last_value = rows[-1]["imported_kwh"].encode("ascii")
                replacement_csv = csv_bytes[:-len(last_value) - 1] + b"999999\n"
                csv.with_suffix(".csv.held").write_bytes(replacement_csv)
                run(*roll_args, cwd=changing_inputs, error="staged meter readings changed",
                    env=dict(fixture, CANARY_TEST_REPLACE_STAGED_ON_FSYNC=str(csv),
                             CANARY_TEST_CHAIN_READ_AFTER_FSYNC=str(csv)))
                assert csv.read_bytes() == replacement_csv
                assert not archive_target.exists() and not writing_temp.exists()
                csv.unlink()
                write(updating_readings, register_seed)

                assert "0 verified, 1 saved" in run(*roll_args, cwd=changing_inputs)
                assert "(match)" in run("--open-review", archive_target, "--previous-cycle", seed.name,
                                       cwd=changing_inputs)

            second_archive.write_bytes(seed_bytes)
            run(*history_args, cwd=workspace, error="previous cycle opening and closing readings")
            second_archive.unlink()
            run(*history_args, cwd=workspace, error="archive gap")
            run(*roll_args, cwd=workspace, error="archive gap")
            second_archive.write_bytes(second_bytes)
            third_archive.rename(workspace / (third_stem + ".cmr.tmp"))
            run(*history_args, cwd=workspace, error="uncertain temporary output")
            run(*roll_args, cwd=workspace, error="uncertain temporary output")

            def await_watch(watcher, log, fragment):
                deadline = time.monotonic() + 12
                while time.monotonic() < deadline and watcher.poll() is None:
                    if fragment in log.read_text(encoding="ascii", errors="replace"):
                        return
                    time.sleep(0.05)
                raise AssertionError(log.read_text(encoding="ascii", errors="replace"))

            rate_watch = root / "declared rate watch"
            rate_watch.mkdir()
            (rate_watch / "seed.cmr").write_bytes(capacity_bytes)
            rate_readings = rate_watch / (renewal_stem + ".readings.json")
            rate_readings.write_text("not JSON", encoding="ascii")
            run("--roll-forward", "seed.cmr", "--watch-every-seconds", "1", cwd=rate_watch,
                error="invalid interval document")
            write(rate_readings, next_registers)
            rate_log = rate_watch / "watch.log"
            with rate_log.open("wb") as output:
                watcher = subprocess.Popen([cli, "meter-bill", "--roll-forward", "seed.cmr",
                                           "--watch-every-seconds", "1"],
                                           cwd=rate_watch, stdout=output, stderr=subprocess.STDOUT)
                try:
                    await_watch(watcher, rate_log, "waiting for a declared rate update")
                    assert not (rate_watch / (renewal_stem + ".cmr")).exists()
                    ready = rate_watch / "rate-update-ready.json"
                    write(ready, capacity_update)
                    ready.rename(rate_watch / staged_rates.name)
                    await_watch(watcher, rate_log, "0 verified, 1 saved")
                    result = run("--open-review", renewal_stem + ".cmr", "--previous-cycle", "seed.cmr", cwd=rate_watch)
                    assert "Cycle estimate at closing 50.000000 USD" in result
                finally:
                    if watcher.poll() is None:
                        watcher.kill()
                        watcher.wait(5)

            watch_workspace = root / "declared watch"
            watch_workspace.mkdir()
            (watch_workspace / seed.name).write_bytes(seed_bytes)
            watch_log = watch_workspace / "watch.log"
            watched_archive = watch_workspace / second_archive.name
            with watch_log.open("wb") as output:
                watcher = subprocess.Popen([cli, "meter-bill", *roll_args, "--watch-every-seconds", "1"],
                                           cwd=watch_workspace, stdout=output, stderr=subprocess.STDOUT)
                try:
                    await_watch(watcher, watch_log, "waiting for complete meter readings")
                    run(*roll_args, cwd=watch_workspace, error="workspace is busy")
                    staged = watch_workspace / "ready.json"
                    write(staged, register_seed)
                    staged.rename(watch_workspace / second_inputs.name)
                    await_watch(watcher, watch_log, "0 verified, 1 saved")
                    changed = watch_workspace / "changed.cmr"
                    changed.write_bytes(seed_bytes)
                    changed.replace(watched_archive)
                    assert watcher.wait(12) == 3
                    assert "latest verified recurring archive changed" in watch_log.read_text(encoding="ascii")
                    assert not (watch_workspace / third_archive.name).exists()
                finally:
                    if watcher.poll() is None:
                        watcher.kill()
                        watcher.wait(5)

            invoice_workspace = root / "declared invoice watch"
            invoice_workspace.mkdir()
            (invoice_workspace / seed.name).write_bytes(seed_bytes)
            invoice_log = invoice_workspace / "watch.log"
            invoice_slot = invoice_workspace / seed_invoice_staged.name
            comparison_slot = invoice_workspace / seed_comparison.name
            if clock_fixture:
                write(invoice_slot, seed_invoice_doc)
                replacement = json.dumps(third_invoice_doc).encode("ascii")
                invoice_slot.with_suffix(".json.held").write_bytes(replacement)
                env = dict(os.environ, LD_PRELOAD=str(clock_fixture),
                           CANARY_TEST_ARCHIVE_TEMP_ON_FSYNC=str(comparison_slot.with_suffix(".cmr.tmp")),
                           CANARY_TEST_REPLACE_STAGED_ON_FSYNC=str(invoice_slot))
                run(*reconcile, cwd=invoice_workspace, env=env, error="staged invoice changed before comparison publication")
                assert not comparison_slot.exists() and not comparison_slot.with_suffix(".cmr.tmp").exists()
                assert invoice_slot.read_bytes() == replacement
                invoice_slot.unlink()
            with invoice_log.open("wb") as output:
                watcher = subprocess.Popen([cli, "meter-bill", *roll_args, "--watch-every-seconds", "1", "--watch-invoices"],
                                           cwd=invoice_workspace, stdout=output, stderr=subprocess.STDOUT)
                try:
                    await_watch(watcher, invoice_log, "1 without a staged invoice")
                    run(*reconcile, cwd=invoice_workspace, error="workspace is busy")
                    staged = invoice_workspace / "ready.json"
                    write(staged, seed_invoice_doc)
                    staged.rename(invoice_slot)
                    await_watch(watcher, invoice_log, "Declared supply invoice reconciliation: 1 saved")
                    assert "Invoice reviews available for 1 of 1" in run(*invoice_history_args, cwd=invoice_workspace)
                    comparison_slot.unlink()
                    assert watcher.wait(12) == 3
                    assert "previously verified invoice comparison changed or disappeared" in invoice_log.read_text(
                        encoding="ascii")
                    assert not comparison_slot.exists()
                finally:
                    if watcher.poll() is None:
                        watcher.kill()
                        watcher.wait(5)

            def absent(problem, readings=register_seed, source=first, cutoff=mar15, extra=()):
                output = "refused-next.cmr"
                continue_cycle(source, readings, cutoff, output, error=problem, extra=extra)
                assert not (root / output).exists() and not (root / (output + ".tmp")).exists()

            absent("opening registers differ", shifted)
            absent("meter format", modeled((feb15, mar15, "0")))
            absent("complete readings for exactly one", register(monthly_steps[4:6]))
            absent("complete readings for exactly one", register(monthly_steps[4:] + [(mar15 + HOUR, "8")]),
                   cutoff=mar15 + HOUR)
            absent("cutoff precedes the saved cutoff", cutoff=feb15 - MINUTE)
            absent("complete supply cycle", source="independent-prefix.cmr")
            absent("requires a recurring supply reset", source="demand.cmr")
            absent("rates in the saved declaration", extra=("--octopus-rates", "missing-rates.json"))
            old_tariff = (root / tariff_name).read_bytes()
            prepare(first, "--save-tariff", tariff_name, error="existing file was preserved")
            assert (root / tariff_name).read_bytes() == old_tariff
            assert (root / first).read_bytes() == first_bytes
            prepare("independent-prefix.cmr", "--save-tariff", "partial-next.json",
                    error="complete supply cycle")
            assert not (root / "partial-next.json").exists()
            damaged = bytearray(first_bytes)
            damaged[-1] ^= 1
            (root / "damaged-prior.cmr").write_bytes(damaged)
            prepare("damaged-prior.cmr", "--save-tariff", "damaged-next.json", error="archive unavailable or invalid")
            assert not (root / "damaged-next.json").exists()
            absent("archive unavailable or invalid", source="damaged-prior.cmr")

            expired = copy.deepcopy(independent)
            expired["plan"]["revisions"][0]["end_utc_ms"] = feb15
            review(expired, register(monthly_steps[:5]), feb15, archive="last-priced.cmr")
            prepare("last-priced.cmr", "--save-tariff", "no-next-rates.json", error="cover the next supply cycle")
            absent("cover the next supply cycle", source="last-priced.cmr")
            assert not (root / "no-next-rates.json").exists()
            assert prepare("last-priced.cmr", "--save-register", "next-unpriced-register.json") == register(monthly_steps[4:5])

            dynamic = copy.deepcopy(independent)
            dynamic_rows = [dict(begin_utc_ms=jan15, end_utc_ms=feb15, published_utc_ms=jan15, rate_per_kwh="1")]
            dynamic["plan"]["revisions"][0].update(time_mode="dynamic", base_rate_per_kwh="0", dynamic=dynamic_rows)
            review(dynamic, register(monthly_steps[:5]), feb15, archive="dynamic-prior.cmr")
            prepare("dynamic-prior.cmr", "--save-tariff", "dynamic-no-next.json", error="dynamic price gap")
            absent("dynamic price gap", source="dynamic-prior.cmr")
            assert not (root / "dynamic-no-next.json").exists()
            dynamic_rows.append(dict(begin_utc_ms=feb15, end_utc_ms=mar15, published_utc_ms=jan15, rate_per_kwh="2"))
            review(dynamic, register(monthly_steps[:5]), feb15, archive="dynamic-complete.cmr")
            dynamic_next = prepare("dynamic-complete.cmr", "--save-tariff", "dynamic-next.json")
            assert dynamic_next["plan"] == dynamic["plan"]
            assert "Cycle estimate at closing 44.000000 USD" in review(dynamic_next, register(monthly_steps[4:]), mar15)

            # The archive reader bounds the tariff part, including the LF added by preparation.
            bounded = declaration(jan15, feb15, reset=dict(monthly_day=15, clock=UTC), rates_end=mar15, minutes=30)
            bounded.update(schema_version=20, demand_reset_policy=dict(monthly_day=1, clock=UTC), source_reference="A")
            bounded["opening"].update(key="k", demand_billing=dict(
                imported_kwh="0", posted_subtotal="0", time_database_version="explicit-fixed-clock"))
            revision = bounded["plan"]["revisions"][0]
            revision.update(time_mode="dynamic", base_rate_per_kwh="0", dynamic=[
                dict(begin_utc_ms=jan15, end_utc_ms=mar15, published_utc_ms=jan15, rate_per_kwh="1"),
            ])
            for index in range(2):
                start = mar15 + index * 250 * HOUR
                periods = [
                    dict(begin_utc_ms=start + n * HOUR, end_utc_ms=start + (n + 1) * HOUR,
                         published_utc_ms=jan15, rate_per_kwh="1" if index == 0 and n < 29 else "1." + "2" * 17)
                    for n in range(250)
                ]
                bounded["plan"]["revisions"].append(dict(revision, key=f"extra-{index}", begin_utc_ms=start,
                                                         end_utc_ms=start + 250 * HOUR, dynamic=periods))
            growth = len("meter-next-" + "a" * 64) - len("k") + 1
            padding = 65536 - growth - len(json.dumps(bounded, separators=(",", ":")))
            assert 0 <= padding < 127
            bounded["source_reference"] += "X" * padding
            zero_first = register([(jan15, "0"), (feb15, "0")])
            zero_next = register([(feb15, "0"), (mar15, "0")])
            for source in ("largest-prior.cmr", "too-wide-prior.cmr"):
                tariff.write_text(json.dumps(bounded, separators=(",", ":")), encoding="ascii")
                write(meter, zero_first)
                run("--tariff", tariff, "--intervals", meter, "--as-of-utc-ms", feb15, "--save-review", source)
                bounded["source_reference"] += "X"
            largest = continue_cycle("largest-prior.cmr", zero_next, mar15, "largest-next.cmr")
            assert run("--open-review", "largest-next.cmr", "--previous-cycle", "largest-prior.cmr") == largest
            absent("tariff declaration exceeds the file size limit", zero_next, source="too-wide-prior.cmr")
            prepare("too-wide-prior.cmr", "--save-tariff", "too-wide-next.json",
                    error="tariff declaration exceeds the file size limit")
            assert not (root / "too-wide-next.json").exists()

            conflicting = copy.deepcopy(independent)
            row = dict(key="local-event-one", begin_minute=60, end_minute=120, weekday_mask=127,
                       month_mask=4095, priority=1, date="2024-02-16", published_utc_ms=jan15, rate_per_kwh="3")
            conflicting["plan"]["revisions"][0].update(
                time_mode="calendar", calendar=[row, dict(row, key="local-event-two", rate_per_kwh="5")],
            )
            review(conflicting, register(monthly_steps[:5]), feb15, archive="calendar-prior.cmr")
            prepare("calendar-prior.cmr", "--save-tariff", "calendar-conflict.json",
                    error="overlapping/unresolved rate definitions")
            assert not (root / "calendar-conflict.json").exists()
            conflicting["plan"]["revisions"][0]["calendar"][1]["priority"] = 2
            review(conflicting, register(monthly_steps[:5]), feb15, archive="calendar-cleared.cmr")
            calendar_next = prepare("calendar-cleared.cmr", "--save-tariff", "calendar-next.json")
            assert calendar_next["plan"] == conflicting["plan"]
            assert "Cycle estimate at closing 44.000000 USD" in review(calendar_next, register(monthly_steps[4:]), mar15)

            split_fee = copy.deepcopy(independent)
            split_fee["plan"]["clock"] = dict(kind="fixed_standard", fixed_offset_seconds=3600)
            split_fee["confirmed_utc"] = (feb15 + MINUTE) // 1000
            old_rate = split_fee["plan"]["revisions"][0]
            old_rate["end_utc_ms"] = feb15
            split_fee["plan"]["revisions"].append(dict(
                old_rate, key="closed-day-rate", begin_utc_ms=feb15, end_utc_ms=mar15,
                published_utc_ms=feb15 + MINUTE, charge_per_civil_day="1",
            ))
            review(split_fee, register(monthly_steps[:5]), feb15, archive="later-fee-prior.cmr")
            prepare("later-fee-prior.cmr", "--save-tariff", "later-fee-next.json", error="reset splits a tariff day")
            assert not (root / "later-fee-next.json").exists()
            assert prepare("later-fee-prior.cmr", "--save-register", "later-fee-register.json") == register(monthly_steps[4:5])
            split_fee["plan"]["revisions"][1]["published_utc_ms"] = feb15
            review(split_fee, register(monthly_steps[:5]), feb15, archive="known-fee-prior.cmr")
            prepare("known-fee-prior.cmr", "--save-tariff", "known-fee-next.json", error="reset splits a tariff day")
            assert not (root / "known-fee-next.json").exists()
            known_fee_register = prepare("known-fee-prior.cmr", "--save-register", "known-fee-register.json")
            assert known_fee_register == register(monthly_steps[4:5])

            modeled_prior = modeled((jan15, feb15, "0"))
            review(independent, modeled_prior, feb15, archive="no-register.cmr")
            prepare("no-register.cmr", "--save-register", "no-absolute-register.json", error="absolute closing meter register")
            assert not (root / "no-absolute-register.json").exists()

            # Integrated energy can be nonterminating, or a measured peak can exceed the declaration precision.
            fraction = modeled((jan15, feb15 - MINUTE, "0"), (feb15 - MINUTE, feb15, "1"))
            precise_peak = modeled((jan15, feb15 - HOUR, "0"),
                                   (feb15 - HOUR, feb15 - HOUR // 2, "1.000000000000000001"),
                                   (feb15 - HOUR // 2, feb15, "0.999999999999999999"))
            for case, reading in (("fractional-import", fraction), ("precise-peak", precise_peak)):
                review(independent, reading, feb15, archive=f"{case}.cmr")
                output = f"{case}-next.json"
                prepare(f"{case}.cmr", "--save-tariff", output, error="represented exactly")
                assert not (root / output).exists()

            # Supply tax amounts restart even when the February demand month stays open.
            for split in (False, True):
                taxed_period = copy.deepcopy(independent)
                taxed_period["plan"]["tax_periods"] = [dict(
                    begin_utc_ms=jan15, end_utc_ms=mar15, published_utc_ms=jan15,
                    rules=[dict(key="tax-demand", kind="fraction", rate="0.1", components=["demand"],
                                included_in=[], prior_taxes=[])],
                )]
                field = "tax_segments" if split else "tax_bases"
                zero_tax = [] if split else dict(energy="0", daily_fee="0", cycle_fee="0", demand="0", billed_kwh="0")
                if split:
                    taxed_period["plan"]["tax_allocation"] = "service_and_cycle_close"
                taxed_period["opening"][field] = zero_tax
                previous_tax = f"{field}.cmr"
                tax_report = review(taxed_period, register(monthly_steps[:5]), feb15, archive=previous_tax)
                assert "Cycle estimate at closing 38.800000 USD" in tax_report
                following_tax = prepare(previous_tax, "--save-tariff", f"{field}.json")
                assert following_tax["opening"][field] == zero_tax
                assert "Cycle estimate at closing 48.400000 USD" in review(following_tax, register(monthly_steps[4:]), mar15)

            # Only unspent, unexpired credit carries to the next supply cycle.
            credited = copy.deepcopy(independent)
            early_credit = dict(expires_utc_ms=jan_close, amount="1")
            live_credit = dict(expires_utc_ms=mar15 + HOUR, amount="11")
            credited["restricted_credit"] = dict(accrued_import_subtotal="0", lots=[early_credit, live_credit])
            report_credit = review(credited, register(monthly_steps[:5]), feb15, archive="credit-prior.cmr")
            assert "Restricted credit applied 8.000000 USD" in report_credit
            next_credit = prepare("credit-prior.cmr", "--save-tariff", "credit-next.json")
            assert next_credit["restricted_credit"] == dict(
                accrued_import_subtotal="0", lots=[dict(expires_utc_ms=mar15 + HOUR, amount="3")],
            )
            credit_next = review(next_credit, register(monthly_steps[4:]), mar15)
            assert "Restricted credit remaining 3.000000 USD" in credit_next

            # The export payment restarts while the absolute register remains continuous.
            exporting = copy.deepcopy(independent)
            exporting["plan"]["export_payment"] = dict(rate_per_kwh="1", published_utc_ms=jan15)
            exporting["opening"].update(exported_kwh="0", accrued_export_payment="0")
            export_register = register(monthly_steps[:5])
            export_register["schema_version"] = 7
            for row, value in zip(export_register["register_readings"], ("0", "1.2345", "4", "4", "4")):
                row["exported_kwh"] = value
            report_export = review(exporting, export_register, feb15, archive="export-prior.cmr")
            assert "Export payment to date 4.000000 USD" in report_export
            next_export = prepare("export-prior.cmr", "--save-tariff", "export-next.json")
            assert next_export["opening"]["exported_kwh"] == next_export["opening"]["accrued_export_payment"] == "0"
            next_export_register = prepare("export-prior.cmr", "--save-register", "export-register.json")
            assert next_export_register["schema_version"] == 7
            assert next_export_register["register_readings"] == [export_register["register_readings"][-1]]
            next_export_register["register_readings"].extend(
                dict(utc_ms=at, imported_kwh=kwh, exported_kwh="4") for at, kwh in monthly_steps[5:])
            assert "Export payment to date 0.000000 USD" in review(next_export, next_export_register, mar15)
            direct_export = continue_cycle("export-prior.cmr", next_export_register, mar15, "direct-export.cmr")
            assert "Export payment to date 0.000000 USD" in direct_export
            assert run("--open-review", "direct-export.cmr", "--previous-cycle", "export-prior.cmr") == direct_export
            shifted_export = copy.deepcopy(next_export_register)
            for point in shifted_export["register_readings"]:
                point["exported_kwh"] = "5"
            absent("opening registers differ", shifted_export, source="export-prior.cmr")

            export_workspace = root / "declared export statements"
            export_workspace.mkdir()
            prior_export = export_workspace / "export-prior.cmr"
            shutil.copyfile(root / prior_export.name, prior_export)
            export_seed = prior_export.read_bytes()
            write(export_workspace / (second_stem + ".readings.json"), next_export_register)
            embedded_export = dict(third_invoice_doc, schema_version=3, cycles=[
                dict(begin_utc_ms=feb15, end_utc_ms=mar15, supply_charge="44", export_payment="-1.25"),
            ])
            write(export_workspace / (second_stem + ".invoice.json"), embedded_export)
            run("--roll-forward", prior_export.name, "--as-of-utc-ms", mar15, cwd=export_workspace)
            # The two independent estimates are exact ties (1.2345 and 2.7655).
            # Rounding each half away from zero gives 4.001, while rounding their sum gives 4.000.
            late_export = dict(schema_version=4, scope=SCOPE, currency="USD",
                supply=dict(decimal_places=2, rounding="half_even", periods=[
                    dict(begin_utc_ms=jan15, end_utc_ms=feb15, supply_charge="36"),
                ]),
                export=dict(decimal_places=3, rounding="half_away_from_zero", periods=[
                    dict(begin_utc_ms=jan15, end_utc_ms=before_close, export_payment="0.250"),
                    dict(begin_utc_ms=before_close, end_utc_ms=jan_close, export_payment="3.125"),
                ]))
            write(export_workspace / f"cycle-{feb15}.invoice.json", late_export)
            assert "1 saved, 1 already compared" in run("--reconcile-invoices", prior_export.name, cwd=export_workspace)
            export_history = run("--cycle-history", prior_export.name, "--with-invoices", cwd=export_workspace)
            assert "Invoice reviews available for 2 of 2" in export_history
            assert "Supply invoice totals cover 2 of 2" in export_history
            assert "Stated supply charges total 80.00 USD" in export_history
            assert "Calculated at each invoice precision 80.00 USD" in export_history
            assert "Supply invoice matches: 2 of 2" in export_history
            assert "Export statements available in 2 of 2 verified cycles (3 statements)" in export_history
            assert "Stated export payments total 2.125 USD" in export_history
            assert "Calculated export payments at each statement precision 4.001 USD" in export_history
            assert "Total export difference (calculated minus invoice) 1.876 USD" in export_history
            assert "Statement net comparison unavailable" in export_history
            assert prior_export.read_bytes() == export_seed
            assert "Export statements available" not in run("--cycle-history", prior_export.name, cwd=export_workspace)

            export_only = root / "only independent export statements"
            export_only.mkdir()
            (export_only / prior_export.name).write_bytes(export_seed)
            late_export["supply"]["periods"].clear()
            write(export_only / f"cycle-{feb15}.invoice.json", late_export)
            assert "1 saved, 0 already compared" in run("--reconcile-invoices", prior_export.name, cwd=export_only)
            only_history = run("--cycle-history", prior_export.name, "--with-invoices", cwd=export_only)
            assert "Supply invoice totals cover 0 of 1" in only_history
            assert "Export statements available in 1 of 1 verified cycles (2 statements)" in only_history
            assert "Stated export payments total 3.375 USD" in only_history
            assert "Total export difference (calculated minus invoice) 0.626 USD" in only_history
            write(export_only / (second_stem + ".readings.json"), next_export_register)
            run("--roll-forward", prior_export.name, "--as-of-utc-ms", mar15, cwd=export_only)
            partial_history = run("--cycle-history", prior_export.name, "--with-invoices", cwd=export_only)
            assert "Supply invoice totals cover 0 of 2" in partial_history
            assert "Export statements available in 1 of 2 verified cycles (2 statements)" in partial_history
            assert "Stated export payments total 3.375 USD" in partial_history
            assert (export_only / prior_export.name).read_bytes() == export_seed

            exporting["plan"]["export_payment"] = dict(dynamic=[
                dict(begin_utc_ms=jan15, end_utc_ms=feb15, published_utc_ms=jan15, rate_per_kwh="1"),
            ])
            review(exporting, export_register, feb15, archive="scheduled-export-prior.cmr")
            prepare("scheduled-export-prior.cmr", "--save-tariff", "missing-export-rates.json",
                    error="saved scheduled export rates")
            assert not (root / "missing-export-rates.json").exists()

            # Renew a scheduled payment without repricing the old cycle or resetting the meter.
            old_export = root / "scheduled-export-prior.cmr"
            old_bytes = old_export.read_bytes()
            export_rates = root / "next-export-rates.json"
            signed_rates = [
                dict(begin_utc_ms=feb15, end_utc_ms=monthly_steps[5][0], published_utc_ms=feb15, rate_per_kwh="-2"),
                dict(begin_utc_ms=monthly_steps[5][0], end_utc_ms=mar15, published_utc_ms=feb15, rate_per_kwh="3"),
            ]
            renewal = dict(schema_version=2, previous_review_sha256=hashlib.sha256(old_bytes).hexdigest(),
                           confirmed_utc=feb15 // 1000, revisions=[], export_rates=signed_rates)
            write(export_rates, renewal)
            next_tariff = root / "renewed-export-tariff.json"
            run("--prepare-next-cycle", old_export.name, "--save-tariff", next_tariff.name,
                "--declared-rates", export_rates)
            next_policy = json.loads(next_tariff.read_text(encoding="ascii"))
            assert next_policy["plan"]["export_payment"]["dynamic"] == signed_rates
            assert next_policy["plan"]["revisions"] == exporting["plan"]["revisions"]
            assert next_policy["opening"]["exported_kwh"] == next_policy["opening"]["accrued_export_payment"] == "0"
            following = copy.deepcopy(next_export_register)
            for point, value in zip(following["register_readings"], ("4", "5", "8", "8", "8")):
                point["exported_kwh"] = value
            renewed = continue_cycle(old_export.name, following, mar15, "renewed-export.cmr",
                                     extra=("--declared-rates", export_rates))
            assert "Export payment to date 7.000000 USD" in renewed, renewed
            assert run("--open-review", "renewed-export.cmr", "--previous-cycle", old_export.name) == renewed
            assert old_export.read_bytes() == old_bytes
            archived = (root / "renewed-export.cmr").read_bytes()
            assert export_rates.read_bytes() in archived
            forged = archived[:-65].replace(b'"rate_per_kwh": "-2"', b'"rate_per_kwh": "-1"', 1)
            assert len(forged) == len(archived) - 65 and forged != archived[:-65]
            (root / "changed-export-source.cmr").write_bytes(forged + hashlib.sha256(forged).hexdigest().encode() + b"\n")
            run("--open-review", "changed-export-source.cmr", error="differs from the reviewed rate schedule")

            for field, value, problem in (
                ("begin_utc_ms", feb15 + 1, "contiguously"),
                ("published_utc_ms", feb15 + 1, "not published by confirmation"),
            ):
                bad = copy.deepcopy(renewal)
                bad["export_rates"][0][field] = value
                write(export_rates, bad)
                continue_cycle(old_export.name, following, mar15, "refused-export.cmr",
                               error=problem, extra=("--declared-rates", export_rates))
            bad = dict(renewal, export_rates=signed_rates[:1])
            write(export_rates, bad)
            continue_cycle(old_export.name, following, mar15, "refused-export.cmr",
                           error="must cover the next supply close", extra=("--declared-rates", export_rates))
            assert not (root / "refused-export.cmr").exists()
            flat_prior = root / "export-prior.cmr"
            write(export_rates, dict(renewal, previous_review_sha256=hashlib.sha256(flat_prior.read_bytes()).hexdigest()))
            continue_cycle(flat_prior.name, following, mar15, "refused-export.cmr",
                           error="require a preceding scheduled export payment", extra=("--declared-rates", export_rates))

            both_policy = copy.deepcopy(exporting)
            both_policy["plan"]["revisions"][0]["end_utc_ms"] = feb15
            both_prior = root / "both-rates-prior.cmr"
            review(both_policy, export_register, feb15, archive=both_prior.name)
            next_import = dict(both_policy["plan"]["revisions"][0], key="renewed-import",
                               begin_utc_ms=feb15, end_utc_ms=mar15, published_utc_ms=feb15, base_rate_per_kwh="3")
            write(export_rates, dict(renewal, previous_review_sha256=hashlib.sha256(both_prior.read_bytes()).hexdigest(),
                                     revisions=[next_import]))
            both = continue_cycle(both_prior.name, following, mar15, "both-rates-next.cmr",
                                  extra=("--declared-rates", export_rates))
            assert "Export payment to date 7.000000 USD" in both
            assert run("--open-review", "both-rates-next.cmr", "--previous-cycle", both_prior.name) == both

            renewal_workspace = root / "scheduled export watch"
            renewal_workspace.mkdir()
            (renewal_workspace / old_export.name).write_bytes(old_bytes)
            write(renewal_workspace / (second_stem + ".readings.json"), following)
            log = renewal_workspace / "watch.log"
            with log.open("wb") as output:
                watcher = subprocess.Popen([cli, "meter-bill", "--roll-forward", old_export.name,
                                           "--watch-every-seconds", "1"],
                                           cwd=renewal_workspace, stdout=output, stderr=subprocess.STDOUT)
                try:
                    await_watch(watcher, log, "waiting for a declared rate update")
                    assert not (renewal_workspace / (second_stem + ".cmr")).exists()
                    ready = renewal_workspace / "ready.json"
                    write(ready, renewal)
                    ready.rename(renewal_workspace / (second_stem + ".declared-rates.json"))
                    await_watch(watcher, log, "0 verified, 1 saved")
                finally:
                    if watcher.poll() is None:
                        watcher.kill()
                        watcher.wait(5)
            watched = run("--open-review", second_stem + ".cmr", "--previous-cycle", old_export.name,
                          cwd=renewal_workspace)
            assert "Export payment to date 7.000000 USD" in watched
            assert "1 verified, 0 saved" in run("--roll-forward", old_export.name, cwd=renewal_workspace)

            # Keep an existing rate that crosses the supply opening when renewing the tail.
            crossing_policy = copy.deepcopy(exporting)
            first, second = crossing_policy["plan"]["export_payment"]["dynamic"], signed_rates[1]
            first[0]["end_utc_ms"] = feb15 - HOUR // 2
            crossing = dict(signed_rates[0], begin_utc_ms=feb15 - HOUR // 2, published_utc_ms=jan15)
            first.append(crossing)
            crossing_prior = root / "crossing-export-prior.cmr"
            review(crossing_policy, export_register, feb15, archive=crossing_prior.name)
            write(export_rates, dict(renewal, previous_review_sha256=hashlib.sha256(crossing_prior.read_bytes()).hexdigest(),
                                     export_rates=[second]))
            run("--prepare-next-cycle", crossing_prior.name, "--save-tariff", "crossing-export.json",
                "--declared-rates", export_rates)
            crossing_tariff = json.loads((root / "crossing-export.json").read_text(encoding="ascii"))
            assert crossing_tariff["plan"]["export_payment"]["dynamic"] == [crossing, second]
            crossing_report = continue_cycle(crossing_prior.name, following, mar15, "crossing-export.cmr",
                                             extra=("--declared-rates", export_rates))
            assert "Export payment to date 7.000000 USD" in crossing_report
            assert run("--open-review", "crossing-export.cmr", "--previous-cycle", crossing_prior.name) == crossing_report

            # A future gap ahead of the saved tail cannot be fixed by appending to either schedule.
            for saved_policy in (exporting, both_policy):
                gapped = copy.deepcopy(saved_policy)
                gapped["plan"]["export_payment"]["dynamic"].append(
                    dict(begin_utc_ms=feb15 + HOUR, end_utc_ms=feb_close,
                         published_utc_ms=jan15, rate_per_kwh="1"),
                )
                gap_workspace = root / f"gapped export {saved_policy is both_policy}"
                gap_workspace.mkdir()
                gap_seed = gap_workspace / "gap-prior.cmr"
                review(gapped, export_register, feb15, archive=gap_seed.name)
                (root / gap_seed.name).rename(gap_seed)
                write(gap_workspace / (second_stem + ".readings.json"), following)
                run("--roll-forward", gap_seed.name, "--watch-every-seconds", "1", cwd=gap_workspace,
                    error="saved scheduled export rates do not cover the next supply cycle")

            # A crossing export row cannot be retired to fit an update at the total tariff row limit.
            def refuse_watcher_renewal(policy, area, problem):
                tariff.write_text(json.dumps(policy, separators=(",", ":")), encoding="ascii")
                write(meter, export_register)
                workspace = root / area
                workspace.mkdir()
                run("--tariff", tariff, "--intervals", meter, "--as-of-utc-ms", feb15, "--save-review", "full-prior.cmr")
                (root / "full-prior.cmr").rename(workspace / "full-prior.cmr")
                write(workspace / (second_stem + ".readings.json"), following)
                run("--roll-forward", "full-prior.cmr", "--watch-every-seconds", "1", cwd=workspace,
                    error=problem)
                assert not (workspace / (second_stem + ".cmr")).exists()

            def compact_rate_rows(cuts):
                return [dict(begin_utc_ms=a, end_utc_ms=b, published_utc_ms=jan15, rate_per_kwh="1")
                        for a, b in zip(cuts, cuts[1:])]

            for import_end in (feb_close + 255 * 1000, mar15):
                full_policy = copy.deepcopy(exporting)
                import_cuts = [jan15] + [feb_close + i * 1000 for i in range(255)] + [import_end]
                export_cuts = import_cuts[:-1]
                full_policy["plan"]["revisions"][0].update(
                    time_mode="dynamic", base_rate_per_kwh="0", end_utc_ms=import_end,
                    dynamic=compact_rate_rows(import_cuts),
                )
                full_policy["plan"]["export_payment"]["dynamic"] = compact_rate_rows(export_cuts)
                refuse_watcher_renewal(full_policy, f"full row tariff {import_end}", "tariff collection limit")

            full_bytes = copy.deepcopy(bounded)
            full_bytes["opening"].update(exported_kwh="0", accrued_export_payment="0")
            full_bytes["plan"]["export_payment"] = dict(dynamic=compact_rate_rows([jan15, feb15 + HOUR]))
            long_rates = full_bytes["plan"]["revisions"][-1]["dynamic"]
            for row in long_rates[:10]:
                row["rate_per_kwh"] = "1"
            full_bytes["source_reference"] = "A"
            byte_padding = 65536 - growth - len(json.dumps(full_bytes, separators=(",", ":")))
            assert 0 <= byte_padding < 127
            full_bytes["source_reference"] += "X" * byte_padding
            refuse_watcher_renewal(full_bytes, "full byte tariff", "exceed the tariff declaration file size limit")

            # Two retired export rows leave room even when the unamended next opening would be oversized.
            repairable = copy.deepcopy(full_bytes)
            repairable["plan"]["export_payment"]["dynamic"] = compact_rate_rows([jan15, jan_close, feb15])
            for row in repairable["plan"]["revisions"][-1]["dynamic"][:13]:
                row["rate_per_kwh"] = "1"
            repairable["source_reference"] = "A"
            padding = 65520 - len(json.dumps(repairable, separators=(",", ":")))
            assert 0 <= padding < 127
            repairable["source_reference"] += "X" * padding
            tariff.write_text(json.dumps(repairable, separators=(",", ":")), encoding="ascii")
            write(meter, export_register)
            repair_workspace = root / "repairable export tariff"
            repair_workspace.mkdir()
            repair_seed = repair_workspace / "repair-prior.cmr"
            run("--tariff", tariff, "--intervals", meter, "--as-of-utc-ms", feb15, "--save-review", repair_seed.name)
            (root / repair_seed.name).rename(repair_seed)
            write(repair_workspace / (second_stem + ".readings.json"), following)
            repair_rates = dict(renewal, previous_review_sha256=hashlib.sha256(repair_seed.read_bytes()).hexdigest(),
                                export_rates=compact_rate_rows([feb15, mar15]))
            repair_log = repair_workspace / "watch.log"
            with repair_log.open("wb") as output:
                watcher = subprocess.Popen([cli, "meter-bill", "--roll-forward", repair_seed.name,
                                           "--watch-every-seconds", "1"],
                                           cwd=repair_workspace, stdout=output, stderr=subprocess.STDOUT)
                try:
                    await_watch(watcher, repair_log, "waiting for a declared rate update")
                    ready = repair_workspace / "ready.json"
                    write(ready, repair_rates)
                    ready.rename(repair_workspace / (second_stem + ".declared-rates.json"))
                    await_watch(watcher, repair_log, "0 verified, 1 saved")
                finally:
                    if watcher.poll() is None:
                        watcher.kill()
                        watcher.wait(5)
            repaired = run("--open-review", second_stem + ".cmr", "--previous-cycle", repair_seed.name,
                           cwd=repair_workspace)
            assert "Export payment to date 4.000000 USD" in repaired

            import_gap = copy.deepcopy(exporting)
            priced = compact_rate_rows([jan15, feb15, feb_close])
            priced[-1]["begin_utc_ms"] += 1
            import_gap["plan"]["revisions"][0].update(
                time_mode="dynamic", base_rate_per_kwh="0", end_utc_ms=feb_close, dynamic=priced,
            )
            refuse_watcher_renewal(import_gap, "expired import with existing gap", "dynamic price gap")

            review(independent, register([(jan15, "0"), (feb15, "8")]), feb15, error=boundary)
            invalid = copy.deepcopy(independent)
            invalid["opening"]["demand_billing"]["posted_subtotal"] = "1"
            review(invalid, register(monthly_steps), mar15, error="saved tariff declaration")
            invalid["opening"]["demand_billing"]["posted_subtotal"] = "0"
            invalid["demand_reset_policy"]["clock"]["fixed_offset_seconds"] = 900
            review(invalid, register(monthly_steps), mar15, error="saved tariff declaration")

            resumed = copy.deepcopy(independent)
            resumed["opening"].update(through_utc_ms=jan_close, peak_demand_kw="0",
                                      demand_billing=dict(imported_kwh="0", posted_subtotal="28",
                                                          time_database_version="explicit-fixed-clock"),
                                      tax_bases=dict(energy="0", daily_fee="0", cycle_fee="0", demand="28", billed_kwh="0"))
            resumed["plan"]["tax_periods"] = [dict(begin_utc_ms=jan15, end_utc_ms=feb15,
                published_utc_ms=jan15, rules=[dict(key="demand-tax", kind="fraction", rate="0.1",
                components=["demand"], included_in=[], prior_taxes=[])])]
            report = review(resumed, register(monthly_steps[2:5]), feb15)
            assert "Cycle estimate at closing 38.800000 USD" in report
            resumed["opening"]["tax_bases"]["demand"] = "0"
            review(resumed, register(monthly_steps[2:5]), feb15, error="saved tariff declaration")

            demand_history = copy.deepcopy(independent)
            annual_end = utc("2025-01-15")
            demand_history["reset_policy"] = dict(annual_month=1, annual_day=15, clock=UTC)
            demand_history["opening"]["cycle_end_utc_ms"] = annual_end
            demand_history["plan"]["revisions"][0]["end_utc_ms"] = annual_end
            demand_history["demand_charge"]["ratchet"] = dict(lookback_months=1, fraction="0.75")
            dec_close = utc("2023-12-31T23:00:00")
            demand_history["opening"]["demand_history"] = [dict(cycle_end_utc_ms=dec_close, peak_kw="20")]
            report = review(demand_history, register(monthly_steps[:3]), jan_close)
            assert "Posted demand fees in this supply cycle 40.000000 USD" in report
            assert "Demand ratchet floor 9.000000 kW" in report
            carried_history = copy.deepcopy(independent)
            carried_history["demand_charge"]["ratchet"] = dict(lookback_months=2, fraction="0.75")
            nov_close = utc("2023-11-30T23:00:00")
            carried_history["opening"]["demand_history"] = [
                dict(cycle_end_utc_ms=nov_close, peak_kw="15"),
                dict(cycle_end_utc_ms=dec_close, peak_kw="20"),
            ]
            review(carried_history, register(monthly_steps[:5]), feb15, archive="ratchet-prior.cmr")
            next_history = prepare("ratchet-prior.cmr", "--save-tariff", "ratchet-next.json")
            assert next_history["confirmed_utc"] == jan_close // 1000
            assert next_history["opening"]["demand_history"] == [
                dict(cycle_end_utc_ms=dec_close, peak_kw="20"),
                dict(cycle_end_utc_ms=jan_close, peak_kw="12"),
            ]
            ratchet = review(next_history, register(monthly_steps[4:]), mar15)
            assert "Cycle estimate at closing 44.000000 USD" in ratchet

            paired_independent = concurrent(independent, dict(window_minutes=30, offset_minutes=0,
                published_utc_ms=jan15, rate_per_kva="3", power_factor_va_places=None))
            paired_independent["schema_version"] = 20
            paired_independent["opening"]["demand_peaks"][1]["peak"] = "16"
            apparent_month = modeled((jan15, jan_close, "0"))
            apparent_month["schema_version"] = 4
            apparent_month["intervals"][0]["average_va"] = "0"
            report = review(paired_independent, apparent_month, jan_close)
            assert "Posted demand fees in this supply cycle 76.000000 USD" in report

            paired_register = register(monthly_steps[:5])
            paired_register["schema_version"] = 5
            for row, value in zip(paired_register["register_readings"], ("0", "0", "0", "0", "10")):
                row["apparent_kvah"] = value
            paired_independent["opening"]["demand_peaks"].reverse()
            review(paired_independent, paired_register, feb15, archive="paired-prior.cmr")
            next_paired = prepare("paired-prior.cmr", "--save-tariff", "paired-next.json")
            assert [(row["key"], row["peak"]) for row in next_paired["opening"]["demand_peaks"]] == [
                ("private-time", "20"), ("private-facility", "16"),
            ]
            next_pair_register = prepare("paired-prior.cmr", "--save-register", "paired-register.json")
            assert next_pair_register["schema_version"] == 5
            assert next_pair_register["register_readings"] == [paired_register["register_readings"][-1]]
            next_pair_register["register_readings"].extend(
                dict(utc_ms=at, imported_kwh=kwh, apparent_kvah="10") for at, kwh in monthly_steps[5:])
            assert "Cycle estimate at closing 104.000000 USD" in review(next_paired, next_pair_register, mar15)
            direct_paired = continue_cycle("paired-prior.cmr", next_pair_register, mar15, "direct-paired.cmr")
            assert "Cycle estimate at closing 104.000000 USD" in direct_paired
            assert run("--open-review", "direct-paired.cmr", "--previous-cycle", "paired-prior.cmr") == direct_paired
            shifted_paired = copy.deepcopy(next_pair_register)
            for point in shifted_paired["register_readings"]:
                point["apparent_kvah"] = str(int(point["apparent_kvah"]) + 1)
            absent("opening registers differ", shifted_paired, source="paired-prior.cmr")

            # A v9 source can resolve demand and energy on different grids.
            quarter_hour = declaration(begin, rounded_end)
            quarter_hour["plan"]["rounding"] = "meter_import_half_hour_kwh_half_even_2"
            quarters = register([(begin + i * HOUR // 4, amount) for i, amount in
                                 enumerate(("0", "0.005", "0.01", "0.015", "0.02"))])
            report = review(quarter_hour, quarters, rounded_end, archive="both-grids.cmr")
            totals(report, "0.020000", "0.120000")
            assert "Billed usage 0.020000 kWh" in report
            assert run("--open-review", "both-grids.cmr") == report
            review(quarter_hour, register([(begin, "0"), (halfway, "0.01"), (rounded_end, "0.02")]),
                   rounded_end, error=boundary)
            twenty = declaration(begin, rounded_end, minutes=20)
            twenty["plan"]["rounding"] = "meter_import_half_hour_kwh_half_even_2"
            shared = [(begin + i * 10 * MINUTE, amount) for i, amount in
                      enumerate(("0", "0.005", "0.01", "0.015", "0.02", "0.025", "0.03"))]
            report = review(twenty, register(shared), rounded_end)
            totals(report, "0.030000", "0.190000")
            assert "Billed usage 0.040000 kWh" in report
            rounding_boundary = "meter rounding needs readings and cycle boundaries on the UTC half hour"
            review(twenty, register(shared[:3] + shared[4:]), rounded_end, error=rounding_boundary)
            zero_gap = register([(begin, "0"), (begin + 10 * MINUTE, "0.005"), (rounded_end, "0.005")])
            totals(review(twenty, zero_gap, rounded_end), "0.015000", "0.075000")
            legacy_rounding = copy.deepcopy(quarter_hour)
            legacy_rounding["schema_version"] = 1
            legacy_rounding.pop("demand_charge")
            legacy_rounding["opening"].pop("peak_demand_kw")
            review(legacy_rounding, quarters, rounded_end, error=rounding_boundary)

            # Review continuation retains the known peak until a later complete window establishes a new one.
            close = end + 15 * MINUTE
            later = declaration(begin, close)
            provisional = review(later, use, end, archive="prefix.cmr")
            assert "Peak demand 4.000000 kW" in provisional
            assert "Provisional cycle estimate 21.000000 USD" in provisional
            old_bytes = (root / "prefix.cmr").read_bytes()
            write(meter, register([(begin, "0"), (cut, "1"), (end, "1"), (close, "3")]))
            extended = run("--extend-review", "prefix.cmr", "--intervals", meter, "--as-of-utc-ms", close,
                           "--save-review", "extended.cmr")
            totals(extended, "8.000000", "43.000000")
            assert (root / "prefix.cmr").read_bytes() == old_bytes
            assert run("--open-review", "extended.cmr") == extended

            declared = copy.deepcopy(later)
            declared["opening"].update(through_utc_ms=end, imported_kwh="2.5",
                                       accrued_subtotal="1", peak_demand_kw="10")
            headroom = review(declared, modeled((end, close, "8000")), close)
            totals(headroom, "10.000000", "53.000000")
            assert "Change from imported readings 2.000000 USD" in headroom
            higher = review(declared, modeled((end, close, "12000")), close)
            totals(higher, "12.000000", "64.000000")
            assert "Change from imported readings 13.000000 USD" in higher
            for impossible in ("2.499", "2.501"):
                declared["opening"]["imported_kwh"] = impossible
                review(declared, modeled((end, close, "8000")), close, error="saved tariff declaration")

            # Minimum and subtotal multiplier are applied after the demand charge.
            floor = copy.deepcopy(policy)
            floor["plan"].update(cycle_charge="1", minimum_cycle_subtotal="25", subtotal_multiplier="1.1")
            totals(review(floor, power, end), "4.000000", "27.500000")
            late = copy.deepcopy(policy)
            late["confirmed_utc"] = (end + MINUTE) // 1000
            late["demand_charge"]["published_utc_ms"] = end + MINUTE
            review(late, power, end, error="rate published after decision instant")
            totals(review(late, power, end + MINUTE), "4.000000", "21.000000")

            feb, mar = map(utc, ("2024-02-01", "2024-03-01"))
            monthly = declaration(begin, feb, reset={"monthly_day": 1, "clock": UTC}, rates_end=mar)
            monthly["plan"]["revisions"][0]["base_rate_per_kwh"] = "0"
            bill = review(monthly, modeled((begin, feb, "4000"), (feb, mar, "1000")), mar)
            totals(bill, "4.000000", "20.000000")
            totals(bill, "1.000000", "5.000000")

            # A legacy declaration with no new rule keeps its old amount and report shape.
            legacy = copy.deepcopy(policy)
            legacy["schema_version"] = 1
            review(legacy, power, end, error="saved tariff declaration")
            legacy.pop("demand_charge")
            legacy["opening"].pop("peak_demand_kw")
            original = review(legacy, power, end)
            assert "Peak demand" not in original and "Cycle estimate at closing 1.000000 USD" in original
            # Monday only, January only. Two aligned eligible windows from 00:30 to 01:00.
            start_peak = begin + 30 * MINUTE
            end_peak = begin + HOUR
            after = begin + 2 * HOUR
            scheduled = declaration(begin, after)
            scheduled["schema_version"] = 17
            scheduled["demand_charge"]["eligible_periods"] = [eligible(30, 60, 1, 1)]
            readings = register([(begin, "0"), (start_peak, "8"), (start_peak + 15 * MINUTE, "9"),
                                 (end_peak, "11"), (after, "31")])
            report = review(scheduled, readings, after, archive="scheduled.cmr")
            totals(report, "8.000000", "71.000000")
            assert "Demand uses only windows in the declared eligibility periods" in report
            assert run("--open-review", "scheduled.cmr") == report

            # Uniform-power intervals can cross the boundary, unlike a nonzero register delta.
            report = review(scheduled, modeled((begin, after, "4000")), after)
            totals(report, "4.000000", "28.000000")
            apparent = copy.deepcopy(scheduled)
            apparent["demand_charge"]["rate_per_kva"] = apparent["demand_charge"].pop("rate_per_kw")
            apparent["demand_charge"]["power_factor_va_places"] = None
            apparent["opening"]["peak_demand_kva"] = apparent["opening"].pop("peak_demand_kw")
            apparent_load = modeled((begin, after, "4000"))
            apparent_load["schema_version"] = 4
            apparent_load["intervals"][0]["average_va"] = "6000"
            report = review(apparent, apparent_load, after)
            assert "Peak demand 6.000000 kVA" in report and "Cycle estimate at closing 38.000000 USD" in report
            review(scheduled, register([(begin, "0"), (end_peak, "11"), (after, "31")]), after,
                   error=boundary)

            holiday = copy.deepcopy(scheduled)
            holiday["demand_charge"]["eligible_periods"].append(
                eligible(0, 1440, date="2024-01-01", included=False))
            totals(review(holiday, register([(begin, "0"), (after, "31")]), after),
                   "0.000000", "31.000000")
            redundant = copy.deepcopy(scheduled)
            redundant["demand_charge"]["eligible_periods"].append(eligible(31, 47, 1, 1))
            totals(review(redundant, readings, after), "8.000000", "71.000000")
            out_of_month = copy.deepcopy(scheduled)
            out_of_month["demand_charge"]["eligible_periods"] = [eligible(30, 60, 1, 2)]
            totals(review(out_of_month, register([(begin, "0"), (after, "31")]), after),
                   "0.000000", "31.000000")

            unaligned = copy.deepcopy(scheduled)
            unaligned["demand_charge"]["eligible_periods"] = [eligible(31, 60)]
            review(unaligned, readings, after, error="saved tariff declaration")
            excluded_opening = copy.deepcopy(scheduled)
            excluded_opening["opening"].update(through_utc_ms=start_peak, imported_kwh="8",
                                               accrued_subtotal="8", peak_demand_kw="1")
            review(excluded_opening, modeled((start_peak, after, "4000")), after,
                   error="saved tariff declaration")
            excluded_opening["opening"]["peak_demand_kw"] = "0"
            totals(review(excluded_opening, modeled((start_peak, after, "4000")), after),
                   "4.000000", "34.000000")
            full_opening = copy.deepcopy(excluded_opening)
            full_opening["demand_charge"]["eligible_periods"] = [eligible(0, 1440)]
            review(full_opening, modeled((start_peak, after, "4000")), after, error="saved tariff declaration")

            history = declaration(begin, feb, reset={"monthly_day": 1, "clock": UTC})
            history["schema_version"] = 17
            history["plan"]["revisions"][0]["base_rate_per_kwh"] = "0"
            history["demand_charge"].update(eligible_periods=[eligible(0, 1440, months=1)],
                                            ratchet={"lookback_months": 1, "fraction": "0.8"})
            history["opening"]["demand_history"] = [{"cycle_end_utc_ms": begin, "peak_kw": "5"}]
            review(history, modeled((begin, feb, "1000")), feb, error="saved tariff declaration")
            history["opening"]["demand_history"][0]["peak_kw"] = "0"
            totals(review(history, modeled((begin, feb, "1000")), feb), "1.000000", "5.000000")

            close = begin + HOUR
            quarters = [begin + i * 15 * MINUTE for i in range(5)]
            multiple = concurrent(declaration(begin, close, minutes=30), dict(
                window_minutes=15, offset_minutes=0, published_utc_ms=begin, rate_per_kw="3",
                eligible_periods=[eligible(15, 45)]))
            quarterly = modeled(*zip(quarters, quarters[1:], ("12000", "4000", "2000", "10000")))
            register_points = list(zip(quarters, ("0", "3", "4", "4.5", "7")))
            report = review(multiple, quarterly, close, archive="concurrent.cmr")
            totals(report, "8.000000", "59.000000")
            assert "Peak demand 4.000000 kW" in report and "Imported usage 7.000000 kWh" in report
            assert "Combined demand charge before subtotal multiplier 52.000000 USD" in report
            assert "private-facility" not in report and "private-time" not in report
            assert run("--open-review", "concurrent.cmr") == report
            cumulative = review(multiple, register(register_points), close)
            assert cumulative[cumulative.index("\nCycle "):] == report[report.index("\nCycle "):]
            review(multiple, register(register_points[:1] + register_points[2:]), close, error=boundary)

            existing = copy.deepcopy(multiple)
            existing["opening"].update(through_utc_ms=quarters[2], imported_kwh="4", accrued_subtotal="4",
                                       demand_peaks=[{"key": "private-time", "peak": "4"},
                                                     {"key": "private-facility", "peak": "8"}])
            report = review(existing, register(register_points[2:]), close)
            totals(report, "8.000000", "59.000000")
            assert "Change from imported readings 3.000000 USD" in report
            contradicts = copy.deepcopy(existing)
            contradicts["demand_charges"][0]["rule"]["window_minutes"] = 15
            contradicts["opening"]["demand_peaks"][0]["peak"] = "9"
            review(contradicts, register(register_points[2:]), close, error="saved tariff declaration")
            disjoint = copy.deepcopy(existing)
            disjoint["demand_charges"][0]["rule"].update(window_minutes=15, eligible_periods=[eligible(0, 15)])
            disjoint["demand_charges"][1]["rule"]["eligible_periods"] = [eligible(15, 30)]
            disjoint["opening"].update(imported_kwh="3", accrued_subtotal="3")
            for state in disjoint["opening"]["demand_peaks"]:
                state["peak"] = "8"
            review(disjoint, register(register_points[2:]), close, error="saved tariff declaration")
            disjoint["opening"].update(imported_kwh="4", accrued_subtotal="4")
            report = review(disjoint, register(register_points[2:]), close)
            totals(report, "8.000000", "71.000000")
            taxed = copy.deepcopy(existing)
            taxed["plan"]["tax_periods"] = [dict(
                begin_utc_ms=begin, end_utc_ms=close, published_utc_ms=begin,
                rules=[dict(key="tax-demand", kind="fraction", rate="0.1",
                            components=["demand"], included_in=[], prior_taxes=[])])]
            taxed["opening"]["tax_bases"] = dict(energy="4", daily_fee="0", cycle_fee="0", demand="52", billed_kwh="0")
            report = review(taxed, register(register_points[2:]), close, archive="concurrent-tax.cmr")
            assert "Cycle estimate at closing 64.200000 USD" in report
            assert run("--open-review", "concurrent-tax.cmr") == report
            taxed["opening"]["tax_bases"]["demand"] = "40"
            review(taxed, register(register_points[2:]), close, error="saved tariff declaration")

            mixed = copy.deepcopy(multiple)
            second = mixed["demand_charges"][1]["rule"]
            second["rate_per_kva"] = second.pop("rate_per_kw")
            second["power_factor_va_places"] = None
            review(mixed, quarterly, close, error="apparent")
            apparent_quarters = copy.deepcopy(quarterly)
            apparent_quarters["schema_version"] = 4
            for row, va in zip(apparent_quarters["intervals"], ("16000", "6000", "3500", "15000")):
                row["average_va"] = va
            report = review(mixed, apparent_quarters, close)
            assert "Peak demand 6.000000 kVA" in report and "Cycle estimate at closing 65.000000 USD" in report
            march = utc("2024-03-01")
            monthly = concurrent(declaration(begin, feb, reset={"monthly_day": 1, "clock": UTC}, rates_end=march),
                                 multiple["demand_charges"][1]["rule"])
            monthly["plan"]["revisions"][0]["base_rate_per_kwh"] = "0"
            for item, state, peak in zip(monthly["demand_charges"], monthly["opening"]["demand_peaks"], ("20", "12")):
                item["rule"]["ratchet"] = {"lookback_months": 1, "fraction": "0.5"}
                state["history"] = [{"cycle_end_utc_ms": begin, "peak_kw": peak}]
            report = review(monthly, modeled((begin, feb, "6000"), (feb, march, "2000")), march,
                            archive="concurrent-months.cmr")
            assert "Cycle estimate at closing 68.000000 USD" in report
            assert "Cycle estimate at closing 24.000000 USD" in report
            assert run("--open-review", "concurrent-months.cmr") == report
            monthly["opening"]["demand_peaks"][1]["history"][0]["peak_kw"] = "21"
            review(monthly, modeled((begin, feb, "6000"), (feb, march, "2000")), march, error="saved tariff declaration")

            for change in (
                lambda x: x.update(schema_version=17),
                lambda x: x.update(demand_charge=x["demand_charges"][0]["rule"]),
                lambda x: x["demand_charges"][1].update(key="private-facility"),
                lambda x: x["opening"]["demand_peaks"][1].update(key="private-facility"),
                lambda x: x["opening"]["demand_peaks"].pop(),
                lambda x: x["demand_charges"][1]["rule"].update(eligible_periods=[eligible(16, 45)]),
            ):
                invalid = copy.deepcopy(multiple)
                change(invalid)
                review(invalid, quarterly, close, error="saved tariff declaration")

            for change in (
                lambda x: x["demand_charge"].update(unit="kVA"),
                lambda x: x["demand_charge"].update(rate_per_kw="-1"),
                lambda x: x["demand_charge"].update(window_minutes=7),
                lambda x: x["opening"].pop("peak_demand_kw"),
                lambda x: x["opening"].update(peak_demand_kw="1"),
            ):
                invalid = copy.deepcopy(policy)
                change(invalid)
                review(invalid, power, end, error="saved tariff declaration")
        print(f"Demand windows: {checks} ordinary meter-bill invocations passed")


if __name__ == "__main__":
    cli = Path(sys.argv[1]).resolve()
    if len(sys.argv) == 4 and sys.argv[2] == "--clock-fixture":
        main(cli, clock_fixture=Path(sys.argv[3]).resolve(strict=True))
    else:
        main(cli, Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else None)
