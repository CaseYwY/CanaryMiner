"""Check wall-energy reports through the ordinary CLI, using local, synthetic meter readings."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

UTC = 1_800_000_000_000
DIVISOR = 3_600_000_000_000
FILE_LIMIT = 4 * 1024 * 1024
HEADER = "CANARY-WALL-ENERGY-1\nrole,meter,setup,workload,unit,max_gap_ms\n"
SAMPLES = "utc_ms,monotonic_ms,power\n"
METER = "fixture-meter"
SETUP = "fixture-setup"
WORKLOAD = "fixture-workload"


def record(rows, *, role="load", unit="W", start=UTC, mono=10_000, gap=5000,
           meter=METER, setup=SETUP, workload=WORKLOAD, utc_offsets=None):
    prefix = HEADER + f"{role},{meter},{setup},{workload},{unit},{gap}\n" + SAMPLES
    return (prefix + "".join(
        f"{start + (elapsed if utc_offsets is None else utc_offsets[i])},{mono + elapsed},{power}\n"
        for i, (elapsed, power) in enumerate(rows)
    )).encode("ascii")


def kwh_approx(energy):
    # Round the positive magnitude once, restore the sign only for a nonzero result.
    billionths = (2 * abs(energy) * 10**9 + DIVISOR) // (2 * DIVISOR)
    whole, decimals = divmod(billionths, 10**9)
    return f"{'-' if energy < 0 and billionths else ''}{whole}.{decimals:09d}"


def check_period(period, start, end, covered, energy):
    assert period["start_utc_ms"] == start and period["end_utc_ms"] == end, period
    assert period["covered_ms"] == covered, period
    assert period["energy_mW_ms"] == (str(energy) if covered else None), period
    assert period["energy_kWh_approx"] == (kwh_approx(energy) if covered else None), period


def check_pair(report, covered, load_energy, baseline_energy):
    pair = report["paired_difference"]
    difference = load_energy - baseline_energy
    assert pair["covered_ms"] == covered, pair
    for key, value in (("load_mW_ms", load_energy), ("baseline_mW_ms", baseline_energy),
                       ("delta_mW_ms", difference)):
        assert pair[key] == (str(value) if covered else None), pair
    assert pair["delta_kWh_approx"] == (kwh_approx(difference) if covered else None), pair


def sized_record(size):
    # All rows remain legal, including when comparing the byte limit and limit + 1.
    count = 96_000
    prefix = HEADER + f"load,{METER},{SETUP},{WORKLOAD},W,5000\n" + SAMPLES
    powers = ("100000", "1000000", "100000.0", "100000.00", "100000.000", "1000000.000")
    mono = 10**18
    shortest = f"{UTC},{mono},{powers[0]}\n"
    remaining = size - len(prefix) - count * len(shortest)
    assert 0 <= remaining <= 5 * count
    parts = [prefix]
    energy = 0
    for i in range(count):
        extra = min(5, remaining)
        remaining -= extra
        power = powers[extra]
        parts.append(f"{UTC + i},{mono + i},{power}\n")
        if i + 1 < count:
            energy += int(power.split(".")[0]) * 1000  # every interval is exactly 1 ms
    data = "".join(parts).encode("ascii")
    assert len(data) == size and remaining == 0
    return data, energy, count - 1


def main(cli):
    with TemporaryDirectory(prefix="canary-wall-energy-") as folder:
        root = Path(folder)
        load = root / "load panel Ω.csv"
        base = root / "idle fixture.csv"
        # The ordinary offline command must ignore an unrelated local config.
        (root / "config.json").write_text("invalid offline fixture", encoding="ascii")
        checks = 0

        def call(*args, code=0):
            nonlocal checks
            def files():
                return {p.name: p.read_bytes() if p.is_file() and not p.is_symlink() else None
                        for p in root.iterdir()}
            before = files()
            result = subprocess.run([cli, "wall-energy", *map(str, args)], cwd=root,
                                    capture_output=True, timeout=30)
            assert files() == before
            assert result.returncode == code, (code, result.returncode, result.stdout[:320], result.stderr[:320])
            assert bool(result.stdout) == (code == 0) and bool(result.stderr) == (code != 0), result
            for private in (str(root), load.name, base.name, METER, SETUP, WORKLOAD, "FORBIDDEN_DEVICE_SETUP"):
                assert private.encode("utf-8") not in result.stdout + result.stderr, result
            checks += 1
            return result.stdout

        def report(*args):
            value = json.loads(call(*args))
            assert value["schema"] == 1 and value["basis"] == "whole_system_wall", value
            assert value["adapter"] == "CANARY-WALL-ENERGY-1", value
            for option, section in (("--file", "load"), ("--baseline", "baseline")):
                if option in args:
                    original = args[args.index(option) + 1].read_bytes()
                    assert value[section]["source_sha256"] == hashlib.sha256(original).hexdigest()
            assert value["mW_ms_per_kWh"] == str(DIVISOR), value
            return value

        help_text = call("--help")
        assert b"wall-energy" in help_text and b"--baseline" in help_text and b"--file" in help_text
        lines = help_text.splitlines()
        start = lines.index(b"CANARY-WALL-ENERGY-1")
        example = root / "help-example.csv"
        example.write_bytes(b"\n".join(lines[start:start + 6]) + b"\n")
        check_period(report("--file", example)["load"], UTC, UTC + 5000, 5000, 360_000 * 5000)
        for args in ((), ("--baseline", base), ("--file",), ("--file", load, "--file", base),
                     ("--file", load, "--baseline", base, "--baseline", base),
                     ("--help", "--file", load), ("--url", "fixture.invalid")):
            call(*args, code=2)
        call("--file", load, code=3)
        call("--file", root, code=3)
        if os.name == "posix":
            pipe = root / "pipe"
            os.mkfifo(pipe)
            call("--file", pipe, code=3)

        # One kW for one hour. The final reading is an endpoint, with no extrapolation.
        load.write_bytes(record([(0, 1000), (3_600_000, "0.001")], gap=3_600_000))
        solo = report("--file", load)
        assert solo["duration_ms"] == 3_600_000 and solo["baseline"] is None and solo["paired_difference"] is None
        check_period(solo["load"], UTC, UTC + 3_600_000, 3_600_000, DIVISOR)

        # A valid zero covers time; an NA or a gap beyond max_gap_ms contributes no interval.
        load.write_bytes(record([(0, "0"), (2000, "1.234"), (4000, "NA"), (4100, "800"),
                                 (6101, "3.5"), (6201, "NA")], gap=2000))
        solo = report("--file", load)
        check_period(solo["load"], UTC, UTC + 6201, 4100, 1234 * 2000 + 3500 * 100)
        load.write_bytes(record([(0, "NA"), (1000, 100)]))
        check_period(report("--file", load)["load"], UTC, UTC + 1000, 0, 0)

        # The physical recordings are separate. Only their elapsed-time profiles line up.
        # The five jointly observed seconds are [1,3), [6,9); unmatched energy stays in its own period.
        load_rows = [(0, 200), (2000, 300), (4000, "NA"), (6000, 500), (8000, 100), (10000, 0)]
        base_rows = [(0, "NA"), (1000, 100000), (3000, "NA"), (5000, 900000),
                     (7000, 300000), (9000, "NA"), (10000, 0)]
        start = UTC + 10000
        load.write_bytes(record(load_rows, gap=2000))
        base.write_bytes(record(base_rows, role="baseline", unit="mW", start=start, mono=0, gap=2000))
        paired = report("--baseline", base, "--file", load)
        assert paired["duration_ms"] == 10000
        check_period(paired["load"], UTC, UTC + 10000, 8000, (200 + 300 + 500 + 100) * 2_000_000)
        check_period(paired["baseline"], start, start + 10000, 6000, (100 + 900 + 300) * 2_000_000)
        check_pair(paired, 5000, (200 + 300 + 500 + 500 + 100) * 1_000_000,
                   (100 + 100 + 900 + 300 + 300) * 1_000_000)

        disjoint = [(0, 0), (1000, "NA"), (2000, "NA")]
        load.write_bytes(record(disjoint))
        base.write_bytes(record([(0, "NA"), (1000, 0), (2000, 0)], role="baseline", start=start))
        paired = report("--file", load, "--baseline", base)
        check_period(paired["load"], UTC, UTC + 2000, 1000, 0)
        check_period(paired["baseline"], start, start + 2000, 1000, 0)
        check_pair(paired, 0, 0, 0)

        # A negative half of the last displayed decimal rounds away from zero; smaller differences
        # retain their exact sign, but a rounded zero has no minus sign.
        for measured, reference in ((1800, 0), (0, 1800), (0, 1), (0, 0)):
            load.write_bytes(record([(0, measured), (1, 0)], unit="mW"))
            base.write_bytes(record([(0, reference), (1, 0)], role="baseline", unit="mW", start=UTC - 1))
            check_pair(report("--file", load, "--baseline", base), 1, measured, reference)

        # UTC is an anchor. Integrate 2,000 monotonic milliseconds despite up to 2 ms of UTC drift.
        rows = [(0, 150), (1000, 300), (2000, 600)]
        for offsets in ([0, 1001, 2002], [0, 999, 1998]):
            load.write_bytes(record(rows, utc_offsets=offsets))
            solo = report("--file", load)
            assert solo["duration_ms"] == 2000
            check_period(solo["load"], UTC, UTC + offsets[-1], 2000, (150 + 300) * 1_000_000)
        for offsets in ([0, 1002, 2003], [0, 998, 1997], [0, 0, 2000], [0, -1, 2000]):
            load.write_bytes(record(rows, utc_offsets=offsets))
            call("--file", load, code=3)

        good = record([(0, 1), (1000, 1)])
        load.write_bytes(good)
        for changed in (dict(meter="other"), dict(setup="other"), dict(workload="other"),
                        dict(gap=4999), dict(role="load"), dict(start=UTC), dict(start=UTC + 999)):
            options = dict(role="baseline", start=start)
            options.update(changed)
            base.write_bytes(record([(0, 1), (1000, 1)], **options))
            call("--file", load, "--baseline", base, code=3)
        base.write_bytes(record([(0, 1), (1001, 1)], role="baseline", start=start))
        call("--file", load, "--baseline", base, code=3)
        call("--file", base, code=3)

        for invalid in (
                record([(0, 1)]), record([(0, 1), (0, 2)]),
                record([(0, 1), (-1, 2)], utc_offsets=[0, 1]),
                record([(0, 1), (1, 1)], gap=0), record([(0, 1), (1, 1)], gap=86_400_001),
                record([(0, 1), (1, 1)], start=0), record([(0, 1), (1, 1)], unit="kWh"),
                record([(0, "1.0001"), (1, 1)]), record([(0, "1.1"), (1, 1)], unit="mW"),
                record([(0, "-1"), (1, 1)]), record([(0, "1e3"), (1, 1)]),
                record([(0, 1_000_001), (1, 1)]), record([(0, 1), (1, 1)], meter="x" * 65),
                record([(0, 1), (1, 1)], meter="bad id"), good.replace(b"CANARY-WALL-ENERGY-1", b"CANARY-WALL-ENERGY-2"),
                good.replace(b"utc_ms,monotonic_ms,power", b"utc_ms,monotonic_ms,temperature"),
                good.replace(b",10000,1\n", b",18446744073709551616,1\n"),
                record([(0, 1), (31 * 86_400_000 + 1, 1)])):
            load.write_bytes(invalid)
            call("--file", load, code=3)

        maximum_duration = 31 * 86_400_000
        load.write_bytes(record([(0, 1), (maximum_duration, 1)]))
        check_period(report("--file", load)["load"], UTC, UTC + maximum_duration, 0, 0)
        load.write_bytes(record([(n, 2) for n in range(100_000)], unit="mW"))
        read = report("--file", load)
        check_period(read["load"], UTC, UTC + 99_999, 99_999, 199_998)
        with load.open("ab") as output:
            output.write(f"{UTC+100000},110000,2\n".encode("ascii"))
        call("--file", load, code=3)
        exact, energy, duration = sized_record(FILE_LIMIT)
        load.write_bytes(exact)
        check_period(report("--file", load)["load"], UTC, UTC + duration, duration, energy)
        load.write_bytes(sized_record(FILE_LIMIT + 1)[0])
        call("--file", load, code=3)

        full = Path("/dev/full")
        if os.name == "posix" and full.is_char_device():
            load.write_bytes(good)
            with full.open("wb") as output:
                result = subprocess.run([cli, "wall-energy", "--file", load], cwd=root,
                                        stdout=output, stderr=subprocess.PIPE, timeout=10)
                assert result.returncode == 1
            checks += 1
        print(f"wall-energy: {checks} ordinary CLI cases passed")


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("wall-energy checks require enabled assertions")
    main(Path(sys.argv[1]).resolve(strict=True))
