# Native manual/offline reference inputs (P-06c)

**Default off; user declarations, not live quotes.** The ordinary supervised terminal can display explicitly entered Pearl mainnet native PRL/USDT and an independently entered USD-per-USDT conversion. No public provider, credit collector, forecast, net-income row, optimizer or GPU control is enabled. P-06 remains `PARTIAL`.

This slice implements the offline-input part of R-MKT-003 and presentation/configuration portions of R-MKT-001, R-UI-007/008. Relevant test families are T-UI, T-CONFIG, T-MARKET, T-INTENT and T-PRIVACY. It does not qualify a source under the [public-feed contract](market-data.md).

## Native controls

Open **S → Market and timing → Manual/offline price references**, or run `canary-miner settings [--config FILE]` without mining. The same subpage is available without a wallet or GPU; noninteractive/redirected settings are rejected.

- **Display enabled:** explicit off/on. Enabling requires a positive PRL/USDT value and its reference UTC instant. Merely opening the subpage writes nothing.
- **PRL price:** USDT per PRL, never USD, an ERC-20 alias or a different asset with a similar ticker. Values are base-10 strings, at most 38 digits and 18 decimal places. Leading/trailing zeros canonicalize without rounding; zero, signs, exponent notation, spaces, symbols and numeric JSON prices are rejected.
- **PRL reference UTC:** integer Unix seconds, not local calendar time or milliseconds. Enter edits it; **N** on the timestamp field explicitly stamps the current UTC time. Use N only for an input genuinely referenced to now. Editing the price or saving does not silently stamp it.
- **FX enabled / FX price / FX reference UTC:** independent declaration of **USD per USDT**, with its own timestamp. No fixed peg or inverse conversion is assumed. FX can remain off while PRL/USDT is shown.
- **Validity seconds:** 60–86400, initially 3600. This is a maximum reference age, **not** a polling interval, a promise of accuracy, or an hour of price observations.
- **Maximum FX skew seconds:** 0–3600, initially 30. A USD product needs both valid references and timestamp separation at or below this limit. Increasing a limit is a user assumption, not a source qualification.

Tab/arrows select a field. Enter/Space edits or toggles; Enter applies only the draft. Esc cancels a value edit. Backspace works; Q/D/L/S typed in an editor are text, not global actions. Ctrl+C still stops. Invalid input remains visible with a wrapped explanation. **V/F2 → review → Enter/F2** is the only save action. Dirty leave offers review, discard or continued editing; Q never implicitly saves.

Review names the one save target, before/after values and activation scope. UI and runtime-default drafts remain separate. Successful save in an already-running supervised dashboard replaces only this terminal's references; it does not restart workers, change their work-wait defaults, alter history, change donation or grant mining/network permission. Idle settings affect the next explicit dashboard session only.

**`--no-market`** suppresses this session's offline reference display, including after a later Save; it neither changes the persisted enabled flag nor forbids editing for a future session. It is also accepted by the idle settings command so its review can show that override. `--no-dashboard` and plain summaries do not print prices. This flag is not a future network-source consent mechanism.

## Honest display and clocks

The separate **MANUAL/OFFLINE PRICE REFERENCES** section says **USER DECLARATION — NOT LIVE**. It displays asset/units, each supplied UTC instant and age, confirmation UTC, validity and FX skew. Confirmation records the settings action's OS-clock time, **not** a trade event, provider observation, authenticated timestamp or append-only audit trail. A hand-edited file remains the user's own declaration.

- Display uses exact decimal multiplication followed only by explicit eight-place half-even presentation rounding. A positive value smaller than that display resolution is `<0.00000001`, not zero.
- Missing/stale FX leaves USDT intact and USD unavailable. A stale token input is unavailable; it is never refreshed by re-saving unchanged reference instants. Validity/skew equality is accepted.
- **1h equal-time mean is N/A:** a point declaration provides no complete minute series, interval coverage or exchange trade-event freshness.
- Activation validates the declaration and current UTC. During the session, age uses the activation age plus monotonic elapsed time. An observed rollback or UTC/monotonic drift over five seconds latches the projector unavailable; clocks catching up cannot revive it. A new explicit review/save or parent session creates a fresh projector, but still uses the old reference times unless the user changes them.
- The projector is single-terminal-owner state, not a concurrently callable financial-data API. It produces a read-only `PublicMarketView`, never a qualified `MarketObservation` or credit/policy input. It performs no I/O or decimal calculations per frame.

