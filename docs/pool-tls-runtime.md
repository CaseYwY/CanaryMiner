# Strict user-pool TLS runtime

P-12h; M-TLS; R-TLS-001/003/004; T-TLS/T-CONFIG/T-INTENT.

This document records the strict baseline. [P-12j](pool-tls-fallback.md) adds separately authorized same-host fallback for saved Prefer TLS; explicit SSL URLs and requests without effective fallback consent retain the strict behavior below.

This module connects the ordinary first-user-pool path to the retained TLS helper. It is available in a local build configured with `-DCANARY_ENABLE_POOL_TLS_RUNTIME=ON`. The option defaults off. Windows uses Schannel and system trust; Linux requires OpenSSL 3.5 or newer development libraries and a glibc 2.40-or-newer build/runtime for the existing atomic `pidfd_spawn` process owner. A build against older glibc cannot launch the duplex TLS helper; a successful CUDA-only build on such a system does not qualify TLS runtime support. Kernel pidfd support and the existing signal/ownership admission checks also remain required. Configuration downloads nothing. The miner and its fixed `canary_pool_tls_stream_worker` sibling must come from the same build, alongside the existing preference helper. [P-12i local installation](pool-tls-runtime-install.md) installs that sibling for enabled builds and verifies the host-only layout.

## Entry and scope

Use an explicit `--pool stratum+ssl://DNS:PORT` or the same URL in config-v1. The port must come from the chosen pool's documentation. [P-12k](pool-tls-presets.md) also provides the explicit `kryptex-tls` preset for the documented US Kryptex endpoint. Other secure ports or regions are not inferred. The existing network and target-semantics requirements still apply to a custom pool. Disable donation explicitly with `--no-donation` or `"donation": false`.

Alternatively, save **strict TLS** for the first slot in Settings → Pools and TLS. Its DNS host must match the configured first pool; the saved declaration supplies the TLS port. If both command/config and saved settings specify strict TLS, their endpoints must agree. A saved declaration cannot redirect credentials to another host. TLS URLs use ASCII DNS names, including explicitly supplied punycode. IP literals, userinfo, paths and malformed names are refused.

The parent freezes the selected TLS URL and disabled-donation choice for worker launches and retries. Later preference edits affect a new explicit parent session. A restarted child cannot drop TLS or change the frozen host. This module does not freeze every unrelated field of the existing main configuration file.

Only ordinary first-user-pool mining is supported. Research/evidence modes, secure requests for unused pool slots and donation TLS are refused before device setup. Saved Prefer TLS follows the additional consent and failure rules in P-12j; it never weakens an explicit SSL input. Legacy TCP remains an explicit compatibility path with its warning. The module neither changes the donation schedule nor applies user TLS permission to the developer's peer. A defensive fee-session check also refuses an unexpected TLS donation attempt.

## Check a pool before mining

A TLS-enabled build can check a documented endpoint through the installed TLS stream worker. To test the Kryptex Hong Kong TLS target, run:

```text
canary-miner pool-tls-check --pool stratum+ssl://prl-hk.kryptex.network:8048
canary-miner pool-tls-check --pool kryptex-hk-tls
```

The checker resolves strict aliases from the same table as `run`. It accepts
one alias or one explicit TLS URL. TCP aliases and URLs are refused before
the TLS worker starts. In builds without the runtime, a valid alias returns
the same unavailable result as a TLS URL.

An explicit `stratum+ssl://` URL must contain an ASCII DNS name and port. The check runs before loading mining configuration or starting GPU work. It uses system trust and the same DNS reference, SNI and certificate validation as a strict mining connection. It sends no Stratum messages and never attempts plaintext. The result describes that one completed handshake. A later mining run performs its own TLS handshake and pool login.

