# Browser

This project involves integrating jillclimb’s JavaScript into Ladybird, while also pursuing optimizations and enhancements.
Browser is an experimental Ladybird fork with [jillclimb](https://github.com/openai/jillclimb) in dedicated workers.
LibJS and its JIT continue to run page scripts, modules, shared workers and unmarked workers.
The official Ladybird downloads do not include these changes.

## Build

This checkout includes jillclimb under `ThirdParty/jillclimb`, based on upstream revision
`0ebfe1cd020ea3e119eb54b6032e7ad606cece77`. Follow the [Ladybird prerequisites](Documentation/BuildInstructionsLadybird.md)
and install mise or Bazel 9.3.3. The build uses the bundled Bazel Cargo export and links the interpreter into LibWeb.
Run these commands from the Ladybird root.

```sh
(cd ThirdParty/jillclimb && mise trust && mise install --locked)
export PATH="$HOME/.cargo/bin:$PATH"
python3 Meta/ladybird.py build ladybird
python3 Meta/ladybird.py run --no-build ladybird
```

On macOS, launch `Build/release/bin/Browser.app` in place because it links to the build tree.
The local build used Python 3.12 with a working `venv` module and the Rust version in `rust-toolchain.toml`.

## Import bookmarks

Open **Bookmarks** → **⋯** → **Import Bookmarks…**. Choose a Safari browsing-data ZIP containing bookmarks
or an HTML bookmarks export from Chrome, Brave, or Firefox. Browser previews the bookmark and folder
counts, then merges the confirmed selection into **Imported Bookmarks**. Links already in the same
folder are skipped. Safari's history, credentials and other archive entries stay out of the import.
[Safari export format](https://developer.apple.com/documentation/SafariServices/importing-data-exported-from-safari)

## Media downloads and WebShield

New profiles use WebShield, EasyList and EasyPrivacy offline from the first launch.
Existing profiles keep their saved choices. Enable individual lists in **Settings → Content blocking**
or pause blocking for one site from the address bar. Automatic filter updates are optional.

### Filter licenses

[EasyList](https://easylist.to/easylist/easylist.txt) · [EasyPrivacy](https://easylist.to/easylist/easyprivacy.txt)
© [The EasyList authors](https://easylist.to/pages/licence.html) · [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/)

The bundled copies (version `202612240004`) retain this license. Browser added attribution and trimmed trailing whitespace.

To load Reelport, quit Browser and start it from the repository with the command below.
Open the Reelport toolbar button on a video page. Direct saves appear in Browser’s **Downloads**.
Network detection starts off and requests site access when enabled. Generated HLS downloads use a 64 MiB buffer limit.

```sh
python3 Meta/ladybird.py run --no-build ladybird --load-extension "$PWD/ThirdParty/Reelport/extension"
```

[Reelport source](ThirdParty/Reelport) · [WebShield source](ThirdParty/WebShield) · [Browser roadmap](Documentation/BrowserRoadmap.md)

## Browser language

Choose **Settings → Startup and browsing → Browser language**. English, Japanese and Simplified Chinese are available.
Restart Browser to apply the change. **Website languages** controls the language preferences sent to sites.

The interface uses the English source strings as fallbacks. Update the shared [translation catalogs](Base/res/ladybird/locale)
for Qt labels and the built-in pages. Wrap new Qt labels in `tr()`, and use `browserText()` for messages rendered by internal
pages. Keep numeric placeholders and their values separate. To add a language, register its locale in
[InterfaceLocale.cpp](Libraries/LibWebCommon/Loader/InterfaceLocale.cpp), add its catalog to
[ResourceFiles.cmake](UI/cmake/ResourceFiles.cmake), and add the language’s own name to the browser-language selector.

## Dedicated worker

Save this as `compute.js`. The first bytes after an optional UTF-8 BOM must be exactly `"use jillclimb";`.
No leading whitespace or comments. Use a classic dedicated worker.

```js
"use jillclimb";
let sum = 0;
for (let i = 1; i <= 100; ++i) sum += i;
postMessage(sum);
```

```js
const worker = new Worker("compute.js");
worker.onmessage = ({ data }) => {
    console.log(data); // 5050
    worker.terminate();
};
worker.onerror = () => worker.terminate();
```

Each execution has a fresh realm. Only one-way `postMessage(value)` with a string, number, boolean, null
or undefined is supported. Use `JSON.stringify` for structured output. Messages are published after successful
execution and ready promise jobs. No incoming messages, DOM, timers, network, dynamic compilation or module loading.
A failed or exhausted turn reports an error without retrying in LibJS. The host uses jillclimb's bounded policy
(10 million fuel units, 64 MiB of metered memory), 1 MiB of UTF-8 input, 256 messages and 524,288 UTF-16 output
units in total. These are guest limits and exclude browser and allocator overhead.

## Verification

Run from `ladybird` after the initial build. For Cargo alone, first run
`mise exec -- bazel build -c opt --symlink_prefix=bazel-ladybird- //:cargo_workspace` in `ThirdParty/jillclimb`.

```sh
cargo test --locked --release -p libjillclimb
cargo check --locked -p libweb_bindings_rust
python3 Meta/ladybird.py run test-web -f Worker-jillclimb -f compiled-script-reuse
```

The compiled-script cache reuses the digest of changed source, skips main-thread hashing on length or
storage-width mismatch, and batches evictions in least-recently-used order within each priority group.
Measure end-to-end worker latency on macOS with the commands below. The benchmark checks both the engine
and the answer, alternates test order, discards the first sample, and reports the median over 11 runs.
These results include worker startup. They do not measure page loading or establish an overall speed ranking.

```sh
python3 Meta/ladybird.py build sign_ladybird_bundle
python3 Meta/measure-worker-engines.py Build/release/bin/Browser.app/Contents/MacOS/ladybird-driver
```

Local results on an Apple M4, macOS, headless, Release preset with LibJS JIT enabled.
Values are median times from worker creation to first reply.

| Additions |  LibJS | jillclimb before | jillclimb after |
| --------: | -----: | ---------------: | --------------: |
|         0 | 0.8 ms |           1.4 ms |          1.4 ms |
|    20,000 | 1.1 ms |          40.4 ms |         37.5 ms |

The before and after samples use the same machine. The change dispatches Number-only operations
without a heap access when the operands need no conversion. The 20,000-addition case took about 7% less time.
The interpreter continues to meter each instruction.

See the [roadmap and Speedometer instructions](Documentation/BrowserRoadmap.md).

## Upstream Ladybird

[Ladybird](https://ladybird.org) is a truly independent web browser, using a novel engine based on web standards.

> [!IMPORTANT]
> Ladybird is alpha software, so some websites won’t work, and it will crash sometimes.
> When that happens, tell us! You can report a broken site from inside the browser.
> After a crash, you can read the crash report and decide whether to send it.
> Our [privacy policy](https://ladybird.org/privacy/) has the details.

## Features

We aim to build a complete, usable browser for the modern web.

Ladybird uses a [multi-process architecture](Documentation/ProcessArchitecture.md) with a main UI process,
WebContent renderer processes, and helper processes for tasks such as networking, image decoding, compositing and media.

Documents from different sites run in separate renderer processes, each sandboxed from the rest of the system.
Image decoding and network connections are done out of process, separately for each site, to be more robust against
malicious content.

At the moment, many core library support components are inherited from SerenityOS:

- LibWeb: Web rendering engine
- LibJS: JavaScript engine
- LibWasm: WebAssembly implementation
- LibCrypto/LibTLS: Cryptography primitives and Transport Layer Security
- LibHTTP: HTTP/1.1 client
- LibGfx: 2D Graphics Library, Image Decoding and Rendering
- LibUnicode: Unicode and locale support
- LibMedia: Audio and video playback
- LibCore: Event loop, OS abstraction layer
- LibIPC: Inter-process communication

## How do I run this?

Download the alpha release for Linux or macOS from [ladybird.org](https://ladybird.org/download/).

To build it yourself, see the [build instructions](Documentation/BuildInstructionsLadybird.md).

Ladybird runs on Linux, macOS, Windows (with WSL2), and many other \*Nixes.

## How do I read the documentation?

Code-related documentation can be found in the [documentation](Documentation/) folder.

## Get in touch and participate!

Join [our Discord server](https://discord.gg/nvfjVJ4Svh) to participate in issue and development discussions.

Please read [Getting involved with Ladybird](Documentation/GettingStartedContributing.md) if you're new to Ladybird and want to help.

Before opening an issue, please see the [issue policy](CONTRIBUTING.md#issue-policy) and the [detailed issue-reporting guidelines](ISSUES.md).

The project participation guidelines can be found in [`CONTRIBUTING.md`](CONTRIBUTING.md).

## Licenses

| Project                    | License                                                         | Copyright                                                     |
| -------------------------- | --------------------------------------------------------------- | ------------------------------------------------------------- |
| Ladybird                   | [BSD 2-Clause (BSD-2-Clause)](LICENSE)                          | © 2018–present, the Ladybird developers                       |
| jillclimb                  | [Apache License 2.0 (Apache-2.0)](ThirdParty/jillclimb/LICENSE) | © 2026 OpenAI                                                 |
| RIP-Server paper placement | [MIT License](ThirdParty/rip-server/LICENSE)                    | © 2026 matsushiba corporation and the RIP-Server contributors |

### TLS key agreement

The RequestServer uses OpenSSL for hybrid TLS key agreement. [Apache-2.0 for OpenSSL 3.x](https://openssl-library.org/source/license/)

### Printing, PDF and SVG

The RIP-Server port is the sheet placement calculation in [`PrintSheetPlacement`](UI/Qt/PrintSheetPlacement.cpp). Its MIT notice is listed above.

| Component                       | Use                                                                 | License                                                                                                                                                                                                                            |
| ------------------------------- | ------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Skia                            | Page rasterization, including WebDriver PDF                         | [BSD-3-Clause](https://skia.googlesource.com/skia/+/refs/heads/main/LICENSE). The [Skia package](Meta/CMake/vcpkg/overlay-ports/skia/portfile.cmake) collects bundled component notices.                                           |
| HarfBuzz                        | Text shaping, including PDF margin boxes                            | [Old MIT, with component notices in COPYING](https://raw.githubusercontent.com/harfbuzz/harfbuzz/main/COPYING)                                                                                                                     |
| zlib                            | Print snapshot compression and PDF image streams                    | [zlib License](https://zlib.net/zlib_license.html)                                                                                                                                                                                 |
| Qt Base (Qt Core, Gui, Widgets) | Print preview, PDF via `QPdfWriter`, and SVG via `QXmlStreamWriter` | LGPL-3.0-only, GPL-2.0-only, GPL-3.0-only, or a Qt commercial license for the APIs used here. [Qt licensing](https://doc.qt.io/qt-6/licensing.html) · [Qt third-party notices](https://doc.qt.io/qt-6/licenses-used-in-qt.html)    |
| libpng                          | PNG encoding through Qt for the image embedded in exported SVG      | [PNG Reference Library License v2 (libpng-2.0)](https://raw.githubusercontent.com/pnggroup/libpng/libpng16/LICENSE)                                                                                                                |
| FreeType                        | Font rasterization when enabled                                     | [FreeType License (FTL) or GPL v2](https://freetype.org/license.html)                                                                                                                                                              |
| Fontconfig                      | System font selection when enabled                                  | [Fontconfig COPYING, including component notices](https://raw.githubusercontent.com/fontconfig/fontconfig/main/COPYING)                                                                                                            |
| ICU                             | Unicode processing and line breaking                                | [Unicode License v3 and component notices](https://github.com/unicode-org/icu/blob/main/icu4c/LICENSE)                                                                                                                             |
| ANGLE                           | GPU compositing backend on applicable builds                        | [BSD-3-Clause](https://chromium.googlesource.com/angle/angle/+/refs/heads/main/LICENSE)                                                                                                                                            |
| PDF.js                          | Built-in PDF viewer                                                 | [Apache-2.0](https://github.com/mozilla/pdf.js/blob/v6.5.438/LICENSE). The [PDF.js package](Meta/CMake/vcpkg/overlay-ports/pdfjs/portfile.cmake) includes WASM notices for OpenJPEG (BSD-2-Clause), qcms (MIT), and QuickJS (MIT). |

Dependencies vary by platform and build options. Additional third-party notices collected at build time appear in `LICENSES.txt` and `about:licenses`. See also the bundled jillclimb [NOTICE](ThirdParty/jillclimb/NOTICE) and [the build's notice generator](Meta/generate-licenses.py).