There are no actual-income, today-forecast, sold-proceeds, holdings or estimated-net rows as a side effect. [FinancialView](display-settings.md) remains disabled in the production supervisor. Actual income still requires separately qualified attributable credits.

## Storage, migration and rollback

`manual-market-preferences.json` schema v1 is a small independent file in the configured state directory. [The example](../config/manual-market-preferences.example.json) contains no enabled reference or price; [the schema](../config/manual-market-preferences.schema.json) describes its shape. The native validator additionally checks paired value/time fields, positive fixed-point capacity and confirmation ordering for enabled values. Asset/currency identities are fixed and cannot be renamed via JSON.

Missing file means disabled defaults and is not written on load. Unknown versions/keys, duplicate keys, bad types, malformed/oversized data and nonregular targets are refused without clearing/rebuilding the file. Load does not auto-apply a later external edit to a running display: reopen the subpage to review it, then explicitly save. Configured and current values are distinguished. A cooperating writer holds a separate OS-owned `.lock` lease and compares the original bytes before atomic replacement; a stale writer must reopen. Symlink targets are refused, but this is not a hostile-local-user sandbox or race-proof credential store.

Save creates an exclusive temporary file, flushes it and replaces the target; failure does not activate the draft. POSIX new files use mode 0600; Windows uses the state directory's ACL policy. **This small preference operation follows the existing synchronous settings-save path.** Genuine disk/kernel stalls, physical power-loss durability (including directory metadata), hostile filesystem races and bounded stop during a stuck preference save are unqualified release gates. Neither bounded JSON size nor a passing fake-worker test proves a hard OS-I/O deadline.

There is no UI/runtime/credential/history/credit schema migration, automatic provider fetch or pending import queue. Rollback to the prior build ignores this independent file. Use the explicit off toggle or `--no-market` before rollback if desired; do not delete credit/history or mining configuration. Runtime preference filenames are ignored by Git and must never be committed or uploaded as evidence.

## Validation and limits

Host tests use invented values and inert workers only. The suites cover decimal/JSON boundaries, no-peg conversion, skew/expiry equality, timestamp identity, clock faults, independent saves and stale writers, lock/file failures, keyboard contexts, no-color/resized frames and CLI override. POSIX PTY exercises the actual idle CLI and fake-worker supervisor: save/review, no GPU setup, live display replacement/off, preserved reference times, separate unsaved UI draft and unchanged child-start count.

Executed evidence:

- Windows/MSVC: **688 manual-input checks, zero failures**; the final focused CTest regression passed **40/40**, including existing credits/process recovery, prices, energy, donation, shutdown, history, settings, intent and launcher cases. Five repeated credit-owner runs also passed. The narrower manual suite has two fewer filesystem checks than POSIX because unprivileged Windows symlink creation is not assumed.
- Linux/WSL/GCC: **690 manual-input checks, zero failures**, including symlink-target preservation; the same 690 pass ASan+UBSan. Existing settings and runtime-settings PTY suites pass; the new manual-market PTY passes **20 checks**. State/render cases exercise 60/80/120 columns and 12/24 rows without color, not sub-60 or multilingual qualification.
- Linux full Python discovery: **121 tests, OK with 7 skips**. Fixture-dependent launcher/CLI skips require separate executable-based tests, not assumed success. Explicit operator-help/exact-profile CLI tests passed **12+1**; schema/build-recipe/import/architecture programs passed **6/2/1/4** tests. This is not native Windows full Python discovery, whose previously recorded GNU-toolchain/default-encoding limitations were not requalified.
- Source/index/history privacy scans passed with the local untracked deny-list; staged binary/runtime artifacts were absent. No account, pool, hardware mining or installed binary was used as evidence.

During validation, initial PTY waits incorrectly treated a shared editor heading as browse readiness and assumed the parent group reset; the test now waits for the actual state and retains group context. A new error-message assertion initially expected one unwrapped line and was corrected to verify wrapped text. The final runs above include those corrections; no failing attempt is counted as a pass.

Reproduce the focused suite with the CPU-only preset (use executable suffixes on Windows):

