# Browser

This project involves integrating jillclimb’s JavaScript into Ladybird, while also pursuing optimizations and enhancements.
Browser is an experimental Ladybird fork with [jillclimb](https://github.com/openai/jillclimb) in dedicated workers.
LibJS and its JIT continue to run page scripts, modules, shared workers and unmarked workers.
The official Ladybird downloads do not include these changes.

LadybirdにjillclimbのJavascriptを統合し、最適化と拡張を進めていくプロジェクトです。
この試作版は、計算専用の Web Worker に jillclimb を組み込みます。
通常のページ、モジュール、共有 Worker、指定のない Worker は従来の LibJS と JIT で実行します。
公式配布版にはこの変更は含まれません。

这是一个将 jillclimb 的 JavaScript 集成到 Ladybird 中，并进行优化与扩展的项目。
此实验版将 jillclimb 集成到专用 Web Worker 中，用于独立计算。
普通网页、模块、共享 Worker 和未指定引擎的 Worker 继续使用 LibJS 及其 JIT。
官方发行版不包含这些改动。

## Build · ビルド · 构建

This checkout includes jillclimb under `ThirdParty/jillclimb`, based on upstream revision
`0ebfe1cd020ea3e119eb54b6032e7ad606cece77`. Follow the [Ladybird prerequisites](Documentation/BuildInstructionsLadybird.md)
and install mise or Bazel 9.3.3. The build uses the bundled Bazel Cargo export and links the interpreter into LibWeb.
Run these commands from the Ladybird root.

jillclimb のソースは `ThirdParty/jillclimb` に同梱しています。Ladybird の依存ツールと mise を準備してください。
jillclimb 源码包含在 `ThirdParty/jillclimb` 中。请先安装 Ladybird 的构建依赖和 mise。

```sh
(cd ThirdParty/jillclimb && mise trust && mise install --locked)
export PATH="$HOME/.cargo/bin:$PATH"
python3 Meta/ladybird.py build ladybird
python3 Meta/ladybird.py run --no-build ladybird
```

On macOS, launch `Build/release/bin/Browser.app` in place because it links to the build tree.
The local build used Python 3.12 with a working `venv` module and the Rust version in `rust-toolchain.toml`.

macOS の開発版はビルド先のライブラリを参照します。`Build/release/bin` に置いたまま起動してください。
macOS 开发版依赖构建目录中的库，请在 `Build/release/bin` 中直接启动。

## Import bookmarks · ブックマークの取り込み · 导入书签

Open **Bookmarks** → **⋯** → **Import Bookmarks…**. Choose a Safari browsing-data ZIP containing bookmarks
or an HTML bookmarks export from Chrome, Brave, or Firefox. Browser previews the bookmark and folder
counts, then merges the confirmed selection into **Imported Bookmarks**. Links already in the same
folder are skipped. Safari's history, credentials and other archive entries stay out of the import.
[Safari export format](https://developer.apple.com/documentation/SafariServices/importing-data-exported-from-safari)

ブックマーク管理画面の **⋯** → **ブックマークを読み込む…** で、Safari の ZIP または Chrome・Brave・Firefox の HTML を選び、件数を確認して取り込みます。

打开书签管理页，选择 **⋯** → **导入书签…**。选择 Safari 导出的 ZIP 或 Chrome、Brave、Firefox 导出的 HTML，确认数量后导入。

## Media downloads and WebShield · 動画保存と WebShield · 视频下载和 WebShield

New profiles use WebShield, EasyList and EasyPrivacy offline from the first launch.
Existing profiles keep their saved choices. Enable individual lists in **Settings → Content blocking**
or pause blocking for one site from the address bar. Automatic filter updates are optional.

新しいプロファイルでは、初回起動時から WebShield・EasyList・EasyPrivacy がオフラインでも有効です。
既存のプロファイルでは保存済みの設定を引き継ぎます。リストの切り替えは **設定 → コンテンツブロック**、
サイト別の一時停止はアドレスバーから行えます。リストの自動更新は任意です。

新建配置从首次启动起即可离线使用 WebShield、EasyList 和 EasyPrivacy。
现有配置保留已保存的选项。可在 **设置 → 内容拦截** 中切换各列表，或通过地址栏暂停某个网站的保护。
可按需开启列表自动更新。

### Filter licenses · フィルターのライセンス · 过滤列表许可

[EasyList](https://easylist.to/easylist/easylist.txt) · [EasyPrivacy](https://easylist.to/easylist/easyprivacy.txt)
© [The EasyList authors](https://easylist.to/pages/licence.html) · [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/)

The bundled copies (version `202612240004`) retain this license. Browser added attribution and trimmed trailing whitespace.
同梱版は上記のライセンスで配布し、出典の追記と行末の空白の削除を行いました。
内置副本依照上述许可分发，增加了来源说明并去除了行尾空白。

To load Reelport, quit Browser and start it from the repository with the command below.
Open the Reelport toolbar button on a video page. Direct saves appear in Browser’s **Downloads**.
Network detection starts off and requests site access when enabled. Generated HLS downloads use a 64 MiB buffer limit.

Reelport を使うには、Browser を終了してからリポジトリのルートで次のコマンドを実行します。
動画のあるページでツールバーの Reelport を開くと、動画を保存できます。直接保存の履歴は Browser の **ダウンロード** に表示されます。
通信検出をオンにすると、サイトへのアクセスを求めます。HLS の生成ファイルは 64 MiB まで保存できます。

要加载 Reelport，请退出 Browser，再从仓库根目录运行以下命令。
在含有视频的网页上打开工具栏中的 Reelport。直接保存的文件会出现在 Browser 的 **下载** 页面。
开启网络检测时会请求网站访问权限。生成的 HLS 文件最大为 64 MiB。

```sh
python3 Meta/ladybird.py run --no-build ladybird --load-extension "$PWD/ThirdParty/Reelport/extension"
```

[Reelport source](ThirdParty/Reelport) · [WebShield source](ThirdParty/WebShield) · [Browser roadmap](Documentation/BrowserRoadmap.md)

## Browser language · ブラウザの表示言語 · 浏览器界面语言

Choose **Settings → Startup and browsing → Browser language**. English, Japanese and Simplified Chinese are available.
Restart Browser to apply the change. **Website languages** controls the language preferences sent to sites.

**設定 → 起動とブラウジング → ブラウザの表示言語** から、英語・日本語・簡体字中国語を選べます。
切り替えは Browser の再起動後に適用されます。サイトに伝える優先言語は **ウェブサイトの優先言語** で設定できます。

在 **设置 → 启动和浏览 → 浏览器界面语言** 中选择英语、日语或简体中文。重启 Browser 后生效。
发送给网站的语言偏好可在 **网站首选语言** 中单独设置。

The interface uses the English source strings as fallbacks. Update the shared [translation catalogs](Base/res/ladybird/locale)
for Qt labels and the built-in pages. Wrap new Qt labels in `tr()`, and use `browserText()` for messages rendered by internal
pages. Keep numeric placeholders and their values separate. To add a language, register its locale in
[InterfaceLocale.cpp](Libraries/LibWebCommon/Loader/InterfaceLocale.cpp), add its catalog to
[ResourceFiles.cmake](UI/cmake/ResourceFiles.cmake), and add the language’s own name to the browser-language selector.

## Dedicated worker · 専用 Worker · 专用 Worker

Save this as `compute.js`. The first bytes after an optional UTF-8 BOM must be exactly `"use jillclimb";`.
No leading whitespace or comments. Use a classic dedicated worker.

`compute.js` の先頭に空白やコメントを入れず、次のように記述します。
将以下代码保存为 `compute.js`，指令前不要加空格或注释。

```js
"use jillclimb";
let sum = 0;
for (let i = 1; i <= 100; ++i)
    sum += i;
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

独立した使い切りの実行環境です。結果は文字列・数値・真偽値・null・undefined のみ送信できます。
受信、DOM、通信、タイマーは使えません。失敗時や上限超過時は結果を破棄し、エラーを通知します。

每次运行都使用独立的一次性环境。仅支持发送字符串、数字、布尔值、null 或 undefined。
不支持接收消息、DOM、网络或定时器。执行失败或超过限额时会丢弃结果并报告错误。

## Verification · 検証 · 验证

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

macOS では次の手順で Worker の起動から結果受信までの時間を比較できます。
在 macOS 上，可以用以下命令比较从启动 Worker 到收到结果的耗时。

```sh
python3 Meta/ladybird.py build sign_ladybird_bundle
python3 Meta/measure-worker-engines.py Build/release/bin/Browser.app/Contents/MacOS/ladybird-driver
```

Local results on an Apple M4, macOS, headless, Release preset with LibJS JIT enabled.
Values are median times from worker creation to first reply.

Apple M4 での実測値です。どちらも Worker の起動時間を含む中央値で、ページ全体の読み込み速度は測定していません。
以下为 Apple M4 上从创建 Worker 到收到首次回复的耗时中位数，未测量整页加载速度。

| Additions · 加算回数 · 加法次数 | LibJS | jillclimb before | jillclimb after |
| ---: | ---: | ---: | ---: |
| 0 | 0.8 ms | 1.4 ms | 1.4 ms |
| 20,000 | 1.1 ms | 40.4 ms | 37.5 ms |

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

## Licenses · ライセンス · 许可证

| Project | License | Copyright |
| --- | --- | --- |
| Ladybird | [BSD 2-Clause (BSD-2-Clause)](LICENSE) | © 2018–present, the Ladybird developers |
| jillclimb | [Apache License 2.0 (Apache-2.0)](ThirdParty/jillclimb/LICENSE) | © 2026 OpenAI |
| RIP-Server paper placement | [MIT License](ThirdParty/rip-server/LICENSE) | © 2026 matsushibadenki and the RIP-Server contributors |

### Printing, PDF and SVG · 印刷・PDF・SVG · 打印、PDF 和 SVG

The RIP-Server port is the sheet placement calculation in [`PrintSheetPlacement`](UI/Qt/PrintSheetPlacement.cpp). Its MIT notice is listed above.

RIP-Server から移植したのは、[`PrintSheetPlacement`](UI/Qt/PrintSheetPlacement.cpp) の用紙配置計算です。対応する MIT ライセンスは上の表に記載しています。

从 RIP-Server 移植的是 [`PrintSheetPlacement`](UI/Qt/PrintSheetPlacement.cpp) 中的纸张布局计算。对应的 MIT 许可证见上表。

| Component · コンポーネント · 组件 | Use · 用途 · 用途 | License · ライセンス · 许可证 |
| --- | --- | --- |
| Skia | Page rasterization, including WebDriver PDF · WebDriver の PDF を含むページの画像化 · 页面光栅化，包括 WebDriver 的 PDF | [BSD-3-Clause](https://skia.googlesource.com/skia/+/refs/heads/main/LICENSE). The [Skia package](Meta/CMake/vcpkg/overlay-ports/skia/portfile.cmake) collects bundled component notices. 同梱コンポーネントの通知はパッケージに収録。包中附有随附组件的许可声明。 |
| HarfBuzz | Text shaping, including PDF margin boxes · PDF のマージンボックスを含む文字組み · 字形塑形，包括 PDF 页边盒 | [Old MIT, with component notices in COPYING](https://raw.githubusercontent.com/harfbuzz/harfbuzz/main/COPYING) |
| zlib | Print snapshot compression and PDF image streams · 印刷スナップショットと PDF 内の画像の圧縮 · 压缩打印快照和 PDF 图像流 | [zlib License](https://zlib.net/zlib_license.html) |
| Qt Base (Qt Core, Gui, Widgets) | Print preview, PDF via `QPdfWriter`, and SVG via `QXmlStreamWriter` · 印刷プレビューと PDF・SVG 書き出し · 打印预览及 PDF、SVG 导出 | LGPL-3.0-only, GPL-2.0-only, GPL-3.0-only, or a Qt commercial license for the APIs used here. 使用 API のライセンス選択肢。所用 API 的许可证选项。 [Qt licensing](https://doc.qt.io/qt-6/licensing.html) · [Qt third-party notices](https://doc.qt.io/qt-6/licenses-used-in-qt.html) |
| libpng | PNG encoding through Qt for the image embedded in exported SVG · SVG に埋め込む画像の Qt 経由の PNG エンコード · 通过 Qt 编码嵌入 SVG 的 PNG 图像 | [PNG Reference Library License v2 (libpng-2.0)](https://raw.githubusercontent.com/pnggroup/libpng/libpng16/LICENSE) |
| FreeType | Font rasterization when enabled · 対応ビルドでのフォントの画像化 · 在启用的构建中进行字体光栅化 | [FreeType License (FTL) or GPL v2](https://freetype.org/license.html) |
| Fontconfig | System font selection when enabled · 対応ビルドでのシステムフォントの選択 · 在启用的构建中匹配系统字体 | [Fontconfig COPYING, including component notices](https://raw.githubusercontent.com/fontconfig/fontconfig/main/COPYING) |
| ICU | Unicode processing and line breaking · Unicode 処理と改行位置の判定 · Unicode 处理与断行 | [Unicode License v3 and component notices](https://github.com/unicode-org/icu/blob/main/icu4c/LICENSE) |
| ANGLE | GPU compositing backend on applicable builds · 対応ビルドでの GPU 合成バックエンド · 适用构建中的 GPU 合成后端 | [BSD-3-Clause](https://chromium.googlesource.com/angle/angle/+/refs/heads/main/LICENSE) |
| PDF.js | Built-in PDF viewer · 内蔵 PDF ビューアー · 内置 PDF 查看器 | [Apache-2.0](https://github.com/mozilla/pdf.js/blob/v6.5.438/LICENSE). The [PDF.js package](Meta/CMake/vcpkg/overlay-ports/pdfjs/portfile.cmake) includes WASM notices for OpenJPEG (BSD-2-Clause), qcms (MIT), and QuickJS (MIT). パッケージに各 WASM コンポーネントの通知を収録。包中附有各 WASM 组件的许可声明。 |

Dependencies vary by platform and build options. Additional third-party notices collected at build time appear in `LICENSES.txt` and `about:licenses`. See also the bundled jillclimb [NOTICE](ThirdParty/jillclimb/NOTICE) and [the build's notice generator](Meta/generate-licenses.py).

依存ライブラリはプラットフォームとビルド設定によって異なります。ビルド時に収集されるほかの第三者ライセンス通知は、`LICENSES.txt` と `about:licenses` で確認できます。[jillclimb の NOTICE](ThirdParty/jillclimb/NOTICE)と[通知生成スクリプト](Meta/generate-licenses.py)も参照してください。

依赖库因平台和构建选项而异。构建时收集的其他第三方许可声明可在 `LICENSES.txt` 和 `about:licenses` 中查看。另请参阅随附的 [jillclimb NOTICE](ThirdParty/jillclimb/NOTICE)和[许可声明生成脚本](Meta/generate-licenses.py)。
