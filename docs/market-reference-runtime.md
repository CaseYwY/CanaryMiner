# Frozen native public-reference ownership (P-06d)

M-MARKET/M-UI/M-SUPERVISOR; R-MKT-001/002/003, R-SAFE-001/002, R-PRIV-001/002;
T-MARKET/T-UI/T-INTENT/T-PRIVACY; D-155.

P-06d introduced a default-empty supervisor seam and a separate owner adapter.
`MarketReferenceSink` exposes one explicit-parent start, a read-only native projection, memory-only revocation and separate
post-drain settlement. Its header carries no network client, URL, credential, provider JSON or filesystem configuration.
Default builds leave the public factory empty.

`makeMarketReferenceRuntime` freezes its owner policy/origin/convention/clock and injected fetch contract. Construction
and rendering do no fetch work; only the one-use explicit start admits the existing bounded background market owner.
Invalid/zero/failed admission consumes that runtime's attempt; stop before start is terminal. The adapter cannot restart
under a later generation or convert a synthetic candle convention into a provider convention. This one-use restriction
belongs to the parent adapter; the existing lower-level owner's explicit newer-generation restart API remains compatible.

`MarketDataOwner::requestStop` serializes cancellation against cache commit and notifies the background worker without
joining it. Its retained snapshot is an original last observation, not proof that the callback has exited. The adapter
immediately projects stopped/unavailable current references even while a callback is still outstanding. Old cache values
keep their original source/time and stale/invalid labels; a late successful reply cannot commit facts after revocation.
`stop` joins separately. Injected callbacks must obey their bounded cancellation contract; this does not turn an arbitrary
callback or native kernel/trust stall into a hard exit-time guarantee.

[P-06e](public-helper-ownership.md) adds whole-owner terminal admission on a parent-only Unreaped fetch outcome, including
one delivered during cancellation. Neither a second feed, an economic refresh nor a newer generation may revive that owner;
retained original quotes remain stopped references, not current authority. The helper's retained quarantine is module-local.

The Dashboard parent may own one price and hour source and one Pearl subsidy source. Both serve all GPUs. `--no-market`,
plain mode and an already requested stop prevent construction. A signal raised during factory/start admission prevents
source activation/worker revival. Failed or thrown admission uses fixed non-private notices and never silently falls back
to another source. The sink is revoked with intent before worker drain and joined afterward; no source data enters public
stats or the worker command/protocol/donation paths. Optional market joining follows the actual controlled-fleet `stop`
settlement callback too, not merely a reported worker exit or memory-only revocation.

With manual mode enabled, requesting public price or hourly data withholds both quote sources and reports the conflict.
If the subsidy is the only public source requested, the Dashboard keeps the manual quote and withholds the subsidy. While a public source is requested for this parent, enabling manual references through the
live manual-save path refuses before store writes or live replacement; changing the selected source requires a new explicit parent.
Disabling a manual declaration does not start public polling in the current parent. With neither a saved public request
nor a supplied public factory, the manual display follows its saved settings.

## Source qualification is still closed

Open **Settings → Market and timing → Public feed readiness** and use Tab or the arrow keys to inspect each Dashboard feed.

| Source | Dashboard role |
| --- | --- |
| Gate `PEARL_USDT` | Latest Pearl ticker or timestamped trade |
| Kraken `USDTUSD` | Latest USDT/USD ticker or timestamped trade |
| MEXC `PEARLUSDT` | Primary Pearl one-hour minute closes |
| Coinbase `USDT-USD` | Primary USDT/USD one-hour minute closes |
| Kraken `USDTUSD` | Optional one-hour FX fallback for a verified Coinbase gap |
| Pearl Blockbook | Next block consensus subsidy at the verified mainnet tip |

