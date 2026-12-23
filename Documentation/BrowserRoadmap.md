# Browser roadmap · ブラウザのロードマップ · 浏览器路线图

## Performance · 性能 · 性能

| Status | English | 日本語 | 简体中文 |
| --- | --- | --- | --- |
| 🟢 [Done] | Run opt-in dedicated workers in jillclimb. Keep page JavaScript on LibJS JIT. | 指定した専用 Worker で jillclimb を実行。ページの JavaScript は LibJS JIT で実行。 | 指定的专用 Worker 使用 jillclimb，网页 JavaScript 使用 LibJS JIT。 |
| 🟢 [Done] | Run Number arithmetic and comparisons directly even after the jillclimb heap is initialized. | jillclimb のヒープ初期化後も Number の演算と比較を直接実行。 | jillclimb 堆初始化后直接执行 Number 运算与比较。 |
| 🟢 [Done] | Establish a Speedometer 3.1 baseline across five macOS browsers. | macOS 上の5ブラウザで Speedometer 3.1 の基準値を測定。 | 测量五款 macOS 浏览器的 Speedometer 3.1 基准成绩。 |
| 🟢 [Done] | Profile Perf Dashboard and TodoMVC-Vue, reuse ICU word iterators, and remove the JIT's liveness seed sort. | 2スイートの実行をプロファイルし、ICU の単語境界イテレータを再利用。JIT の生存解析で開始点のソートを省略。 | 分析两个项目的运行，复用 ICU 单词边界迭代器，并省去 JIT 活跃性分析起点的排序。 |
| 🟢 [Done] | Skip pending IntersectionObserver deliveries when the callback’s document has become inactive. On macOS, the full Speedometer 3.1 run completed all 20 suites over 10 iterations. Inactive-document callback exceptions fell from 11 to 0. | コールバック先の文書が非アクティブになった場合、保留中の IntersectionObserver 通知の配信を取り消す。macOS の Speedometer 3.1 で全20スイートを10反復して完走し、該当する例外は11件から0件になった。 | 当回调所在文档已不再处于活动状态时，取消待处理的 IntersectionObserver 通知。在 macOS 上，Speedometer 3.1 的全部 20 个项目完成 10 次迭代，此类回调异常从 11 次降为 0 次。 |
| 🟢 [Done] | Measure jillclimb compilation, realm startup, and execution separately for arithmetic, objects, and promises. Verify the worker reply on every sample. | 数値演算、オブジェクト操作、Promise のコンパイル、実行環境の初期化、実行を個別に計測し、各回の Worker の返答を検証する。 | 分别测量算术、对象操作和 Promise 的编译、运行环境初始化与执行耗时，并核对每次测量的 Worker 返回值。 |

### jillclimb worker timing · Worker の処理時間 · Worker 各阶段耗时

Apple M4, macOS 27.3, optimized Rust build. Each workload ran 10 warmups followed by 101 measured samples. Realm startup includes installing `postMessage`. Execution includes draining the promise job queue.

Apple M4、macOS 27.3 の最適化ビルドで、各処理を10回予熱し、101回計測した。実行環境の初期化には `postMessage` の登録、実行には Promise のジョブキューの処理を含む。

在 Apple M4、macOS 27.3 上使用优化构建，每组预热 10 次，再测量 101 次。运行环境初始化包括注册 `postMessage`，执行阶段包括清空 Promise 作业队列。

| Workload · 処理 · 工作负载 | Compile · コンパイル · 编译 (µs) | Realm startup · 初期化 · 环境初始化 (µs) | Execution · 実行 · 执行 (µs) |
| --- | ---: | ---: | ---: |
| Arithmetic · 数値演算 · 算术 | 64.0 | 1,016.6 | 61,309.2 |
| Objects · オブジェクト操作 · 对象操作 | 46.5 | 887.4 | 2,548.7 |
| Promises · Promise · Promise | 29.8 | 874.8 | 540.3 |

