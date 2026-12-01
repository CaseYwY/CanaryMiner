"""One-shot hour sample using only an inert installed sibling."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest


def signed(contents):
    return contents + hashlib.sha256(contents).hexdigest().encode("ascii") + b"\n"


def asset_receipt(rest):
    present, observed, size, data = rest.split(b"\n", 3)
    assert present == b"2"
    payload_size = int(size)
    return int(observed), data[:payload_size], data[payload_size:]


def legacy_public_hour(version, initial, end, receipts, report, options=b""):
    old_report = b"".join(line for line in report.splitlines(keepends=True)
                          if not line.startswith((b"MEXC Pearl spot pair metadata", b"DNS selection at capture was ")))
    prefix = f"CANARY-MARKET-HOUR-REVIEW-{version}\n".encode() + initial + b"\n" + end + b"\n" + options
    return signed(prefix + receipts + str(len(old_report)).encode() + b"\n" + old_report), old_report.decode()


def rewrite_dns_hour(raw, report, header, selection, replacement_report):
    before = report.encode("ascii")
    after = replacement_report.encode("ascii")
    suffix = str(len(before)).encode() + b"\n" + before
    assert raw[:-65].endswith(suffix)
    _, initial, end, _, originals = raw[:-65 - len(suffix)].split(b"\n", 4)
    fields = [header, initial, end]
    if selection is not None:
        fields.append(selection)
    body = b"\n".join(fields) + b"\n" + originals + str(len(after)).encode() + b"\n" + after
    return signed(body)


def require_matching_batch_dns(path, run):
    raw = path.read_bytes()
    fields = raw[:-65].split(b"\n", 6)
    first_size = int(fields[5])
    first, tail = fields[6][:first_size], fields[6][first_size:]
    single = path.with_name("first-original.cmh")
    try:
        single.write_bytes(first)
        original = run("--open-review", single.name)
        assert original.returncode == 0 and "DNS selection at capture was system resolver" in original.stdout
        changed = rewrite_dns_hour(first, original.stdout, b"CANARY-MARKET-HOUR-REVIEW-12", b"2",
                                   original.stdout.replace("system resolver", "Cloudflare DoH"))
        single.write_bytes(changed)
        assert run("--open-review", single.name).returncode == 0
        fields[5] = str(len(changed)).encode()
        fields[6] = changed + tail
        path.write_bytes(signed(b"\n".join(fields)))
        refused = run("--open-review", path.name)
        assert refused.returncode == 3 and "does not match the requested sequence" in refused.stderr, refused
    finally:
        single.unlink()
        path.write_bytes(raw)


def main(cli_path, fixture, enabled, sample_only):
    worker_name = "canary_public_json_worker" + (".exe" if os.name == "nt" else "")
    libc = os.confstr("CS_GNU_LIBC_VERSION") if sys.platform == "linux" else None
    older_linux = libc and tuple(map(int, libc.split()[1].split(".")[:2])) < (2, 40)
    allow = "--allow-public-candles"
    fallback = "--kraken-fallback"
    with tempfile.TemporaryDirectory(prefix="canary-hour-sample-") as directory:
        root = Path(directory)
        installed = root / "installed"
        operator = root / "operator"
        installed.mkdir()
        operator.mkdir()
        config = operator / "config.json"
        config.write_text("private-sentinel", encoding="ascii")
        cli = installed / ("canary-miner.exe" if os.name == "nt" else "canary-miner")
        shutil.copy2(cli_path, cli)
        helper = installed / worker_name
        shutil.copy2(fixture, helper)
        # Check the staged images before running any command. The CUDA stub exits
        # on device setup; the HTTP fixture reads its response from scenario files.
        cli_image, helper_image = cli.read_bytes(), helper.read_bytes()
        if cli_image == helper_image:
            raise SystemExit("The miner and the market test fixture must be different programs.")
        if not sample_only and b"FORBIDDEN_DEVICE_SETUP (host CLI stub)" not in cli_image:
            raise SystemExit("Dashboard checks require the host CLI stub.")
        if b"identity-scenario" not in helper_image:
            raise SystemExit("The public JSON helper must be the market test fixture.")
        shutil.copy2(helper, operator / worker_name)
        if not sample_only:
            preferences = "canary_preferences_worker" + (".exe" if os.name == "nt" else "")
            shutil.copy2(cli_path.parent / preferences, installed / preferences)
        requests = installed / "candle-requests"
        resolver_requests = installed / "resolver-requests"
        resolver = "fd00::53"
        dns = ("--dns-server", resolver)
        scenario = installed / "candle-scenario"
        archive = operator / "public.cmh"
        save = (allow, "--save-review", archive.name)
        temporary = archive.with_suffix(".cmh.tmp")
        sample_archive = operator / "sample.cmh"
        capture = (allow, "--save-sample", sample_archive.name)

        def call(command, *args, timeout=8):
            result = subprocess.run([cli, command, *args], cwd=operator, capture_output=True, text=True, timeout=timeout)
            assert all(private not in result.stdout + result.stderr for private in
                       ("private-sentinel", "FORBIDDEN_DEVICE_SETUP")), result
            return result

        def run(*args, timeout=8):
            return call("market-hour", *args, timeout=timeout)

        def launched(expected, requested_end=None):
            rows = [line.split() for line in requests.read_text(encoding="ascii").splitlines()]
            assert [row[0] for row in rows] == expected, rows
            intervals = {(int(row[1]), int(row[2])) for row in rows}
            assert len(intervals) == 1, rows
            start, end = intervals.pop()
            assert start % 60 == end % 60 == 0 and end - start == 3600
            if requested_end is None:
                assert 5 <= int(time.time()) - end <= 90
            else:
                assert end == requested_end, rows
            requests.unlink()
            return start, end

        for flag in ("--help", "-h"):
            result = run(flag)
            assert result.returncode == 0 and "market-hour " + allow in result.stdout
            assert "--save-sample" in result.stdout and "--minutes 1..719" in result.stdout
        for arguments in ((), (allow, allow), (allow, "--no-market"), (allow, "--config", config.name),
                          ("--file", config.name, allow), (allow + "=true",), ("--help", allow),
                          ("--allow-public-candle\uff53",), ("--url", "private-sentinel"), dns,
                          (allow, "--dns-server"), (allow, "--dns-server", "hostname"),
                          (allow, *dns, *dns), ("--file", config.name, *dns),
                          ("--open-review", archive.name, *dns), (allow, "--dn\uff53-server", resolver),
                          (fallback,), (allow, fallback, fallback), (allow, fallback + "=true"),
                          (allow, "--kraken-fallbac\u212a"), ("--open-review", archive.name, fallback),
                          ("--save-sample", sample_archive.name), (allow, "--save-sample"),
                          (*capture, "--save-review", archive.name), (*capture, *capture[1:]),
                          (allow, "--save-sampl\uff45", sample_archive.name), (allow, "--save-sample", "../bad.cmh"),
                          ("--end-utc", "1700000040"), (allow, "--end-utc"), (allow, "--end-utc", "0"),
                          (allow, "--end-utc", "01700000040"), (allow, "--end-utc", "\uff11"),
                          (allow, "--end-utc", "1700000040", "--end-utc", "1700000040"),
                          ("--open-review", archive.name, "--end-utc", "1700000040"),
                          (allow, "--hours"), (allow, "--hours", "1"), (allow, "--hours", "9"),
                          (allow, "--hours", "08"), (allow, "--hour\uff53", "8"), ("--hours", "8"),
                          (allow, "--hours", "2", "--hours", "8"), ("--open-review", archive.name, "--hours", "2"),
                          (allow, "--minutes"), (allow, "--minutes", "0"), (allow, "--minutes", "720"),
                          (allow, "--minutes", "01"), (allow, "--minute\uff53", "1"), ("--minutes", "1"),
                          (allow, "--minutes", "1", "--minutes", "61"),
                          (allow, "--minutes", "61", "--hours", "2"), (allow, "--hours", "2", "--minutes", "61"),
                          ("--open-review", archive.name, "--minutes", "1")):
            result = run(*arguments)
            assert result.returncode == 2 and not result.stdout and not requests.exists(), result
        result = call("market-hou\uff52", allow)
        assert result.returncode == 2 and not result.stdout and not requests.exists(), result

        ticker = "--allow-public-tickers"
        trades = "--allow-public-trades"
        reward = "--allow-public-reward"
        hour_only = "--allow-public-hour-only"
        dashboard_dns = "--market-dns-server"
        dns_help = f"{dashboard_dns} IP|system|cloudflare-doh"
        dns_required = "--market-dns-server requires --allow-public-tickers at the Dashboard parent"
        dns_usage = "--market-dns-server requires one unicast IPv4 or unscoped IPv6 address for run"
        hour_only_parent = "--allow-public-hour-only requires the Dashboard parent"
        hour_only_once = "--allow-public-hour-only is accepted once without a value"
        dashboard_refusals = (
            ([reward, reward], "--allow-public-reward is accepted once without a value"),
            ([reward + "=true"], "--allow-public-reward is accepted once without a value"),
            ([reward, "--worker-child"], "--allow-public-reward requires the Dashboard parent"),
            (["--pass", reward, dashboard_dns, resolver], dns_required),
            ([trades, trades], "--allow-public-trades is accepted once, for run only"),
            ([trades + "=true"], "--allow-public-trades takes no value"),
            ([ticker, trades], "cannot be combined with --allow-public-tickers"),
            ([trades, "--worker-child"], "--allow-public-trades requires the Dashboard parent"),
            (["--pass", trades, dashboard_dns, resolver], dns_required),
            ([allow], "Dashboard candles require --allow-public-tickers as well"),
            ([ticker, allow, allow], "--allow-public-candles is accepted once, for run only"),
            ([ticker, allow + "=true"], "--allow-public-candles takes no value"),
            ([ticker, fallback], "--kraken-fallback requires --allow-public-candles at the Dashboard parent"),
            ([ticker, allow, fallback, fallback], "--kraken-fallback is accepted once without a value"),
            ([ticker, allow, fallback + "=true"], "--kraken-fallback is accepted once without a value"),
            ([ticker, allow, fallback, "--worker-child"], "--kraken-fallback requires --allow-public-candles at the Dashboard parent"),
            (["--pass", ticker, allow], "Dashboard candles require --allow-public-tickers as well"),
            ([dashboard_dns, resolver], dns_required),
            ([dashboard_dns, "system"], dns_required),
            (["--pass", ticker, dashboard_dns, resolver], dns_required),
            ([ticker, dashboard_dns], dns_usage),
            ([ticker, dashboard_dns, "private-sentinel"], dns_usage),
            ([ticker, dashboard_dns, "fe80::53%1"], dns_usage),
            ([ticker, dashboard_dns + "=" + resolver], dns_usage),
            ([ticker, dashboard_dns, resolver, dashboard_dns, resolver], dns_usage),
            ([ticker, dashboard_dns, "--worker", "fixture-name", resolver], dns_usage),
            ([ticker, dashboard_dns, resolver, "--worker-child"], dns_required),
            ([hour_only, hour_only], hour_only_once),
            ([hour_only + "=true"], hour_only_once),
            ([hour_only, ticker], hour_only_parent),
            ([trades, hour_only], hour_only_parent),
            ([hour_only, allow], hour_only_parent),
            ([hour_only, "--worker-child"], hour_only_parent),
            (["--pass", hour_only, dashboard_dns, resolver], dns_required),
            ([hour_only, dashboard_dns], dns_usage),
        )
        # Native installs only exercise the one-shot command; run refusals use the inert host binary.
        for args, expected in (() if sample_only else dashboard_refusals):
            result = subprocess.run([cli, "run", "--pool", "kryptex", "--wallet", "prl1" + "q" * 59,
                                     *args], cwd=installed, capture_output=True, text=True, timeout=8)
            assert result.returncode == 2 and not result.stdout and expected in result.stderr, result
            assert resolver not in result.stderr and "private-sentinel" not in result.stderr
            assert not requests.exists() and not (installed / "ticker-requests").exists()
        if not sample_only:
            run_help = call("run", "--help")
            assert run_help.returncode == 0 and trades in run_help.stdout and hour_only in run_help.stdout
            assert any(allow in line and "with either quote flag" in line for line in run_help.stdout.splitlines())
            assert dns_help in run_help.stdout and reward in run_help.stdout
            full_help = call("run", "--help-all")
            assert full_help.returncode == 0 and dns_help in full_help.stdout
            positive = call("run", ticker, allow, dashboard_dns, resolver, "--help")
            assert positive.returncode == 0 and dns_help in positive.stdout
            assert resolver not in positive.stdout + positive.stderr
            for flags in ([ticker, allow, fallback, dashboard_dns, resolver],
                          [trades, allow, fallback, dashboard_dns, resolver],
                          [hour_only], [fallback, hour_only, dashboard_dns, resolver],
                          [reward], [reward, dashboard_dns, resolver], [reward, hour_only], [reward, ticker],
                          [hour_only, dashboard_dns, "system"],
                          ["--no-market", hour_only]):
                admitted = subprocess.run([cli, "run", "--algo", "pearl-pow", "--pool", "kryptex",
                                           "--wallet", "prl1" + "q" * 59, "--no-donation",
                                           *flags],
                                          cwd=operator, capture_output=True, text=True, timeout=8)
                if older_linux:
                    assert admitted.returncode == 3 and "Pre-run preferences unavailable" in admitted.stderr, admitted
                    assert "FORBIDDEN_DEVICE_SETUP" not in admitted.stderr, admitted
                else:
                    assert admitted.returncode == 97 and "FORBIDDEN_DEVICE_SETUP" in admitted.stderr, admitted
                assert resolver not in admitted.stdout + admitted.stderr
            for args in (("--allow-public-rewar\uff44", dashboard_dns, resolver),
                         ("--allow-public-ticker\uff53", dashboard_dns, resolver),
                         ("--allow-public-trade\uff53", dashboard_dns, resolver),
                         ("--allow-public-hour-onl\uff59", dashboard_dns, resolver),
                         (ticker, "\u00ad-market-dns-server", resolver),
                         (ticker, "--market-dns-\u017ferver", resolver),
                         (ticker, allow, "--kraken-fallbac\u212a")):
                rejected = call("run", *args)
                assert rejected.returncode in (1, 2) and not rejected.stdout
            for command in ("status", "version", "settings", "list-devices", "selftest"):
                rejected = call(command, dashboard_dns, resolver)
                assert rejected.returncode == 2 and "--market-dns-server is for run only" in rejected.stderr
                rejected = call(command, reward)
                assert rejected.returncode == 2 and f"{reward} is for run only" in rejected.stderr
                rejected = call(command, hour_only)
                assert rejected.returncode == 2 and f"{hour_only} is for run only" in rejected.stderr
            for alias in ("--version", "--list-devices"):
                rejected = call(dashboard_dns, resolver, alias)
                assert rejected.returncode == 2 and "--market-dns-server is for run only" in rejected.stderr
                rejected = call(alias, dashboard_dns, resolver)
                assert rejected.returncode == 2 and "--market-dns-server is for run only" in rejected.stderr
                for args in ((hour_only, alias), (alias, hour_only)):
                    rejected = call(*args)
                    assert rejected.returncode == 2 and f"{hour_only} is for run only" in rejected.stderr
            assert not requests.exists() and not (installed / "ticker-requests").exists()

        assert not resolver_requests.exists()
        if not enabled:
            for args in ((allow,), save, capture, (allow, *dns), (allow, fallback, *dns),
                         (allow, "--end-utc", "1700000040"), (allow, "--hours", "8")):
                result = run(*args)
                assert result.returncode == 3 and not result.stdout and "HTTPS unavailable in this build" in result.stderr
            assert not requests.exists()
            assert not archive.exists() and not sample_archive.exists() and not resolver_requests.exists()
            print("Public hour: default build refuses network opt-in")
            return 0
        result = run(allow)
        unavailable = "verified HTTPS/c-ares backend unavailable"
        if sys.platform == "linux" and not requests.exists() and unavailable in result.stdout:
            assert older_linux, result
            return 77
        assert result.returncode == 0 and not result.stderr, result
        start, end = launched(["4", "5"])
        assert f"UTC seconds [{start}, {end})" in result.stdout
        assert re.search(r"window ended [0-9]+ s ago", result.stdout)
        assert "candle finality is unverified" in result.stdout
        assert result.stdout.count("60/60 elapsed minute buckets") == 2
        assert "180 / 60" in result.stdout and "210 / 60" in result.stdout
        assert len(re.findall(r"observed UTC [0-9]+ \(receipt age [0-9]+ s\)", result.stdout)) == 2
        identity_requests = installed / "identity-requests"
        identity_scenario = installed / "identity-scenario"
        assert identity_requests.read_text(encoding="ascii").splitlines() == ["13"]
        identity_requests.unlink()
        identity_scenario.write_text("wrong-pair", encoding="ascii")
        denied = run(allow, fallback)
        assert denied.returncode == 3 and "public market asset identity could not be verified" in denied.stdout, denied
        assert "210 / 60" not in denied.stdout
        launched(["5"])
        assert identity_requests.read_text(encoding="ascii").splitlines() == ["13"]
        identity_requests.unlink()
        captured_denial = run(*capture, fallback)
        assert captured_denial.returncode == 3 and "MEXC Pearl spot pair metadata: identity refused" in captured_denial.stdout
        assert b'"symbol":"PRLUSDT"' in sample_archive.read_bytes()
        assert run("--open-review", sample_archive.name).stdout == captured_denial.stdout
        launched(["5"])
        sample_archive.unlink()
        identity_requests.unlink()
        identity_scenario.write_text("future-clock", encoding="ascii")
        captured_clock_failure = run(*capture, fallback)
        assert captured_clock_failure.returncode == 3 and not captured_clock_failure.stderr
        assert "public market asset observation time could not be verified" in captured_clock_failure.stdout
        assert "MEXC Pearl spot pair metadata: unavailable" in captured_clock_failure.stdout
        assert "210 / 60" not in captured_clock_failure.stdout
        launched(["5"])
        assert identity_requests.read_text(encoding="ascii").splitlines() == ["13"]
        replay = run("--open-review", sample_archive.name)
        assert replay.returncode == 0 and replay.stdout == captured_clock_failure.stdout and not replay.stderr
        sample_archive.unlink()
        identity_requests.unlink()
        identity_scenario.unlink()

        batch_end = (int(time.time()) - 5) // 60 * 60 - 3600
        batch_archive = operator / "batch.cmh"
        batch = run(allow, "--hours", "8", "--end-utc", str(batch_end), "--save-review", batch_archive.name,
                    timeout=45)
        assert batch.returncode == 0 and "1680 / 480" in batch.stdout and not batch.stderr, batch
        batch_rows = [line.split() for line in requests.read_text(encoding="ascii").splitlines()]
        assert batch_rows == [
            [feed, str(batch_end - 3600 * (8 - i)), str(batch_end - 3600 * (7 - i))]
            for i in range(8) for feed in ("4", "5")
        ], batch_rows
        requests.unlink()
        identity_requests.unlink()
        assert batch_archive.read_bytes().startswith(b"CANARY-MARKET-HOUR-REVIEW-13\n")
        batch_replay = run("--open-review", batch_archive.name)
        assert batch_replay.returncode == 0 and batch_replay.stdout == batch.stdout and not batch_replay.stderr
        require_matching_batch_dns(batch_archive, run)
        batch_bytes = batch_archive.read_bytes()

        def combine_batch(minutes, cutoff, *sources):
            return run("--combine-public-hours", "--end-utc", str(batch_end), "--minutes", str(minutes),
                       "--as-of-utc", str(cutoff), *sources)

        batch_cutoff = int(batch_bytes.split(b"\n", 4)[3])
        recombined_archive = operator / "recombined.cmh"
        recombined = combine_batch(480, batch_cutoff, "--archive", batch_archive.name,
                                   "--save-review", recombined_archive.name)
        assert (recombined.returncode, recombined.stderr, recombined.stdout) == (0, "", batch.stdout), recombined
        assert batch_bytes in recombined_archive.read_bytes()
        assert not requests.exists()
        batch_archive.unlink()
        assert run("--open-review", recombined_archive.name).stdout == recombined.stdout
        recombined_archive.unlink()
        print("Historical public batch: 8 hours collected and replayed in one command")

        for minutes, chunks, expected_sum in ((1, 1, 6), (61, 2, 216), (719, 12, 2519)):
            sample_flag = "--save-sample" if minutes == 1 else "--save-review"
            result = run(allow, "--minutes", str(minutes), "--end-utc", str(batch_end), sample_flag,
                         batch_archive.name, timeout=40)
            assert result.returncode == 0 and not result.stderr, result
            assert f"UTC seconds [{batch_end - 60 * minutes}, {batch_end})" in result.stdout
            assert f"{minutes}/{minutes} usable minutes" in result.stdout
            assert f"{expected_sum} / {minutes}" in result.stdout, result
            rows = [line.split() for line in requests.read_text(encoding="ascii").splitlines()]
            assert rows == [[feed, str(batch_end - 3600 * (chunks - i)), str(batch_end - 3600 * (chunks - i - 1))]
                            for i in range(chunks) for feed in ("4", "5")], rows
            requests.unlink()
            identity_requests.unlink()
            version = 10 if minutes == 1 else 13
            assert batch_archive.read_bytes().startswith(f"CANARY-MARKET-HOUR-REVIEW-{version}\n".encode())
            replayed = run("--open-review", batch_archive.name)
            assert replayed.returncode == 0 and replayed.stdout == result.stdout and not replayed.stderr
            if minutes == 719:
                capped = combine_batch(minutes, int(time.time()), "--archive", batch_archive.name,
                                       "--archive", batch_archive.name)
                assert capped.returncode == 3 and "exceeds the original public hour limit" in capped.stderr, capped
            assert not requests.exists() and not identity_requests.exists()
            batch_archive.unlink()
        print("Historical public minute windows: 1, 61 and 719 minutes collected and replayed")

        scenario.write_text("limited", encoding="ascii")
        partial = run(allow, "--minutes", "61", "--end-utc", str(batch_end), "--save-sample", batch_archive.name)
        assert partial.returncode == 3 and "Original public hours 1" in partial.stdout and not partial.stderr, partial
        assert "Remaining hours withheld after a provider response." in partial.stdout
        launched(["4", "5"], batch_end - 3600)
        identity_requests.unlink()
        raw = batch_archive.read_bytes()
        assert raw.startswith(b"CANARY-MARKET-HOUR-REVIEW-10\n")
        replayed = run("--open-review", batch_archive.name)
        assert replayed.returncode == 0 and replayed.stdout == partial.stdout and not replayed.stderr
        clipped = combine_batch(61, int(raw.split(b"\n", 4)[3]), "--archive", batch_archive.name)
        assert (clipped.returncode, clipped.stderr) == (3, ""), clipped
        assert "MEXC Pearl mainnet PRL/USDT: 1/61 usable minutes" in clipped.stdout
        assert "Coinbase USDT/USD: 0/61 usable minutes" in clipped.stdout
        batch_archive.write_bytes(signed(raw[:-65].replace(b"CANARY-MARKET-HOUR-REVIEW-10\n",
                                                           b"CANARY-MARKET-HOUR-REVIEW-9\n", 1)))
        refused = run("--open-review", batch_archive.name)
        assert refused.returncode == 3 and "invalid historical batch sample bounds" in refused.stderr, refused
        assert not requests.exists() and not identity_requests.exists()
        batch_archive.unlink()
        scenario.unlink()

        scenario.write_text("prefix-gap-kraken-throttled", encoding="ascii")
        narrow = run(allow, "--minutes", "1", "--end-utc", str(batch_end), fallback,
                     "--save-review", batch_archive.name)
        assert narrow.returncode == 0 and "6 / 1" in narrow.stdout, narrow
        assert "Kraken USDT/USD fallback: provider requested backoff" in narrow.stderr, narrow
        launched(["4", "5", "3"], batch_end)
        identity_requests.unlink()
        replayed = run("--open-review", batch_archive.name)
        assert replayed.returncode == 0 and replayed.stdout == narrow.stdout and not replayed.stderr
        assert not requests.exists() and not identity_requests.exists()
        batch_archive.unlink()
        scenario.unlink()

        too_early = run(allow, "--hours", "8", "--end-utc", "28800", "--save-review", batch_archive.name)
        assert too_early.returncode == 3 and not too_early.stdout and not batch_archive.exists()
        assert not requests.exists() and not identity_requests.exists()
        too_early = run(allow, "--minutes", "61", "--end-utc", "7200", "--save-sample", batch_archive.name)
        assert too_early.returncode == 3 and not too_early.stdout and not batch_archive.exists()
        assert not requests.exists() and not identity_requests.exists()

        # An explicit fallback is tried only on eligible hours and never splices FX sources.
        scenario.write_text("gap-fx", encoding="ascii")
        fallback_batch = run(allow, "--hours", "2", fallback, "--end-utc", str(batch_end), timeout=16)
        assert fallback_batch.returncode == 0 and "960 / 120" in fallback_batch.stdout, fallback_batch
        rows = [line.split() for line in requests.read_text(encoding="ascii").splitlines()]
        assert rows == [[feed, str(batch_end - 3600 * (2 - i)), str(batch_end - 3600 * (1 - i))]
                        for i in range(2) for feed in ("4", "5", "3")], rows
        requests.unlink()
        identity_requests.unlink()

        for mode, feeds, detail in (
            ("limited", ["4", "5"], "Coinbase USDT/USD: provider requested backoff. HTTP 429. Retry-After 1 s"),
            ("kraken-throttled", ["4", "5", "3"], "Kraken USDT/USD fallback: provider requested backoff"),
            ("forbidden", ["4", "5"], "Coinbase USDT/USD: provider refused access. HTTP 403"),
            ("restricted", ["4", "5"], "Coinbase USDT/USD: provider refused access. HTTP 451"),
        ):
            scenario.write_text(mode, encoding="ascii")
            opts = (allow, "--hours", "3", "--end-utc", str(batch_end), fallback)
            sampled = run(*opts, "--save-sample", batch_archive.name)
            assert sampled.returncode == 3 and not sampled.stderr, sampled
            assert "Original public hours 1" in sampled.stdout
            assert "Remaining hours withheld after a provider response." in sampled.stdout and detail in sampled.stdout
            launched(feeds, batch_end - 7200)
            assert identity_requests.read_text(encoding="ascii").splitlines() == ["13"]
            identity_requests.unlink()
            raw = batch_archive.read_bytes()
            assert raw.startswith(b"CANARY-MARKET-HOUR-REVIEW-9\n")
            batch_replay = run("--open-review", batch_archive.name)
            assert batch_replay.returncode == 0 and batch_replay.stdout == sampled.stdout and not batch_replay.stderr
            if mode == "limited":
                header, end, minutes, cutoff, count, size, remainder = raw[:-65].split(b"\n", 6)
                reused = combine_batch(180, int(cutoff), "--archive", batch_archive.name)
                assert (reused.returncode, reused.stderr) == (3, ""), reused
                assert "MEXC Pearl mainnet PRL/USDT: 60/180 usable minutes" in reused.stdout
                assert "Coinbase USDT/USD: 0/180 usable minutes" in reused.stdout
                inner_size = int(size)
                inner, report = remainder[:inner_size], remainder[inner_size:]
                inn_header, _, inn_end, inn_rest = inner[:-65].split(b"\n", 3)
                shifted_end = int(end) + 3600
                forged_inner = signed(b"\n".join((inn_header, str(shifted_end + 1).encode(), inn_end, inn_rest)))
                forged = signed(b"\n".join((header, str(shifted_end).encode(), str(int(minutes) + 60).encode(),
                                            cutoff, count, str(len(forged_inner)).encode(), forged_inner + report)))
                batch_archive.write_bytes(forged)
                refused = run("--open-review", batch_archive.name)
                assert refused.returncode == 3 and "end was unavailable at command startup" in refused.stderr, refused
            batch_archive.unlink()
            incomplete = run(*opts, "--save-review", batch_archive.name)
            assert incomplete.returncode == 3 and not incomplete.stdout and "complete aligned" in incomplete.stderr
            assert detail in incomplete.stderr
            launched(feeds, batch_end - 7200)
            identity_requests.unlink()
            assert not batch_archive.exists() and not batch_archive.with_suffix(".cmh.tmp").exists()
        scenario.unlink()

        # An implicit end is frozen at the newest eligible UTC boundary.
        implicit = run(allow, "--hours", "2", "--save-sample", batch_archive.name, timeout=16)
        assert implicit.returncode == 0 and "Sample result: complete" in implicit.stdout, implicit
        match = re.search(r"UTC seconds \[([0-9]+), ([0-9]+)\)", implicit.stdout)
        begin, end = map(int, match.groups())
        assert end - begin == 7200 and 5 <= int(time.time()) - end <= 90
        assert requests.read_text(encoding="ascii").splitlines() == [
            f"{feed} {hour} {hour + 3600}" for hour in (begin, begin + 3600) for feed in ("4", "5")
        ]
        requests.unlink()
        identity_requests.unlink()
        assert batch_archive.read_bytes().startswith(b"CANARY-MARKET-HOUR-REVIEW-9\n")
        assert run("--open-review", batch_archive.name).stdout == implicit.stdout
        require_matching_batch_dns(batch_archive, run)
        batch_archive.unlink()

        if os.name != "nt":
            with subprocess.Popen([cli, "market-hour", allow, "--hours", "3", "--end-utc", str(batch_end),
                                   "--save-sample", batch_archive.name], cwd=operator,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) as child:
                try:
                    deadline = time.monotonic() + 5
                    while time.monotonic() < deadline:
                        if requests.exists() and any(line.startswith("5 ") for line in requests.read_text().splitlines()):
                            break
                        assert child.poll() is None
                        time.sleep(0.02)
                    else:
                        raise AssertionError("batch did not reach the first FX request")
                    child.send_signal(signal.SIGINT)
                    out, err = child.communicate(timeout=4)
                    assert child.returncode == 130 and not out and "sample cancelled" in err
                finally:
                    if child.poll() is None:
                        child.kill()
                        child.wait(timeout=3)
            launched(["4", "5"], batch_end - 7200)
            identity_requests.unlink()
            assert not batch_archive.exists() and not batch_archive.with_suffix(".cmh.tmp").exists()

        # Collect the eight requested UTC hours now, then reconstruct the historical mean offline.
        historical_end = (int(time.time()) - 5) // 60 * 60 - 3600
        historical_archives = []
        requested = ("--end-utc", str(historical_end))
        for early_end in (3600, historical_end + 1, historical_end + 7200):
            denied = run(allow, "--end-utc", str(early_end), "--save-review", "invalid-end.cmh")
            assert denied.returncode == 3 and not denied.stdout and "completed UTC minute boundary" in denied.stderr, denied
            assert not (operator / "invalid-end.cmh").exists()
            assert not requests.exists() and not identity_requests.exists()
        for index in range(8):
            end = historical_end - 3600 * (7 - index)
            target = operator / f"historical-{index}.cmh"
            result = run(allow, "--end-utc", str(end), "--save-review", target.name)
            assert result.returncode == 0 and not result.stderr, result
            assert "Historical public candle sample" in result.stdout and f"UTC seconds [{end - 3600}, {end})" in result.stdout
            assert "180 / 60" in result.stdout and "210 / 60" in result.stdout
            launched(["4", "5"], end)
            raw_history = target.read_bytes()
            assert raw_history.startswith(b"CANARY-MARKET-HOUR-REVIEW-12\n")
            assert "DNS selection at capture was system resolver" in result.stdout
            replay = run("--open-review", target.name)
            assert replay.returncode == 0 and replay.stdout == result.stdout and not replay.stderr, replay
            assert not requests.exists()
            if index == 0:
                header, initial, _, rest = raw_history[:-65].split(b"\n", 3)
                future = str((int(initial) // 60 + 1) * 60).encode()
                for forged in (b"\n".join((header, initial, future, rest)),
                               raw_history[:-65].replace(b"REVIEW-12\n", b"REVIEW-11\n", 1)):
                    invalid = operator / "forged-window.cmh"
                    invalid.write_bytes(signed(forged))
                    refused = run("--open-review", invalid.name)
                    assert refused.returncode == 3 and not refused.stdout and "archive unavailable or invalid" in refused.stderr
                    invalid.unlink()
            historical_archives.extend(("--archive", target.name))
        cutoff = int(time.time())
        combined = run("--combine-public-hours", "--end-utc", str(historical_end), "--minutes", "480",
                       "--as-of-utc", str(cutoff), *historical_archives, "--save-review", "backfilled.cmh")
        assert combined.returncode == 0 and not combined.stderr, combined
        assert "1440 / 480" in combined.stdout and "1680 / 480" in combined.stdout
        assert "DNS selections in original hours | system resolver=8" in combined.stdout
        assert (operator / "backfilled.cmh").read_bytes().startswith(b"CANARY-MARKET-HOUR-REVIEW-8\n")
        for name in historical_archives[1::2]:
            (operator / name).unlink()
        replay = run("--open-review", "backfilled.cmh")
        assert replay.returncode == 0 and replay.stdout == combined.stdout and not replay.stderr
        (operator / "backfilled.cmh").unlink()
        print("Historical public hours: 8 captures and 480-minute offline replay passed")
        identity_requests.unlink()
        assert not requests.exists()

        latest = run(*save)
        assert latest.returncode == 0 and not latest.stderr
        _, latest_end = launched(["4", "5"])
        assert archive.read_bytes().startswith(b"CANARY-MARKET-HOUR-REVIEW-11\n")
        older_name = "older.cmh"
        older = run(allow, "--end-utc", str(latest_end - 3600), "--save-review", older_name,
                    "--dns-server", "cloudflare-doh")
        assert older.returncode == 0 and not older.stderr
        launched(["4", "5"], latest_end - 3600)
        assert resolver_requests.read_text(encoding="ascii").splitlines() == ["cloudflare-doh"] * 2
        resolver_requests.unlink()
        assert "DNS selection at capture was Cloudflare DoH" in older.stdout
        older_captured = int(re.search(r"Capture UTC ([0-9]+)", older.stdout)[1])
        mixed_args = ("--combine-public-hours", "--end-utc", str(latest_end), "--minutes", "120",
                      "--as-of-utc")
        sources = ("--archive", archive.name, "--archive", older_name)
        early = run(*mixed_args, str(older_captured - 1), *sources)
        assert early.returncode == 3 and not early.stdout and "saved review cutoff is in the future" in early.stderr
        mixed = run(*mixed_args, str(older_captured), *sources, "--save-review", "mixed.cmh")
        assert mixed.returncode == 0 and "420 / 120" in mixed.stdout, mixed
        assert "DNS selections in original hours | system resolver=1 | Cloudflare DoH=1" in mixed.stdout
        mixed_archive = operator / "mixed.cmh"
        v8 = mixed_archive.read_bytes()
        assert v8.startswith(b"CANARY-MARKET-HOUR-REVIEW-8\n")
        assert run("--open-review", mixed_archive.name).stdout == mixed.stdout
        mixed_archive.write_bytes(signed(v8[:-65].replace(b"REVIEW-8\n", b"REVIEW-6\n", 1)))
        assert run("--open-review", mixed_archive.name).returncode == 3
        mixed_archive.unlink()
        older_archive = operator / older_name
        old_report = older.stdout.rsplit("DNS selection at capture was ", 1)[0]
        older_archive.write_bytes(rewrite_dns_hour(older_archive.read_bytes(), older.stdout,
                                                   b"CANARY-MARKET-HOUR-REVIEW-7", None, old_report))
        assert run("--open-review", older_name).stdout == old_report
        mixed_legacy = run(*mixed_args, str(older_captured), *sources, "--save-review", "mixed-legacy.cmh")
        assert mixed_legacy.returncode == 0 and not mixed_legacy.stderr, mixed_legacy
        assert "DNS selections in original hours | unrecorded=1 | system resolver=1" in mixed_legacy.stdout
        assert run("--open-review", "mixed-legacy.cmh").stdout == mixed_legacy.stdout
        assert not requests.exists() and not resolver_requests.exists()
        (operator / "mixed-legacy.cmh").unlink()
        older_archive.unlink()
        archive.unlink()
        identity_requests.unlink()
        assert not requests.exists()

        scenario.write_text("gap-fx", encoding="ascii")
        incomplete = run(allow, *capture[1:], *dns, *requested)
        assert incomplete.returncode == 3 and not incomplete.stderr and "Sample result: incomplete" in incomplete.stdout
        assert "Historical public candle sample" in incomplete.stdout and "59/60 elapsed minute buckets" in incomplete.stdout
        assert sample_archive.read_bytes().startswith(b"CANARY-MARKET-HOUR-REVIEW-12\n")
        assert "DNS selection at capture was custom DNS" in incomplete.stdout
        assert run("--open-review", sample_archive.name).stdout == incomplete.stdout
        launched(["4", "5"], historical_end)
        assert resolver_requests.read_text(encoding="ascii").splitlines() == [resolver, resolver]
        resolver_requests.unlink()
        identity_requests.unlink()
        sample_archive.unlink()
        assert not requests.exists()

        fallback_hour = run(*save, fallback, *requested)
        assert fallback_hour.returncode == 0 and not fallback_hour.stderr, fallback_hour
        assert "Historical public candle sample" in fallback_hour.stdout and "480 / 60" in fallback_hour.stdout
        launched(["4", "5", "3"], historical_end)
        assert run("--open-review", archive.name).stdout == fallback_hour.stdout
        scenario.unlink()
        identity_requests.unlink()
        archive.unlink()
        assert not requests.exists()

        assert not resolver_requests.exists()
        for args in ((allow, *dns), (*save, *dns), (allow, *dns, *save[1:])):
            resolved = run(*args)
            assert resolved.returncode == 0 and not resolved.stderr and resolver not in resolved.stdout, resolved
            assert "180 / 60" in resolved.stdout and "210 / 60" in resolved.stdout
            launched(["4", "5"])
            assert resolver_requests.read_text(encoding="ascii").splitlines() == [resolver, resolver]
            resolver_requests.unlink()
            if "--save-review" in args:
                assert resolver.encode("ascii") not in archive.read_bytes()
                assert "DNS selection at capture was custom DNS" in resolved.stdout
                replay = run("--open-review", archive.name)
                assert replay.returncode == 0 and replay.stdout == resolved.stdout and not replay.stderr, replay
                archive.unlink()
            assert not requests.exists() and not resolver_requests.exists()

        for mode, expected in (
            ("gap-fx", "59/60 elapsed minute buckets"),
            ("gap-pearl", "59/60 elapsed minute buckets"),
            ("malformed", "invalid minute response schema"),
            ("future", "invalid response observation time"),
            ("stale", "invalid response observation time"),
            ("limited", "provider rate limited"),
            ("blocked", "non-public destination refused"),
        ):
            scenario.write_text(mode, encoding="ascii")
            result = run(allow)
            assert result.returncode == 3 and not result.stderr and expected in result.stdout, result
            assert "210 / 60" not in result.stdout and "Mean USD per PRL (exact sum / minutes): N/A" in result.stdout
            assert ("180 / 60" in result.stdout) == (mode != "gap-pearl")
            launched(["4", "5"])
            result = run(*save)
            assert result.returncode == 3 and not result.stdout and "complete aligned" in result.stderr, result
            assert expected in result.stderr and "UTC seconds [" in result.stderr, result
            assert "MEXC Pearl mainnet PRL/USDT:" in result.stderr and "Coinbase USDT/USD:" in result.stderr
            assert "Mean " not in result.stderr and "180 / 60" not in result.stderr
            launched(["4", "5"])
            assert not archive.exists() and not temporary.exists()

        scenario.write_text("archive", encoding="ascii")
        saved = run(*save, fallback)
        assert saved.returncode == 0 and not saved.stderr, saved
        start, end = launched(["4", "5"])
        data = archive.read_bytes()
        body = data[:-65]

        assert len(data) > 65536 and data == signed(body)
        header, initial, saved_end, selection, mode, receipt_count, rest = body.split(b"\n", 6)
        assert header == b"CANARY-MARKET-HOUR-REVIEW-11" and int(saved_end) == end
        assert selection == mode == b"1" and receipt_count == b"2"
        price_receipts = rest
        assert (int(initial) - 5) // 60 * 60 == end
        clock = int(initial)
        timings = {}
        for side in ("pearl", "fx"):
            sent, observed, received, size, rest = rest.split(b"\n", 4)
            assert clock <= int(sent) <= int(observed) <= int(received)
            timings[side] = [sent, observed, received, size]
            clock = int(received)
            n = int(size)
            assert rest[:n] == (installed / ("body-" + side)).read_bytes()
            (installed / ("body-" + side)).unlink()
            rest = rest[n:]
        price_receipts = price_receipts[:-len(rest)]
        evidence_start = len(body) - len(rest)
        asset_observed, metadata, rest = asset_receipt(rest)
        evidence_end = len(body) - len(rest)
        assert json.loads(metadata)["symbols"][0]["symbol"] == "PEARLUSDT"
        assert f"MEXC Pearl spot pair metadata: identity checked | observed UTC {asset_observed}" in saved.stdout
        length, report = rest.split(b"\n", 1)
        assert len(report) == int(length) and report.decode() == saved.stdout
        legacy_bytes, legacy_report = legacy_public_hour(2, initial, saved_end, price_receipts, report)
        archive.write_bytes(legacy_bytes)
        old = run("--open-review", archive.name)
        assert old.returncode == 0 and old.stdout == legacy_report and not old.stderr
        old_report = b"".join(report.splitlines(keepends=True)[:-1])
        legacy_v5 = b"\n".join((b"CANARY-MARKET-HOUR-REVIEW-5", initial, saved_end, mode, receipt_count)) + b"\n"
        legacy_v5 += price_receipts + body[evidence_start:evidence_end]
        legacy_v5 += str(len(old_report)).encode() + b"\n" + old_report
        archive.write_bytes(signed(legacy_v5))
        assert run("--open-review", archive.name).stdout == old_report.decode()
        for changed in (b"2", b"4", b"0"):
            forged = b"\n".join((header, initial, saved_end, changed, mode, receipt_count)) + b"\n"
            forged += body.split(b"\n", 6)[-1]
            archive.write_bytes(signed(forged))
            refused = run("--open-review", archive.name)
            assert refused.returncode == 3 and not refused.stdout and not requests.exists(), refused
        archive.write_bytes(data)
        assert f"Capture UTC {clock} (ages at capture)" in saved.stdout
        assert "180 / 60" in saved.stdout and "210 / 60" in saved.stdout
        if os.name != "nt":
            assert archive.stat().st_mode & 0o777 == 0o600

        refused = run(*save)
        assert refused.returncode == 3 and not refused.stdout and "existing archive was preserved" in refused.stderr
        launched(["4", "5"])
        assert archive.read_bytes() == data and not temporary.exists()
        scenario.unlink()

        changed_price = body.replace(b'"2","2","2","2","1"', b'"3","3","3","3","1"', 1)
        assert changed_price != body

        def change_receipt(side, field, value):
            original = timings[side]
            changed = [*original]
            changed[field] = str(value).encode("ascii")
            return signed(body.replace(b"\n".join(original) + b"\n", b"\n".join(changed) + b"\n", 1))

        for altered, problem in (
            (data[:-1], "review archive unavailable or invalid"),
            (signed(changed_price), "report differs from the recalculated report"),
            (signed(body.replace(b"\n" + saved_end + b"\n", b"\n" + str(end + 60).encode() + b"\n", 1)),
             "review archive unavailable or invalid"),
            (change_receipt("pearl", 1, int(timings["pearl"][0]) - 1), "saved public hour response unavailable or invalid"),
            (change_receipt("pearl", 2, int(timings["fx"][0]) + 1), "review archive unavailable or invalid"),
            (change_receipt("fx", 1, clock + 1), "saved public hour response unavailable or invalid"),
            (change_receipt("fx", 2, clock + 3600), "saved review cutoff is in the future"),
            (signed(body[:evidence_start] + b"1\n" + body[evidence_end:]), "saved MEXC pair metadata evidence is invalid"),
            (signed(body[:evidence_start] + f"2\n{clock + 1}\n{len(metadata)}\n".encode() + metadata + body[evidence_end:]),
             "saved MEXC pair metadata evidence is invalid"),
        ):
            archive.write_bytes(altered)
            invalid = run("--open-review", archive.name)
            assert invalid.returncode == 3 and not invalid.stdout and problem in invalid.stderr, invalid
            assert not requests.exists()
        archive.write_bytes(data)

        for mode, expected in (("gap-pearl", "59/60"), ("malformed", "invalid minute response schema"),
                               ("future", "invalid response observation time"), ("limited", "rate limited"),
                               ("blocked", "non-public destination refused")):
            scenario.write_text(mode, encoding="ascii")
            result = run(allow, fallback)
            assert result.returncode == 3 and expected in result.stdout and "Kraken" not in result.stdout, result
            launched(["4", "5"])
        for mode, expected in (("kraken-gap", "59/60"), ("kraken-open-in-window", "invalid minute response schema"),
                               ("kraken-disordered", "invalid minute response schema"),
                               ("kraken-limited-json", "provider rate limited"),
                               ("kraken-throttled", "provider throttled the request")):
            scenario.write_text(mode, encoding="ascii")
            result = run(allow, fallback)
            assert result.returncode == 3 and f"Kraken USDT/USD fallback: {expected}" in result.stdout, result
            assert "180 / 60" in result.stdout and "Mean USD per PRL (exact sum / minutes): N/A" in result.stdout
            launched(["4", "5", "3"])

        fallback_archive = operator / "fallback.cmh"
        scenario.write_text("kraken-archive", encoding="ascii")
        captured = run(allow, *dns, fallback, "--save-review", fallback_archive.name)
        assert captured.returncode == 0 and not captured.stderr, captured
        assert "Coinbase USDT/USD: 59/60" in captured.stdout
        assert "Kraken USDT/USD fallback: 60/60" in captured.stdout
        assert "FX source for USD mean: Kraken USDT/USD (candidate, minute starts inferred at receipt)" in captured.stdout
        assert "180 / 60" in captured.stdout and "480 / 60" in captured.stdout
        _, fallback_end = launched(["4", "5", "3"])
        assert resolver_requests.read_text(encoding="ascii").splitlines() == [resolver] * 3
        resolver_requests.unlink()
        fallback_data = fallback_archive.read_bytes()
        assert fallback_data.startswith(b"CANARY-MARKET-HOUR-REVIEW-11\n")
        assert resolver.encode("ascii") not in fallback_data
        fallback_body = fallback_data[:-65]
        _, initial, closing, selection, mode, count, details = fallback_body.split(b"\n", 6)
        assert selection == b"3" and mode == b"1" and count == b"3"
        all_receipts = details
        receipts = []
        for side in ("pearl", "fx", "kraken"):
            sent, observed, received, size, details = details.split(b"\n", 4)
            payload_size = int(size)
            payload, details = details[:payload_size], details[payload_size:]
            side_path = installed / ("body-" + side)
            assert payload == side_path.read_bytes()
            receipts.append((sent, observed, received, payload))
            side_path.unlink()
        assert int(receipts[1][2]) <= int(receipts[2][0])
        all_receipts = all_receipts[:-len(details)]
        _, _, details = asset_receipt(details)
        report = details.split(b"\n", 1)[1]
        assert report.decode() == captured.stdout
        legacy_bytes, legacy_report = legacy_public_hour(3, initial, closing, all_receipts, report)
        fallback_archive.write_bytes(legacy_bytes)
        old = run("--open-review", fallback_archive.name)
        assert old.returncode == 0 and old.stdout == legacy_report and not old.stderr
        fallback_archive.write_bytes(fallback_data)
        kraken_payload = receipts[2][-1]
        coinbase_payload = receipts[1][-1]
        coinbase_full = json.loads(coinbase_payload)
        coinbase_full["candles"].append(dict(start=str(fallback_end - 60), open="1.5", high="1.5",
                                             low="1.5", close="1.5", volume="1"))
        for payload, forged in ((kraken_payload, kraken_payload.replace(b"USDTZUSD", b"USDCZUSD")),
                                (kraken_payload, kraken_payload.replace(b'"error":[]', b'"error":["fixture failure"]')),
                                (coinbase_payload, json.dumps(coinbase_full).encode("ascii"))):
            prefix = str(len(payload)).encode("ascii") + b"\n" + payload
            revised = str(len(forged)).encode("ascii") + b"\n" + forged
            assert prefix in fallback_body and forged != payload
            fallback_archive.write_bytes(signed(fallback_body.replace(prefix, revised, 1)))
            refused = run("--open-review", fallback_archive.name)
            assert refused.returncode == 3 and not refused.stdout and "saved Kraken fallback" in refused.stderr, refused
            assert not requests.exists()
        fallback_archive.write_bytes(fallback_data)
        scenario.unlink()

        for mode, flags, expected, feeds, code in (
            ("gap-pearl", (), "MEXC Pearl mainnet PRL/USDT missing elapsed-minute ranges", ["4", "5"], 3),
            ("limited", (), "HTTP status 429 (Retry-After 1 s)", ["4", "5"], 3),
            ("forbidden", (), "HTTP status 403", ["4", "5"], 3),
            ("restricted", (), "HTTP status 451", ["4", "5"], 3),
            ("server-error", (), "HTTP status 503", ["4", "5"], 3),
            ("blocked", (), "non-public destination refused", ["4", "5"], 3),
            ("malformed", (fallback,), "invalid minute response schema", ["4", "5"], 3),
            ("future", (fallback,), "invalid response observation time", ["4", "5"], 3),
            ("kraken-gap", (fallback,), "Kraken USDT/USD fallback missing elapsed-minute ranges", ["4", "5", "3"], 3),
            ("kraken-throttled", (fallback,), "provider throttled the request", ["4", "5", "3"], 3),
            ("kraken-archive", (fallback,), "480 / 60", ["4", "5", "3"], 0),
        ):
            scenario.write_text(mode, encoding="ascii")
            sample = run(*capture, *flags, *dns)
            assert sample.returncode == code and not sample.stderr and expected in sample.stdout, sample
            assert ("Sample result: incomplete" in sample.stdout) == (code == 3), sample
            sample_start, sample_end = launched(feeds)
            if mode == "gap-pearl":
                assert f"[{sample_end - 60}, {sample_end})" in sample.stdout
            if mode == "kraken-gap":
                assert f"[{sample_start + 12 * 60}, {sample_start + 13 * 60})" in sample.stdout
                assert f"[{sample_end - 60}, {sample_end})" in sample.stdout
            if mode in ("limited", "forbidden", "restricted", "server-error", "blocked", "malformed", "future"):
                assert "missing elapsed-minute ranges" not in sample.stdout, sample
            assert resolver_requests.read_text(encoding="ascii").splitlines() == [resolver] * len(feeds)
            resolver_requests.unlink()
            captured_bytes = sample_archive.read_bytes()
            captured_body = captured_bytes[:-65]
            assert captured_bytes == signed(captured_body)
            assert captured_body.startswith(b"CANARY-MARKET-HOUR-REVIEW-11\n")
            assert resolver.encode("ascii") not in captured_body
            if mode == "limited":
                assert b"CMJSON1 10 429 0 1 0\n" in captured_body
            if mode == "malformed":
                assert b'{"private-sentinel":"untrusted"}' in captured_body
            if mode == "kraken-archive":
                for role in ("pearl", "fx", "kraken"):
                    original_body = installed / ("body-" + role)
                    assert original_body.read_bytes() in captured_body
                    original_body.unlink()

            replay_sample = run("--open-review", sample_archive.name)
            assert replay_sample.returncode == 0 and replay_sample.stdout == sample.stdout and not replay_sample.stderr
            assert not requests.exists() and captured_bytes == sample_archive.read_bytes()

            if mode == "kraken-gap":
                header, initial, closing, selection, mode, count, permission, receipts = captured_body.split(b"\n", 7)
                assert mode == b"2" and permission == b"2" and count == b"3"
                changed = b"\n".join((header, initial, closing, selection, mode, count, b"1", receipts))
                sample_archive.write_bytes(signed(changed))
                refused_sample = run("--open-review", sample_archive.name)
                assert refused_sample.returncode == 3 and not refused_sample.stdout
                assert "captured request permission" in refused_sample.stderr

            if mode == "limited":
                _, initial, closing, _, _, count, permission, details = captured_body.split(b"\n", 7)
                all_receipts = details
                for _ in range(int(count)):
                    _, _, size, details = details.split(b"\n", 3)
                    details = details[int(size):]
                all_receipts = all_receipts[:-len(details)]
                _, _, details = asset_receipt(details)
                legacy_bytes, legacy_report = legacy_public_hour(4, initial, closing, all_receipts,
                                                                 details.split(b"\n", 1)[1], permission + b"\n" + count + b"\n")
                sample_archive.write_bytes(legacy_bytes)
                old = run("--open-review", sample_archive.name)
                assert old.returncode == 0 and old.stdout == legacy_report and not old.stderr
                sample_archive.write_bytes(signed(captured_body.replace(b"rate limited", b"rate altered", 1)))
                refused_sample = run("--open-review", sample_archive.name)
                assert refused_sample.returncode == 3 and not refused_sample.stdout
                assert "differs from the recalculated report" in refused_sample.stderr
                sample_archive.write_bytes(captured_bytes)
                refused_sample = run(*capture)
                assert refused_sample.returncode == 3 and not refused_sample.stdout
                assert "existing archive was preserved" in refused_sample.stderr
                launched(feeds)
                assert captured_bytes == sample_archive.read_bytes()

            assert not sample_archive.with_suffix(".cmh.tmp").exists()
            sample_archive.unlink()
        scenario.write_text("cancelled", encoding="ascii")
        cancelled_sample = run(*capture)
        assert cancelled_sample.returncode == 130 and not cancelled_sample.stdout
        assert "sample cancelled" in cancelled_sample.stderr
        launched(["4", "5"])
        assert not sample_archive.exists() and not sample_archive.with_suffix(".cmh.tmp").exists()
        scenario.unlink()

        cancellations = (("slow", (), ("4",), "--save-review"),
                         ("slow-kraken", (fallback,), ("4", "5", "3"), "--save-review"),
                         ("slow-kraken", (fallback,), ("4", "5", "3"), "--save-sample"))
        for mode, flags, feeds, save_flag in cancellations if os.name != "nt" else ():
            scenario.write_text(mode, encoding="ascii")
            with subprocess.Popen([cli, "market-hour", allow, *flags, save_flag, "cancelled.cmh"],
                                  cwd=operator, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, text=True) as child:
                try:
                    deadline = time.monotonic() + 4
                    while time.monotonic() < deadline:
                        if requests.exists() and any(line.startswith(feeds[-1] + " ")
                                                     for line in requests.read_text().splitlines()):
                            break
                        assert child.poll() is None
                        time.sleep(0.02)
                    else:
                        raise AssertionError(f"expected helper {feeds[-1]} did not launch")
                    child.send_signal(signal.SIGINT)
                    out, error = child.communicate(timeout=4)
                    assert child.returncode == 130 and not out and "sample cancelled" in error
                finally:
                    if child.poll() is None:
                        child.kill()
                        child.wait(timeout=3)
            launched(list(feeds))
            assert not (operator / "cancelled.cmh").exists() and not (operator / "cancelled.cmh.tmp").exists()

        helper.unlink()
        reopened = run("--open-review", archive.name)
        assert reopened.returncode == 0 and reopened.stdout == saved.stdout and not reopened.stderr, reopened
        assert not requests.exists() and archive.read_bytes() == data
        archive.unlink()
        reopened = run("--open-review", fallback_archive.name)
        assert reopened.returncode == 0 and reopened.stdout == captured.stdout and not reopened.stderr, reopened
        assert not requests.exists() and fallback_archive.read_bytes() == fallback_data
        fallback_archive.unlink()
        result = run(allow)
        assert result.returncode == 3 and unavailable in result.stdout and "180 / 60" not in result.stdout
        assert not requests.exists() and not (operator / requests.name).exists()
        assert {p.name for p in operator.iterdir()} == {"config.json", worker_name}
        assert config.read_text() == "private-sentinel"
    print("Public hour: bounded requests, independent FX fallback, exact means, archive replay, error/cancellation and consent")
    return 0


class MarketHourFixtureAdmission(unittest.TestCase):
    def test_refuse_before_starting_any_binary(self):
        with tempfile.TemporaryDirectory() as directory:
            cli, helper = Path(directory) / "cli", Path(directory) / "helper"
            # These files cannot run. Reaching process creation would fail the test.
            cli.write_bytes(b"ordinary miner")
            helper.write_bytes(b"identity-scenario")
            with self.assertRaisesRegex(SystemExit, "host CLI stub"):
                main(cli, helper, True, sample_only=False)
            helper.write_bytes(b"ordinary public helper")
            with self.assertRaisesRegex(SystemExit, "market test fixture"):
                main(cli, helper, True, sample_only=True)
            cli.write_bytes(helper.read_bytes())
            with self.assertRaisesRegex(SystemExit, "different programs"):
                main(cli, helper, True, sample_only=True)

    def test_missing_mode_is_rejected_before_opening_images(self):
        for flags in ([], ["--ho"], ["--sample"], ["--host-stub", "--sample-only"]):
            with self.subTest(flags=flags):
                result = subprocess.run([sys.executable, __file__, "missing-miner", "missing-worker", "1", *flags],
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, 2)
                self.assertIn("--host-stub", result.stderr)
                self.assertIn("--sample-only", result.stderr)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("cli", type=Path)
    parser.add_argument("fixture", type=Path)
    parser.add_argument("public_https", choices=("0", "1"))
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--sample-only", action="store_true", help="exercise one-shot commands with the test helper")
    mode.add_argument("--host-stub", action="store_true", help="also exercise Dashboard startup with the host CLI stub")
    args = parser.parse_args()
    sys.exit(main(args.cli.resolve(), args.fixture.resolve(), args.public_https == "1", args.sample_only))
