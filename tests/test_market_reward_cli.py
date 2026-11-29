"""Production reward command with saved status and a socket-free installed helper."""
from concurrent.futures import ThreadPoolExecutor
import ctypes
from datetime import datetime, timezone
from hashlib import sha256
import json
import os
from pathlib import Path
import random
import shutil
import signal
import subprocess
import sys
import tempfile
import time

ALLOW = "--allow-public-reward"
TIP_HASH = "ab" * 32
MAX_TIP = (1 << 31) - 2
LEGACY_HEADER = b"CMR1 PearlMainnetTip\n"
ARCHIVE_HEADER = b"CMR2 PearlMainnetTip\n"
SAMPLE_HEADER = b"CMR3 PearlMainnetTip\n"
PUBLIC_HEIGHT = 148_569
REQUEST_SEQUENCE = ["6", f"9 {PUBLIC_HEIGHT}", "6"]


def run(cli, cwd, *args):
    result = subprocess.run([cli, "market-reward", *args], cwd=cwd, capture_output=True, text=True, timeout=10)
    assert "FORBIDDEN_DEVICE_SETUP" not in result.stdout + result.stderr, result
    return result


def status(height, when):
    utc = datetime.fromtimestamp(when, timezone.utc).strftime("%Y-%m-%dT%H:%M:%S")
    return {
        "blockbook": {"coin": "Pearl", "network": "PRL", "decimals": 8, "inSync": True,
                      "initialSync": False, "syncMode": True, "bestHeight": height,
                      "lastBlockTime": utc + ".169902767Z"},
        "backend": {"chain": "mainnet", "blocks": height, "headers": height, "bestBlockHash": TIP_HASH},
    }


def expected_subsidy(tip):
    h = tip + 1
    decay = 4 * 365 * 24 * 60 * 60 // 194
    grains = 2_100_000_000 * 100_000_000 * decay // ((h + decay) * (h + decay - 1))
    return f"{grains // 100_000_000}.{grains % 100_000_000:08} PRL"


def assert_reward(result, height):
    assert result.returncode == 0 and not result.stderr, result
    assert f"Indexed height: {height}\n" in result.stdout, result
    assert f"Backend tip hash: {TIP_HASH}\n" in result.stdout, result
    assert f"Next block height: {height + 1}\n" in result.stdout, result
    assert f"Next block subsidy: {expected_subsidy(height)}" in result.stdout, result
    assert "scheduled consensus subsidy, excluding fees" in result.stdout, result


def with_checksum(payload):
    return payload + sha256(payload).hexdigest().encode("ascii") + b"\n"


def run_with_closed_stdout(cli, cwd, *args):
    read_end, write_end = os.pipe()
    os.close(read_end)
    try:
        result = subprocess.run([cli, "market-reward", *args], cwd=cwd, stdout=write_end,
                                stderr=subprocess.PIPE, timeout=10)
        assert result.returncode == 1 and not result.stderr, result
    finally:
        os.close(write_end)


