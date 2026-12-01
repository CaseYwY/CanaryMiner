# Whole-system wall energy

Run `canary-miner wall-energy --file load.csv` to calculate the energy a wall meter observed during a run. Add `--baseline baseline.csv` to compare two separately recorded sessions. The command reads local files and writes one JSON report to standard output. Use `canary-miner wall-energy --help` for the command syntax.

## Prepare the recordings

Use power measured at the wall for the whole system. Keep the meter, connected equipment, and background workload consistent across a comparison. Record the load with the activity under study running and the baseline with that activity idle. Other changes in system power also affect the difference.

Give the meter, setup, and comparison workload short labels of your choice. Each label takes 1–64 ASCII letters, digits, periods, hyphens, or underscores. Use the same three labels and `max_gap_ms` in both files. The report omits these labels.

Keep the original recording with the report. The JSON identifies the reader format in `adapter` and includes a `source_sha256` for the exact bytes of each input file. This lets you match a saved result to the file containing the meter and setup labels.

Here is a synthetic ten-second load recording for `load.csv`.

```csv
CANARY-WALL-ENERGY-1
role,meter,setup,workload,unit,max_gap_ms
load,plug-a,desk-a,task-a,W,5000
utc_ms,monotonic_ms,power
1800000000000,100,360
1800000005000,5100,360
1800000010000,10100,360
```

Save this synthetic baseline as `baseline.csv`. It uses the same meter and expresses power in milliwatts.

```csv
CANARY-WALL-ENERGY-1
role,meter,setup,workload,unit,max_gap_ms
baseline,plug-a,desk-a,task-a,mW,5000
utc_ms,monotonic_ms,power
1799999980000,250,180000
1799999985000,5250,180000
1799999990000,10250,180000
```

Keep the headers and their order as shown. Use ASCII text, comma-separated fields, and decimal numbers without grouping, padding, or leading signs. A recording accepts 2–100,000 sample rows, up to 4 MiB in total, spanning at most 31 days.

| Field | Accepted values |
| --- | --- |
| `role` | `load` in the file supplied to `--file`, `baseline` in the file supplied to `--baseline`. |
| `unit`, `power` | `W` accepts whole watts or up to three fractional digits. `mW` accepts whole milliwatts. The range is zero through 1 MW. Use `NA` for a missing reading. |
| `max_gap_ms` | Maximum time a reading can stand for, from 1 to 86,400,000 ms inclusive. Choose a value appropriate to the meter's sampling interval. |
| `utc_ms` | Positive Unix UTC milliseconds up to 253402300799999 (end of year 9999). |
| `monotonic_ms` | Unsigned 64-bit milliseconds from the recording clock. Each file can have its own clock origin. |

Both clocks must increase at every sample. Relative to the first sample, UTC elapsed time and monotonic elapsed time must agree within 2 ms at every row. Use timestamps obtained during measurement. A UTC-only export lacks the independent monotonic timing this format requires.

## Read the report

Each row's power applies from that row up to the next, using the monotonic clock. If the left reading is `NA` or the interval exceeds `max_gap_ms`, the entire interval is uncovered. A measured zero counts toward coverage and contributes zero energy. Integration stops at the final timestamp.

For a comparison, both recordings must have the same monotonic duration and their UTC windows must be separate. One can end exactly when the other begins. The command lines up the starts of the two recordings and compares the portions of elapsed time that both cover. Different sampling times and gaps can reduce this common coverage.

```shell
canary-miner wall-energy --file load.csv --baseline baseline.csv
```

In the examples, both files cover all 10,000 ms. The load uses 360 W × 10 s = 0.001000000 kWh. The baseline uses 180 W × 10 s = 0.000500000 kWh. Their difference is 1,800,000,000 mW·ms, or 0.000500000 kWh.

| JSON field | Meaning |
| --- | --- |
| `schema`, `basis`, `duration_ms` | Schema version 1, measurement basis `whole_system_wall`, and elapsed monotonic duration in milliseconds. |
| `load`, `baseline` | Each contains the actual first and last UTC timestamps (`start_utc_ms`, `end_utc_ms`), its own `covered_ms`, exact `energy_mW_ms`, and rounded `energy_kWh_approx`. |
| `paired_difference` | `covered_ms` is the elapsed time observed in both files. `load_mW_ms` and `baseline_mW_ms` cover only that time. `delta_mW_ms` and `delta_kWh_approx` represent load minus baseline. A negative result means the baseline used more energy over the common intervals. |

Exact energies are decimal integer strings. Divide by `mW_ms_per_kWh` (3,600,000,000,000) for kWh. Approximate kWh values are strings rounded to nine decimal places, with ties rounded away from zero. When coverage is zero, the corresponding energies are JSON `null`. For a load file alone, `baseline` and `paired_difference` are both `null`.

An exit code of 0 means the report or help was written. Code 2 indicates invalid command arguments, code 3 indicates an unreadable or invalid input or incompatible recordings, and code 1 indicates an output write failure.
