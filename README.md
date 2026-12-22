# Browser

Browser is an experimental Ladybird fork with [jillclimb](https://github.com/openai/jillclimb) in dedicated workers.
LibJS and its JIT continue to run page scripts, modules, shared workers and unmarked workers.
The official Ladybird downloads do not include these changes.

この試作版は、計算専用の Web Worker に jillclimb を組み込みます。
通常のページ、モジュール、共有 Worker、指定のない Worker は従来の LibJS と JIT で実行します。
公式配布版にはこの変更は含まれません。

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

See the bundled jillclimb [NOTICE](ThirdParty/jillclimb/NOTICE)
for third-party attributions. The browser's `about:licenses` includes the engine and runtime data notices.