def offline_archive(cli, root, cutoff):
    file = root / "\u00adcapture 主网.cmr"
    body = json.dumps(status(42, cutoff), indent=2).encode("ascii") + b"\n"
    report = (
        "Pearl mainnet subsidy [historical Blockbook capture]\n"
        f"Indexed height: 42\nBackend tip hash: {TIP_HASH}\nIndexer update UTC: {cutoff}\n"
        f"Observation UTC: {cutoff}\nNext block height: 43\n"
        f"Next block subsidy: {expected_subsidy(42)} (scheduled consensus subsidy, excluding fees)\n"
        f"Request start UTC: {cutoff - 1}\nCapture completed UTC: {cutoff + 1}\n"
    ).encode("ascii")

    def encode(sent, observed, received, raw, shown):
        return with_checksum(LEGACY_HEADER + f"{sent}\n{observed}\n{received}\n{len(raw)}\n".encode("ascii") +
                             raw + f"{len(shown)}\n".encode("ascii") + shown)

    original = encode(cutoff - 1, cutoff, cutoff + 1, body, report)
    file.write_bytes(original)
    result = run(cli, root, "--open-review", file.name)
    assert_reward(result, 42)
    assert result.stdout.encode("ascii") == report and file.read_bytes() == original, result
    if os.name != "nt":
        run_with_closed_stdout(cli, root, "--open-review", file.name)
        assert file.read_bytes() == original
    reject = (
        (original[:-1], "archive unavailable or invalid"),
        (original + b"extra", "archive unavailable or invalid"),
        (original.replace(b"PearlMainnetTip", b"ForeignFeed"), "archive unavailable or invalid"),
        (with_checksum(original[:-65].replace(b"CMR1 ", b"CMR2 ", 1)), "archive unavailable or invalid"),
        (with_checksum(original[:-65].replace(b"\n" + str(cutoff - 1).encode(), b"\n0" + str(cutoff - 1).encode(), 1)),
         "archive unavailable or invalid"),
        (encode(cutoff + 1, cutoff, cutoff + 1, body, report), "observation times"),
        (encode(cutoff - 1, cutoff, cutoff - 1, body, report), "observation times"),
        (encode(cutoff - 1, cutoff, cutoff + 3600, body, report), "observation times"),
        (encode(cutoff - 1, cutoff, cutoff + 1, body.replace(b'"mainnet"', b'"testnet"'), report), "invalid or stale"),
        (encode(cutoff - 1, cutoff, cutoff + 1, body, report.replace(b"height: 43", b"height: 44")),
         "differs from the recalculated report"),
        (encode(cutoff - 1, cutoff, cutoff + 1, body, b"X" * 1025), "archive unavailable or invalid"),
    )
    for data, error in reject:
        file.write_bytes(data)
        result = run(cli, root, "--open-review", file.name)
        assert result.returncode == 3 and not result.stdout and error in result.stderr, result
        assert file.read_bytes() == data
    file.unlink()


def offline_reconciled_archive(cli, root, cutoff):
    file = root / "reconciled.cmr"
    first = json.dumps(status(42, cutoff - 1), indent=2).encode("ascii") + b"\n"
    index = json.dumps({"blockHash": TIP_HASH}).encode("ascii")
    last = json.dumps(status(42, cutoff)).encode("ascii") + b"\n"
    frames = ((cutoff - 2, cutoff - 1, cutoff - 1, first),
              (cutoff - 1, cutoff, cutoff, index),
              (cutoff, cutoff + 1, cutoff + 1, last))
    report = (
        "Pearl mainnet subsidy [historical Blockbook capture, tip verified across three requests]\n"
        f"Indexed height: 42\nBackend tip hash: {TIP_HASH}\nIndexer update UTC: {cutoff}\n"
        f"Closing status observation UTC: {cutoff + 1}\nNext block height: 43\n"
        f"Next block subsidy: {expected_subsidy(42)} (scheduled consensus subsidy, excluding fees)\n"
        f"Indexed block hash: {TIP_HASH}\nRequest start UTC: {cutoff - 2}\n"
        f"Opening status observation UTC: {cutoff - 1}\nIndexed hash observation UTC: {cutoff}\n"
        f"Capture completed UTC: {cutoff + 1}\n"
    ).encode("ascii")

    def encode(frames, shown=report):
        response_parts = b"".join(f"{sent}\n{observed}\n{received}\n{len(raw)}\n".encode("ascii") + raw
                                  for sent, observed, received, raw in frames)
        return with_checksum(ARCHIVE_HEADER + response_parts + f"{len(shown)}\n".encode("ascii") + shown)

    original = encode(frames)
    file.write_bytes(original)
    result = run(cli, root, "--open-review", file.name)
    assert_reward(result, 42)
    assert result.stdout.encode("ascii") == report and file.read_bytes() == original

    different_hash = TIP_HASH.replace("ab", "cd").encode("ascii")
    for data, error in (
        (original.replace(TIP_HASH.encode("ascii"), different_hash, 1), "archive unavailable or invalid"),
        (encode(frames[:2]), "archive unavailable or invalid"),
        (encode((frames[0], (cutoff - 2, cutoff, cutoff, index), frames[2])), "observation times"),
        (encode((*frames[:2], (cutoff, cutoff + 30, cutoff + 30, last))), "observation times"),
        (encode((*frames[:2], (cutoff, cutoff + 3600, cutoff + 3600, last))), "observation times"),
        (encode((frames[0], (*frames[1][:3], index.replace(TIP_HASH.encode("ascii"), different_hash)), frames[2])),
         "indexed block hash differs"),
        (encode((*frames[:2], (*frames[2][:3], last.replace(TIP_HASH.encode("ascii"), different_hash)))),
         "tip changed"),
        (encode(frames, report.replace(b"Next block height: 43", b"Next block height: 44")), "recalculated report"),
    ):
        file.write_bytes(data)
        result = run(cli, root, "--open-review", file.name)
        assert result.returncode == 3 and not result.stdout and error in result.stderr, result
        assert file.read_bytes() == data
    file.unlink()