The review shows HTTPS build availability, launch requirements and whether `--no-market` suppresses the current launch.
The English view summarizes the requirements below 60 columns and spells out the flags at 60 columns and wider.
Opening the review does not start polling or save a request. Provider use and release qualification are pending.
The [Simplified Chinese preview](language-settings.md#simplified-chinese-preview) shows these requirements with exact
provider identifiers, pair names and flags. Page Up and Page Down reveal additional rows when the text wraps past one screen.

### Check the provider asset before sampling

Gate lists Pearl mainnet under `PEARL_USDT` and Perle under `PRL_USDT`. Before fetching Gate Pearl prices, trades or candles, the native market client asks Gate for the `PEARL` currency record. It checks the currency name, the Pearl network, the absence of a token contract and the currency's listing and trading status. The one-hour MEXC path checks that `PEARLUSDT` is the enabled spot pair with `PEARL` as its base and `USDT` as its quote. The MEXC public pair record does not establish a deposit or withdrawal network. [Gate Pearl listing](https://www.gate.com/announcements/article/102410) · [Gate Perle listing](https://www.gate.com/announcements/article/50405) · [MEXC Pearl listing](https://www.mexc.com/announcements/article/mexc-to-list-pearl-pearl-in-assessment-zone-17827791539927)

Each metadata check and its data request share the original time limit, resolver choice and cancellation. The market client waits at least one second after each Gate or MEXC request ends before requesting that provider again. If a provider reports a different identity, the client withholds the new Pearl price. The Dashboard discards current Pearl values from that provider. A separate FX source can still report its own observation, while Pearl/USD requires an eligible Pearl price. Builds with older public HTTPS helpers cannot fetch the new metadata requests.

The client checks that the metadata observation falls between dispatch after provider pacing and local receipt before it requests Pearl data. A price observation earlier than the verified metadata second is unusable. An invalid observation clock in the HTTPS helper also withholds the affected Pearl source. The Dashboard removes its cached values and leaves independently verified FX eligible. An incomplete capture records the reason and preserves the original price response when it arrived out of order. It includes metadata only when its receipt time was verified. Use a current build to replay captures containing these new status codes.

If a Kraken ticker or trade refresh returns a different pair, the Dashboard withdraws that USDT/USD reference and its PRL/USD conversion immediately. Gate's PRL/USDT remains available while fresh. An unexpected pair in the optional Kraken hourly candles withdraws that fallback window. The latest quotes and the MEXC and Coinbase hourly observations retain their own timestamps. A temporary network failure leaves the last accepted observation eligible until its original freshness limit.

Ticker and trade archives from version 2 and public-hour archives from version 5 keep the original Gate or MEXC metadata response when the metadata request succeeds, including when its contents cause an identity refusal. Offline replay checks the original identity rule and the recorded request and receipt times. A price observation within those bounds must follow the metadata observation or share its second. Incomplete captures preserve invalid price replies and record any metadata request failure. Older archives remain readable with their original reports. The archived response records what the helper received at capture time. It carries no provider signature or current identity claim.

### Save a public ticker request

**Settings → Market and timing → Public ticker request** configures the request for Gate `PEARL_USDT` and Kraken
USDT/USD latest prices. Space changes the draft, V shows its old and proposed values, and Enter confirms the
save. The default is off, including for existing configurations. Saving off removes the optional
`public_tickers_requested` field from `runtime-preferences.json`. Use that off setting before downgrading to
a strict decoder that predates the field.

The next explicit Dashboard session reads the saved request. When both public tickers and manual references are
requested, that session withholds both and reports the conflict. Disabling the request from inside a running session
applies on the next start. `--no-market` suppresses both sources for its launch.

The request covers latest display references. One-hour coverage, reward data and economic-mode activation each
have separate qualifications. Economic mode defaults off.

### Set the market refresh intervals

Open **Settings → Market and timing → Market refresh**. Set **Latest** for the
ticker or trade feeds and **1h feeds** for the candle sources. Each accepts 1 to
86,400 whole seconds and defaults to 60 seconds. In the same panel you can set
the maximum number of attempts per feed per cycle, from 1 to 5. The default of
3 allows the first request and up to two retries after transient failures.
At 1, a transient failure goes straight to the failed-cycle cooldown. A later
cycle can try again. Longer provider waits still apply, and terminal failures
still stop polling the affected feed.

Use V to review the values and Enter to save them. A running Dashboard shows
the policy frozen at startup. Saved changes apply on the next explicit
Dashboard launch with the existing public feed permissions. One-shot market
commands keep their own request limits.

**Maximum observation age** sets how long the Dashboard can use public ticker,
trade and hourly candle observations, including Kraken fallback. It accepts
1 to 86,400 whole seconds and defaults to 120. Age starts at the original
observation and also accounts for elapsed monotonic time since receipt. A
failed request cannot extend it. A longer refresh interval can leave a reference
unavailable until another successful request. A longer age preserves the
trade-event, cross-source skew, hourly window and coverage requirements.
Manual prices, block subsidy and offline archive reviews retain their own expiry rules.
The optional fields in `runtime-preferences.json` are
`public_quote_refresh_seconds`, `public_hour_refresh_seconds`, `public_market_max_attempts`
and `public_market_max_observation_age_seconds`. Existing files use 120 seconds
when the maximum age is absent, and 3 when the attempt limit is absent.
To open the file with an older strict decoder, restore any unsupported fields
to their defaults and save. This removes them from the file.
The market refresh screen does not request permission or turn on economic
mode.

### Run the opt-in latest ticker path

A build with `CANARY_ENABLE_PUBLIC_HTTPS=ON` can serve a saved request when an ordinary Dashboard launch includes
`--allow-public-tickers`. The permission lasts for that launch. Startup without the flag leaves the saved request
pending. Plain mode, automatic tuning, worker processes and `--no-market` withhold polling. The parent consumes the permission flag
before assembling worker arguments. The installed helper must be beside the executable in its protected directory.

The path uses only the Gate `api.gateio.ws` ticker for `PEARL_USDT` and the Kraken `api.kraken.com` ticker for
`USDTUSD`. The Dashboard labels local observation times and expires stale references. It uses the existing bounds
for refresh, timeout and retry. The ticker path excludes minute candles and economic scheduling. The default
CMake build and current release policy keep the HTTPS capability off.

### Show trade event times in the Dashboard

Save **Public ticker request**, then use `--allow-public-trades` on an ordinary
Dashboard launch of an HTTPS-enabled build. Choose one latest-price source flag
per launch. The trade mode selects the newest timestamp in each returned Gate
and Kraken batch. It shows separate event and receipt times. PRL/USD requires
fresh observations on both sides and no more than 30 seconds between their
events or between their receipts. The view estimates ages from the end of the
current local UTC second and uses elapsed monotonic time to prevent a wall clock
rollback from making an expired trade current again. The worker records receipt
times in milliseconds.

The existing background owner applies its refresh, timeout and retry policy.
During a session, earlier trade times cannot move a source's cached event
backward or renew its receipt. Conflicting prices for a cached or newer event
withhold that source. A receipt clock fault stops the owner and withholds the
current values. Cached prices expire as either their event or receipt age
exceeds two minutes, or the saved maximum observation age expires earlier. `--no-market`, active manual source conflict,
missing launch permission and stop follow the same admission rules as tickers.

The launch can also include `--allow-public-candles` for the same separate
one-hour view. This trade reference is for display. Economic mode defaults off.

<a id="choose-a-resolver-for-one-dashboard-launch"></a>

### Choose the Dashboard market resolver

Open **Settings > Market and timing > Market DNS**, choose **System DNS** or **Cloudflare DoH**, then press **V** to review and **Enter** to save. New preferences and old preference files without the setting use System DNS. Saving takes effect on the next authorized Dashboard market launch.

For one launch, use `--market-dns-server system`, `--market-dns-server cloudflare-doh` or `--market-dns-server IP` alongside `--allow-public-tickers`, `--allow-public-trades`, `--allow-public-hour-only` or `--allow-public-reward`. A custom resolver must be a unicast IPv4 or unscoped IPv6 address on port 53. The override takes precedence over the saved choice for that session, including refreshes, retries and any separately authorized candles. See the [fixed encrypted resolver](#choose-a-resolver-for-one-public-sample) for endpoint details.

Latest-price launches still require a saved public ticker request. The parent passes the resolver only to the public data helper and consumes the command-line option before launching mining workers. A custom address remains visible to people who can inspect the parent's command line. The helper still checks the provider's public address, HTTPS certificate and hostname.

Older versions with a strict preference decoder require the saved setting to be reset to **System DNS** before opening the preferences file. That removes `public_market_cloudflare_doh` from `runtime-preferences.json`.

### Show a public hour in the Dashboard

In a build with public HTTPS enabled, add `--allow-public-hour-only` to your usual Dashboard startup command to show just the hourly reference. The launch authorizes MEXC `PEARLUSDT` pair verification and minute candles and Coinbase `USDT-USD` minute candles. It leaves the saved public ticker request and economic settings unchanged, and skips all ticker and trade requests even when the saved ticker request is enabled.

To show the hour alongside latest prices, save the public ticker request and launch with
`--allow-public-candles` and one latest-price flag (`--allow-public-tickers` or `--allow-public-trades`).
These flags cannot be combined with `--allow-public-hour-only`. Both candle permissions are per launch.
Plain output, automatic tuning, `--no-market` and a conflicting manual request suppress the public Dashboard path.

By default the background owner refreshes candles about once a minute. When both sources are ready, it requests the same
fixed UTC window from each. Each source shows its own elapsed-minute coverage, receipt age and latest request status.
The one-hour mean is a TWAP approximation using equally weighted minute closes. USDT per PRL requires all 60 Pearl minutes. USD per PRL also
requires 60 FX closes for the exact same minutes. The display labels the exact UTC bounds and marks a previous
minute window while waiting for the next update. The default age limit is two minutes on both local clocks.
The hour remains a candidate reference with unverified candle finality. Economic mode defaults off and consumes
no data from this display.

The installed-path test uses a synthetic helper beside an inert executable. Live provider requests, source-use
approval and helper trust/deployment qualification require separate evidence.

### Allow a separate Kraken hourly FX fallback

Add `--kraken-fallback` to either Dashboard launch that allows the hour.

```sh
canary-miner run --allow-public-hour-only --kraken-fallback
```

The Dashboard can ask Kraken for the same hour if MEXC supplies all 60 Pearl closes and
a valid Coinbase response leaves an FX gap in that window. It attempts the Kraken request
at most once for that UTC window and uses the launch's resolver. When latest prices are
also enabled, the fallback shares the Kraken provider budget with the quote request. A Kraken service throttle holds both requests
through the reported UTC deadline, or for the session when the deadline is invalid or
outside the automatic wait limit. Coinbase remains the primary hourly FX source.
A failed or invalid primary response gives no fallback permission.

The Dashboard reports both venues' coverage. A Kraken USD average requires all 60 aligned
Kraken closes and fresh receipts for the primary observations and the fallback. Its
label identifies Kraken. It uses the existing Kraken candidate decoder, which excludes the
open terminal OHLC row. The display remains a candidate reference and economic mode defaults off.
[Kraken Spot REST OHLC contract](https://docs.kraken.com/api-reference/market-data/get-ohlc-data)

### Check public tickers without mining

Run `canary-miner market-tickers --allow-public-tickers` from a build with public HTTPS enabled. The explicit flag permits one request each to the existing Gate Pearl mainnet ticker and Kraken USDT/USD ticker. The command exits after the sample. It leaves Dashboard and economic-mode settings untouched.

The output shows the exact prices, source status and local observation times. USD per PRL requires fresh and closely timed observations from both sources. Providers do not supply a trade timestamp through these adapters. The command returns 0 for a complete fresh pair, 3 for an unavailable or incomplete sample, and 130 for cancellation with confirmed helper cleanup. If helper cleanup cannot be confirmed, the command stops sampling and withholds both quotes. It does not request candles or retry either provider. Use a protected installation with the approved helper beside the executable. The same public-source use and deployment requirements apply.


The [Gate Spot REST contract](https://www.gate.com/docs/developers/apiv4/en/spot/#market-candlesticks) still lacks an
unambiguous returned time anchor and consistent candle row definition. [Kraken Spot REST](https://docs.kraken.com/api-reference/market-data/get-ohlc-data)
identifies the last row as provisional and leaves the other rows' timestamps unspecified as start or end.
[Kraken WebSocket v2](https://docs.kraken.com/exchange/api-reference/spot-websocket-v2/ohlc) defines its own
`interval_begin` field. The WebSocket contract applies to that transport. The generic Gate and Kraken candle adapters remain unqualified. The opt-in hourly Kraken FX fallback uses the separate candidate decoder.

The [2026-11-06 primary-source recheck](research/market-source-qualification-2026-11.md) does not settle Gate's REST candle
shape or either REST minute time anchor. Public-feed use rights, regional/deployment/trust approval and any required
trade-event-age basis remain separate. The generic candle adapter used by the background owner accepts explicit fixture minute starts
and returns `UnsupportedConvention` for Gate and Kraken provider candles. The [standalone hourly review](#check-a-public-hour-without-mining)
can test Kraken's receipt-minute alignment as a candidate source on explicit request.
Ticker receipt age is never a fabricated trade-event age, one-hour coverage,
credited income, reward calibration, net estimate or economic/mining permission.

The injected tests exercise synthetic quote responses, missing/invalid/one-use admission, frozen policies,
source/time/stale/clock behavior and a deliberately held callback across non-joining revocation. Native fake-worker tests
exercise suppression, per-parent ownership, signal/failure/exception paths and manual-source conflict with preserved files.
They load no NVML driver and do not open an exchange, wallet/account, pool, game or GPU. Exact platform/repetition/sanitizer/
CLI/PTY/privacy results are recorded in the [execution ledger](architecture/execution-plan.md), not inferred from this design.
The actual-owner/parser PTY separately checks a live manual-enable refusal without file writes, source-conflict and CLI
suppression with exact original files, unchanged inert-child start count and a real controlling-terminal SIGINT.

Source-use and capability approval, native helper deployment/trust/auxiliary egress, qualified live averages/latest
sources, archives, actual credit/reward collection, economic/forecast source wiring and production/physical qualification
remain unfinished. P-06 and the affected requirements remain partial.

### Check public trade event times

In a build with public HTTPS enabled, run:

```text
canary-miner market-tickers --allow-public-trades
canary-miner market-tickers --allow-public-trades --save-review fills.cmt
canary-miner market-tickers --open-review fills.cmt
```

The explicit flag permits one request each for up to 20 Gate Pearl mainnet
`PEARL_USDT` trades and Kraken `USDTUSD` trades. These are public market-data
requests. The optional `--dns-server IP` applies to the sample. The command
selects the newest timestamp present in each returned batch. It shows the
provider's event time, the local receipt time, and their separate ages at the
cutoff. If equal newest event times give different prices, the source remains
unavailable. Gate's pair and any supplied trade quote must agree with the
requested market. Kraken must return the documented internal pair key
`USDTZUSD`. [Gate spot trades](https://www.gate.com/docs/developers/apiv4/en/spot/#query-market-transaction-records) · [Kraken recent trades](https://docs.kraken.com/api-reference/market-data/get-recent-trades)

Both receipts and events must be at most 120 seconds old at the cutoff. A
difference of more than 30 seconds between either the two event times or the
two receipts withholds the USD product. The product is an exact decimal
multiplication. A stale price can still appear with its age and an explicit
stale label. The command returns 0 for a complete pair, 3 for an unavailable
pair, and 130 for cancellation after confirmed cleanup.

`--save-review` requires a complete pair. The local archive retains the original
responses and clocks. Reopening recalculates the capture offline at its
original cutoff. Earlier readers need an update to open the trade archive.
The returned batches establish only which entries the providers returned.
The reference carries no global completeness, candle coverage or execution
guarantee. It is independent of the opt-in Dashboard and economic-mode
settings.

### Archive and replay one public ticker sample

```sh
canary-miner market-tickers --allow-public-tickers --save-review tickers.cmt
canary-miner market-tickers --open-review tickers.cmt
```

Save requires both Gate and Kraken replies to pass their market identity and timestamp checks. Each observation
must be within 120 seconds of capture and the two observations must be at most 30 seconds apart. The checks use
UTC and the local monotonic clock. The archive stores the two original JSON responses, observation and receipt
times, and relative elapsed times. The report uses the sample's original cutoff and labels prices as historical.
An optional `--dns-server IP` applies only when sampling. Its value is omitted from the archive.

Use a new `.cmt` filename in a trusted local working directory. Save preserves any existing archive. Open works
offline on either build profile. It checks the checksum, validates the saved times, and recomputes the report
using the original cutoff. The command checks for cancellation before the final publication step.
Once published, the archive stays saved through terminal output errors. The checksum detects corruption.
It provides no signature or proof of a provider's
trade time. The command runs independently of Dashboard consent and economic-mode settings.

### Keep incomplete ticker or trade samples

```text
canary-miner market-tickers --allow-public-tickers --save-sample quote-attempt.cmt
canary-miner market-tickers --allow-public-trades --save-sample trade-attempt.cmt
canary-miner market-tickers --open-review quote-attempt.cmt
```

Use `--save-sample` to keep both source outcomes even if either quote fails, is stale
or cannot be aligned. The archive includes bounded original JSON for successful HTTP replies,
request and receipt timestamps, and available HTTP status and retry delay. The report shows
which prices were available at capture. The existing eligibility checks still govern the USD
reference. The archive records the selected DNS policy category and omits the custom address.

Capture returns 0 for a complete reference or 3 for an incomplete reference, including a
successfully saved incomplete sample. A saved capture prints its report after the file is
published. Clock failure, cancellation or uncertain helper ownership prevents publication.
Use a new basename in a protected directory. A valid reopen returns 0 and reproduces the
original report offline on either build profile. Older readers require an update to read
sample archives.

### Review saved ticker payloads

Use `canary-miner market-tickers --file FILE` to review a local document on either
build profile. Use a regular JSON file of at most 64 KiB in a trusted local directory.
Each supplied source
contains its declared observation UTC second and the original JSON response encoded
as a string. Supply either source or both. The cutoff must be at or before the local
clock, and each observation must be at or before the cutoff.

```json
{
  "schema_version": 1,
  "as_of_utc": 1760000060,
  "gate": {
    "observed_utc": 1760000058,
    "response_json": "[{\"currency_pair\":\"PEARL_USDT\",\"last\":\"2.5\"}]"
  },
  "kraken": {
    "observed_utc": 1760000060,
    "response_json": "{\"error\":[],\"result\":{\"USDTZUSD\":{\"c\":[\"0.98\",\"1\"]}}}"
  }
}
```

The command uses the provider price parsers. A source qualifies for this historical
calculation if its declared observation is within 120 seconds of the cutoff. The
USD value is the exact product of the two eligible last prices when the observations
are at most 30 seconds apart. The same file produces the same report at that cutoff.
Exit code 0 means the pair produced a USD reference, 3 means it was unavailable
or the file failed validation, and 130 means the review was cancelled. The output
identifies the figures as declared and historical. The saved file supplies no
authenticated source, trade-event time, credentials or permission to activate
Dashboard or economic mode.

For a review that also checks the declared Gate asset identity, set
`schema_version` to `2` and add a `gate_asset` observation alongside `gate`.
This complete example produces a declared PRL/USD reference of 2.45.

```json
{
  "schema_version": 2,
  "as_of_utc": 1760000060,
  "gate_asset": {
    "observed_utc": 1760000057,
    "response_json": "{\"currency\":\"PEARL\",\"name\":\"Pearl\",\"chain\":\"PEARL\",\"delisted\":false,\"trade_disabled\":false,\"chains\":[{\"name\":\"PEARL\",\"addr\":\"\"}]}"
  },
  "gate": {
    "observed_utc": 1760000058,
    "response_json": "[{\"currency_pair\":\"PEARL_USDT\",\"last\":\"2.5\"}]"
  },
  "kraken": {
    "observed_utc": 1760000060,
    "response_json": "{\"error\":[],\"result\":{\"USDTZUSD\":{\"c\":[\"0.98\",\"1\"]}}}"
  }
}
```

The review uses the same Gate native-chain identity check as the public ticker
path. Its original JSON response is limited to 16 KiB. The metadata observation
must be at or before the Gate quote observation
and within 120 seconds of the cutoff. Missing or unusable metadata withholds
the Gate price and the combined USD reference. The Kraken FX observation is
evaluated independently. A Kraken-only file omits both Gate fields.
An invalid quote envelope or a document with more than 64 members in any JSON
object is rejected before prices are calculated.
All timestamps and original responses in this format are supplied by the
file's author. Version 1 retains its original symbol-based review.

### Check a public hour without mining

Run `canary-miner market-hour --allow-public-candles` from a public-HTTPS-enabled installation. The permission applies to this invocation. Use the approved helper installed beside the miner in a protected directory. The helper requests one minute series per fixed market, MEXC `PEARLUSDT` and Coinbase `USDT-USD`, for the same 60-minute window. The exclusive end is a UTC minute boundary at least five seconds before the initial local time. Each request has a 15-second budget and a 64 KiB response-body limit. The command makes no retries. [MEXC candle format](https://www.mexc.com/api-docs/spot-v3/market-data-endpoints/klinecandlestick-data) · [Coinbase candle format](https://docs.cdp.coinbase.com/api-reference/advanced-trade-api/rest-api/public/get-public-product-candles)

The report names each source, the UTC window, minute coverage, local receipt times and ages, and exact sums divided by 60. The USDT mean requires every Pearl minute. The USD mean additionally requires a valid FX close for each of those exact minutes. The report labels candle finality as unverified. A missing or malformed response gets a bounded reason, while an independent complete Pearl series can still supply the USDT mean.

Add `--kraken-fallback` to authorize one optional Kraken OHLC request. The request uses the pair `USDTUSD`
and the response uses the result key `USDTZUSD`.
The helper makes the request only after a valid, complete MEXC response and a valid Coinbase
response with fewer than 60 in-window minutes. It uses the same requested hour, DNS selection,
15-second per-request budget and 64 KiB body limit. Kraken must supply its own 60 aligned minutes.
The command checks that the timestamp of Kraken's uncommitted last row matches the current UTC
minute at receipt, then excludes that row. A mismatch, including one caused by a UTC minute rollover
during delivery, makes the Kraken response unusable for the sample. Kraken's published REST format
does not define the historical timestamp anchor. A USD mean using Kraken is labeled as a candidate that
infers minute starts from the receipt check. The report shows both FX outcomes. Use is subject to the terms and source limits in
the [provider review](research/market-source-qualification-2026-11.md).
[Kraken Spot REST OHLC](https://docs.kraken.com/api-reference/market-data/get-ohlc-data)

Exit code 0 indicates both means were available, 3 means a mean or the helper was unavailable, and 130 indicates a cancelled sample with confirmed helper cleanup. If cleanup is uncertain, the command exits with 3, withholds both means and admits no further request. The command leaves Settings, Dashboard polling and economic mode alone. Live provider response qualification and deployment acceptance remain open.

### Save and replay a public hour

Run the save command from a trusted private local directory. Use a new, simple ASCII basename ending in `.cmh`.

```text
canary-miner market-hour --allow-public-candles --save-review capture.cmh
canary-miner market-hour --allow-public-candles --kraken-fallback --save-review capture-with-fallback.cmh
canary-miner market-hour --open-review capture.cmh
```

A save requires all 60 aligned minutes from both providers and both exact means. A failed or incomplete sample
returns an error and publishes no review. If a sample finishes with incomplete coverage, stderr shows
the UTC window and both provider outcomes from that attempt. Stdout is reserved for a saved report.
A source marked `non-public destination refused` reached the address check before HTTPS.
Check the DNS response for that provider. Benchmark, private and other non-public
ranges remain refused. The archive holds both original response bodies byte for byte, the selected
window, command start and per-request times, the calculated report, and a SHA-256 checksum. When the
USD calculation uses Kraken, the archive also keeps the original Kraken body and receipt times alongside
the MEXC and incomplete Coinbase receipts. New archives also retain the MEXC pair metadata and observation time.
The save preserves any existing archive or temporary sibling. If the command reports uncertain publication or cleanup,
check the archive and its temporary sibling. Reopen any published archive to verify it.

Opening the archived hour works in builds with public HTTPS disabled. It reads only the supplied archive,
checks the checksum, revalidates the source formats and request-time bounds, and recalculates both means.
For a saved fallback it also checks the original Coinbase gap and the full Kraken coverage.
The ages in the report are measured at its recorded capture time. The archive and checksum provide a way to
check the stored calculation and detect corruption. They carry no provider signature or current freshness claim.
Existing [user-declared reviews](manual-market.md#save-and-reopen-a-local-hour-review) remain readable.

### Keep a public hour with incomplete coverage

Use `--save-sample` when you need an offline record of the attempt, including gaps or provider errors.

```text
canary-miner market-hour --allow-public-candles --kraken-fallback --save-sample sample.cmh
canary-miner market-hour --open-review sample.cmh
```

The archive records the frozen window, request and receipt times, fallback permission, DNS selection,
the pair metadata when available, and the bounded response for each attempted source. It keeps
admitted JSON bodies byte for byte.
An HTTP request failure carries its recorded status and no body. The report shows any recorded HTTP status
and bounded retry delay for failed or invalid responses. For each usable minute series,
the report lists contiguous missing UTC ranges. A series with an invalid or unavailable response
shows the failure instead of attributing a missing-minute count to the provider.

A saved complete sample exits with 0. A saved incomplete sample prints its report and exits with 3.
A save failure prints an error on stderr. Opening a valid archive exits with 0 and recalculates the
original report with its captured clock and completeness status. Cancellation, uncertain helper
cleanup, or a discontinuous clock during sampling prevent publication.

Use a new ASCII basename in a trusted private local directory. `--save-review` keeps its complete-coverage requirement.
`--save-sample` and `--save-review` are mutually exclusive. Treat the archive as local market-data
evidence, subject to the same provider access and use terms.

### Capture a historical public hour

Add `--end-utc END` to the explicit public candle command to retrieve the
60 minutes immediately before a chosen UTC minute boundary.

```text
canary-miner market-hour --allow-public-candles --end-utc END --save-review hour.cmh
```

Enter `END` as Unix seconds. The latest selectable end uses the same five-second
guard as the ordinary public candle command. A future or unaligned end is refused
before sending any request. Each request keeps its existing timeout, size, provider
identity check and completeness rules. Historical availability depends on the
provider's response. Use `--save-sample` to preserve an incomplete result and its
original receipt times. Kraken fallback still requires explicit permission and a
valid, incomplete Coinbase response paired with a complete MEXC hour.

Historical hour archives keep the selected end and the separate command and receipt
times. Reopening them works offline. Gather adjacent hours by choosing end times
3,600 seconds apart. Combine eight complete hours to review 480 minutes. The
report labels the result historical, with candle finality unverified.

### Capture a historical window in one command

Add `--hours 8` for 480 consecutive minutes. Choose 2 to 8 hours. The command
freezes the final UTC boundary at startup, then requests each hour from oldest
to newest. With `--end-utc END`, it uses that boundary. Otherwise it uses the
latest boundary allowed by the five-second guard.

```text
canary-miner market-hour --allow-public-candles --hours 8 --end-utc END --save-review window.cmh
```

Use `--minutes 1..719` in place of `--hours` to set the exact lookback. For example,
`--minutes 61` requests two full provider hours ending at the selected UTC
boundary. Only the final 61 minutes count toward coverage and the means. A
719-minute window uses up to twelve consecutive hour requests per provider.
The existing Kraken fallback checks apply to each full provider hour.

The command uses the same helper and provider checks for each hour. It leaves
at least one second between hourly requests. A provider throttle, a retry delay
on an unsuccessful response or an HTTP access refusal stops further hours after
the current hour. The command identifies the provider and any HTTP error status
and retry delay. A complete review can still succeed if the missing data precedes
the selected window. The live warning then goes to standard error and the saved
report can be replayed unchanged. The command sends no retries.
One complete, aligned FX series is required across the whole window for a USD mean.

`--save-review` writes a version 13 batch archive only when both means are available. The
reader verifies that every original hour used the same recorded DNS selection.
`--save-sample` writes a version 9 archive containing the attempted hours, even
if the batch is incomplete. With `--minutes`, the sample archive is version 10
and retains the exact lookback. Existing version 8 and 9 archives still open.
No separate hour files are written. An incomplete
batch exits with 3, and opening its saved sample recalculates the report offline.
Cancellation or uncertain helper cleanup prevents publication. This explicit
command supplies a historical market reference. Economic mode still defaults off.

### Combine saved public hours

Review 1 to 719 consecutive UTC minutes, including the 480-minute lookback.
Pass a single-hour archive (version 5, 7, 11 or 12) or a historical capture batch
(version 9, 10 or 13) with each `--archive FILE`. Input archives together may
contain up to 16 original public hours. Set `END` to the exclusive UTC
minute boundary and `CUTOFF` to a historical Unix second at or after the
capture of every supplied archive.

```text
canary-miner market-hour --combine-public-hours --end-utc END --minutes 480 --as-of-utc CUTOFF --archive hour1.cmh --archive hour2.cmh ...
```

The command replays each original with its recorded timestamps and checks
its checksum, metadata record, original coverage and saved report. Each
archive must overlap the requested window. Identical close values for an
overlapping minute count once. Conflicting closes remove that minute from the
affected series. The report shows per-source coverage and conflict counts.

A historical batch must replay its complete original report, including the
recorded UTC cutoff and any provider stop. Only recorded minutes inside both
the batch's own requested window and the new window may contribute. For
example, a saved 61-minute capture contributes at most 61 minutes even when
its provider responses contained two full hours. Add independent captures to
fill gaps. Supply each contributing original public hour once.

A complete Pearl series supplies the exact USDT mean. USD also needs one
complete, aligned FX series. Coinbase is preferred. A Coinbase gap can use
Kraken only when complete, originally authorized Kraken hours cover the
whole requested window. The command excludes disputed Coinbase windows from
fallback selection. It multiplies PRL and FX closes minute by minute before
summing them. Exit code 0 means both means are available, including when
Kraken supplies complete FX coverage. For previews, code 3 means a mean is unavailable or
the input was refused. Partial previews can still show the complete Pearl mean.

Add `--save-review NAME.cmh` to save a complete result in a trusted private
local directory. Version 6 embeds the original archive bytes, fixed window,
review cutoff and calculated report. If any original is a version 7 or 12 historical
hour, the combined archive uses version 8. Independently acquired hours can have
different recorded selections.

Use `--save-sample NAME.cmh` to retain a complete or incomplete result as a
version 14 archive. It includes the same original bytes and records whether the
result is complete. If a gap or conflicting close leaves a required mean
unavailable, the command saves the sample, shows the missing mean and exits
with code 3.

When the inputs include a historical capture batch, either save option writes
version 15 and preserves each source archive in full. Keep the original batch
or single-hour files for future combinations. Version 15 is an offline replay
format.
An invalid original or cutoff prevents saving. Use one save option per command.
Reopening a valid sample normally exits with code 0 even if it records
incomplete coverage.

Reopen the saved result with
`market-hour --open-review FILE` to validate all original archives and
recalculate the result without separate copies. Existing single-hour
archives remain readable. The command performs no network requests and
reports historical candidates. Provider qualification, current freshness
and economic-mode admission have separate requirements.

### Choose a resolver for one public sample

A public sample can use one explicitly selected DNS server if the deployment's resolver returns a
non-public address for a provider. Enter one IPv4 or unscoped IPv6 address for ordinary DNS on
port 53. The `cloudflare-doh` preset uses Cloudflare's fixed DNS-over-HTTPS endpoint over
verified TLS. It sends the public provider's DNS name to Cloudflare. A resolver failure ends
the selected request. [Cloudflare DNS over HTTPS](https://developers.cloudflare.com/1.1.1.1/encryption/dns-over-https/)

```text
canary-miner market-tickers --allow-public-tickers --dns-server IP
canary-miner market-hour --allow-public-candles --dns-server cloudflare-doh --save-review capture.cmh
```

The flag applies only to the one-shot public invocation and requires the public consent flag. If
omitted, the helper uses its usual resolver configuration. Settings and the Dashboard launch
keep their own resolver policy. See the [Dashboard resolver settings](#choose-the-dashboard-market-resolver). A DNS answer must still resolve to an allowed
public destination, and HTTPS still verifies the provider name and certificate. The selected
resolver selector is visible to users with access to the command line. The encrypted preset
requires a public HTTPS worker with libcurl 8.16 or later. Candidate packages use the pinned
worker. [libcurl TLS version defaults](https://curl.se/libcurl/c/CURLOPT_SSLVERSION.html)

New one-shot ticker, trade, candle and subsidy archives store which DNS policy the invocation selected.
Replay identifies the system resolver, Cloudflare DoH or a custom resolver. The configured
custom address is omitted from the archive and the report. Combined candle reviews count the
selection in each original hour, and show how many older originals lack a record. A batch
sample retains one selection across all of its attempted hours. This is evidence of the
requested policy. Provider status and response validation are still recorded separately.

Ticker and trade archives with the selection use version 3. Individual candle archives use
version 11 for the implied end and version 12 for an explicitly selected or batched end.
Earlier archives still replay with their original output. Embedded hours with DNS selection
require an updated reader for combined and batch reviews. Opening a local file uses the
saved responses and sends no DNS or HTTPS requests.

### Show the next Pearl subsidy on the Dashboard

Open **Settings → Market and timing → Pearl block subsidy**, turn on **Request**,
and save through **Review**. In a build with public HTTPS enabled, add
`--allow-public-reward` to the next ordinary Dashboard launch. For example:

```text
canary-miner run --allow-public-reward
```

The request defaults off. Choose a refresh interval from 60 to 86,400 seconds
(default 300). Each cycle queries the Pearl Blockbook status, the indexed hash at
the reported height, and the closing status within a single 15-second budget.
The Dashboard shows the scheduled subsidy in PRL for the indicated next height,
with the closing observation and index update times in UTC. The amount excludes
transaction fees and is independent of the economic-mode setting.

A rejected sample replaces the amount with its reason. In the same panel,
**Maximum observation age** sets how long a successful closing observation can
supply the displayed subsidy. Choose 1 to 86,400 whole seconds. The default of
120 seconds can leave the amount unavailable between 300-second refreshes.
For example, an age of 360 seconds can keep a sample visible across a scheduled
refresh. A rejected sample or an index update older than 30 minutes can still
make it unavailable earlier. For the closing status request, the helper records
UTC and monotonic time when it validates the response. Either clock can expire
the sample. Delivery time counts toward its age, including fractions of a
second. Time spent waiting for the provider before that observation does not.

The optional `public_reward_max_observation_age_seconds` field in
`runtime-preferences.json` applies on the next authorized Dashboard launch.
Older settings use 120 seconds. Saving the default removes the field. Public
price observations have a separate maximum age in **Market refresh**.

A provider delay pauses further requests. If the closing response completes a
valid sample, its subsidy stays visible until expiry. Consecutive HTTP 429
responses without a Retry-After double the wait, up to one hour or the configured
interval if longer. HTTP 401, 403 and 451, a capped delay, or a provider stop
whose details expired with the request end automatic refresh for the session.

Ticker and hourly permissions can be added independently. The same Dashboard
DNS setting applies to the authorized feeds. Manual mode, an unreadable manual
source preference, `--no-market`, and a plain or redirected launch all withhold
the subsidy requests. Source and interval edits take effect on the next launch.

### Review the next Pearl mainnet subsidy

The live command queries the Pearl Research Labs Blockbook indexer in order. It reads `/api/status`,
asks `/api/v2/block-index/{height}` for the indexed hash at the reported height, then reads `/api/status`
again. The three requests share one 15-second sampling budget and one helper-ownership lifetime.
Use a build with public HTTPS enabled. The optional DNS server is scoped to this sample. The saved-file command opens
a user-selected raw status response with a declared UTC cutoff in Unix seconds. It starts no HTTPS helper.

```text
canary-miner market-reward --allow-public-reward [--dns-server IP]
canary-miner market-reward --file blockbook-status.json --as-of UTC_SECONDS
```

The command checks Pearl mainnet identity, eight-digit grain precision, synchronized index and backend
heights, and a valid index update time no more than 30 minutes before the observation or declared
cutoff. The provider exposes index update time as `lastBlockTime`, which records synchronization
activity. Live mode also requires both status responses to agree on height and backend tip hash, and
the indexed hash at that height to match. An advance, an observed same-height reorganization, or a
hash mismatch rejects the sample without retrying. The result records agreement among these three
responses from one provider. A later reorganization can still change the tip. The live checks use
each status response's whole observation second. The raw saved-file mode uses only the selected
status response and treats the supplied cutoff as an exact instant, rejecting even a fractional
second after it. [Pearl Blockbook contract](https://github.com/pearl-research-labs/blockbook/blob/master/openapi.yaml) · [Status time source](https://github.com/pearl-research-labs/blockbook/blob/master/api/worker.go#L2691-L2748)

For next height `h`, calculate the integer subsidy in grains by flooring
`S × H / ((h + H) × (h + H − 1))`. The supply cap `S` is 210,000,000,000,000,000 grains and
`H = floor(4 × 365 × 86400 / 194) = 650226`. Divide by 100,000,000 to display eight decimal places in
PRL. The report covers scheduled consensus subsidy. Transaction fees, pool payouts, each miner's credited earnings
and profit forecasts require their own data. [Pearl v1.5.8 subsidy implementation](https://github.com/pearl-research-labs/pearl/blob/3db05e0de0ca90c3a043abd927b968cf53bcd4c8/node/blockchain/validate.go) · [Pearl mainnet target interval](https://github.com/pearl-research-labs/pearl/blob/3db05e0de0ca90c3a043abd927b968cf53bcd4c8/node/chaincfg/params.go)

For live sampling or a raw status file, exit code 0 means a valid subsidy reference. Exit code 1 means a report write failed. Exit code 2 means invalid input flags, 3 means an unusable
source or review, and 130 means a cancelled sample or review. A public sample with unconfirmed helper
cleanup returns 3. A rejected response never supplies a subsidy or changes financial settings.

### Archive and replay the subsidy query

Run these commands from a trusted private local directory. The save name must be a new ASCII basename ending in `.cmr`.

```text
canary-miner market-reward --allow-public-reward --save-review capture.cmr
canary-miner market-reward --allow-public-reward --save-sample attempt.cmr
canary-miner market-reward --open-review capture.cmr
```

`--save-review` requires a verified three-request result. `--save-sample` can also keep a settled
attempt that failed transport or subsidy validation. The command prints the reason and returns
3 after saving a rejected attempt. It ends sampling at a transport failure or a rejected opening
tip. A chain advance, reorganization or hash disagreement after three successful requests leaves
all three responses available for offline review. Reports for rejected attempts contain no subsidy.
Cancellation, an invalid observation clock, or an unconfirmed helper exit leaves no sample.

Version 3 archives keep each attempted request in order, its original response or failure status,
the recorded times, its HTTP code and Retry-After when available, and the exact report. The archive
stores the selected DNS category. The resolver address does not appear in the DNS metadata or report.
The SHA-256 checksum detects local corruption. The original HTTPS request supplies the transport
evidence for response origin. Capture preserves existing archives and temporary siblings. If stdout
fails after publication, the command returns 1 and the archive remains available. After an uncertain
publication, inspect both files before retrying.

Replay works without public HTTPS support. It validates request order and times, repeats the subsidy
checks at the original observations, and verifies the recomputed report. Exit 0 confirms a valid
local archive, including a valid record of a rejected attempt. Version 1 status-only and version 2
three-request archives still reproduce their original reports. Capture and replay have no access
to account payouts or income settings.

### Native ownership during one-shot ticker and hour sampling

Each ticker or hour invocation gives both of its requests one native ownership lifetime. The request threads carry that original lifetime when they start. A helper fault in the same application invalidates the sample even if the fault is settled before the next request. The command withholds its report, including any earlier successful observation, and returns 3. An in-flight helper receives cancellation and retains its existing bounded cleanup behavior.

The CLI regression uses the real native process client with an installed synthetic worker. It checks stale caller scopes on Windows and Linux. On Linux it also changes the ownership epoch at the first or second request-thread creation. A valid sample launches both workers. A stale caller or first-request fault launches none, and a second-request fault launches only the first. These cases use no provider connection.
