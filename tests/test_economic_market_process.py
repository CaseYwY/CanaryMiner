"""Run a default economic Market ticket through the real helper process client."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def main(owner, fixture):
    if sys.platform == "linux":
        libc = os.confstr("CS_GNU_LIBC_VERSION")
        if libc and tuple(map(int, libc.split()[1].split(".")[:2])) < (2, 40):
            return 77
    with tempfile.TemporaryDirectory(prefix="canary-economic-market-") as path:
        root = Path(path)
        helper = root / ("canary_public_json_worker.exe" if os.name == "nt" else "canary_public_json_worker")
        shutil.copy2(fixture, helper)
        result = subprocess.run([Path(owner).resolve(), helper], cwd=root, text=True, capture_output=True, timeout=45)
        assert result.returncode == 0 and "0 failures" in result.stdout, result
        rows = [line.split() for line in (root / "candle-requests").read_text(encoding="ascii").splitlines()]
        end = int(rows[15][2])
        assert rows[:16] == [[feed, str(end - 3600 * (8 - i)), str(end - 3600 * (7 - i))]
                             for i in range(8) for feed in ("4", "5")], rows
        assert [row[0] for row in rows[16:]] == ["5", "5", "3"], rows
        assert (root / "identity-requests").read_text(encoding="ascii").splitlines() == ["13"] * 8
        print(result.stdout.rstrip())
    return 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
