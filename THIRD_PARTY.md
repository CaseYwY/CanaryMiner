# Third-party notices

CanaryMiner is MIT-licensed (see `LICENSE`). It contains and was built with the third-party material below. Each
third-party component keeps its own licence, and that licence applies to that component only.

## 1. SOAT Miner (MIT License)

Portions derived from SOAT Miner, Copyright (c) 2026 Son of a Tech, used under the MIT License. The copyright and
permission notice is reproduced below as the licence requires (SHA-256 of `LICENSES/MIT-UPSTREAM.txt`:
`3d1501ecb1df3e6fbbd6330ef0cdaf7194747ce81fe4cbd4dd682bc0ebc73386`). The upstream author does not endorse, sponsor or support CanaryMiner.

```text
MIT License

Copyright (c) 2026 Son of a Tech

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## 2. Pearl Research Labs (ISC License)

CanaryMiner includes ports of, and is validated against, Pearl reference material. This is the root licence of the
`pearl-research-labs/pearl` repository as retained in `LICENSES/Pearl-821c811d.txt` (revision
`821c811d3e05979721f61434e804ec5f5473b4c0`; SHA-256 of the LF bytes `f88bcb5ffff7a414674de43c9d38508fa55a8065ab13ec112417a1833a9de126`). The list of sub-projects inside the
notice does not mean CanaryMiner includes those sub-projects, and the exact revision the historical port was taken
from is not recorded. Keep this paragraph with the text.

```text
ISC License

Copyright (c) 2025-2026 Pearl Research Labs
Copyright (c) 2015-2016 The Decred developers

Permission to use, copy, modify, and distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

---

This monorepo contains multiple sub-projects, each with its own LICENSE
file. See the LICENSE in each sub-directory for details:

  node/             ISC                (Pearl Research Labs)
  wallet/           ISC                (Pearl Research Labs)
  spv/              MIT                (Lightning Labs)
  dnsseeder/        Apache-2.0
  plonky2/          MIT OR Apache-2.0  (The Plonky2 Authors, Pearl Research Labs)
  xmss/external/    CC0-1.0
  miner/pearl-gemm/third_party/cutlass/  BSD-3-Clause (NVIDIA)
