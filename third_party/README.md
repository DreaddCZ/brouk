# Third-party code

Every third-party library and binary distribution used by the build, with its
pinned version and licence. Adding one needs the user's approval (see
`CLAUDE.md`) and is called out in the pull request.

Everything here that ships in the app is also on its open-source licences
page (`brouk://credits`, spec 023), with its licence texts:
`scripts/credits.mjs` collects them at build time and fails the build when a
component has no licence text, or when this table lists one it does not know.
The page also lists the Rust standard library (compiled into the ad blocking
engine), every Rust crate linked into the app and the npm packages the pages
use at run time.

| Name | Version | Licence | How it is fetched | Why |
|---|---|---|---|---|
| Chromium Embedded Framework (CEF), minimal binary distribution | 158.0.7+g8900448+chromium-158.0.8127.108 | BSD-3-Clause (CEF); Chromium components under their own licences, listed in the distribution's `CREDITS.html` | `scripts/fetch_cef` (SHA-256 checked) into `third_party/cef/<platform>/` | The browser engine (spec 001) |
| yaml-cpp | 0.9.0 | MIT | CMake `FetchContent` in `cmake/BroukYaml.cmake` (SHA-256 checked) | Reading and writing the YAML settings files (spec 004); approved by the user 2026-10-22. It throws exceptions, so only `src/core/yaml_io.cc` uses it and catches them all |
| SQLite (amalgamation) | 3.55.0 | Public domain | CMake `FetchContent` in `cmake/BroukSqlite.cmake` (SHA-256 checked; the SHA3-256 matches the one published on sqlite.org) | The per-profile history databases (specs 013 and 003); approved by the user 2026-10-23. Used only by the core's history storage |
| adblock-rust (crate `adblock`) | 0.13.11 | MPL-2.0 | Cargo, pinned with every dependency by version and checksum in `src/adblock/Cargo.lock`; built by `cmake/BroukAdblock.cmake` | Brave's ad and tracker blocking engine (spec 007); approved by the user 2026-10-23. Used only through our C wrapper `src/adblock` (the only Rust code) and `src/core/adblock_engine.h`. Its dependencies (serde, regex, flatbuffers, psl, …) are MIT/Apache-2.0 crates listed in the lock file; `psl` (the public suffix list) is also used directly for the password manager's site matching (008) |
| libsodium | 1.0.23 | ISC | CMake `FetchContent` in `cmake/BroukSodium.cmake` (SHA-256 checked; the same file as the GitHub release `1.0.23-RELEASE`) | Encrypting saved passwords and autofill data, and the password-protected profile export (specs 008, 009); approved by the user 2026-10-24. Used only by `src/core/crypto.cc` |
| Brave adblock-resources | commit 70528df4d81c | MPL-2.0 | CMake `file(DOWNLOAD)` in `cmake/BroukAdblock.cmake` (SHA-256 checked) | The redirect and scriptlet resources of ad blocking (spec 007), bundled as the first copy; newer copies are downloaded with the filter lists |
| Sparkle | 2.11.0 | MIT | `scripts/fetch_sparkle` (SHA-256 checked, the same as GitHub's digest of the release asset) into `third_party/sparkle/` | The updater of release builds (spec 019); approved by the user 2026-10-26. `Sparkle.framework` is embedded thinned to the build's architecture and without its XPC services (Brouk is not sandboxed); `generate_keys` and `sign_update` are used by `scripts/release` |
| zxing-cpp | 3.2.2 | Apache-2.0 | CMake `FetchContent` in `cmake/BroukZxing.cmake` (SHA-256 checked), Windows only | Reading QR codes from the page for 2FA setup ("Read QR code from this page", spec 008) on Windows, which has no QR code reader for desktop apps (macOS uses Vision); approved by the user 2026-11-01. Readers only, QR codes only; used only by `src/platform/win/qr_reader.cc`, which catches its exceptions |
| GoogleTest | 1.18.0 | BSD-3-Clause | CMake `FetchContent` in `tests/CMakeLists.txt` (SHA-256 checked) | C++ unit tests (spec 001) |

Build tools (not linked into the app) are pinned in `scripts/install_tools`:
CMake 4.4.4, Ninja 1.13.2, Node.js 24.21.0 LTS, GitHub CLI 2.102.0,
clang-format and clang-tidy 22.1.8, Rust 1.98.0 (rustc and cargo, only for
the ad blocking engine; specs 007 and 001), and the security scanners of
`scripts/sast` (approved by the user 2026-10-28): Opengrep 1.30.2
(LGPL-2.1; a standalone scanner, never linked or shipped), gitleaks 8.30.1
(MIT), OSV-Scanner 2.7.0 (Apache-2.0), cargo-deny 0.20.2
(MIT/Apache-2.0) and zizmor 1.30.1 (MIT). The TypeScript compiler (`tsc`, chosen in
spec 001) is pinned in `web/package-lock.json` with its integrity hash:
TypeScript 6.0.3 (Apache-2.0), installed by `scripts/web`. The help page's
Markdown is converted at build time with markdown-it 15.2.0 (MIT, spec 016,
approved by the user 2026-10-23; nothing of it ships in the app), with its
dependencies argparse, entities, linkify-it, mdurl, punycode.js and uc.micro
(MIT/BSD-2-Clause/Python-2.0 for argparse), pinned in the same lockfile. The only package the
pages use at run time is the password strength estimate of the passwords page
(008, approved by the user 2026-10-24): `@zxcvbn-ts/core` 4.2.0,
`@zxcvbn-ts/language-common` 4.1.3 and `@zxcvbn-ts/language-en` 4.1.1 (MIT),
with their dependencies `@zxcvbn-ts/dictionary-compression` 3.0.1 and
`fastest-levenshtein` 1.0.16 (MIT), pinned in the same lockfile and copied
into the page by `scripts/vendor_modules.mjs`.
