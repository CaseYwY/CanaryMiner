# Optional Windows automatic controller

## Heartbeat repair

This patch repairs the optional local Windows automatic controller used alongside CanaryMiner. The base repository does not contain that controller. Apply this patch to an installation that already has `auto_controller.py`, `gpu-clock-helper.ps1`, `auto_economics.py`, and `safe_mining.py`.

The helper previously published `clock-status.json` every second with Windows PowerShell 5.1 `Move-Item -Force`. A concurrent controller read could fail with `FileNotFoundError` or `PermissionError`, ending the mining session. The patch uses the .NET Framework Visual Basic `MoveFile` overwrite operation, which calls Windows `MoveFileEx`, and retries transient sharing errors for up to about 0.5 seconds. The controller retries only missing-file and permission errors for the same bounded period.

An unreadable status file after the retry window still raises an error. Malformed JSON, another session, a failed acknowledgement, and a timestamp outside the existing 15-second validity window still fail the heartbeat check. The controller's existing shutdown path stops the worker and closes the dashboard.

The native replacement behavior is documented in Microsoft's implementation. [FileSystem source](https://github.com/microsoft/referencesource/blob/main/Microsoft.VisualBasic/runtime/msvbalib/FileIO/FileSystem.vb)

### Apply the heartbeat repair

End the current mining session, then run these commands from the repository root in an elevated PowerShell window.

```powershell
$install = Join-Path $env:ProgramFiles 'CanaryMiner'
$patch = (Resolve-Path '.\contrib\windows-auto-controller\clock-status-race.patch').Path
$backup = Join-Path $install ('backups\clock-status-race-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
git -c core.autocrlf=false -C $install apply --check $patch
if ($LASTEXITCODE) { throw 'The installed scripts do not match this patch.' }
New-Item -ItemType Directory -Path $backup -ErrorAction Stop | Out-Null
Copy-Item -LiteralPath (Join-Path $install 'auto_controller.py'), (Join-Path $install 'gpu-clock-helper.ps1') -Destination $backup -ErrorAction Stop
git -c core.autocrlf=false -C $install apply $patch
if ($LASTEXITCODE) { throw 'Patch application failed. Restore the saved scripts.' }
python -I -B .\contrib\windows-auto-controller\test_clock_status.py --install-dir $install
```

The tests load the installed controller and exercise its heartbeat check and the helper's actual `Write-Status` function against temporary files. They require Windows PowerShell 5.1 and Python 3.10 or later. They also run concurrent publications to detect intermittent failures.

To restore the saved scripts, end the mining session and copy `auto_controller.py` and `gpu-clock-helper.ps1` from the backup directory into the installation directory.

## Driver-aware clock qualification

The controller queries the active NVIDIA driver for the configured GPU. On the first start with a new driver, GPU, set of enabled clock frequencies, or miner executable, it runs the offline CUDA self-test at each distinct enabled frequency. Before each test it waits for any detected game to exit. Mining starts after the tests pass, telemetry confirms the requested clocks under load, and the clock helper acknowledges unlocking the GPU. The existing GPU clock allowlist and temperature limit also apply during qualification.

The controller records the last successful qualification in `auto/driver-qualification.json` under the existing data directory. A matching record skips the self-tests. The legacy `tested_driver` field can remain in `auto-settings.json`. A failed or cancelled qualification cannot publish a successful record. The controller logs progress in `auto/controller.log` and writes each offline self-test's output to its session directory. These checks cover startup compatibility and clock enforcement. The profiles' rate and power estimates still come from their original measurements.

### Apply driver-aware qualification

Apply the heartbeat repair first. End the current mining session, then run these commands from the repository root in PowerShell. Use the directory that contains the active `auto_controller.py`. An installation under `Program Files` requires an elevated shell.

```powershell
$install = Join-Path $env:ProgramFiles 'CanaryMiner'
$patch = (Resolve-Path '.\contrib\windows-auto-controller\driver-qualification.patch').Path
$backup = Join-Path $install ('backups\driver-qualification-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
git -c core.autocrlf=false -C $install apply --check $patch
if ($LASTEXITCODE) { throw 'The installed controller does not match this patch.' }
New-Item -ItemType Directory -Path $backup -ErrorAction Stop | Out-Null
Copy-Item -LiteralPath (Join-Path $install 'auto_controller.py') -Destination $backup -ErrorAction Stop
git -c core.autocrlf=false -C $install apply $patch
if ($LASTEXITCODE) { throw 'Patch application failed. Restore the saved controller.' }
python -I -B .\contrib\windows-auto-controller\test_driver_qualification.py --install-dir $install -v
```

The tests replay the installed controller's startup with temporary files and synthetic GPU, helper, and child-process responses. They leave any running session alone. To roll back, end the mining session and restore the saved `auto_controller.py`.

## Pool reconnect watchdog

Apply `pool-reconnect-watchdog.patch` after `driver-qualification.patch` to the same controller installation. Back up `auto_controller.py`, `auto_economics.py`, and `safe_mining.py` first. Use the same `git -c core.autocrlf=false apply --check` and `apply` steps described above, then run `python -I -B .\contrib\windows-auto-controller\test_pool_reconnect.py --install-dir $install -v`. Restoring the three backed-up scripts rolls back this patch.

The worker publishes a Pearl pool retry warning while waiting for a new job, when normal rate statistics can be absent. The controller keeps the worker alive while it receives fresh retry messages for known transport or job-wait conditions and displays `Pool reconnecting` until the next sample. A login refusal, protocol violation, or unrecognized Pearl retry reason clears the retry progress signal. After the five-minute startup allowance, 60 seconds without fresh statistics or retry progress enters the existing 90-second worker restart cooldown. Three consecutive worker failures latch a fault. A replacement that reports healthy statistics after its startup allowance resets the count. GPU telemetry and temperature checks continue during reconnects.

Reconnects discard the in-progress game power and rate samples. The last completed game estimate stays available until mining resumes and a new measurement window completes. Thermal protection and the worker restart cooldown take priority over operator force-resume.