def offline_rejected_sample(cli, root, cutoff):
    file = root / "rejected.cmr"
    wire = b"CMJSON1 10 429 0 30 0\n"
    def make_sample(sent, elapsed, outcome, reasons):
        report = (
            "Historical Pearl mainnet sample [subsidy unavailable]\n"
            f"Reason: {reasons[0]}\n"
            f"Opening status request UTC {sent} | receipt UTC {cutoff}{reasons[1]}\n"
            "DNS selection at capture was system resolver\n"
        ).encode("ascii")
        record = (SAMPLE_HEADER + f"1\n{sent}\n1\n{sent}\n{cutoff}\n{elapsed + 1}\n{len(outcome)}\n".encode("ascii") +
                  outcome + f"{len(report)}\n".encode("ascii") + report)
        return record, report

    http = ("public provider HTTP error", " | HTTP 429 | Retry-After 30 s")
    body, report = make_sample(cutoff - 1, 1000, wire, http)
    encoded = with_checksum(body)
    file.write_bytes(encoded)
    result = run(cli, root, "--open-review", file.name)
    assert result.returncode == 0 and not result.stderr and result.stdout.encode("ascii") == report, result
    assert file.read_bytes() == encoded
    for status in (b"4", b"14", b"15", b"16", b"17"):
        # Cancellation, Unreaped, and contexts outside the Blockbook operation are not archive states.
        corrupted = with_checksum(body.replace(b"CMJSON1 10 ", b"CMJSON1 " + status + b" ", 1))
        file.write_bytes(corrupted)
        result = run(cli, root, "--open-review", file.name)
        assert result.returncode == 3 and not result.stdout and file.read_bytes() == corrupted, result
    late, _ = make_sample(cutoff - 15, 15000, wire, http)
    file.write_bytes(with_checksum(late))
    result = run(cli, root, "--open-review", file.name)
    assert result.returncode == 3 and not result.stdout and "archive unavailable or invalid" in result.stderr, result
    timed_out, timed_out_report = make_sample(cutoff - 15, 15800, b"CMJSON1 5 0 0 0 0\n",
                                             ("public request deadline exceeded", ""))
    file.write_bytes(with_checksum(timed_out))
    result = run(cli, root, "--open-review", file.name)
    assert result.returncode == 0 and not result.stderr and result.stdout.encode("ascii") == timed_out_report, result
    late_metadata, _ = make_sample(cutoff - 15, 15800, b"CMJSON1 5 429 0 30 0\n",
                                                  ("public request deadline exceeded", http[1]))
    file.write_bytes(with_checksum(late_metadata))
    result = run(cli, root, "--open-review", file.name)
    assert result.returncode == 3 and not result.stdout and "archive unavailable or invalid" in result.stderr, result
    contradictory, _ = make_sample(cutoff - 1, 1000, b"CMJSON1 10 200 0 30 0\n",
                                                   (http[0], " | HTTP 200 | Retry-After 30 s"))
    file.write_bytes(with_checksum(contradictory))
    result = run(cli, root, "--open-review", file.name)
    assert result.returncode == 3 and not result.stdout and "archive unavailable or invalid" in result.stderr, result
    file.unlink()