```

## 3. NVIDIA CUDA Toolkit 13.1.1 components

The native executables are built with, and statically link parts of, the CUDA 13.1 toolkit (nvcc 13.1.115, libnvvm,
CRT, cudart, CCCL, cuobjdump). The exact licence files of those components are preserved, unmodified, in
`LICENSES/NVIDIA-CUDA-13.1.1/` (cuda_cccl.txt, cuda_crt.txt, cuda_cudart.txt, cuda_cuobjdump.txt, cuda_nvcc.txt, libnvvm.txt, provenance.json); `provenance.json` records each official download URL, version and
hash. The NVIDIA redistribution terms for a shipped binary have not been assessed in Gate 1a.

## 4. BLAKE3

The host and device BLAKE3 implementations are in `src/algos/pearl-pow/job.h` and `blake3.cuh`. Their external
derivation is **UNVERIFIED**: the code carries only internal port and test-vector comments, and testing an
implementation against a library does not show it was copied from that library. No authorship or licence is assigned
here. (The Python `blake3` 1.0.8 wheel used by the validation provider ships its own licence file and is a separate
component.)

## 5. Not yet inventoried

| item | status |
|---|---|
| Python `blake3` and `typing_extensions` wheels (provider package) | licence files ship with the wheels; Gate 6 inventories the final package |
| Pearl verifier build (`pearl_mining`, Cargo dependency set) | rc.1 collected a conservative Cargo notice set; regenerate at Gate 6 |
| Nuitka compiler and runtime-library exception (if the controller stays Nuitka-compiled) | re-evaluate at Gate 6 |
| NVML / CUDA driver libraries | system libraries, not redistributed |

## 6. Optional system SQLite runtime (development history feature)

Local accepted-share history and the fixture-qualified credit core load the OS `winsqlite3.dll` on Windows or the distribution `libsqlite3.so.0` on Linux.
This change includes no SQLite implementation, header, library binary or source archive. SQLite's upstream public-domain
statement is at <https://www.sqlite.org/copyright.html>; Windows system components remain subject to their platform terms.
The required ABI floor is 3.31.0, not a patch/security baseline. Keep the selected system runtime serviced. Any future bundled
build requires its own exact artifact/provenance and licence inventory. See `docs/accepted-history.md` and `docs/credit-ledger.md` for separate scopes, limits and recovery.

## 7. Optional public JSON HTTPS development backend

The default-off `CANARY_ENABLE_PUBLIC_HTTPS` build uses external libcurl/c-ares and Schannel (Windows) or distribution
OpenSSL (Linux). No library binary, implementation source archive or CA bundle is included in this change. The notices
from development curl 8.23.0 `COPYING` and c-ares 1.34.9 `LICENSE.md` are retained verbatim in `LICENSES/curl-8.23.0.txt`
and `LICENSES/c-ares-1.34.9.txt`; exact download hashes and source-authentication limitations are in `docs/public-https.md`.
These do not substitute for the final package's exact dependency graph, OpenSSL/provider notices, CRT/OS terms,
security review and clean-machine qualification. No production binary for this feature is published.

The independent default-off `CANARY_ENABLE_POOL_TLS_OPENSSL` development target also uses separately supplied Linux
OpenSSL 3.5+ for native TLS record steps and in-memory synthetic tests. It includes no OpenSSL implementation, library,
provider module, private key, CA bundle or production runtime activation. Any eventual redistribution must inventory
the exact OpenSSL/provider artifacts and their notices separately; the API floor is not patch/security approval.
See `docs/pool-native-tls.md` for the unqualified Windows, revocation, whole-connection and deployment boundaries.

The separate disabled offline Windows private-trust inspector uses native Crypt32 under platform terms. Its explicit
synthetic public-DER generator imports separately installed Python `cryptography` only for development fixtures; no
package/implementation, private key, certificate bundle or OS-store enrollment is distributed or automatically installed.

Default-off native Schannel record steps use the serviced Windows SSPI/Secur32/Crypt32 facilities under platform terms.
Their explicit no-socket integration fixture uses a separate Python standard-library SSL/OpenSSL peer and separately
supplied `cryptography` generator; neither Python nor that peer's libraries are loaded by the miner. Test-only ephemeral
keys/material are generated into controlled process memory/private scratch, not distributed or installed as trust.

The separate default-off one-shot native TLS inspection helper uses the same OS/OpenSSL facilities and the existing
native local-task process boundary. Its optional loopback fixture uses Python only as an owned development TLS peer,
not a miner runtime dependency; no library, certificate/private key or trust-store change is bundled or installed.

## 8. Optional offline named-time development backend

`CANARY_ENABLE_NAMED_TZDB` is default-off. When enabled, the electricity/civil-time host core links separately supplied
HowardHinnant/date-tz with remote APIs/automatic downloads compiled out and explicitly loads a reviewed private IANA
text database. No implementation archive, library binary or timezone dataset is included. Development source v3.0.5
(whose CMake metadata still says 3.0.4), IANA 2026e and a pinned CLDR Windows mapping are identified with official
source locations, hashes and authentication/packaging limits in `docs/electricity-core.md`.

Per-file MIT author lists/terms for the selected date headers/source are retained in `LICENSES/date-3.0.5-notices.txt`;
any different build must inventory its own used files. IANA's development licence text is retained in
`LICENSES/IANA-tzdata-2026e.txt`. The selected CLDR root copyright/permission notice is retained in
`LICENSES/CLDR-7afa5cdb.txt`: the Windows mapping is data under Unicode-3.0; the notice separately restricts the LDML
publication, which is not copied here. Future packages must include all applicable exact dependency notices, OS/CRT
terms and reviewed data/update provenance. These development inputs have not passed independent release-signature
authentication or clean-machine production qualification. No production binary for this feature is published.

## 9. Optional maintained Unicode presentation backend

`CANARY_ENABLE_TERMINAL_ICU` defaults OFF. The independently linked development presentation library uses separately
supplied ICU4C 79.1+ for UAX #29 boundaries, Unicode character/emoji properties and UAX #9 levels/index maps.
No ICU implementation archive, library binary, corpus or data package is included or downloaded by this build.
The full upstream 79.1 `LICENSE`, including its third-party notices, is retained byte-exactly in
`LICENSES/ICU-79.1.txt` (SHA-256 `e09827667e0bb3c808b2a463548ba814a5e6249b67353234d70c8dfc2bcc417d`).
See `docs/terminal-text.md` for the exact development source/binary/corpus hashes, different Windows/Linux linkage,
signature-authentication limitations and unqualified data-loading/deployment/terminal/font/shaping boundaries.
The optional Simplified Chinese Settings build also uses a private static ICU4C 79.1 prefix. It includes the full
ICU license in the local install and sets an empty data directory before ICU initialization. The standard release
profile keeps this capability off. See [Language settings](docs/language-settings.md#simplified-chinese-preview).

The separate `canary_localized_format` development library uses the same explicitly selected ICU number/cardinal
facilities after the existing exact decimal display-rounding boundary. It includes no additional external binary,
dataset or runtime activation. The same notice/data-owner/servicing/redistribution qualification limits apply.
See `docs/localized-format.md`; no locale, asset precision, currency, tariff or timezone is inferred.
