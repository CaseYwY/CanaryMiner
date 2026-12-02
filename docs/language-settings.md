# Native independent language requests (P-13e)

M-I18N/M-CONFIG; R-I18N-001/002; T-I18N/T-CONFIG/T-UI/T-PRIVACY; D-103.

Press **S** in the dashboard or run `canary-miner settings` to edit language, format and layout requests. Both entries use
keyboard navigation and explicit review, save and discard. Default builds show the English editor. The optional native
preview adds Simplified Chinese to both Settings entries and the Dashboard's Main, Details and Log pages. It uses the
existing saved schema.

## Simplified Chinese preview

Build from source with a private static ICU4C 79.1 prefix. Use `-DICU_ROOT=/path/to/icu`,
`-DCANARY_ENABLE_TERMINAL_ICU=ON` and `-DCANARY_ENABLE_NATIVE_SETTINGS_LANGUAGE=ON`. With MSVC, also set
`-DCANARY_ICU_STATIC_MSVC=ON` and use a prefix built for the same toolchain. The prefix's official `LICENSE` accompanies
a native install. The preview sets an empty ICU data directory before initialization and uses the linked data.

In Language, select `zh-Hans`, text order `logical` and direction `auto` or `ltr`. Press **V** to review and
**Enter** to save, then restart the settings command or miner session. The Chinese navigation and editor require a UTF-8
terminal with enough rows and columns. Other language or layout requests and `--ascii-ui` use the English interface.
The Dashboard translates navigation, section titles, known states and hardware and share labels. In Settings, the Display,
Privacy, Details and Log groups include translated fields and before/after values in the review. A display save shows a
pending message while waiting for a writer receipt. If that save conflicts with a newer file, the narrow view marks it
unconfirmed and asks for a larger window before inspecting the conflict. A rejected or unadmitted request leaves the draft
open and reports that result separately. The numeric formatting requests remain separate.
Games uses the Chinese preview for the six defaults, validation, review and save status. Review shows the next
explicit start's defaults and the running session's frozen values. A long process name wraps for review.
Open Runtime from **Automatic mining → Host wait** or **Privacy → History collection** to edit the wait duration,
history collection and economic mode request. Review shows the saved and proposed defaults alongside settings frozen
for the current session. Command-line overrides include an explicit wait of `0 ms`. History files are retained when
collection is turned off. Economic mode defaults to Off, and startup checks whether the requested mode can run.
Scroll the review to the end before saving. The shared editor waits for the terminal to write the review and for the
preference worker to confirm the save.
**Market and timing → Public feed readiness** shows six data-source roles in Chinese. Tab and the arrow keys change the
feed. The view lists each provider and pair, the launch flags, HTTPS build capability and the `--no-market` override.
You can inspect the requirements with the feeds inactive. [Public feed readiness](market-reference-runtime.md#source-qualification-is-still-closed)
In **Market and timing → Manual/offline price references**, the Chinese editor shows the exact saved and proposed
decimals and UTC reference times. Press **N** on a reference-time field to stamp the current UTC instant explicitly.
Scroll to the end of Review and wait for the write confirmation after saving. During an eligible running session,
the confirmed manual reference replaces the previous display reference. Idle saves supply defaults for a later start.
`--no-market` suppresses the current display. Manual values are for display only.
In **Electricity → Session board energy / declared flat energy-only rate**, the Chinese editor covers the seventeen
session fields and **T** opens the existing saved tariff plan selector. Review shows exact signed or zero amounts,
UTC start and end, the selected plan key and the running session. **N** stamps the start field only. Scroll to the
end of Review before saving. A confirmed save supplies defaults for the next explicit launch. `--no-energy` takes
precedence in the current session.
Copy the exact `plan.key` from the saved declaration. The session uses the plan's currency and clock. If the plan
is missing or unsupported, the session cannot price the affected board energy.
Changes to a saved rate, identity, clock or effective dates require a new version key. The Chinese editor returns to
the version field with the proposal intact so you can supply it before submitting the save.
**Electricity → Combined tariff / declared whole-meter opening** has a Chinese editor in both Settings entries.
Review shows structured changes and the complete original and proposed declarations. Page Up and Page Down move among
delivered viewports. Resizing restarts the review. Use a fresh **Enter** or **F2** at the last screen and wait for the
save confirmation. Press **P** for the Chinese whole-meter comparison. It uses the saved declaration and displays the
exact inputs, UTC span, currency and cost difference. Page Up and Page Down show more rows if the result exceeds the viewport.
**Energy persistence / authorization** has a Chinese entry in both **Electricity** and **Privacy**. With energy runtime
enabled, the panel reviews the fourteen policy and retention fields. Enrollment, confirmation and acknowledgement of
an unknown result require explicit private reveal, full review, **Space** and **Enter**. The enrollment review shows
the selected devices captured when it opened. Saving stores the next session's policy. Energy runtime remains disabled
by default. [Authorization and recovery](energy-authorization.md#native-controls)
Pools / TLS includes the seven declaration fields, before/after rules for each user slot and the independent donation scope,
and the [explicit old-config migration](pool-tls-migration.md). Scroll through both addresses, ports and launch conditions
to the end of the migration review. Each screen must be written to the terminal before the next portion can be reached.
Save requires the matching end screen at the current terminal size. Endpoints show canonical bytes. The ASCII confirmation
phrases are case-sensitive. The editor rejects unsupported input and asks you to re-enter the field. The panel
distinguishes the running transport from saved declarations. The next explicit start checks whether it can apply those
declarations. Use arrows or Page Up / Page Down
to scroll the review by one display row. In the text editors, Q/D/L/S are input and Ctrl+C stops.
After a Game, Pool, Runtime, manual-reference, session electricity or tariff declaration file conflict, the preview asks for a larger window if the shared inspector cannot fit a private data
row. Other specialist settings, reference details and the miner's redacted log text retain their existing language.
The Chinese copy is machine-assisted and still needs human review.

Use **M**, **D** and **L** for Main, Details and Log. The localized Dashboard wraps by display cells. At narrow
widths, hardware and share counters appear in labeled groups. Use the arrows or Page Up and Page Down to scroll. **F**
resumes Log follow when follow is enabled in Settings. The renderer substitutes a visible `?` for unsafe control
characters and invalid UTF-8 in display values, and bounds oversized lines. The underlying worker output remains unchanged.

## Independent requests and storage

`language-preferences.json` has exactly nine schema-v1 members: schema version, language, formatting locale, digits, text order,
direction, ambiguous cells, emoji cells and grouping. Language accepts the sixteen [common catalog](localization-catalog.md)
IDs; formatting accepts the separate 31-entry [number format](localized-format.md) list. Digits are Latin or locale-default,
order ASCII/logical/visual, direction auto/LTR/RTL, and ambiguous/emoji widths independently one or two cells. Defaults request
`en`, format `en`, Latin, ASCII, auto direction, one ambiguous cell, two emoji cells and grouping on. No global/OS locale or
language-driven region detection is used. The lightweight metadata header is shared with the number core without linking ICU.

The strict native parser rejects missing/extra/duplicate members, malformed JSON, unsupported IDs/enums, wrong types,
non-unsigned-integer numeric tokens and input above 4096 bytes. [The schema](../config/language-preferences-v1.schema.json)
documents the semantic shape; JSON Schema alone does not enforce native duplicate/token/byte restrictions. Parse failure
preserves the old output. This is an independent private local preference target: it neither rewrites main config/UI/runtime
preferences nor carries wallets, accounts, worker/device identifiers, tariffs, currencies, timezones, assets or protocol fields.

Saving reuses the existing private bounded regular-file store, per-file lease, original-byte compare-and-swap and exclusive
temporary replacement. Load must succeed before Save; an external writer, invalid file/lock or unsupported future schema is
preserved rather than repaired/overwritten. POSIX permissions/symlink refusal are tested. Windows uses native wide paths and
reparse-point refusal; inherited Windows directory ACLs still require deployment qualification. Synchronous filesystem/save
latency, kernel/disk failure and physical power-loss durability remain release gates, not proven bounded by a small document.

## Native review, CLI precedence and effective state

Arrows/Tab move, Left/Right/Space/Enter cycle one field, V/F2 opens a complete review, Enter/F2 saves, Esc edits/returns and a
dirty leave requires explicit Discard or review. Q/Ctrl+C stops without implicitly saving. Narrow review scrolls to a final
marker and survives resize; the focused field stays visible. The review includes every before/after value and, when applicable,
the frozen current-parent request, plus translation-review/fallback/worker invariants. A failed Save keeps the draft and old
active requests. Success says **Saved requests only**, never “translation activated.” The parent’s current request is frozen:
even saving while workers run changes neither it nor their lifecycle. Reopening reads saved requests independently.

`--language ID` / `--language=ID`, `--format-locale ID` / its equals form, and the valueless `--ascii-ui` override only their own
requested fields. Repeated options, unsupported exact IDs, empty values or a value attached to `--ascii-ui` refuse without
echoing rejected text. They apply to the current launch and preserve the saved file. ASCII recovers the English Settings
interface. Help/version requests report the effective legacy presentation on stderr. Machine JSON and raw log/device
output follow their existing formats. Ordinary parent/idle settings read saved requests independently. An absent file uses
the defaults, and an invalid or unreadable file emits a generic preservation warning and starts with the English interface.

The common catalog supplies thirteen keys per pack. Non-English status stays **machine-assisted draft / not human reviewed**;
English source status is not independent certification. Saving a language is not full-domain coverage, maintained plural
sentences, date/time formatting, typed colored-span integration, terminal/font/bidi/shaping/accessibility qualification or
production deployment. Existing exact amounts, clocks, machine keys and upstream donation/protocol semantics remain unchanged.

## Validation scope

Own-code fixtures cross all sixteen languages/31 formats/two digit/three order choices, independent direction/width/grouping
policies, strict schema/parser failures, Unicode file paths, absent/corrupt/store/CAS/lock preservation, keyboard/root routing,
review/save/refusal/discard, focused short layouts and frozen current requests. Real host-stub CLI tests stop at an explicit
device sentinel (never real GPU setup), check bad-file fallback and no mutation/echo, and exercise help/ASCII/duplicate paths.
POSIX PTYs drive actual idle settings and the existing synthetic supervisor through save/discard/external conflict/resize,
SIGINT, frozen CLI requests and unchanged worker-start records. The initial CLI assertion conflated two correct fallback warning
forms; a minimal real-process probe distinguished them. The PTY now waits for a browse-only marker rather than a title shared
with the review page, preventing a stale frame from authorizing a second Esc.

The [execution ledger](architecture/execution-plan.md) records the original P-13e checks. The Chinese preview builds through
CMake on Windows and Linux. Its ConPTY and PTY tests cover the idle command, the Settings entry of an inert supervisor and
localized Dashboard navigation. These tests check follow, scrolling, opaque worker output and English recovery. The Pool
tests use fixture files and synthetic current transport. They exercise declaration review, confirmed saving and Hong Kong
Kryptex migration without connecting to a pool.
Further work covers the remaining native pages, plural and date/time messages, physical terminal fonts, accessibility,
translation review and release qualification.