def offline(cli, root):
    cutoff = int(time.time()) - 30
    file = root / "saved index \u4e3b\u7f51.json"
    args = ("--file", file.name, "--as-of", str(cutoff))
    rng = random.Random(650226)
    heights = (0, 1, 148_569, 650_225, 650_226, 650_227, MAX_TIP, *(rng.randrange(MAX_TIP) for _ in range(32)))
    for height in heights:
        file.write_text(json.dumps(status(height, cutoff - 1800)), encoding="utf-8")
        before = file.read_bytes()
        result = run(cli, root, *args)
        assert_reward(result, height)
        assert f"Indexer update UTC: {cutoff - 1800}" in result.stdout
        assert f"Declared cutoff UTC: {cutoff}" in result.stdout
        assert "saved Blockbook status, user-declared cutoff" in result.stdout
        assert file.read_bytes() == before

    precise = status(42, cutoff)
    whole_second = precise["blockbook"]["lastBlockTime"].split(".", 1)[0]
    precise["blockbook"]["lastBlockTime"] = whole_second + ".000000000Z"
    file.write_text(json.dumps(precise), encoding="utf-8")
    assert_reward(run(cli, root, *args), 42)
    precise["blockbook"]["lastBlockTime"] = whole_second + ".000000001Z"
    file.write_text(json.dumps(precise), encoding="utf-8")
    after_cutoff = run(cli, root, *args)
    assert after_cutoff.returncode == 3 and not after_cutoff.stdout and "future" in after_cutoff.stderr

    for group, field, value, error in (
        ("blockbook", "coin", "Bitcoin", "invalid Pearl"),
        ("blockbook", "network", "TPRL", "invalid Pearl"),
        ("backend", "chain", "testnet", "invalid Pearl"),
        ("blockbook", "decimals", 12, "invalid Pearl"),
        ("blockbook", "bestHeight", MAX_TIP + 1, "invalid Pearl"),
        ("blockbook", "bestHeight", 42.0, "invalid Pearl"),
        ("blockbook", "initialSync", True, "not synchronized"),
        ("blockbook", "inSync", False, "not synchronized"),
        ("blockbook", "inSync", "true", "invalid Pearl"),
        ("backend", "blocks", 41, "not synchronized"),
        ("backend", "headers", 43, "not synchronized"),
        ("backend", "bestBlockHash", "0" * 64, "invalid Pearl"),
        ("backend", "bestBlockHash", "ab" * 31 + "\n!", "invalid Pearl"),
        ("blockbook", "lastBlockTime", "2025-02-29T00:00:00Z", "index time is invalid"),
        ("blockbook", "lastBlockTime", "2026-03-01T00:00:00.Z", "index time is invalid"),
        ("blockbook", "lastBlockTime", "2026-03-01T00:00:60Z", "index time is invalid"),
        ("blockbook", "lastBlockTime", "2026-03-01T00:00:00+00:00", "index time is invalid"),
        ("blockbook", "lastBlockTime", status(42, cutoff + 1)["blockbook"]["lastBlockTime"], "index time is invalid"),
        ("blockbook", "lastBlockTime", status(42, cutoff - 1801)["blockbook"]["lastBlockTime"], "over 1800 seconds"),
    ):
        body = status(42, cutoff - 5)
        body[group][field] = value
        file.write_text(json.dumps(body), encoding="utf-8")
        result = run(cli, root, *args)
        assert result.returncode == 3 and error in result.stderr and not result.stdout, result

    for data in ("", "[1, 2]", '{"blockbook":{},"blockbook":{}}', " " * 16_385):
        file.write_text(data, encoding="utf-8")
        result = run(cli, root, *args)
        assert result.returncode == 3 and not result.stdout, result

    file.write_text(json.dumps(status(42, cutoff)), encoding="utf-8")
    future = run(cli, root, "--file", file.name, "--as-of", str(cutoff + 3600))
    assert future.returncode == 3 and "future" in future.stderr and not future.stdout
    for args in (("--file", file.name), ("--file", file.name, "--as-of", "0" + str(cutoff)),
                 ("--file", file.name, "--as-of", str(cutoff), ALLOW),
                 ("--file", file.name, "--as-o\uff46", str(cutoff)),
                 ("--fil\uff45", file.name, "--as-of", str(cutoff))):
        result = run(cli, root, *args)
        assert result.returncode == 2 and not result.stdout, result
    assert {x.name for x in root.iterdir()} == {file.name}
    offline_archive(cli, root, cutoff)
    offline_reconciled_archive(cli, root, cutoff)
    offline_rejected_sample(cli, root, cutoff)
    print("Pearl subsidy review checks exact consensus floor, historical cutoff, identity, sync and input limits")


