# Independent strict donation transport

The user and donation lanes carry separate transport policies. The donation lane keeps the compiled F2Pool peer, account, worker, mainnet and donation scheduler. Its TLS route, if qualified for this build, requires a saved Strict TLS declaration for that exact donor host and port. The supervisor freezes the exact approved URL for worker restarts. A replacement worker must still find its matching strict donation declaration. A missing, changed or unrequested donation policy refuses startup before device setup. Each donation run selects the approved TLS endpoint, clears the user's plaintext fallback, and uses the existing native trust and hostname verification before sending protocol bytes.

**Production admission remains closed.** F2Pool publishes TCP port 5500 for Pearl and labels the SSL example on that port invalid. The production build leaves the qualified donation port unset. A saved declaration or private worker flag cannot supply this capability. Legacy donation with a TCP user session and strict user TLS with donation off retain their existing behavior. [F2Pool address table](https://f2pool.zendesk.com/hc/en-us/articles/360058887912-Mining-pools-info-payout-schemes-and-thresholds-at-f2pool) · [F2Pool Pearl tutorial](https://f2pool.zendesk.com/hc/zh-cn/articles/59248379419417-PRL-Pearl-%E6%8C%96%E7%9F%BF%E6%95%99%E7%A8%8B)

Tests supply an internal fixture approval to check policy admission and donation lane handoff. An unsuccessful donation window uses the existing retry and debt accounting, and user work resumes with the original user policy. A real secure donation endpoint requires affirmative Pearl-specific evidence, trust and authentication validation for the fixed account, and independent release acceptance.

## Check the saved donation TLS policy

Run `canary-miner pool-tls-check --config FILE --donation --json` from the same
working directory as the planned mining launch. This reads the config and its
saved pool preferences. A connection requires donation to be enabled, a qualified
donation peer in the build and a saved strict declaration for that exact peer.
The check runs the same transport policy resolution as ordinary startup. It
uses the installed worker to verify TLS with system trust and retires it before
reporting. Pool login and share submission have separate acceptance.

Exit 3 with `donation_disabled` means the selected config disables donation.
`donation_unqualified` means the build has no qualified donation TLS peer.
`strict_donation_required` means no strict donation route resolved, while
`policy` indicates a refusal during ordinary policy resolution. A build without
the TLS runtime reports `runtime_unavailable`. The JSON receipt omits peer and
config details. See [preflight result and exit codes](pool-tls-runtime.md#read-a-preflight-result-in-release-checks).

## Observe the donation connection

During an active window, the Dashboard, Details and `status` show a separate
**Donation pool transport** line. The Dashboard summary combines active
windows only when it has a fresh, coherent view of every expected worker.
Inactive workers do not contribute a connection. Different known active
connections show Mixed. Missing worker data or an unknown active connection
prevents an aggregate Verified TLS result.
The age of the combined donation observation also accounts for the oldest
worker-window evidence, measured from that worker request's start. An active
window also needs a current sample. Incomplete or expired samples can retain
earlier share totals without reporting an active window.

The observation comes from the donation run's actual transport callbacks,
independently of share counts. It expires after five seconds. A closed window,
invalid sampling or worker stop removes the current observation. Verified TLS
describes the transport's verified open. Pool authentication and accepted
shares have their own outcomes.

Local stats optionally carry `donation.transport` alongside the existing
`pool.transport`. The object uses the same closed state, error, port and
age fields. Older workers can report an active window without the object.
Their connection state is Unknown. These fields grant no donation routing,
fallback or trust permission.