DNS, TCP and TLS setup share the ordinary ten-second budget, including the [bounded selection of a resolved address](pool-tls-check.md#native-connection-and-verification). The command retires its worker before reporting. Exit status 0 records verified TLS, 2 indicates invalid arguments, and 3 indicates an unavailable build or a connection failure. It prints a bounded failure category such as `dns`, `connect`, `verification` or `timeout`. Status 130 indicates cancellation with confirmed cleanup. Status 8 indicates that worker cleanup could not be confirmed.

If a connected address stalls during TLS, the worker can continue on another address from the same DNS lookup within that deadline. The alternate verifies the same DNS identity. A certificate or protocol failure ends the attempt.

### Check a saved TLS configuration

After [reviewing and saving a migration](pool-tls-migration.md), use a TLS-enabled installation:

```text
canary-miner pool-tls-check --config FILE
```

Use the same working directory as the planned mining launch so a relative `state_dir` selects the same preferences. The command reads the explicit config-v1 file and its saved pool declarations through the installed preferences worker. It uses the ordinary first-pool transport policy, including donation requirements and endpoint conflict checks. The configured first pool must use TLS without a plaintext fallback. The command accepts the file as its only input. Wallet and worker data are unnecessary for this check.

The check verifies the resolved TLS peer and closes the connection. It leaves the config and declarations intact. A subsequent mining session resolves its own configuration, opens a fresh connection and authenticates separately.

Append `--donation` after the config path to [check the separate saved donation policy](pool-donation-tls.md#check-the-saved-donation-tls-policy).

### Read a preflight result in release checks

Append `--json` after the other arguments. For example:

```text
canary-miner pool-tls-check --pool kryptex-hk-tls --json
```

The command writes one `canaryminer-pool-tls-check-v1` object to standard output. A verified connection produces
`{"schema":"canaryminer-pool-tls-check-v1","status":"verified","reason":"none"}`.
The exit code remains authoritative. A completed failure uses `failed` (exit 3) with a
bounded reason such as `runtime_unavailable`, `strict_tls_required`, `dns`, or
`verification`. A rejected endpoint uses `invalid` (exit 2). An interrupted
check uses `cancelled` (exit 130) after confirmed cleanup, or `cleanup_unconfirmed`
(exit 8) if helper retirement could not be confirmed. Argument syntax errors
report usage on standard error. Diagnostics may also appear on standard error.
If writing the JSON fails, the command reports an output error and returns exit 1
for a verified connection. Other exit codes retain their meanings.
The JSON omits endpoint names, local paths, configuration contents, and account data.

## Connection and failure behavior

The actual `runMiner` source construction owns a `PoolTlsRuntimeTransport` for the complete `PearlPoolSource` lifetime. Each open creates a fresh one-attempt process transport. The old helper is closed and settled first; the shared native admission epoch prevents replacement after unresolved ownership. Normal close permits a new TLS connection. Stop or loss of the original epoch permanently revokes this runtime owner. A caller from another scope cannot close or cancel the original owner's connection.

The helper performs DNS, connect and TLS processing. Authorization and proof bytes use the same verified connection. The ordinary runtime accepts system trust only. The TLS engines use TLS 1.2 or later, reference-name verification and SNI. Schannel uses automatic chain validation, revocation checks and explicit refusal of automatic client credentials. The Linux worker verifies stapled leaf certificate status and also checks supplied intermediate status on TLS 1.3 builds using OpenSSL 3.6 or newer. Linux online revocation and release qualification remain open. [Microsoft's credential flags](https://learn.microsoft.com/en-us/windows/win32/api/schannel/ns-schannel-sch_credentials) · [Linux certificate status](pool-native-tls.md#linux-certificate-status-in-the-handshake)

Connection setup has one ten-second budget. A stop signal is observed inside the process transport's open and record loops; it does not wait for the helper's native operation to finish naturally. Native OS termination/reaping limits remain those of the existing process owner, not a physical hard-deadline claim.

A reconnect performs fresh authorization. It does not replay an ambiguous submit. Attempted writes whose local reply was lost retain the canonical source's PossiblySent/Unknown evidence; they are not counted as accepted shares. Missing helpers, certificate/name errors, protocol errors and timeouts never select TCP.

## Validation and remaining acceptance

Final software validation on 2026-11-12:

| Configuration | Evidence and result |
| --- | --- |
| Windows, runtime off | Clean host build: 847 build steps succeeded. Full CTest run: 474/475 passed; the remaining test expected the old refusal wording. Its assertion was updated while retaining exit-code, no-device, privacy and file-preservation checks. `--rerun-failed` then passed 1/1. The full run includes the secret scan. |
| Windows, runtime on, private trust off | Clean focused build: 68 build steps succeeded, including the actual `run.cpp` artifact. Eight focused CTest groups passed: runtime owner, policy, actual inert CLI, existing process transport, check contract, Schannel stream, normal-trust rejection loopback and artifact isolation. A subsequent compatibility run passed release preferences, pool-security CLI and architecture contracts, 3/3. |
| Linux, runtime on, OpenSSL 3.5.5 | Seven focused CTest groups passed, including actual `runMiner` admission. The native stream and ordinary runtime rejection loopbacks passed 2/2; artifact isolation passed 1/1. The runtime-owner regression passed again after the final stop-latching correction. Existing config, CLI, privacy, pool-security and fee-session regressions passed 5/5. |

The policy suite covers 69 checks and the enabled actual inert CLI covers 43. The runtime owner covers 65 checks using real child-process IPC and synthetic protocol replies: repeat reconnect/reauthorization, partial transfers, failure before authorization, ambiguous submit without replay, missing helper, stop during open, permanent stop/epoch revocation, foreign-caller denial and rejected private trust. The independent normal-trust loopback confirms that an untrusted certificate receives no application authorization bytes. Encrypted positive fixture tests use a private test CA in the development helper; they do not qualify ordinary system-trust success.

Review corrected nested-scheme parsing, late research-environment admission, foreign callers affecting an existing owner, and a read-only stop observation that could otherwise be cleared before reconnect. Regression coverage accompanies those fixes. The broad Windows run also exposed a local MSVC/Ninja include-prefix encoding mismatch: header dependencies were missing and an old object requested the previous constructor signature. A build-local UTF-8 prefix correction was verified with `ninja -t deps`, then both Windows configurations were cleaned and rebuilt. The final runtime test object records the runtime, process and admission headers; earlier incremental Windows results are not used as final evidence.

Host-only reproduction starts with the normal tests profile. Set `CANARY_ENABLE_POOL_TLS_RUNTIME=ON` for the enabled directory; Linux additionally needs the OpenSSL development installation discoverable by CMake. The explicit localhost fixture options and scratch-directory contract are the same as [the retained TLS helper](pool-tls-stream.md). Do not run the trusted-private-CA Schannel fixture with private trust disabled.

```sh
cmake -S . -B build/tests-local -G Ninja -DCANARY_PROFILE=tests -DCANARY_ENABLE_POOL_TLS_RUNTIME=OFF
cmake --build build/tests-local
ctest --test-dir build/tests-local --output-on-failure
cmake -S . -B build/tests-tls -G Ninja -DCANARY_PROFILE=tests -DCANARY_ENABLE_POOL_TLS_RUNTIME=ON
cmake --build build/tests-tls
ctest --test-dir build/tests-tls --output-on-failure -R '^(pool_tls_runtime_transport|pool_tls_runtime_policy|pool_tls_runtime_cli|pool_tls_process_transport|pool_tls_check_contract|pearl_tls_stream|pool_tls_stream_artifacts)$'
```

Retained local logs are `build/windows-final-clean-build.log`, `build/windows-final-clean-ctest.log`, `build/windows-final-rerun-failed.log`, `build/windows-tls-final-clean-build.log`, `build/windows-tls-final-ctest.log`, `build/windows-tls-final-header-deps.log`, `build/windows-tls-final-compat-rerun.log`, `build/linux-tls-focused-ctest.log`, `build/linux-tls-loopback.log`, `build/linux-tls-runtime-final.log` and `build/linux-tls-artifacts.log`. They remain outside the public tree. The final Windows follow-up commands, after selecting the local CTest executable, were:

```sh
ctest --test-dir build/tests-local-windows --rerun-failed --output-on-failure
ctest --test-dir build/tests-tls-windows --output-on-failure -R '^(pool_security_cli|architecture_contract|release_preferences|aux_imports)$'
```

The second expression selected three tests; this build has no test named `aux_imports`. No zero-test invocation is counted as evidence.

No public pool authentication, real wallet, GPU mining, installed-program replacement or release publication is part of this module's software checks. The pinned CUDA 13.1 toolchain was unavailable for this run, so `tools/test_all.sh` and its production CUDA/SASS/pinned-verifier gates were not run. Public normal-trust positive acceptance, real pool/proof acceptance, secure donation tuples, consent-bound fallback and release/deployment qualification also remain open. The standard release builders explicitly keep this runtime off and reject an enabled TLS artifact until that separate qualification. P-12 remains partial.