def public(cli_path, fixture, enabled, root):
    installed = root / "installed"
    installed.mkdir()
    cli = Path(shutil.copy2(cli_path, installed / cli_path.name))
    name = "canary_public_json_worker" + (".exe" if os.name == "nt" else "")
    shutil.copy2(fixture, installed / name)
    requests = installed / "reward-requests"
    resolver_requests = installed / "resolver-requests"
    body = installed / "reward-response.json"
    indexed = installed / "reward-indexed.json"
    closing = installed / "reward-closing.json"
    original_index = json.dumps({"blockHash": TIP_HASH}, indent=2).encode("ascii") + b"\n"
    indexed.write_bytes(original_index)
    scenario = installed / "reward-scenario"
    config = root / "config.json"
    config.write_text("private-sentinel", encoding="ascii")
    archive = root / "review.cmr"
    temporary_archive = archive.with_suffix(".cmr.tmp")
    resolver = "192.168.50.53"
    for args in ((), ("--dns-server", resolver), (ALLOW, ALLOW), (ALLOW, "--dns-server"),
                 (ALLOW, "--dns-server", "host.example"),
                 (ALLOW, "--dns-server", f"{resolver}:53"),
                 ("--allow-public-rewar\uff44",), (ALLOW, "--dn\uff53-server", resolver),
                 ("--save-review", archive.name), (ALLOW, "--save-review", "../escape.cmr"),
                 (ALLOW, "--save-review", "review.cmh"), (ALLOW, "--save-review", "NUL.cmr"),
                 (ALLOW, "--save-review", archive.name, "--save-review", archive.name),
                 ("--save-sample", archive.name), (ALLOW, "--save-sample", "../escape.cmr"),
                 (ALLOW, "--save-sample", archive.name, "--save-review", archive.name),
                 (ALLOW, "--save-sampl\uff45", archive.name),
                 (ALLOW, "--save-revie\uff57", archive.name), (ALLOW, "--save-review", "revie\uff57.cmr"),
                 (ALLOW, "--sav\u00f0-review", archive.name), (ALLOW, "\u00ad-save-review", archive.name),
                 ("--open-review", archive.name, ALLOW), ("--open-review",), ("--open-review", "--help"),
                 ("--h\u00f0lp",)):
        result = run(cli, root, *args)
        assert result.returncode == 2 and not result.stdout and not requests.exists(), result
    for flag in ("-h", "--help"):
        top_help = subprocess.run([cli, flag], cwd=root, capture_output=True, text=True, timeout=10)
        assert top_help.returncode == 0 and "canary-miner market-reward" in top_help.stdout, top_help
        assert "FORBIDDEN_DEVICE_SETUP" not in top_help.stdout + top_help.stderr, top_help
    help_result = run(cli, root, "--help")
    assert help_result.returncode == 0 and "--as-of UTC_SECONDS" in help_result.stdout
    assert "--allow-public-reward" in help_result.stdout
    assert not requests.exists()
    body.write_text(json.dumps(status(148_569, int(time.time()) - 1)), encoding="utf-8")
    default = run(cli, root, ALLOW)
    if not enabled:
        for attempt in (default, run(cli, root, ALLOW, "--dns-server", resolver),
                        run(cli, root, ALLOW, "--save-review", archive.name),
                        run(cli, root, ALLOW, "--save-sample", archive.name)):
            assert attempt.returncode == 3 and "HTTPS unavailable in this build" in attempt.stderr, attempt
        assert not requests.exists() and not resolver_requests.exists() and not archive.exists()
        print("Default-off reward command started no helper")
        return 0
    if sys.platform == "linux" and not requests.exists() and "backend unavailable" in default.stderr:
        libc = os.confstr("CS_GNU_LIBC_VERSION")
        assert libc and tuple(map(int, libc.split()[1].split(".")[:2])) < (2, 40), default
        return 77
    assert_reward(default, 148_569)
    assert "live Blockbook tip verified across three requests" in default.stdout
    assert f"Indexed block hash: {TIP_HASH}" in default.stdout
    assert requests.read_text().splitlines() == REQUEST_SEQUENCE and not resolver_requests.exists()
    requests.unlink()
    result = run(cli, root, ALLOW, "--dns-server", resolver)
    assert_reward(result, 148_569)
    assert resolver not in result.stdout
    assert requests.read_text().splitlines() == REQUEST_SEQUENCE and resolver_requests.read_text().splitlines() == [resolver] * 3
    requests.unlink()
    resolver_requests.unlink()
    original_response = json.dumps(status(148_569, int(time.time()) - 1), indent=2).encode("ascii") + b"\n"
    body.write_bytes(original_response)
    saved = run(cli, root, ALLOW, "--save-review", archive.name, "--dns-server", resolver)
    assert_reward(saved, 148_569)
    assert "historical Blockbook capture" in saved.stdout and resolver not in saved.stdout, saved
    assert requests.read_text().splitlines() == REQUEST_SEQUENCE and resolver_requests.read_text().splitlines() == [resolver] * 3
    requests.unlink()
    resolver_requests.unlink()
    original_archive = archive.read_bytes()
    assert original_archive.startswith(SAMPLE_HEADER) and original_archive.count(original_response) == 2
    assert original_index in original_archive
    assert "DNS selection at capture was custom DNS" in saved.stdout and resolver.encode() not in original_archive
    assert with_checksum(original_archive[:-65]) == original_archive
    reopened = run(cli, root, "--open-review", archive.name)
    assert reopened.returncode == 0 and reopened.stdout == saved.stdout and not reopened.stderr, reopened
    assert not requests.exists() and not resolver_requests.exists() and archive.read_bytes() == original_archive
    existing = run(cli, root, ALLOW, "--save-review", archive.name)
    assert existing.returncode == 3 and not existing.stdout and "existing archive was preserved" in existing.stderr, existing
    assert archive.read_bytes() == original_archive and not temporary_archive.exists()
    assert requests.read_text().splitlines() == REQUEST_SEQUENCE
    requests.unlink()
    archive.unlink()
    temporary_archive.write_bytes(b"existing temporary")
    collision = run(cli, root, ALLOW, "--dns-server", resolver, "--save-review", archive.name)
    assert collision.returncode == 3 and not collision.stdout and not archive.exists(), collision
    assert temporary_archive.read_bytes() == b"existing temporary"
    temporary_archive.unlink()
    requests.unlink()
    resolver_requests.unlink()
    with tempfile.TemporaryDirectory(dir=root) as other_dir:
        other = Path(other_dir)
        rival = Path(shutil.copy2(cli_path, other / cli_path.name))
        shutil.copy2(fixture, other / name)
        (other / body.name).write_bytes(original_response)
        (other / indexed.name).write_bytes(original_index)
        with ThreadPoolExecutor(max_workers=2) as pool:
            submissions = [pool.submit(run, contender, root, ALLOW, "--save-review", archive.name)
                           for contender in (cli, rival)]
            simultaneous = [submission.result() for submission in submissions]
        assert (other / requests.name).read_text().splitlines() == REQUEST_SEQUENCE
    assert sorted(result.returncode for result in simultaneous) == [0, 3], simultaneous
    winner = next(result for result in simultaneous if result.returncode == 0)
    loser = next(result for result in simultaneous if result.returncode == 3)
    assert not loser.stdout and "existing archive was preserved" in loser.stderr, loser
    assert run(cli, root, "--open-review", archive.name).stdout == winner.stdout
    assert archive.is_file() and not temporary_archive.exists() and requests.read_text().splitlines() == REQUEST_SEQUENCE
    archive.unlink()
    requests.unlink()
    if os.name != "nt":
        run_with_closed_stdout(cli, root, ALLOW, "--save-review", archive.name)
        assert requests.read_text().splitlines() == REQUEST_SEQUENCE and not temporary_archive.exists()
        assert_reward(run(cli, root, "--open-review", archive.name), 148_569)
        archive.unlink()
        requests.unlink()
        scenario.write_text("timeout-index", encoding="ascii")
        run_with_closed_stdout(cli, root, ALLOW, "--save-sample", archive.name)
        replay = run(cli, root, "--open-review", archive.name)
        assert replay.returncode == 0 and "deadline exceeded" in replay.stdout and not replay.stderr, replay
        assert requests.read_text().splitlines() == REQUEST_SEQUENCE[:2] and not temporary_archive.exists()
        scenario.unlink()
        archive.unlink()
        requests.unlink()
    def reject(expected, sequence=REQUEST_SEQUENCE):
        result = run(cli, root, ALLOW, "--save-review", archive.name)
        assert result.returncode == 3 and expected in result.stderr and not result.stdout, result
        assert not archive.exists() and not temporary_archive.exists()
        assert requests.read_text().splitlines() == sequence and not resolver_requests.exists()
        requests.unlink()

    for mode, expected, count in (("future", "invalid response observation time", 1),
                                  ("timeout", "deadline exceeded", 1),
                                  ("timeout-index", "deadline exceeded", 2),
                                  ("future-closing", "invalid response observation time", 3)):
        scenario.write_text(mode, encoding="ascii")
        reject(expected, REQUEST_SEQUENCE[:count])
        if mode.startswith("future"):
            result = run(cli, root, ALLOW, "--save-sample", archive.name)
            assert result.returncode == 3 and not result.stdout and expected in result.stderr
            assert not archive.exists() and not temporary_archive.exists()
            assert requests.read_text().splitlines() == REQUEST_SEQUENCE[:count]
            requests.unlink()
    scenario.unlink()

    def save_sample(problem, count, *flags):
        result = run(cli, root, ALLOW, "--save-sample", archive.name, *flags)
        assert result.returncode == 3 and not result.stderr and problem in result.stdout, result
        assert "Next block subsidy:" not in result.stdout and "subsidy unavailable" in result.stdout, result
        assert requests.read_text().splitlines() == REQUEST_SEQUENCE[:count]
        requests.unlink()
        original = archive.read_bytes()
        assert original.startswith(SAMPLE_HEADER) and with_checksum(original[:-65]) == original
        replay = run(cli, root, "--open-review", archive.name)
        assert replay.returncode == 0 and not replay.stderr and replay.stdout == result.stdout, replay
        assert not requests.exists() and not temporary_archive.exists()
        archive.unlink()
        return original, result.stdout

    unsynced = status(PUBLIC_HEIGHT, int(time.time()) - 1)
    unsynced["blockbook"]["inSync"] = False
    original_unsynced = json.dumps(unsynced, indent=2).encode("ascii") + b"\n"
    body.write_bytes(original_unsynced)
    partial, report = save_sample("not synchronized", 1, "--dns-server", resolver)
    assert original_unsynced in partial and b"custom DNS" in partial
    assert resolver.encode() not in partial and resolver not in report
    assert resolver_requests.read_text().splitlines() == [resolver]
    resolver_requests.unlink()
    body.write_bytes(original_response)
    scenario.write_text("timeout-index", encoding="ascii")
    partial, report = save_sample("deadline exceeded", 2)
    assert partial.count(original_response) == 1 and original_index not in partial
    assert "Indexed hash request" in report and "system resolver" in report
    assert b"Closing status request" not in partial
    assert partial.startswith(SAMPLE_HEADER + b"1\n")
    # A recomputed checksum does not make changed metadata or an impossible sequence valid.
    header_fields = partial[len(SAMPLE_HEADER):-65].split(b"\n", 5)
    for index, replacement in ((0, b"4"), (0, b"2"), (2, b"1"), (2, b"4"),
                               (3, str(int(header_fields[4]) + 1).encode("ascii"))):
        fields = header_fields.copy()
        fields[index] = replacement
        archive.write_bytes(with_checksum(SAMPLE_HEADER + b"\n".join(fields)))
        replay = run(cli, root, "--open-review", archive.name)
        assert replay.returncode == 3 and not replay.stdout, replay
    archive.unlink()
    assert not requests.exists()
    scenario.write_text("limited-index", encoding="ascii")
    partial, report = save_sample("public provider HTTP error", 2)
    assert "HTTP 429 | Retry-After 30 s" in report and original_index not in partial
    scenario.unlink()
    closing.write_bytes(original_response.replace(TIP_HASH.encode("ascii"), ("cd" * 32).encode("ascii")))
    partial, report = save_sample("tip changed", 3)
    assert original_index in partial and closing.read_bytes() in partial
    closing.unlink()
    result = run(cli, root, ALLOW, "--save-sample", archive.name, "--dns-server", "cloudflare-doh")
    assert_reward(result, PUBLIC_HEIGHT)
    assert "DNS selection at capture was Cloudflare DoH" in result.stdout
    assert requests.read_text().splitlines() == REQUEST_SEQUENCE
    assert resolver_requests.read_text().splitlines() == ["cloudflare-doh"] * 3
    requests.unlink()
    resolver_requests.unlink()
    assert run(cli, root, "--open-review", archive.name).stdout == result.stdout
    archive.unlink()

    for payload, expected in (
        ({"blockHash": "cd" * 32}, "indexed block hash differs"),
        ({"blockHash": "0" * 64}, "invalid Pearl indexed block hash"),
        ({"blockHash": TIP_HASH.upper()}, "invalid Pearl indexed block hash"),
        ({"hash": TIP_HASH}, "invalid Pearl indexed block hash"),
    ):
        indexed.write_text(json.dumps(payload), encoding="utf-8")
        reject(expected)
    indexed.write_bytes(original_index)
    for payload, expected in (
        (status(PUBLIC_HEIGHT + 1, int(time.time()) - 1), "tip changed"),
        (status(PUBLIC_HEIGHT, int(time.time()) - 1801), "over 1800 seconds"),
    ):
        closing.write_text(json.dumps(payload), encoding="utf-8")
        reject(expected)
    closing.write_bytes(original_response.replace(TIP_HASH.encode("ascii"), ("cd" * 32).encode("ascii")))
    reject("tip changed")
    closing.unlink()

    scenario.write_text("budget", encoding="ascii")
    assert_reward(run(cli, root, ALLOW), PUBLIC_HEIGHT)
    stages = [line.rsplit(" ", 1) for line in requests.read_text().splitlines()]
    budgets = [int(limit) for _, limit in stages]
    assert [step for step, _ in stages] == REQUEST_SEQUENCE and 15000 >= budgets[0] > budgets[1] > budgets[2] >= 50
    requests.unlink()

    can_signal = os.name != "nt" or ctypes.windll.kernel32.GetConsoleCP() != 0
    if can_signal:
        flags = subprocess.CREATE_NEW_PROCESS_GROUP if os.name == "nt" else 0
        scenario.write_text("slow-closing", encoding="ascii")
        with subprocess.Popen([cli, "market-reward", ALLOW, "--save-sample", archive.name], cwd=root, stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, creationflags=flags, text=True) as child:
            try:
                deadline = time.monotonic() + 4
                while child.poll() is None and time.monotonic() < deadline:
                    if requests.exists() and requests.read_text().splitlines() == REQUEST_SEQUENCE:
                        break
                    time.sleep(0.02)
                else:
                    raise AssertionError("reward helper did not start")
                child.send_signal(signal.CTRL_BREAK_EVENT if os.name == "nt" else signal.SIGINT)
                out, error = child.communicate(timeout=4)
                assert child.returncode == 130 and not out and "sample cancelled" in error
                assert not archive.exists() and not temporary_archive.exists()
            finally:
                if child.poll() is None:
                    child.kill()
                    child.wait(timeout=3)
        requests.unlink()
    assert config.read_text() == "private-sentinel"
    assert {x.name for x in root.iterdir()} == {config.name, installed.name}
    print("Public reward checks consent, original bytes, exclusive capture, replay, clock bound and cancellation")
    return 0


if __name__ == "__main__":
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="canary-market-reward-") as temporary:
        root = Path(temporary)
        if sys.argv[2] == "--offline":
            offline(cli, root)
        else:
            sys.exit(public(cli, Path(sys.argv[2]).resolve(), sys.argv[3] == "1", root))
