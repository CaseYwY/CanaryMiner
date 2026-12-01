"""A CUDA binding failure must stop selftest before it can use another GPU."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    executable = Path(sys.argv[1]).resolve(strict=True)
    env = dict(os.environ, PEARL_CLI_DEVICE_BIND_FAILURE="1")
    with tempfile.TemporaryDirectory() as workdir:
        result = subprocess.run([str(executable), "selftest", "--devices", "1", "--json"],
                                env=env, cwd=workdir, capture_output=True, text=True, timeout=15)
    if result.returncode != 5 or "FORBIDDEN_DEVICE_SETUP" in result.stderr:
        raise SystemExit(f"Expected selftest failure before algorithm creation, got {result.returncode}\n"
                         f"{result.stdout}{result.stderr}")
    report = json.loads(result.stdout.splitlines()[-1])
    if (report["device"] != 1 or report["result"] != "fail" or report["steps"] != [
            {"name": "CUDA device selection", "ok": False, "detail": "fixture device is unavailable"}]):
        raise SystemExit(f"Unexpected selftest failure report: {report}")


if __name__ == "__main__":
    main()