```sh
cmake --preset tests -B build/manual-market-check
cmake --build build/manual-market-check --target test_manual_market test_product_supervisor test_pearl_cuda_cli_host
ctest --test-dir build/manual-market-check -R '^(manual_market|manual_market_terminal|config_schemas|native_build_recipe)$' --output-on-failure
```

Windows native tests and Linux/WSL host/PTY/sanitizer results are development evidence, not a new production CUDA or native Linux gaming qualification. Real source/candle/trust-egress/terms, persistent candle archive, reward/credit source, today's forecast, energy/net integration, all multilingual terminal support and full pinned release gates remain unfinished. No installed miner or production binary is replaced.

The legacy compile-only `tools/build_natives.py` recipe now includes the two host-only projector/arithmetic objects without changing existing CUDA compile flags/seeds; `--only` still compiles just the kernel unit. Its fake-compiler recipe tests prove command construction/link inputs, **not** a successful real nvcc build, SASS identity or release qualification.

## Review a complete historical hour

Run `canary-miner market-hour --file FILE` to review local, user-declared closed minute prices. The command opens a regular JSON file of at most 64 KiB from a trusted local directory. It reports the half-open UTC hour, the declared source and observation age, coverage, and exact sums divided by minute counts. The report does not establish the freshness or authenticity of the source. It does not load or modify Settings or feed economic mode.

| Field | Required value |
| --- | --- |
| `schema_version` | Integer `1`. |
| `end_utc` | Exclusive hour end in Unix seconds. Must be a completed minute boundary. The first minute starts 3,600 seconds earlier. |
| `pearl` | A series object with `series` set to `"gate-pearl-mainnet-usdt-v1"`, declaring Gate Pearl mainnet native PRL in USDT per PRL. All 60 minutes are required. |
| `fx` | Optional series object with `series` set to `"kraken-usdt-usd-v1"`, declaring Kraken USD per USDT. Omit this field when no FX sample is available. |

Each series object contains exactly `series`, `observed_utc`, and `minutes`. The declared observation is an integer Unix UTC second at or after `end_utc` and at or before the local clock. Each `minutes` entry has exactly three fields, for example `{"start_utc":1760000040,"closed":true,"close":"0.125"}`. Supply only settled minutes in the requested hour, ordered by increasing UTC start with no duplicates. Use canonical positive base-10 strings with at most 38 digits and 18 decimal places, without a sign, exponent, or redundant leading or trailing zeros.

The USDT mean is the sum of the 60 PRL closes divided by 60. The USD mean averages the 60 products of each PRL close and the FX close from the **same minute**. A valid but incomplete FX series shows its coverage and leaves the USD mean unavailable. If exact USD arithmetic exceeds the calculation limit, the report still shows the exact USDT mean. Invalid input fails the review without a report. The Dashboard's manual point reference continues to display the historical mean as unavailable.

### Review saved MEXC and Coinbase candle payloads

Set `schema_version` to `2` in the same local document. The hour still uses `end_utc`. Each series now contains `series`, `observed_utc` and `candles`. Set `observed_utc` to the time the payload was obtained, in Unix seconds. The review uses your declared market identity and observation time.