The table reports medians for the worker engine. The harness also prints each phase’s minimum and maximum. 数値は Worker エンジン内の中央値で、計測ツールは最小値と最大値も出力する。表中为 Worker 引擎内部各阶段的中位数，测量程序还会输出最小值和最大值。 [Benchmark source](../Libraries/LibJillClimb/lib.rs)

```sh
cargo test --locked --release -p libjillclimb tests::measure_worker_phases -- --exact --ignored --nocapture
```

### Speedometer 3.1

Use the unmodified [Speedometer 3.1](https://github.com/WebKit/Speedometer/tree/release/3.1) release in a local folder.
The runner uses graphical WebDriver sessions on macOS with a fresh profile and the default suite set.
Install Selenium in a virtual environment and make compatible ChromeDriver and GeckoDriver installations available
through Selenium Manager or `PATH`. Safari needs **Allow Remote Automation** enabled for its own WebDriver session.

macOS の同一マシンで各ブラウザを順番に計測します。実機比較は既定の全スイートを10反復し、3回の計測の中央値を使います。
在同一台 macOS 设备上依次运行各浏览器。使用默认的所有项目，每次运行迭代 10 次，报告 3 次运行的中位数。

```sh
python3 -m venv Build/speedometer-venv
Build/speedometer-venv/bin/python -m pip install selenium
Build/speedometer-venv/bin/python Meta/measure-speedometer.py Build/Speedometer-release-3.1 --runs 3
```

The Worker timing harness exercises jillclimb. Speedometer measures the standard page, DOM and rendering paths in Ladybird.
Record browser versions, settings, viewport, suite count and failures alongside scores.

### Apple M4 baseline · Apple M4 の実測 · Apple M4 基准成绩

macOS 27.3, Apple M4, default rendering settings, three graphical runs per browser.
Each run completed 10 iterations of all 20 workloads using the same local Speedometer 3.1 release.
The benchmark's workload viewport was 800 × 600 in all sessions. The outer window was 1200 × 900.

5ブラウザとも全20スイートを10反復し、3回ずつ完走しました。括弧内は各回の最小値と最大値です。
五款浏览器均完成全部 20 个项目，每轮 10 次迭代，共运行 3 轮。括号内为分数的最小值和最大值。

| Browser | Version | Median score (range) |
| --- | --- | ---: |
| Chrome | 159.0.8154.108 | 50.93 (47.48–58.68) |
| Brave | 159.1.101.67 | 47.52 (41.27–51.30) |
| Safari | 27.3 | 39.82 (39.79–52.18) |
| Firefox | 163.0 | 35.68 (33.57–36.22) |
| Ladybird + jillclimb | 0.1.0 | 26.42 (26.39–33.92) |

The largest relative gap against Chrome was in Perf Dashboard (57.52 ms vs 24.93 ms, median of run means).
TodoMVC-Vue followed (29.64 ms vs 13.46 ms). Ladybird logged inactive-document callback exceptions during
the benchmark and returned complete results on all three runs. Raw iteration scores and workload means
are in `Build/speedometer-m4.jsonl` in the measured workspace.

### Targeted Browser comparison · Browser の変更前後 · Browser 优化前后

Both builds ran the same two suites from the unmodified local Speedometer 3.1 release on the Apple M4
with macOS 27.3, graphical WebDriver and a 1200 × 824 browser viewport at device pixel ratio 1.
Each sample is a suite mean over 30 iterations. The table gives the median and range over five fresh sessions per build.

同じ2スイートを各30反復、変更前後それぞれ5回測定しました。表示値は各セッションの平均値の中央値と範囲です。
针对同样的两个项目，每轮迭代 30 次，优化前后各运行 5 轮。表中为各轮平均耗时的中位数和范围。

| Speedometer 3.1 suite | Before, ms | After, ms | Change in median |
| --- | ---: | ---: | ---: |
| Perf Dashboard | 47.29 (46.84–47.43) | 44.90 (44.57–45.44) | 5.0% shorter |
| TodoMVC-Vue | 23.11 (22.71–24.55) | 22.97 (22.66–23.10) | 0.6% shorter |

Perf Dashboard sampled in ICU word-break iterator setup during title casing. The engine now
keeps the iterator for the most recently used locale on each thread. TodoMVC-Vue sampled in JIT
register allocation, with liveness analysis the most frequent named JIT leaf. Grouping the walk
seeds by value removes its global sort. The TodoMVC-Vue ranges overlap, so measure it again before
treating the median change as a repeatable improvement. The JS engine for Speedometer page code was LibJS.

```sh
Build/speedometer-venv/bin/python Meta/measure-speedometer.py Build/Speedometer-release-3.1 \
    --browsers ladybird --suites Perf-Dashboard TodoMVC-Vue --iterations 30 --runs 5
```

Before and after timing records are in `Build/speedometer-targeted-before.jsonl` and
`Build/speedometer-targeted-after.jsonl`. CPU samples were taken in separate single-suite runs.

## Import browser data on macOS · macOS 版のデータ移行 · macOS 浏览器数据迁移

| Status | Source | First release | Follow-up |
| --- | --- | --- | --- |
| 🟢 [Done] | Chrome, Brave, Firefox | Import HTML bookmarks into Browser, preserving folder hierarchy and order. | Use the export from [Chrome](https://support.google.com/chrome/answer/96816?hl=en), [Brave](https://support.brave.app/hc/en-us/articles/360019782291-How-do-I-import-or-export-browsing-data) or [Firefox](https://support.mozilla.org/en-US/kb/export-firefox-bookmarks-to-backup-or-transfer). |
| 🟢 [Done] | Safari | Import bookmarks from a user-selected Safari export ZIP. | Add history from the same export after verifying the format with test profiles. [Safari export guide](https://support.apple.com/guide/safari/export-browsing-data-ibrwebf10132/mac) |
| 🔴 [Later] | Chrome and Brave | Select a Chromium profile and import its bookmarks. | Import visit URLs, titles and timestamps from a read-only history snapshot. |
| 🔴 [Later] | Firefox | Select a Firefox profile and import Places bookmark folders. | Import visit timestamps from the selected profile. |
| ⭕️ [Pending] | All four browsers | Personal profile and macOS permission checks on supported system versions. | Validate with dedicated test profiles before release. |

**English** · **Import Bookmarks…** is available in the Bookmarks menu on the library page. It previews counts and merges confirmed entries into Imported Bookmarks. Follow-up work includes first-run setup and history import. Passwords, cookies, sessions, payment data and autofill are outside this phase.

**日本語** · ブックマーク管理画面の「ブックマークを読み込む…」で、件数を確認して保存できます。フォルダ構造と文字を保持し、同じ取り込み先フォルダ内の重複を省きます。初回セットアップからの導線と閲覧履歴の移行は今後の作業です。

**简体中文** · 在书签管理页选择“导入书签…”，确认条目数后保存。保留文件夹及 Unicode 标题，并跳过同一导入文件夹中的重复书签。首次设置入口和浏览历史迁移留待后续实现。

## Downloads and protection · ダウンロードと保護 · 下载和保护

| Status | English | 日本語 | 简体中文 |
| --- | --- | --- | --- |
| 🟢 [Done] | Load Reelport from the toolbar to detect and save videos through Browser’s download manager. | Reelport で動画を検出し、Browser のダウンロード管理で保存。 | 从工具栏使用 Reelport 检测视频，并通过 Browser 下载管理保存。 |
| 🟢 [Done] | Ship the WebShield standard list for offline ad and tracker blocking. | WebShield の標準リストを同梱し、オフラインでも広告とトラッカーを遮断。 | 内置 WebShield 标准列表，离线也可拦截广告和跟踪器。 |
| 🔴 [Later] | Stream generated HLS files to disk and support tab recording. | HLS のディスクへのストリーミング保存とタブ録画に対応。 | 支持将 HLS 流式写入磁盘和录制标签页。 |
| 🔴 [Later] | Port WebShield’s site-specific repair tools and filter update UI. | WebShield のサイト別の修復ツールとフィルター更新画面を移植。 | 移植 WebShield 的网站修复工具和筛选列表更新界面。 |

## Built-in security and privacy · ブラウザー本体のセキュリティとプライバシー · 浏览器内置安全与隐私

**English** · Use Brave Desktop’s default protections and Chromium’s site isolation design as references. Start on macOS and compare each defense under the same conditions. The target covers hostile web pages and downloads, phishing, cross-site tracking, and limiting the privileges of a renderer even if it is compromised. [Brave Shields](https://brave.com/shields/) · [Brave’s privacy policy](https://brave.com/privacy/browser/) · [Chromium site isolation](https://www.chromium.org/developers/design-documents/site-isolation/)

**日本語** · Brave デスクトップ版の標準保護と Chromium のサイト分離設計を参照し、まず macOS で保護項目ごとに同じ条件で比較する。悪意あるページやダウンロード、フィッシング、サイト横断追跡に備え、レンダラーが侵害された場合も権限をそのプロセスに閉じ込める。 [Brave Shields](https://brave.com/shields/) · [Brave のプライバシーポリシー](https://brave.com/privacy/browser/) · [Chromium のサイト分離](https://www.chromium.org/developers/design-documents/site-isolation/)

**简体中文** · 以 Brave 桌面版的默认保护和 Chromium 的站点隔离设计为参考，优先在 macOS 上逐项对照验证。目标涵盖恶意网页和下载、网络钓鱼、跨站跟踪，并在渲染进程被攻陷时限制其权限。 [Brave Shields](https://brave.com/shields/) · [Brave 隐私政策](https://brave.com/privacy/browser/) · [Chromium 站点隔离](https://www.chromium.org/developers/design-documents/site-isolation/)

### Trust boundaries · 信頼境界 · 信任边界

**English** · The browser’s Hub derives the profile, top-level site, and document origin from its own navigation state. It binds that context to the request, storage access, or permission grant. RequestServer enforces transport policy and rechecks redirected destinations before sending data. Renderers, extensions, and content-processing helpers run within their assigned permissions. Browser-controlled warnings identify the destination or initiating origin. An extension or a filter exception cannot grant permission to cross these boundaries.

**日本語** · Hub は自身が管理するナビゲーション状態からプロファイル、最上位サイト、文書のオリジンを確定し、通信・保存領域・権限の判断に使う。RequestServer は送信前に通信ポリシーを適用し、転送先も再判定する。レンダラー、拡張機能、コンテンツ処理用の補助プロセスは割り当てられた権限内で動作する。警告には接続先や要求元のオリジンを表示し、拡張機能やフィルターの例外から保護境界を越える許可は付与できない設計とする。

**简体中文** · 浏览器的 Hub 根据自身管理的导航状态确定用户配置、顶层站点和文档来源，并将该上下文用于网络请求、存储访问和权限授予。RequestServer 在发送数据前执行传输策略，并重新检查重定向目标。渲染进程、扩展和内容处理辅助进程仅使用分配给它们的权限。浏览器控制的警告明确显示目标或请求来源，扩展和过滤规则例外均无法越过这些边界授予权限。

**English** · Apply the core policy with or without WebShield enabled. Allow temporary, site-specific exceptions for compatibility-sensitive features. Keep sandboxing, HSTS, certificate verification, and update signatures mandatory. Favor temporary partitioned storage to preserve embedded sign-in. Measure compatibility against blocking third-party storage outright.

**日本語** · WebShield の有効・無効にかかわらず本体の保護を適用する。互換性のための例外はサイト単位かつ一時的に許可し、サンドボックス、HSTS、証明書検証、更新署名の検証は必須とする。埋め込みログインを維持できるよう一時的な分離ストレージを採用し、第三者ストレージを全面遮断する場合との互換性を比較する。

**简体中文** · 核心策略始终生效，无论 WebShield 是否启用。兼容性例外按站点临时授予，沙盒、HSTS、证书验证和更新签名验证始终强制执行。优先采用临时分区存储以维持嵌入式登录，并与完全阻止第三方存储的方案比较兼容性。

**English** · Verify the IPC boundary and signed update path first. Build HTTPS-first navigation and threat checks on that boundary while auditing storage and network state.

**日本語** · 最初に IPC の権限境界と署名付き更新の経路を検証する。その上で HTTPS 優先と脅威照合を実装し、並行して保存領域とネットワーク状態の共有範囲を点検する。

**简体中文** · 优先验证 IPC 权限边界与签名更新流程。在此基础上实现 HTTPS 优先和威胁检查，同时审查存储和网络状态的共享范围。

| Status | English | 日本語 | 简体中文 |
| --- | --- | --- | --- |
| 🟢 [Done] | The current tree has WebShield filtering, renderer and helper sandbox policies, and site isolation with per-origin process placement by default. | 現行コードには WebShield の遮断、レンダラーと補助プロセスのサンドボックス設定、既定でオリジン単位にプロセスを配置するサイト分離がある。 | 当前代码已实现 WebShield 拦截、渲染进程和辅助进程的沙盒策略，以及默认按来源分配进程的站点隔离。 |
| 🟢 [Done] | HSTS and its preload lookup, partition keys for the HTTP disk cache, one-time permission decisions, and macOS download quarantine are implemented. | HSTS と事前登録リストの照合、HTTP ディスクキャッシュの分離キー、一時的な権限許可、macOS のダウンロード隔離属性が実装済み。 | 已实现 HSTS 及其预加载列表查询、HTTP 磁盘缓存分区键、一次性权限决定和 macOS 下载隔离标记。 |
| 🟠 [Next] | **Process and IPC isolation.** Keep site isolation on in release defaults. Validate document ownership and origin in the Hub on access to storage, credentials, devices, clipboard, and files. Give each helper only the handles and routes it needs. Cover workers, iframes, process reuse, and restoration. | **プロセスと IPC の分離。** 配布版の既定でサイト分離を有効にする。Hub が文書の所属とオリジンを確認してから、保存領域、認証情報、デバイス、クリップボード、ファイルへのアクセスを許可する。補助プロセスには必要なハンドルと通信経路だけを渡し、Worker・iframe・プロセス再利用・復元も検証する。 | **进程与 IPC 隔离。** 发布版默认启用站点隔离。Hub 确认文档归属及来源后，才允许访问存储、凭据、设备、剪贴板或文件。辅助进程仅获得必需的句柄和通信通道，并覆盖 Worker、iframe、进程复用和恢复场景。 |
| 🟠 [Next] | **HTTPS-first navigation.** Attempt HTTPS before a public-site navigation can use plaintext. Keep HSTS mandatory and never retry certificate failures over HTTP. Require confirmation before fallback, withhold credentials and form data on fallback, and offer HTTPS-only mode. Apply the policy to redirects and downloads too. | **HTTPS 優先の接続。** 公開サイトへの平文通信に先立ち HTTPS を試す。HSTS を強制し、証明書エラー時の HTTP への自動切り替えを禁止する。HTTP への切り替えは確認を求め、切り替え時に認証情報やフォームデータを送信しない。HTTPS 専用モードを用意し、転送とダウンロードにも通信ポリシーを適用する。 | **优先使用 HTTPS。** 访问公共站点时，先尝试 HTTPS 再考虑明文通信。强制执行 HSTS，证书验证失败时禁止自动回退到 HTTP。回退前须征求确认，回退时不发送凭据或表单数据。提供仅 HTTPS 模式，并将传输策略应用于重定向和下载。 |
| 🟠 [Next] | **State partitioning.** Isolate third-party state by profile, browsing session, and top-level site. Keep the usual origin boundaries for DOM storage, IndexedDB, and service workers, and domain and path rules for cookies within each partition. Make third-party storage temporary by default. Audit DNS, connection pools, and HTTP authentication for shared state. Use scoped, revocable storage grants for sign-in flows. | **ブラウザー状態の分離。** 第三者の状態をプロファイル・閲覧セッション・最上位サイトで分離する。各分離領域でも、DOM ストレージ、IndexedDB、Service Worker のオリジン境界と、Cookie のドメイン・パス規則を維持する。第三者の保存領域は既定で一時的にし、DNS・接続プール・HTTP 認証の共有状態を点検する。ログインには対象を限定し、取り消せるストレージ許可を使う。 | **浏览器状态分区。** 按用户配置、浏览会话和顶层站点隔离第三方状态。各分区内保留 DOM 存储、IndexedDB 和 Service Worker 的来源边界，以及 Cookie 的域名和路径规则。第三方存储默认采用临时存储，检查 DNS、连接池和 HTTP 身份验证的共享状态。登录流程使用范围受限、可撤销的存储访问授权。 |
| 🟠 [Next] | **Phishing and download protection.** Check top-level destinations and redirect chains against local threat data. Require any remote lookup to minimize disclosed data, with no full URLs or file contents sent by default. Keep risky files quarantined through completion, resume, and launch confirmation. Show when threat data is stale. | **フィッシングとダウンロードの保護。** 最上位の接続先と転送先を端末内の脅威データと照合する。外部照会が必要な場合は送るデータを最小限にし、完全な URL やファイルの内容は既定で送信しない。危険性のあるファイルの隔離を、保存完了・再開・起動確認の各段階で維持する。脅威データが古い場合は状態を表示する。 | **钓鱼与下载防护。** 使用本机威胁数据检查顶层访问目标及重定向链。确需远程查询时最小化披露范围，默认不发送完整网址或文件内容。在下载完成、续传和启动确认各阶段维持高风险文件的隔离，并显示威胁数据已过期的状态。 |
| 🟠 [Next] | **Updates and release integrity.** Verify signed app and component updates before activation. Reject unauthorized downgrades and keep the last verified filter set if a component update fails. Track upstream fixes and exercise a macOS emergency release with the existing Sparkle integration. | **更新と配布の完全性。** アプリ本体とコンポーネントの署名を適用前に検証する。未承認のダウングレードを拒否し、リストの更新に失敗した場合は直近の検証済み版を維持する。上流の修正を追跡し、既存の Sparkle 連携で macOS の緊急配布を訓練する。 | **更新与发布完整性。** 激活前验证应用与组件更新的签名。拒绝未经授权的降级，过滤列表更新失败时保留上一份已验证的版本。跟踪上游修复，并使用现有 Sparkle 集成演练 macOS 紧急发布。 |
| 🔴 [Later] | **Fingerprinting and bounce tracking.** Reduce identifiable signals in Canvas, audio, WebGL, fonts, and device APIs. Keep any site-specific protections consistent across a document and its workers. Evaluate temporary state for known tracking redirects and scoped parameter filtering with sign-in and payments tests. | **フィンガープリントとリダイレクト追跡。** Canvas・音声・WebGL・フォント・デバイス API から得られる識別情報を減らす。サイト単位の保護は文書と Worker で一貫させる。既知の追跡用転送への一時保存領域と、対象を限定したパラメーター除去をログイン・決済で検証する。 | **指纹识别与跳转跟踪。** 减少 Canvas、音频、WebGL、字体和设备 API 暴露的可识别信息。站点级防护在文档和 Worker 间保持一致。结合登录和支付测试，评估对已知跟踪跳转使用临时存储及限定范围的参数清理。 |
| 🔴 [Later] | **Permission and extension boundaries.** Extend revocable grants to sensitive device and local-network access. Separate public-web permissions from extension permissions, require confirmation for increases in extension privileges, and keep developer exceptions separate from release defaults. | **権限と拡張機能の境界。** 機密性の高いデバイスとローカルネットワークへのアクセスに、取り消せる許可を適用する。公開サイトと拡張機能の権限を分け、拡張機能の権限が増える更新では確認を求める。開発用の例外は配布版の既定設定に含めない。 | **权限与扩展边界。** 将可撤销授权扩展至敏感设备和本地网络访问。分别管理公开网站与扩展的权限，扩展升级扩大权限时要求确认。开发例外独立于发布版默认设置。 |
| ⭕️ [Pending] | Verify production signing and update delivery, managed-device behavior, and equivalent isolation on Linux and Windows on representative systems. | 本番署名と更新配信、管理対象端末での挙動、Linux・Windows での保護境界を対象環境で検証する。 | 在具有代表性的环境中验证正式签名与更新交付、受管理设备上的行为，以及 Linux 和 Windows 上相应的隔离边界。 |

### Release criteria · リリース判定 · 发布标准

**English** · Extend the existing sandbox, HSTS, permissions, download, and WebDriver tests with local fixtures. Require successful cross-site navigation and rejection of cross-site data access, separation between ordinary and private profiles, no automatic downgrade after certificate failure, quarantine across resume, and rejection of invalid or outdated updates. Verify these checks with WebShield enabled and disabled. Compare Brave and Browser on the same macOS device with default settings and fresh profiles. Record build versions, results per defense, sign-in, payments, video playback, intranet compatibility, navigation latency, and renderer memory.

**日本語** · 既存のサンドボックス・HSTS・権限・ダウンロード・WebDriver テストをローカルの試験データで拡張する。サイト間の正常な遷移とデータ参照の拒否、通常・プライベート間の分離、証明書エラー時の自動ダウングレードの禁止、ダウンロード再開時の隔離維持、無効または古い更新の拒否を、WebShield の有効時と無効時の両方で確認する。同一の macOS 端末で、Brave と Browser のバージョンを記録し、既定設定と新規プロファイルで比較する。保護項目別の結果に加え、ログイン・決済・動画・イントラネットの互換性、遷移時間、レンダラーのメモリ使用量を記録する。

**简体中文** · 以本地测试数据扩充现有的沙盒、HSTS、权限、下载和 WebDriver 测试。分别在启用与关闭 WebShield 时验证跨站导航正常且跨站数据访问被拒绝、普通模式和无痕模式相互隔离、证书错误时不会自动降级、续传保留下载隔离，以及无效或过期更新被拒绝。在同一 macOS 设备上记录 Brave 与 Browser 版本，并使用默认设置和全新用户配置对照测试。逐项记录防护结果，并测量登录、支付、视频、内网兼容性、导航延迟与渲染进程内存。

**Implementation references · 実装根拠 · 实现依据**

- WebShield and isolation · WebShield とサイト分離 · WebShield 与站点隔离. [Settings](../Libraries/LibWebView/Settings.cpp) · [Renderer sandbox policy](../Services/RendererSandboxPolicy.h) · [Navigation placement](../Libraries/LibWebView/CanonicalNavigable.cpp) · [Sandbox tests](../Tests/LibSandbox/TestHelperSandboxes.cpp)
- Transport and partitioning · 通信と分離 · 传输与分区. [Fetch and HSTS](../Libraries/LibWebView/FetchController.cpp) · [Network isolation key](../Libraries/LibHTTP/NetworkIsolationKey.h) · [DOM storage key](../Libraries/LibWebCommon/StorageAPI/StorageKey.h) · [Brave HTTPS by Default](https://brave.com/privacy-updates/22-https-by-default/) · [Brave network-state partitioning](https://brave.com/privacy-updates/14-partitioning-network-state/)
- Permissions, files and updates · 権限・ファイル・更新 · 权限、文件与更新. [Permission manager](../Libraries/LibWebView/PermissionManager.cpp) · [Downloader and quarantine](../Libraries/LibWebView/FileDownloader.cpp) · [macOS updater](../UI/Qt/SoftwareUpdaterMac.mm) · [Brave release notes](https://brave.com/latest/)

## Interface languages · 表示言語 · 界面语言

| Status | English | 日本語 | 简体中文 |
| --- | --- | --- | --- |
| 🟢 [Done] | Choose English, Japanese or Simplified Chinese for browser menus and built-in pages. | メニューと内蔵ページの表示を英語・日本語・簡体字中国語から選択。 | 支持为浏览器菜单和内置页面选择英语、日语或简体中文。 |
| 🔴 [Later] | Extend coverage to diagnostic details and less common dialogs. | 診断の詳細や使用頻度の低いダイアログに翻訳範囲を拡大。 | 扩展对诊断详情和低频对话框的翻译覆盖。 |