| Field | Series ID | Value of `candles` |
| --- | --- | --- |
| `pearl` | `mexc-pearl-mainnet-usdt-v1` | The raw MEXC Spot one-minute array for `PEARLUSDT`. Each eight-field row has numeric open and close times in Unix milliseconds. The accepted interval is the 60,000 ms difference in the published example. [MEXC candle format](https://www.mexc.com/api-docs/spot-v3/market-data-endpoints/klinecandlestick-data) |
| Optional `fx` | `coinbase-usdt-usd-v1` | The raw Coinbase Advanced Trade public `ONE_MINUTE` object for `USDT-USD`. The object has one field, `candles`, with rows of `start`, `open`, `high`, `low`, `close` and `volume`. Start is a Unix seconds string. [Coinbase candle format](https://docs.cdp.coinbase.com/api-reference/advanced-trade-api/rest-api/public/get-public-product-candles) |

The review validates prices and volumes as decimals, rejects inconsistent OHLC values, duplicate minute starts and starts after the stated observation, and sorts by UTC minute. Valid rows outside the requested hour are skipped, including an open row at the hour's exclusive end. The limits are 500 MEXC rows and 350 Coinbase rows within the same 64 KiB document. Missing Pearl minutes withhold the report. Incomplete aligned FX withholds the USD mean. Version 2 reports elapsed minute buckets and labels candle finality as unverified. Source identity and observation time are user declarations.

### Supply a local Kraken fallback for a Coinbase gap

Set `schema_version` to `3` to add a required `kraken_fallback` series to the MEXC and Coinbase
document. Both original series are required. The Coinbase payload must be valid and have fewer than
60 in-window minutes. A complete Coinbase hour can use version 2.

Set the fallback `series` to `kraken-usdt-usd-v1`, `observed_utc` to the declared capture time in Unix
seconds, and `candles` to the raw Kraken REST OHLC response for one-minute `USDTZUSD`. The response
must include its current, uncommitted terminal row. Its timestamp must match the UTC minute of
the declared observation. The review excludes this row and infers minute starts for earlier rows.
It then requires all 60 aligned Kraken minutes for the USD calculation. The report shows each
source's coverage and observation age. A valid but incomplete Kraken hour still shows the PRL mean
in USDT and withholds the USD mean. [Kraken Spot REST OHLC](https://docs.kraken.com/api-reference/market-data/get-ohlc-data)

The same 64 KiB document limit applies. Request only the needed history when obtaining the input
payloads. These are local declarations. The review makes no provider requests and preserves all
three original payloads when saving.

### Check the MEXC pair in a declared hour

Version 4 accepts the same candle payloads and adds a required top-level `mexc_pair` object. Its `response_json` field is the original MEXC `exchangeInfo?symbol=PEARLUSDT` response text, stored as a JSON string of at most 16 KiB. The response must contain exactly one entry in `symbols`. That entry must have `symbol` set to `"PEARLUSDT"`, `baseAsset` to `"PEARL"`, `quoteAsset` to `"USDT"`, `status` to the string `"1"` and `isSpotTradingAllowed` to the boolean `true`.

Set `mexc_pair.observed_utc` to the positive Unix second when you obtained the pair response. It must fall at or before `pearl.observed_utc`, within 120 seconds. A gap of exactly 120 seconds qualifies. You can review a historical file years later because this check uses the two declared observation times.

For example, suppose `hour-v2.json` has `pearl.observed_utc` equal to `1760000400`, and you obtained the response in `exchangeInfo.json` at `1760000280`. This Python snippet creates a version 4 file from those local inputs and escapes the response text for JSON.

```python
import json
from pathlib import Path

hour = json.loads(Path("hour-v2.json").read_text(encoding="utf-8"))
hour["schema_version"] = 4
hour["mexc_pair"] = {
    "observed_utc": 1760000280,
    "response_json": Path("exchangeInfo.json").read_bytes().decode("utf-8"),
}
Path("hour-v4.json").write_text(json.dumps(hour, separators=(",", ":")), encoding="utf-8")
```

Run `canary-miner market-hour --file hour-v4.json`. Missing, malformed or mismatched pair data, or a pair observation outside the allowed interval, stops the review before it prints a report or saves an archive. Coinbase `fx` is optional. If you include `kraken_fallback`, you must also include a valid Coinbase series with fewer than 60 in-window minutes. Kraken must independently cover all 60 aligned minutes to supply the USD mean.

The check compares the supplied pair fields and timestamps offline. The caller still declares the response's origin, the source of the unlabeled candle rows and the on-chain asset identity. Reviewing the file makes no network request and supplies no input to economic mode. Versions 1–3 retain their original input and replay rules.

### Save and reopen a local hour review

```sh
canary-miner market-hour --file candles.json --save-review hour.cmh
canary-miner market-hour --open-review hour.cmh
```

All four input versions can be saved. Run the save command in a trusted private local folder. It creates a new archive with a simple ASCII `.cmh` name and preserves any existing file or temporary sibling. The archive contains the exact input bytes, original review UTC second, calculated report and SHA-256 checksum. It contains financial input in readable form, protected by the folder's access controls.

Opening reads the archive without writing files. It verifies the checksum and recalculates the report at the saved UTC second, including the ages and exact means. The saved report must match the calculation before anything is printed. Version 1 archives bind the report format as well as the values. A renamed or removed source document has no effect on replay. The checksum detects corruption, while the source and its observation time remain user declarations. The archive supplies a historical offline review. Settings, Dashboard polling and economic mode keep their existing inputs.
