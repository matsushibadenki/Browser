# Browser roadmap · ブラウザのロードマップ · 浏览器路线图

Implementation proceeds on macOS and Linux in parallel. Linux hardware testing stays ⭕️ [Pending] until the corresponding macOS implementation and tests are complete.

macOS と Linux の実装は並行して進める。Linux 実機テストは、対応する macOS の実装と検証が完了するまで ⭕️ [Pending] とする。

macOS 和 Linux 并行实现。相应的 macOS 实现与测试完成前，Linux 真机测试标为 ⭕️ [Pending]。

## Performance · 性能 · 性能

**Top performance priorities.** Evaluate responsiveness, memory efficiency and energy efficiency together. Prioritize reductions in long-lived allocations, duplicate buffers, and unnecessary background rendering and wakeups. Preserve security, web compatibility, and user data.

**性能の最優先方針。** 応答性・メモリ効率・省エネを並べて評価する。長時間残る割り当て、重複バッファ、不要なバックグラウンド描画や起床を優先して削減する。セキュリティ、Web 互換性、ユーザーデータを守る。

**最高性能优先级。** 同时评估响应速度、内存效率和能效。优先减少长期保留的内存分配、重复缓冲区以及不必要的后台绘制和唤醒。维护安全性、网页兼容性及用户数据。

[macOS and Linux performance design · macOS と Linux の高速化設計 · macOS 与 Linux 性能设计](BrowserPerformanceDesign.md)

| Status | English | 日本語 | 简体中文 |
| --- | --- | --- | --- |
| 🟠 [Next] | Establish memory and energy baselines for active browsing and idle tabs. Measure browser-wide memory, energy per task, and idle power. Profile buffer copies and background wakeups first. | 操作中と待機中のメモリ・エネルギー消費の基準値を取る。ブラウザ全体のメモリ使用量、処理1回あたりの消費エネルギー、待機時の消費電力を測り、バッファのコピーとバックグラウンド起床を優先して調べる。 | 建立浏览操作和标签页空闲时的内存与能耗基准。测量浏览器整体内存、每项任务耗能和空闲功耗，优先分析缓冲区复制和后台唤醒。 |
| 🟢 [Done] | Ranked all 20 workloads in the existing M4 baseline by elapsed time difference from Chrome. The largest gap was 48.23 ms in React-Stockcharts-SVG. | 既存の M4 測定値から全20項目を Chrome との所要時間差で集計。最大は React-Stockcharts-SVG の 48.23 ms。 | 按与 Chrome 的耗时差对已有 M4 基准的 20 项测试排序。React-Stockcharts-SVG 差距最大，为 48.23 ms。 |
| 🟠 [Next] | Trace chart rendering, panning and zooming across JS, layout, paint and presentation. Measure Canvas transfers and WebGL waits separately. | グラフの描画・移動・拡大を JS、レイアウト、描画、画面表示まで追跡。Canvas の転送と WebGL の待機を個別に計測する。 | 分阶段跟踪图表绘制、平移和缩放，从 JS、布局、绘制到显示。分别测量 Canvas 传输和 WebGL 等待。 |
| 🟠 [Next] | Test partial Canvas updates on both systems and GPU synchronization for shared Linux WebGL surfaces. Keep the existing fallback paths. | 両 OS で Canvas の部分更新を検証し、Linux で WebGL 共有画像の GPU キュー間同期を試す。現行の代替経路は保持する。 | 在两个系统上验证 Canvas 局部更新，在 Linux 上测试 WebGL 共享图像的 GPU 同步。保留现有回退路径。 |
| ⭕️ [Pending] | Verify Wayland and X11 on Linux hardware, including Intel, AMD and NVIDIA drivers. | Linux 実機で Wayland と X11 を検証する。Intel、AMD、NVIDIA の各ドライバーを対象とする。 | 在 Linux 真机上验证 Wayland 和 X11，覆盖 Intel、AMD 和 NVIDIA 驱动。 |
| 🔴 [Later] | Prototype WebGPU with wgpu-core on Metal and Vulkan. Gate exposure on conformance, isolation and recovery tests. | wgpu-core で Metal・Vulkan 向け WebGPU を試作。適合性・分離・障害復旧を検証してから公開する。 | 基于 wgpu-core 在 Metal 和 Vulkan 上试作 WebGPU。通过一致性、隔离和故障恢复测试后再开放。 |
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
| 🟢 [Done] | Bundle WebShield, EasyList and EasyPrivacy for offline blocking. Apply regional rules and site exceptions to network requests and dynamically inserted ads. | WebShield・EasyList・EasyPrivacy を同梱。地域別の広告通信と動的に追加される広告枠を遮断し、サイト別の例外にも対応。 | 内置 WebShield、EasyList 和 EasyPrivacy，离线拦截地区性广告请求并隐藏动态插入的广告位，支持网站例外。 |
| 🟢 [Done] | Compare six pages with Brave and fix missed ad requests on YouTube, Yahoo! JAPAN, Impress Watch and 7movies. | 6ページで Brave と比較し、YouTube・Yahoo! JAPAN・Impress Watch・7movies の広告関連通信の取りこぼしを修正。 | 对比 Brave 在六个页面上的表现，修复 YouTube、Yahoo! JAPAN、Impress Watch 和 7movies 的漏拦截问题。 |
| 🟢 [Done] | Reduce stalls when HTTP/3 is unavailable at the origin. Recheck six pages against Brave. | 同じホスト・ポートで HTTP/3 が応答しない場合の待ち時間を短縮し、6ページで Brave と再比較。 | 缩短同一主机和端口上 HTTP/3 无响应时的等待时间，复测六个页面并与 Brave 对比。 |
| 🟢 [Done] | Filter YouTube client-side ad schedules and ad-only requests. Verify with local playback data. | YouTube の再生前・途中の広告枠と広告専用通信を遮断。ローカルの再生データで検証。 | 过滤 YouTube 客户端的片头和片中广告安排及广告专用请求，使用本地播放数据验证。 |
| 🟢 [Done] | Filter native JSON responses from YouTube’s player API when requested through XMLHttpRequest. Verify in WebDriver that the media URL, captions and site exceptions work. | YouTube のプレーヤー API から XMLHttpRequest で直接受け取る JSON の広告枠も除去。本編 URL・字幕・サイト例外を WebDriver で確認。 | 移除通过 XMLHttpRequest 直接从 YouTube 播放器 API 获取的 JSON 广告位。通过 WebDriver 验证正片地址、字幕和网站例外。 |
| 🟢 [Done] | Preload the two late font stylesheets on desktop YouTube search and check live player data with protection on and off. | PC 版 YouTube 検索で遅れて追加されるフォント用 CSS 2件を先読み。保護オン・オフで実配信の広告枠を照合。 | 在桌面版 YouTube 搜索页预加载两份稍后添加的字体样式表，对比开启和关闭保护时实际下发的广告位。 |
| 🟠 [Next] | Compare longer paired runs using in-page timestamps to resolve differences below 100 ms. | ページ内の時刻を使い、100 ミリ秒未満の差を判別できる精度で測定回数を増やして比較。 | 使用页面内时间戳增加配对测试次数，分辨小于 100 毫秒的差异。 |
| 🟢 [Done] | Reproduce a live pre-roll with protection off and compare the same search-to-video route with Brave. | 保護オフで実配信の再生前広告を再現し、検索結果から動画への同じ遷移で Brave と比較。 | 关闭保护复现实际片头广告，通过相同的搜索结果入口与 Brave 对比。 |
| 🟢 [Done] | Filter streamed YouTube watch responses and shorten same-origin POST connection fallback. Recheck live pre-roll protection against Brave. | YouTube のストリーム経由の再生応答で広告枠除去に対応し、同一接続先の POST の切り替え待ちを短縮。Brave と再生前広告の結果を再比較。 | 过滤 YouTube 流式播放响应并缩短同一源 POST 的连接回退等待，与 Brave 复测实际片头广告。 |
| 🟢 [Done] | Trace the SABR wait and stream filtered player objects as they arrive. | SABR の待機を特定し、広告枠を除いた再生情報を受け取り次第渡す。 | 定位 SABR 等待并逐段交付已过滤的播放器数据。 |
| 🟢 [Done] | Compare the playback request sequence with Brave and skip parsing watch response objects without player data. | Brave と再生開始時の要求順序を比較し、再生情報がない応答オブジェクトの解析を省略。 | 与 Brave 比较启动请求顺序，跳过不含播放器数据的响应对象的解析。 |
| ⭕️ [Pending] | Recheck stable startup when the site supplies media without the initial SABR wait. | 初回の SABR 待機指定なしで配信される条件が得られたら、再生開始の安定性を再検証。 | 在服务器能直接下发视频数据且无初始 SABR 等待时，复测启动稳定性。 |
| ⭕️ [Pending] | Verify live mid-roll protection when playback can be reproduced with protection off. | 保護オフで途中広告の再生を再現できる条件で、実配信の遮断を検証。 | 待关闭保护可复现片中广告后，验证实际拦截效果。 |
| 🔴 [Later] | Stream generated HLS files to disk and support tab recording. | HLS のディスクへのストリーミング保存とタブ録画に対応。 | 支持将 HLS 流式写入磁盘和录制标签页。 |
| 🔴 [Later] | Port WebShield’s site-specific repair tools and filter update UI. | WebShield のサイト別の修復ツールとフィルター更新画面を移植。 | 移植 WebShield 的网站修复工具和筛选列表更新界面。 |

### Initial live comparison · 初回の実サイト比較 · 首次实际网站对比

2026-12-24 JST · macOS 27.3 · 1366 × 768 · Browser Release (WebShield, EasyList, EasyPrivacy) · Brave 1.101.67 (Standard) · [CSV](BlockingComparison.csv)

**English** · Each cell shows blocked ad endpoints / observed endpoints across three visits, then the median time in milliseconds until the page finished loading and the main content appeared. The sample covers specific ad delivery and measurement endpoints. It cannot establish a browser-wide block rate.

**日本語** · 各セルは、3回分の「遮断した広告配信・計測先の数 / 観測した対象数」と、読み込み完了と主要コンテンツ表示の両方を確認するまでの時間の中央値（ミリ秒）です。選定した通信先の結果であり、ブラウザ全体の広告遮断率は推定できません。

**简体中文** · 每格依次列出三次访问中拦截的广告投放及测量端点数 / 观察到的目标端点数，以及页面加载完成且主要内容可见所需时间的中位数（毫秒）。样本仅涵盖选定的端点，无法推算浏览器的整体广告拦截率。

| Site · サイト · 网站 | Browser | Brave |
| --- | ---: | ---: |
| [YouTube · Search](https://www.youtube.com/results?search_query=web+browser&hl=ja&gl=JP) | 12/12 · 1853 ms | 12/12 · 1540 ms |
| [YouTube · Me at the zoo](https://www.youtube.com/watch?v=jNQXAC9IVRw&hl=ja&gl=JP&autoplay=0&mute=1) | 18/18 · 1285 ms | 18/18 · 1511 ms |
| [Yahoo! JAPAN](https://www.yahoo.co.jp/) | 9/12 · 705 ms | 6/9 · 703 ms |
| [Impress Watch](https://www.watch.impress.co.jp/) | 12/12 · 363 ms | 12/12 · 580 ms |
| [Ars Technica](https://arstechnica.com/) | 6/6 · 1447 ms | 6/6 · 1294 ms |
| [7movies · Discover](https://7movies.la/discover?lang=ja) | 9/9 · 574 ms | 6/9 · 720 ms |
| **Total · 合計 · 合计** | **66/69 (95.7%)** | **60/66 (90.9%)** |

**English** · Browser now blocks the Yahoo! JAPAN banner that covered the news and weather, the Impress Watch auction script, and YouTube follow-on measurement and event logging. The Yahoo loader allowed by EasyList remains enabled. On 7movies the same placement switched hosts. Restricting the rule to third-party scripts on that site raised the observed count from 2/3 to 9/9. Both browsers displayed the listing with 30 large images. Only the listing was tested. The three candidate scripts were identified by matching placement IDs across hosts. No horizontal overflow or missing primary content was observed. Browser still showed the Impress cookie notice. YouTube playback advanced in all three trials per browser using the play button when needed. An earlier scripted autoplay attempt stalled in Browser. No inserted video ad was observed, so in-stream blocking remains unverified.

**日本語** · Yahoo! JAPAN ではニュースや天気に重なったバナーを止め、EasyList が互換性のために許可しているスクリプトは引き続き読み込めます。Impress Watch の広告入札、YouTube の広告効果測定とイベント送信も遮断しました。7movies では同じ広告枠が別のホストに切り替わったため、同サイトの第三者スクリプトに限定して対処しました。遮断は修正前の 2/3 から修正後の 9/9 になり、両ブラウザで一覧の大きな画像 30 枚を確認しました。7movies の対象は一覧のみで、配信先をまたいで広告枠 ID を照合した候補を集計しました。横方向のはみ出しや主要コンテンツの欠落は確認されませんでした。Browser では Impress の Cookie 通知が表示されました。YouTube では必要に応じて再生ボタンを押し、両ブラウザで各3回とも再生位置が進みました。予備測定では Browser でスクリプトによる再生開始が一度失敗しました。動画内広告は観測できず、遮断の成否は未検証です。

**简体中文** · Browser 已拦截遮挡 Yahoo! JAPAN 新闻和天气的横幅，同时保留 EasyList 为兼容性而放行的加载脚本。还拦截了 Impress Watch 的广告竞价脚本以及 YouTube 的广告效果测量和事件上报。7movies 的同一广告位会切换域名，因此仅对该站的第三方脚本添加规则。拦截结果从修改前的 2/3 提升至 9/9，两个浏览器均显示了 30 张大图。7movies 仅测试了列表页，按广告位 ID 跨域匹配候选脚本。未发现横向溢出或主要内容缺失。Browser 仍显示 Impress 的 Cookie 提示。在需要时点击播放按钮后，两个浏览器的 YouTube 播放进度均在三次测试中前进。预试时 Browser 有一次未能通过脚本启动播放。未观察到插播广告，尚无法验证其拦截效果。

<details>
<summary>Method and limits · 測定方法と制約 · 方法与局限</summary>

**English** · We alternated the order of signed-out headless visits in fresh profiles with empty site caches, after Brave’s filter components had downloaded. Browser used WebDriver, Brave used CDP. We polled about every 100 ms for five seconds from navigation. Readiness required `document.readyState === "complete"` and visible results, video, news links or listing cards. This excludes startup and can vary with the network and page content. Screenshots and document width covered the initial viewport. Cookie notices were left untouched.

**日本語** · Brave のフィルター配信完了後、サイトキャッシュのない未ログインの一時プロファイルを使い、ヘッドレスで測定順を交互に変更しました。Browser は WebDriver、Brave は CDP で、遷移開始から5秒間、約100ミリ秒間隔で確認しました。`document.readyState === "complete"` と検索結果・動画・記事リンク・一覧のいずれかの表示を条件としています。起動時間は含まず、回線や配信内容に左右されます。初期画面の画像とページ幅を確認し、Cookie 通知は操作していません。

**简体中文** · 等待 Brave 过滤组件下载完成后，使用未登录、无站点缓存的临时配置，交替安排两个无头浏览器的测试顺序。Browser 使用 WebDriver，Brave 使用 CDP。从导航开始每约 100 毫秒检查一次，共 5 秒。就绪条件为 `document.readyState === "complete"` 且搜索结果、视频、新闻链接或列表卡片可见。时间不含启动过程，受网络和页面内容影响。检查首屏截图和页面宽度，未操作 Cookie 提示。

**English** · We counted each host and path once per visit, ignoring queries. All attempts had to be blocked. Browser used a temporary trace of Fetch decisions. Brave counted explicit client blocks and 21 inferred local substitutes (HTTP 200, HTTP/1.1, no remote address and initial encoded length −1). On 7movies, all three Brave misses failed certificate validation. Those requests did not deliver ads and were not credited to the ad blocker. Earlier blocking can prevent later requests, so denominators differ. Each page uses its first three paired runs after its own fix and playback checks were in place. General analytics, video streams and cookie notices were excluded.

**日本語** · クエリを除くホストとパスの組を訪問ごとに1件とし、全試行が遮断された場合だけ成功としました。Browser は一時的に Fetch の判定を記録しました。Brave は明示的な遮断に加え、ローカル代替応答と推定した 21 件（HTTP 200、HTTP/1.1、接続先アドレスなし、初期転送長 −1）も含めました。7movies で Brave の遮断に数えなかった3件は、すべて証明書エラーで失敗しており、広告が表示されたわけではありません。先行する遮断によって後続の通信が発生せず、分母が変わります。ページごとの修正と再生確認の手順を適用した後の最初の3組を採用しました。一般的なアクセス解析、動画本体、Cookie 通知は集計対象外です。

**简体中文** · 每次访问按主机名和路径去重，忽略查询参数，仅在所有尝试均被拦截时计为成功。Browser 临时记录 Fetch 的判断。Brave 除明确的客户端拦截外，还计入 21 次推定的本地替代响应（HTTP 200、HTTP/1.1、无远端地址、初始编码长度为 −1）。在 7movies 上，Brave 未计入拦截的三次请求均因证书错误而失败，并未实际展示广告。提前拦截可能阻止后续请求，因此分母会不同。各页面采用对应修复和播放检查就绪后的前三组成对测试。排除常规访问分析、视频流和 Cookie 提示。

| CSV | Endpoint sample · 集計対象 · 统计范围 |
| --- | --- |
| `yt`, `watch` | `*.doubleclick.net`, Google / YouTube `/pagead/`, `/measurement/follow_on/`, `/api/stats/ads` |
| `yahoo` | `yads.c.yimg.jp`, `yads.yjtag.yahoo.co.jp`, `s.yimg.jp/images/listing/tool/yads/`, `s.yimg.jp/images/advertising/common/js/`, `da.flvcdn.net/spaces/da-media/` |
| `impress` | `flux-cdn.com/client/impress/`, `c.amazon-adsystem.com`, `*.doubleclick.net`, `cdn.microad.jp`, `yield-manager.browsiprod.com`, `cdn.jsdelivr.net/gh/prebid/` |
| `ars` | `www.googletagservices.com`, `ads-static.conde.digital` |
| `seven` | `/154553`, `/159025` (third-party scripts · 第三者スクリプト · 第三方脚本) |

</details>

### YouTube follow-up · YouTube 再検証 · YouTube 复测

2026-12-24 JST · macOS 27.3 · 1366 × 768 · Browser Release · Brave 1.101.67 Standard · [36 visits · 全36回 · 36 次访问](BlockingComparisonYouTube.csv)

**English** · The three Browser search times were 1,869, 1,742 and 2,351 ms. The range narrowed from 2,844 to 609 ms, while the median changed from 1,853 to 1,869 ms. Brave’s new median was 1,534 ms. The first visible result appeared at a median of 1,199 ms in Browser and 1,392 ms in Brave. With only three visits per browser, the reduction in variation needs longer monitoring. We repeated the six-page test above with the same browser settings, cache policy and readiness checks, creating a fresh profile for each visit.

**日本語** · Browser の検索は 1,869、1,742、2,351 ミリ秒でした。最短と最長の差は 2,844 から 609 ミリ秒に縮まり、中央値は 1,853 から 1,869 ミリ秒とほぼ横ばいでした。Brave の今回の中央値は 1,534 ミリ秒です。最初の検索結果が見えるまでの中央値は Browser が 1,199 ミリ秒、Brave が 1,392 ミリ秒でした。前回と同じ6ページを、毎回新しいプロファイルで、同じキャッシュ条件と表示判定で比較しました。各3回と少ないため、ばらつきの改善が続くかは継続測定が必要です。

**简体中文** · Browser 的三次搜索耗时为 1,869、1,742 和 2,351 毫秒。最快与最慢之差从 2,844 缩小到 609 毫秒，中位数从 1,853 变为 1,869 毫秒，基本持平。Brave 本次的中位数为 1,534 毫秒。首条搜索结果可见时间的中位数分别为 Browser 1,199 毫秒、Brave 1,392 毫秒。沿用上次的六个页面、缓存条件和就绪判定，每次使用全新配置。每个浏览器仅测三次，仍需持续观察波动。

| Blocked / observed · 遮断 / 対象 · 拦截 / 目标 | Browser | Brave |
| --- | ---: | ---: |
| YouTube · Search | 12/12 · 1869 ms | 12/12 · 1534 ms |
| YouTube · Me at the zoo | 18/18 · 1316 ms | 18/18 · 1406 ms |
| Yahoo! JAPAN | 9/12 · 662 ms | 6/9 · 661 ms |
| Impress Watch | 12/12 · 364 ms | 12/12 · 448 ms |
| Ars Technica | 6/6 · 2000 ms | 6/6 · 1151 ms |
| [7movies · Discover](https://7movies.la/discover?lang=ja) | 9/9 · 566 ms | 6/9 · 1023 ms |
| **Total · 合計 · 合计** | **66/69 (95.7%)** | **60/66 (90.9%)** |

**English** · Times are medians. Counts include 21 inferred local substitutions in Brave. The rates cover only the selected endpoints listed above. Earlier blocks can prevent later requests, so the totals differ. All pages showed their main content without horizontal overflow. Both browsers showed 30 images on the 7movies listing. Three Brave requests there failed certificate validation and were excluded from the blocked count. Both players advanced in all three trials. Neither browser showed an ad indicator during loading or the first three seconds of playback. In three additional Browser visits, the initial page contained no entries in `adPlacements`, `adSlots` or `playerAds` even before filtering. Live ad removal remains unverified.

**日本語** · 時間は中央値です。Brave の遮断数にはローカル代替応答と推定した 21 件を含みます。遮断率は選定した通信先について集計しました。先行する遮断で後続の通信が発生しない場合があり、分母は異なります。動画内広告の除去率は算出していません。全ページで主要コンテンツが表示され、横方向のはみ出しはありませんでした。7movies は一覧のみを確認し、両ブラウザで画像30枚を表示しました。Brave で証明書エラーになった3件は遮断に数えていません。両ブラウザとも3回すべてで動画の再生位置が進みました。読み込み中と再生冒頭の約3秒間に、どちらでも広告表示を示す状態は検出されませんでした。Browser で別途3回確認した初期データは、処理前から `adPlacements`・`adSlots`・`playerAds` が各0件で、実配信での除去効果は未検証です。

**简体中文** · 时间取中位数。Brave 的拦截数包含 21 次推定的本地替代响应。拦截率仅针对选定的端点，不能据此推算视频插播广告的去除率。提前拦截可能阻止后续请求，因此分母不同。所有页面的主要内容均可见，未出现横向溢出。7movies 仅检查列表，两款浏览器均显示 30 张图片。Brave 的三次请求因证书验证失败，未计入拦截数。两款浏览器在三次测试中均能播放视频。加载期间和播放开始约 3 秒内，两款浏览器均未检测到广告播放标记。另用 Browser 检查了三次初始页面，过滤前 `adPlacements`、`adSlots` 和 `playerAds` 均为零条，实际投放时的拦截效果仍待验证。

<details>
<summary>Implementation and checks · 実装と検証 · 实现与验证</summary>

**English** · A slow search showed ~2 s waits for thumbnails and the Cast script. A local TLS server advertising HTTP/3 with silent UDP reproduced a 2.007 s delay. For GET, HEAD and OPTIONS at the same host and port, [curl can start TCP while QUIC is pending](https://curl.se/docs/http3.html). The entire regression test took 0.12 s after the change and verified one HTTP request per navigation. The live timings alone cannot identify every cause of delay.

**日本語** · 遅い検索ではサムネイルと Cast 用スクリプトで約2秒の待ちがありました。HTTP/3 を通知し、UDP に応答しないローカル TLS サーバーで 2.007 秒の遅延を再現しました。ホストとポートが同じ GET・HEAD・OPTIONS に限り、QUIC の応答待ち中に TCP でも接続を試みます。修正後の単独テストは全体で 0.12 秒で完了し、リクエストが二重送信されないことを確認しました。実サイトの遅延原因をすべて特定できたわけではありません。

**简体中文** · 较慢的搜索中，缩略图和 Cast 脚本均等待了约 2 秒。在声明支持 HTTP/3 但不响应 UDP 的本地 TLS 服务器上，复现了 2.007 秒的延迟。仅对主机和端口相同的 GET、HEAD 和 OPTIONS，在等待 QUIC 响应时也尝试建立 TCP 连接。修改后，单项测试总耗时 0.12 秒，确认请求没有重复发送。实际网站延迟还可能有其他原因。

**English** · With WebShield enabled, the top-level HTTPS pages on `www.youtube.com` and `m.youtube.com` filter client-side pre-roll and mid-roll schedules in playable responses. The local WebDriver fixture covers the initial page, later API responses, site exceptions, disabled filters, captions and the original media URL. Network rules also cover `/youtubei/v1/player/ad_break` and YouTube media requests marked `source=yt_ads`. Reload after changing protection. Server-stitched ads remain outside this filter.

**日本語** · WebShield が有効なとき、`www.youtube.com` と `m.youtube.com` の HTTPS トップレベルページで、再生可能な応答からクライアントが挿入する再生前・途中の広告枠を除きます。初期ページ、後続の API 応答、サイト例外、保護オフ、字幕と本編 URL の保持をローカルの WebDriver テストで確認しました。通信側でも `/youtubei/v1/player/ad_break` と `source=yt_ads` が付いた YouTube のメディアリクエストを遮断します。保護設定を変更したらページを再読み込みしてください。配信側で動画本体に合成した広告は対象外です。

**简体中文** · 启用 WebShield 后，在`www.youtube.com` 和 `m.youtube.com` 的 HTTPS 顶层页面中，从可播放的响应里移除由客户端插入的片头及片中广告安排。本地 WebDriver 测试覆盖初始页面、后续 API 响应、网站例外、关闭保护以及保留字幕和正片网址。网络层还会拦截 `/youtubei/v1/player/ad_break` 和带有 `source=yt_ads` 标记的 YouTube 媒体请求。修改保护设置后请重新加载页面。此过滤器不处理服务端已拼接到视频流中的广告。

</details>

### Search completion and live ad placements · 検索表示後の待ち時間と実配信の広告枠 · 搜索结果显示后的等待时间与实际广告位

2026-12-24 JST · macOS 27.3 · 1366 × 768 · Browser Release · Brave 1.101.67 Standard · [36 visits · 全36回 · 36 次访问](BlockingComparisonSearch.csv) · [14 playback checks · 再生確認14回 · 14 次播放检查](YouTubePlayerComparison.csv)

| Median in ms · 中央値（ミリ秒） · 中位数（毫秒） | Browser · 前回 · 上次 | Browser · 今回 · 本次 | Brave · 今回 · 本次 |
| --- | ---: | ---: | ---: |
| First result · 最初の検索結果 · 首条搜索结果 | 1,199 | 1,164 | 1,336 |
| Remaining wait · 表示後の待ち時間 · 显示后的等待时间 | 670 | 643 | 331 |
| Search ready · 検索の読み込み完了 · 搜索加载完成 | 1,869 | 1,780 | 1,740 |
| Watch page ready · 動画ページの読み込み完了 · 视频页加载完成 | 1,316 | 1,272 | 1,447 |

**English** · On desktop YouTube search, WebShield preloads two late stylesheets for Roboto italic and Roboto Mono at low priority if the site has loaded its main Roboto stylesheet. The page still controls when to apply them. In each run the two requests served both stylesheets without a second fetch. We measured the remaining wait per visit as `ready_ms − first_visible_ms` and then took the median. Browser recorded 616, 643 and 712 ms. The median fell by 27 ms, less than the roughly 100 ms polling interval. Three visits cannot establish a repeatable speedup.

**日本語** · PC 版 YouTube 検索では、サイトが Roboto の基本スタイルを読み込んだ場合に限り、後から追加される斜体と Roboto Mono の CSS 2件を WebShield が低い優先度で先読みします。スタイルの適用時期はページ側が決めます。3回とも追加の CSS は各1回の取得で済みました。表示後の待ち時間は訪問ごとに `ready_ms − first_visible_ms` を計算し、その中央値を取りました。Browser の実測は 616、643、712 ミリ秒です。中央値の短縮幅は 27 ミリ秒で、約 100 ミリ秒の測定間隔より小さく、3回の結果だけでは継続的な改善を断定できません。

**简体中文** · 在桌面版 YouTube 搜索页，只有网站已加载 Roboto 主样式表时，WebShield 才会以低优先级预加载稍后添加的 Roboto 斜体和 Roboto Mono 样式表。应用样式的时机仍由页面决定。三次测试中，两份额外的 CSS 每份均只请求一次。每次访问先计算 `ready_ms − first_visible_ms`，再取中位数。Browser 三次分别为 616、643 和 712 毫秒。中位数缩短 27 毫秒，小于约 100 毫秒的轮询间隔，仅凭三次测试无法确认提速是否稳定。

| Blocked / observed · 遮断 / 対象 · 拦截 / 目标 | Browser | Brave |
| --- | ---: | ---: |
| YouTube · Search | 12/12 · 1780 ms | 12/12 · 1740 ms |
| YouTube · Me at the zoo | 18/18 · 1272 ms | 18/18 · 1447 ms |
| Yahoo! JAPAN | 9/12 · 761 ms | 6/9 · 610 ms |
| Impress Watch | 12/12 · 347 ms | 12/12 · 453 ms |
| Ars Technica | 6/6 · 1698 ms | 6/6 · 1575 ms |
| [7movies · Discover](https://7movies.la/discover?lang=ja) | 9/9 · 569 ms | 6/9 · 740 ms |
| **Total · 合計 · 合计** | **66/69 (95.7%)** | **60/66 (90.9%)** |

**English** · We repeated the same six pages three times per browser with fresh profiles, the same endpoint sample and the same readiness checks. Times are medians. Brave’s count includes 21 inferred substitutions. All pages showed the main content without horizontal overflow. On 7movies we checked only the listing. Three Brave requests failed certificate validation and did not count as blocks. Both browsers advanced playback in all three trials. In a separate test, Browser opened seven videos once with protection on and once with it off. We sampled the player for about 10 seconds from navigation and compared the original inline response with the player object for the same video. Six videos supplied one `adPlacements` entry each. WebShield removed all six. All six remained with protection off. Neither setting showed an ad indicator, so the proportion of video ads prevented is unknown.

**日本語** · 前回と同じ6ページを両ブラウザで各3回、新規プロファイルで測定しました。集計する通信先と表示判定は前回と同じで、時間は中央値です。Brave の遮断数には代替応答と推定した 21 件を含めました。全ページで主要コンテンツを表示でき、横方向のはみ出しはありませんでした。7movies は一覧のみで、Brave の証明書エラー3件は遮断に数えていません。動画は両ブラウザとも3回すべてで再生が進みました。別途 Browser で7本を保護オン・オフ各1回、ページ遷移から約10秒間観測し、同じ動画のページ内の初期データとプレーヤーのデータを照合しました。6本に `adPlacements` が各1件あり、オンでは6件すべてが除かれ、オフでは6件とも残りました。どちらでも広告再生を示す状態は検出されず、広告映像の遮断率は未確定です。

**简体中文** · 沿用上次的六个页面、统计端点和就绪判定，每款浏览器各测三次，每次使用全新配置。耗时取中位数。Brave 的拦截数包含 21 次推定的本地替代响应。所有页面均显示主要内容，未出现横向溢出。7movies 仅检查列表，Brave 的三次证书错误未计入拦截数。两款浏览器三次均能正常推进播放。另用 Browser 对七个视频分别开启和关闭保护各测一次，从打开页面起观察约 10 秒，对比同一视频的页面初始数据和播放器数据。其中六个视频各含一条 `adPlacements`。开启保护时六条全部移除，关闭时六条全部保留。两种设置下均未检测到广告播放标记，无法据此计算广告视频的实际拦截率。

**English** · We repeated both settings on videos `97rrm_J7Si0` and `lBBLydvww-I` for about 20 seconds per visit. All four initial responses had a start placement (`AD_PLACEMENT_KIND_START`, `clientForecastingAdRenderer`). Both protected visits removed it. No ad playback was observed across the four visits. Later mid-rolls were outside this observation window.

**日本語** · 動画 `97rrm_J7Si0` と `lBBLydvww-I` は、保護オン・オフで各約20秒間、追加確認しました。4回とも再生開始時の広告候補枠（`AD_PLACEMENT_KIND_START`、`clientForecastingAdRenderer`）があり、オンの2回はどちらも除去できました。4回とも広告映像の再生は確認できず、観測時間より後の途中広告は検証対象外です。

**简体中文** · 对视频 `97rrm_J7Si0` 和 `lBBLydvww-I` 分别开启和关闭保护，每次追加观察约 20 秒。四次初始响应均含片头广告候选位（`AD_PLACEMENT_KIND_START`、`clientForecastingAdRenderer`），开启保护的两次均已移除。四次均未观察到广告视频播放，观察时段之后的片中广告尚未验证。

### YouTube ad playback after XHR support · XHR 対応後の YouTube 広告再生 · 支持 XHR 后的 YouTube 广告播放

2026-12-24 JST · macOS 27.3 · 1366 × 768 · Browser Release · Brave 1.101.67 Standard · [Trial data · 検証データ · 验证数据](YouTubeAdPlaybackAfterXHR.csv)

**English** · With protection off, direct visits to 11 videos in both browsers showed no video ads. The 85-second direct checks and 18-second windowed checks on one of the videos also showed no ads. A pre-roll played after clicking the [Vivaldi tutorial](https://www.youtube.com/watch?v=97rrm_J7Si0) in YouTube search results. We confirmed the advertisement visually in Browser and paired the same route in both browsers. Each mode used three fresh, signed-out, Japanese-language profiles, muted playback, and a 12-second observation window. Brave used Standard Shields or the temporary YouTube-only Shields exception. Browser used WebShield, EasyList and EasyPrivacy or disabled content blocking.

**日本語** · 保護オフで11本の動画を両ブラウザから直接開いたところ、広告映像は流れませんでした。1本を対象にした85秒の直接再生と、ウインドウを表示する通常モードでの18秒の観測でも広告は確認されませんでした。YouTube 検索結果から [Vivaldi の解説動画](https://www.youtube.com/watch?v=97rrm_J7Si0) をクリックすると、再生前広告が流れました。Browser では広告画面も目視し、両ブラウザを同じ遷移で比較しました。日本語設定の新規プロファイル、ログアウト、消音の条件で保護オン・オフを各3回、クリックから12秒間観測しました。Brave は標準 Shields と YouTube のサイト例外を、Browser は WebShield・EasyList・EasyPrivacy が有効な設定とコンテンツブロック無効を使いました。

**简体中文** · 关闭保护后，两款浏览器直接打开 11 个视频时均未播放视频广告。对其中一个视频直接观察 85 秒，以及在有界面的模式下额外观察 18 秒，也未出现广告。从 YouTube 搜索结果点击 [Vivaldi 教程](https://www.youtube.com/watch?v=97rrm_J7Si0) 时复现了片头广告，并在 Browser 中查看画面确认是广告。两款浏览器使用相同入口，日语、未登录、静音，每次使用新配置。每种保护模式测三次，点击后观察 12 秒。Brave 使用标准 Shields 或仅对 YouTube 关闭，Browser 使用 WebShield、EasyList 和 EasyPrivacy 或关闭内容拦截。

| Mode · 設定 · 设置 | Ad played · 広告が再生 · 播放广告 | Main video started · 本編が再生 · 播放正片 | Median main start time · 本編開始の中央値 · 正片开始时间中位数 |
| --- | ---: | ---: | ---: |
| Browser · Off | 3/3 | 0/3 | — |
| Browser · On | 0/3 | 1/3 | 7.29 s |
| Brave · Off | 3/3 | 0/3 | — |
| Brave · On | 0/3 | 3/3 | 2.24 s |

**English** · We counted ad playback when the player indicated an ad and the decoded video position advanced by at least 0.5 seconds. With protection enabled, Browser started the main video in 1/3 visits within 12 seconds and Brave in 3/3. In a separate 26-second Browser check, the main video started in 2/2 visits (12.16 / 12.60 seconds). The table reports median start times from successful starts only. On the direct-visit baseline from the previous comparison, both browsers advanced playback in 3/3 visits with no ads observed. Resource Timing provided no XHR entries for the exact player endpoint in these paired visits. The local WebDriver fixture passed for native XHR JSON, so the live comparison measures the protection as a whole. Later mid-rolls remain pending. YouTube documents that a mid-roll slot may receive no ad. [YouTube Help](https://support.google.com/youtube/answer/6175006)

**日本語** · プレーヤーが広告を表示する状態で、映像の再生位置が0.5秒以上進んだ回を計上しました。保護オンでは、12秒以内に本編が Browser で 1/3 回、Brave で 3/3 回始まりました。Browser の保護オンで別途26秒間観測したところ、本編は 2/2 回で始まりました（12.16 / 12.60 秒）。表の中央値は、12秒以内に本編が始まった回から算出しています。前回の基準動画を直接開く比較では、両ブラウザとも3回すべてで本編が進み、広告は検出されませんでした。今回の比較では、プレーヤー API の XHR 通信は Resource Timing に記録されませんでした。ネイティブ XHR の JSON はローカルの WebDriver テストで確認済みです。実配信で観測した差は、ブラウザの広告保護全体の結果です。観測範囲より後の途中広告は未検証です。YouTube の説明でも途中広告の枠に広告が入るとは限りません。 [YouTube ヘルプ](https://support.google.com/youtube/answer/6175006?hl=ja)

**简体中文** · 播放器进入广告状态且视频播放位置前进至少 0.5 秒时，计为播放广告。开启保护时，Browser 有 1/3 次在 12 秒内开始播放正片，Brave 有 3/3 次。另对开启保护的 Browser 观察 26 秒，正片有 2/2 次开始播放（12.16 / 12.60 秒）。表中的中位数仅统计在 12 秒内开始播放正片的测试。沿用上次的直接访问基准视频时，两款浏览器三次均能正常播放，且均未观察到广告。本次对比的 Resource Timing 中未记录播放器 API 的 XHR 请求。原生 XHR JSON 已通过本地 WebDriver 测试。实际对比反映的是各浏览器整套广告保护的效果。观察窗口之后的片中广告仍待验证。YouTube 也说明，设置片中广告位后仍可能不投放广告。 [YouTube 帮助](https://support.google.com/youtube/answer/6175006?hl=zh-Hans)

### YouTube playback after pre-roll blocking · 再生前広告を遮断したあとの本編開始 · 拦截片头广告后的正片启动

2026-12-24 JST · macOS 27.3 · 1366 × 768 · Browser Release · Brave 1.101.67 Standard · [Trial data · 測定データ · 测试数据](YouTubePlaybackStartupComparison.csv)

**English** · Opening the [Vivaldi tutorial](https://www.youtube.com/watch?v=97rrm_J7Si0) from search used `/youtubei/v1/get_watch` and read its JSON through `Response.body`. In a slow run this response arrived in about 0.6 s and the player remained buffering until a later video request, roughly 10 s after the click. The stream contained ad schedules that the JSON getter hooks could miss. Filtering the stream before playback brought a test run down to about 7 s. The bundled filter now removes client-side ad information from successful JSON responses at that endpoint, preserving the media URLs and captions. The local WebDriver tests cover the stream, a neighboring endpoint, protection off and site exceptions.

**日本語** · 検索結果から [Vivaldi の解説動画](https://www.youtube.com/watch?v=97rrm_J7Si0) を開くと、`/youtubei/v1/get_watch` の JSON が `Response.body` 経由で読み込まれます。遅延した回では約0.6秒で応答が届きましたが、クリックから約10秒後に動画データを再要求するまで、プレーヤーは読み込み中でした。この経路では既存の JSON 処理が広告枠を取り除けない場合があり、ストリームに含まれていた広告情報を先に除くと、予備試行の本編開始は約7秒になりました。対象 API の成功した JSON 応答だけを処理し、本編 URL と字幕を保持します。WebDriver でストリーム、別の API、保護オフ、サイト例外を検証しました。

**简体中文** · 从搜索结果打开 [Vivaldi 教程](https://www.youtube.com/watch?v=97rrm_J7Si0) 时，播放器通过 `Response.body` 读取 `/youtubei/v1/get_watch` 的 JSON。较慢的一次在约 0.6 秒时收到响应，播放器持续缓冲，直到点击约 10 秒后再次请求视频数据。这个流式路径中的广告安排可能绕开已有的 JSON 读取处理。提前过滤后，试验中的正片约 7 秒开始。内置过滤器仅处理该接口成功返回的 JSON，并保留正片网址和字幕。WebDriver 已验证流式读取、相邻接口、关闭保护及网站例外。

**English** · Separately, the video used POST for media requests. A local server that advertises HTTP/3 and drops UDP reproduced a 2.006 s fallback delay. The network service now allows the QUIC and TCP handshakes to race at the same host and port before sending even a POST. The complete regression test finished in 0.22 s and verified one request and body per operation. All 178 network service tests passed. [curl HTTP/3 documentation](https://curl.se/docs/http3.html)

**日本語** · 動画データの取得には POST が使われていました。HTTP/3 を通知し UDP に応答しないローカルサーバーで、接続切り替えに 2.006 秒かかることを再現しました。同一ホスト・ポートでは POST でも QUIC と TCP の接続確立を競合させ、先に確立した接続だけで送信します。修正後の単独テストは全体で 0.22 秒で完了し、各要求と POST 本体が1回ずつ届くことを確認しました。通信サービスの178件もすべて合格しました。 [curl の HTTP/3 ドキュメント](https://curl.se/docs/http3.html)

**简体中文** · 视频数据请求使用 POST。在声明支持 HTTP/3 但不响应 UDP 的本地服务器上，复现了 2.006 秒的回退延迟。现在同一主机和端口的 POST 也可以先竞争 QUIC 和 TCP 连接，再通过先建立的连接发送请求。单项回归测试总耗时 0.22 秒，确认每次操作只发送一次请求及请求正文。网络服务的 178 项测试全部通过。 [curl HTTP/3 文档](https://curl.se/docs/http3.html)

| Mode · 設定 · 设置 | Pre-roll played · 再生前広告が再生 · 播放片头广告 | Main video started · 本編が再生 · 播放正片 | Median main start · 本編開始の中央値 · 正片开始时间中位数 |
| --- | ---: | ---: | ---: |
| Browser · Off | 3/3 | 0/3 | — |
| Browser · On | 0/3 | 2/3 | 9.50 s |
| Brave · Off | 3/3 | 0/3 | — |
| Brave · On | 0/3 | 3/3 | 2.45 s |

**English** · We repeated the same search click, fresh signed-out Japanese profiles, viewport and muted playback, with a 12-second observation window and three runs per mode. We recorded advancing video under the player’s ad indicator and measured the time from clicking to advancing main video. Both browsers played the pre-roll in 3/3 visits with protection off and in 0/3 with it on. Browser started the main video within 12 s in 2/3 visits (7.62 / 11.38 s), up from 1/3. Brave started in 3/3 with a median of 2.45 s. The medians include successful starts only. Two additional 20-second Browser visits showed no ads. The main video started in 2/2 visits (2.57 / 11.03 s). In an instrumented run there was still a 4.6 s gap between completed media transfer and the next player request despite a fast connection. The remaining startup delay is open. One supplemental navigation could not find the result and was repeated. This comparison covers pre-roll on one video.

**日本語** · 前回と同じ検索結果からのクリック、日本語設定の新規未ログインプロファイル、画面サイズ、消音で、保護設定ごとに3回ずつ12秒間観測しました。広告表示中の映像の進行と、クリックから本編の再生位置が進むまでの時間を記録しました。保護オフでは両ブラウザとも3回中3回で再生前広告が流れ、オンでは0回でした。12秒以内に本編が始まった回は Browser で前回の1/3回から 2/3 回（7.62 / 11.38 秒）に増えました。Brave は 3/3 回で中央値は 2.45 秒でした。中央値は観測時間内に本編が始まった回から算出しています。Browser で別途20秒間観測した2回も広告は流れず、本編は 2/2 回で始まりました（2.57 / 11.03 秒）。別途通信を計測した回では、接続が早く確立しても、動画データ取得完了から次の要求まで4.6秒空いていました。続く本編の遅延は未解消です。補足試行で対象の検索結果が出なかった1回は、検索結果の表示を待って再試行しました。今回の比較対象は1本の動画の再生前広告です。

**简体中文** · 沿用上次的搜索结果入口、全新未登录的日语配置、视口尺寸和静音设置。每种保护模式测三次，每次观察 12 秒。记录播放器显示广告状态时视频是否前进，以及从点击到正片播放位置前进的时间。关闭保护时，两款浏览器三次均播放片头广告。开启保护时均为零次。Browser 在 12 秒内开始播放正片的次数从上次的 1/3 提升到 2/3（7.62 / 11.38 秒）。Brave 为 3/3，耗时中位数为 2.45 秒。中位数只计观察窗口内成功的播放。Browser 追加两次 20 秒观察均未出现广告，正片有 2/2 次开始播放（2.57 / 11.03 秒）。另一次网络跟踪中，连接建立很快，播放器仍在一次视频数据传输完成后等待了 4.6 秒才发起下一次请求。剩余启动延迟仍待解决。一次追加试验未找到目标搜索结果，等待结果显示后重试。本次对比仅涵盖一个视频的片头广告。

### YouTube startup and server wait · YouTube の再生開始とサーバーの待機指定 · YouTube 启动与服务器等待

2026-12-24 JST · macOS 27.3 · 1366 × 768 · Browser Release · Brave 1.101.67 Standard · [Trial data · 測定データ · 测试数据](YouTubePlaybackWaitComparison.csv)

**English** · In an instrumented Browser visit, the first `videoplayback` response arrived 69 ms after the request. Its SABR response supplied a 4,000 ms `backoff_time_ms` and no media. The player sent the next media request roughly 4.2 seconds after those headers. Media Source received its first data after that request. Brave also received a backoff instruction in the instrumented visit. Its player made separate player API requests before its second media request, so the two visits do not establish why Brave obtained a new playback response earlier. [SABR field definitions](https://github.com/LuanRT/googlevideo/blob/main/protos/video_streaming/next_request_policy.proto)

**日本語** · 通信を計測した Browser の試行では、最初の `videoplayback` 要求から69ミリ秒で応答が届きました。SABR 応答には動画データがなく、`backoff_time_ms` で4,000ミリ秒の待機が指定されていました。次の動画データ要求は応答ヘッダーから約4.2秒後で、Media Source に初めてデータが届いたのはその後でした。Brave の計測でも待機指定を確認し、次の動画データ要求の前に別のプレーヤー API 要求が発生しました。Brave が早く次の再生応答を得た理由は、この計測だけでは特定できません。 [SABR のフィールド定義](https://github.com/LuanRT/googlevideo/blob/main/protos/video_streaming/next_request_policy.proto)

**简体中文** · 在带网络跟踪的 Browser 测试中，首个 `videoplayback` 请求在 69 毫秒后收到响应。SABR 响应没有视频数据，`backoff_time_ms` 指定等待 4,000 毫秒。播放器在收到响应头约 4.2 秒后发出下一个视频请求，随后才将数据送入 Media Source。Brave 的跟踪也记录到了等待指令，其播放器在第二次视频请求前还发出了播放器 API 请求。仅根据这两次跟踪，无法确定 Brave 更早获得新播放响应的原因。 [SABR 字段定义](https://github.com/LuanRT/googlevideo/blob/main/protos/video_streaming/next_request_policy.proto)

**English** · The browser used to buffer the entire `get_watch` JSON response. WebShield now sends each complete top-level player object downstream as soon as its ad metadata is removed. The stream test holds the response tail until the filtered object is read. WebDriver verifies the same path with protection on, off and a site exception. All 32 WebShield tests passed. The server’s SABR timing still applies.

**日本語** · 従来は `get_watch` の JSON 応答全体を受け取ってから処理していました。WebShield は、トップレベルの再生情報を読み終えるたびに広告枠を除去し、その部分をすぐプレーヤーに渡します。後続データが未着でも先に読み取れることをテストし、WebDriver で保護オン・オフとサイト例外も確認しました。WebShield の32件もすべて合格しました。サーバーが指定する SABR の待機時間は引き続き適用されます。

**简体中文** · 此前 Browser 会先接收完整的 `get_watch` JSON 响应。现在 WebShield 每读完一个顶层播放器对象，就移除广告位并立即向播放器交付。流式测试确认后续数据尚未到达时即可读取过滤后的对象，WebDriver 也覆盖开启、关闭保护及网站例外。WebShield 的 32 项测试全部通过。服务器指定的 SABR 等待时间仍然生效。

| Mode · 設定 · 设置 | Pre-roll played · 再生前広告が再生 · 播放片头广告 | Main video started · 本編が再生 · 播放正片 | Median main start · 本編開始の中央値 · 正片开始时间中位数 |
| --- | ---: | ---: | ---: |
| Browser · Off | 3/3 | 0/3 | — |
| Browser · On | 0/3 | 3/3 | 10.62 s |
| Brave · Off | 3/3 | 0/3 | — |
| Brave · On | 0/3 | 3/3 | 2.18 s |

**English** · Three visits per mode used the previous Vivaldi tutorial, opened from YouTube search with fresh signed-out Japanese profiles, muted playback and a 12-second window. Start times are measured from the search-result click. The median includes successful starts only. Browser started the main video within 12 seconds in 3/3 trials (10.46 / 10.62 / 11.16 s). Brave started in 3/3 (2.10 / 2.18 / 2.26 s). Browser completed three starts within the window, compared with two in the previous run. The timings did not establish a faster start or close the gap with Brave.

**日本語** · 前回と同じ Vivaldi の解説動画を、YouTube の検索結果から開きました。日本語設定の新規未ログインプロファイルと消音再生を使い、各条件で3回ずつクリックから12秒間観測しました。中央値は12秒以内に本編が始まった回から算出しました。12秒以内に本編が始まったのは、Browser が 3/3 回（10.46 / 10.62 / 11.16 秒）、Brave が 3/3 回（2.10 / 2.18 / 2.26 秒）でした。 Browser の12秒以内の再生開始は前回の2回から3回に増えました。開始時間の短縮は確認できず、Brave との差も残りました。

**简体中文** · 从 YouTube 搜索结果打开与上次相同的 Vivaldi 教程。使用全新未登录的日语配置和静音播放，每种设置测三次，点击后观察 12 秒。中位数仅纳入观察窗口内成功开始播放正片的测试。Browser 有 3/3 次在 12 秒内开始正片（10.46 / 10.62 / 11.16 秒），Brave 为 3/3 次（2.10 / 2.18 / 2.26 秒）。 Browser 在 12 秒内成功启动的次数由上次的两次增至三次。此次未确认启动时间缩短，与 Brave 仍有差距。

### YouTube startup request timing · YouTube の再生開始時の要求順序 · YouTube 启动时的请求顺序

2026-12-24 JST · macOS 27.3 · 1366 × 768 · Browser Release · Brave 1.101.67 Standard · [Trial data · 測定データ · 测试数据](YouTubeStartupRequestComparison.csv)

**English** · A timing trace reproduced the difference seen in the previous comparison. Brave received its first media response at 0.730 s, sent a separate player API request 21 ms later, and requested media again at 1.251 s. The main video began at 2.17 s. In Browser, the first media response arrived at 0.912 s. The next media request was at 10.097 s and the main video began at 10.41 s. These are observations from one instrumented visit per browser. The trace shows where the paths diverged. The trigger for Brave’s separate player request remains unverified.

**日本語** · サーバーの待機指定を確認した前回に続き、要求の時刻だけを再計測しました。Brave では最初の動画データ応答が0.730秒に届き、21ミリ秒後に別のプレーヤー API を要求し、1.251秒で再度動画データを要求しました。本編は2.17秒で始まりました。Browser では最初の動画データ応答が0.912秒に届き、次の要求は10.097秒、本編開始は10.41秒でした。通信を計測した各1回の結果です。要求の順序の違いを確認しましたが、Brave で別のプレーヤー API 要求が起きるきっかけは特定できませんでした。

**简体中文** · 在上次确认服务器等待指令后，本次再次记录了请求时间。Brave 在 0.730 秒收到首个视频数据响应，21 毫秒后发出独立的播放器 API 请求，在 1.251 秒再次请求视频数据，正片在 2.17 秒开始。Browser 在 0.912 秒收到首个视频数据响应，下一次视频请求在 10.097 秒发出，正片在 10.41 秒开始。这是两款浏览器各一次带跟踪的结果，显示了请求顺序的差异。Brave 发出独立播放器 API 请求的触发条件仍未确认。

**English** · WebShield now skips decoding and parsing objects in the `get_watch` stream when they contain no top-level player fields. This forwards the original bytes for unrelated objects and avoids a copy when a player object arrives in one chunk. A local test previously parsed a 512 KiB continuation and the player object. It now parses just the player object, including when its name is JSON-escaped. The 32 WebShield tests and the WebDriver suite passed. The server’s playback controls remain in effect.

**日本語** · WebShield は `get_watch` のストリームで、再生情報を含まないオブジェクトのデコードと JSON 解析を省き、受信したバイト列を渡すようになりました。再生情報が1チャンクに収まる場合のコピーも省きました。ローカルテストでは従来解析していた約512 KiBの後続データが処理対象から外れ、キーがエスケープされた再生情報の広告枠は引き続き除去できました。WebShield の32件と WebDriver 統合テストが合格しました。サーバーの再生制御は引き続き適用されます。

**简体中文** · WebShield 现在跳过对 `get_watch` 流中不含顶层播放器字段的对象进行解码和 JSON 解析，直接转发原始字节。播放器对象只有一个数据块时也省去复制。使用约 512 KiB 后续数据的本地测试确认了这项优化，并验证键名经过 JSON 转义时仍能过滤广告位。WebShield 的 32 项测试和 WebDriver 集成测试均已通过。服务器的播放控制继续生效。

| Mode · 設定 · 设置 | Pre-roll played · 再生前広告が再生 · 播放片头广告 | Main video started · 本編が再生 · 播放正片 | Median main start · 本編開始の中央値 · 正片开始时间中位数 |
| --- | ---: | ---: | ---: |
| Browser · Off | 3/3 | 0/3 | — |
| Browser · On | 0/3 | 3/3 | 5.67 s |
| Brave · Off | 3/3 | 0/3 | — |
| Brave · On | 0/3 | 3/3 | 2.15 s |

**English** · The paired test used the same Vivaldi tutorial and search-result click, fresh signed-out Japanese profiles, muted playback, and three 12-second visits per mode. The median includes successful starts only. Browser’s median was 5.67 seconds, compared with 10.62 seconds in the previous run. Brave’s median was 2.15 seconds, compared with 2.18 seconds previously. The local optimization removes parsing work. The live runs do not establish a sustained improvement in Browser startup time. One protected Brave attempt produced no usable measurement and was repeated under the same conditions.

**日本語** · 前回と同じ Vivaldi の解説動画を検索結果から開き、日本語設定の新規未ログインプロファイルで消音再生しました。保護設定ごとに各3回、クリック後12秒間観測し、中央値はその間に始まった回から算出しました。開始時間の中央値は Browser が 5.67 秒（前回 10.62 秒）、Brave が 2.15 秒（前回 2.18 秒）でした。ローカル処理は減りましたが、実サイトでの再生開始が継続して短くなることは確認できませんでした。保護オンの Brave で計測結果が取れなかった1回は、同条件で再試行しました。

**简体中文** · 使用上次相同的 Vivaldi 教程和搜索结果入口，全新未登录的日语配置，静音播放。每种设置测三次，点击后观察 12 秒，中位数仅纳入在观察窗口内开始播放正片的试验。Browser 的启动中位数为 5.67 秒（上次 10.62 秒），Brave 为 2.15 秒（上次 2.18 秒）。减少了本地解析工作，但实测尚未确认启动时间得到持续改善。Brave 开启保护的一次试验未获得有效数据，已在相同条件下重试。

## Built-in security and privacy · ブラウザー本体のセキュリティとプライバシー · 浏览器内置安全与隐私

**English** · Use Brave Desktop’s default protections and Chromium’s site isolation design as references. Start on macOS and compare each defense under the same conditions. The target covers hostile web pages and downloads, phishing, cross-site tracking, and limiting the privileges of a renderer even if it is compromised. [Brave Shields](https://brave.com/shields/) · [Brave’s privacy policy](https://brave.com/privacy/browser/) · [Chromium site isolation](https://www.chromium.org/developers/design-documents/site-isolation/)

**日本語** · Brave デスクトップ版の標準保護と Chromium のサイト分離設計を参照し、まず macOS で保護項目ごとに同じ条件で比較する。悪意あるページやダウンロード、フィッシング、サイト横断追跡に備え、レンダラーが侵害された場合も権限をそのプロセスに閉じ込める。 [Brave Shields](https://brave.com/shields/) · [Brave のプライバシーポリシー](https://brave.com/privacy/browser/) · [Chromium のサイト分離](https://www.chromium.org/developers/design-documents/site-isolation/)

**简体中文** · 以 Brave 桌面版的默认保护和 Chromium 的站点隔离设计为参考，优先在 macOS 上逐项对照验证。目标涵盖恶意网页和下载、网络钓鱼、跨站跟踪，并在渲染进程被攻陷时限制其权限。 [Brave Shields](https://brave.com/shields/) · [Brave 隐私政策](https://brave.com/privacy/browser/) · [Chromium 站点隔离](https://www.chromium.org/developers/design-documents/site-isolation/)

### Post-quantum TLS · 耐量子 TLS · 后量子 TLS

| Status | English | 日本語 | 简体中文 |
| --- | --- | --- | --- |
| 🟢 [Done] | RequestServer offers `X25519MLKEM768` first with compatible OpenSSL 3.5+ providers. It also sends an `X25519` key share for servers that only support classical key exchange. A provider without the hybrid group can skip that entry. | RequestServer は対応する OpenSSL 3.5 以降のプロバイダーで `X25519MLKEM768` を優先する。従来方式のみのサーバー向けに `X25519` の鍵共有も送信し、ハイブリッド方式を提供しないプロバイダーではその項目を省く。 | RequestServer 在兼容的 OpenSSL 3.5 及更高版本的提供程序上优先提供 `X25519MLKEM768`，同时发送 `X25519` 密钥份额以连接仅支持传统密钥交换的服务器。提供程序缺少混合组时会跳过该项。 |
| 🟢 [Done] | On macOS with OpenSSL 3.6.5, the server confirmed hybrid negotiation when it offered the hybrid group and classical negotiation when it offered X25519 alone. All 180 RequestServer tests passed. | macOS の OpenSSL 3.6.5 で、対応サーバーではハイブリッド方式、X25519 のみのサーバーでは従来方式が選ばれたことをサーバー側で確認。RequestServer 全180件に合格した。 | 在 macOS 的 OpenSSL 3.6.5 上，服务端确认支持混合组时协商到混合方式，仅支持 X25519 时协商到传统方式。RequestServer 全部 180 项测试通过。 |
| 🟢 [Done] | The rebuilt macOS Browser loaded local HTTPS pages from two TLS 1.3 servers restricted to `X25519MLKEM768` and `X25519`, respectively. | 再ビルドした macOS 版 Browser で、鍵交換を `X25519MLKEM768` と `X25519` にそれぞれ限定したローカル TLS 1.3 サーバーの HTTPS ページを表示できた。 | 重新构建的 macOS 版 Browser 成功加载了两个本地 TLS 1.3 服务器的 HTTPS 页面，服务器分别仅允许 `X25519MLKEM768` 和 `X25519`。 |
| 🟢 [Done] | macOS Browser loaded pages over HTTP/3 from Caddy servers restricted to `X25519MLKEM768` and `X25519` in separate cases. The same WebDriver test can run on Linux. | macOS 版 Browser が、鍵交換を `X25519MLKEM768` と `X25519` にそれぞれ限定した Caddy サーバーから、HTTP/3 でページを読み込んだ。同じ WebDriver テストを Linux でも実行できる。 | macOS 版 Browser 分别通过 HTTP/3 加载了 Caddy 页面，服务器分别仅允许 `X25519MLKEM768` 和 `X25519`。相同的 WebDriver 测试可在 Linux 上运行。 |
| ⭕️ [Pending] | Run TLS 1.3 and HTTP/3 checks on Linux hardware. The shared RequestServer implementation is in place, and the Linux Flatpak recipe specifies OpenSSL 3.6.5 and ngtcp2. | Linux 実機で TLS 1.3 と HTTP/3 を検証する。RequestServer の共通実装は適用済みで、Linux の Flatpak ビルドは OpenSSL 3.6.5 と ngtcp2 を指定している。 | 在 Linux 真机上验证 TLS 1.3 和 HTTP/3。RequestServer 共用实现已就绪，Linux Flatpak 构建配置指定 OpenSSL 3.6.5 和 ngtcp2。 |

[HTTP/3 WebDriver test · HTTP/3 の WebDriver テスト · HTTP/3 WebDriver 测试](../Tests/LibWebView/test-webdriver-post-quantum-http3.py) · [Caddy TLS curves](https://caddyserver.com/docs/caddyfile/directives/tls#curves) · [Linux Flatpak](../Meta/CMake/flatpak/org.ladybird.Ladybird.json)

PQC Kit's interoperability checks informed the test design. OpenSSL implements the standardized TLS group. This entry covers session key agreement, while server identity still depends on certificate verification and the peer's certificate. [RFC 10024](https://datatracker.ietf.org/doc/html/rfc10024) · [OpenSSL groups](https://docs.openssl.org/3.5/man3/SSL_CTX_set1_groups_list/)

テスト設計は PQC Kit の相互運用検証を参考にした。標準の TLS 鍵交換グループには OpenSSL の実装を使用する。対象はセッション鍵の合意であり、サーバーの認証は従来どおり相手の証明書を検証する。 [RFC 10024](https://datatracker.ietf.org/doc/html/rfc10024) · [OpenSSL の鍵交換グループ](https://docs.openssl.org/3.5/man3/SSL_CTX_set1_groups_list/)

测试设计参考了 PQC Kit 的互操作检查。标准 TLS 密钥交换组由 OpenSSL 实现。这一项覆盖会话密钥协商，服务器身份仍依赖对方证书及其验证结果。 [RFC 10024](https://datatracker.ietf.org/doc/html/rfc10024) · [OpenSSL 密钥交换组](https://docs.openssl.org/3.5/man3/SSL_CTX_set1_groups_list/)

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

## Protected video playback · DRM 動画の再生 · DRM 视频播放

Continue the common EME and media pipeline implementation on macOS and Linux. Widevine is the first production integration candidate because Google documents support on both systems. Use the provider's authorized CDM under its license. Amazon lists the browsers it supports and limits Linux playback to standard definition. [Widevine requirements](https://developers.google.com/widevine/drm/overview) · [Prime Video browser requirements](https://www.primevideo.com/help?csTools=&nodeId=GUX9FYHU5D8LC9EJ)

macOS と Linux で共通の EME と動画再生処理を進める。Google が両 OS での対応を案内している Widevine を本番統合の第一候補とし、利用許諾に基づく正規 CDM を使う。Prime Video は対応ブラウザを指定しており、Linux での画質は標準画質に制限される。 [Widevine の要件](https://developers.google.com/widevine/drm/overview) · [Prime Video のブラウザ要件](https://www.primevideo.com/help?csTools=&nodeId=GUX9FYHU5D8LC9EJ)

在 macOS 和 Linux 上并行实现通用 EME 与媒体管线。Google 公布了两个系统上的 Widevine 支持，因此优先评估集成，并按许可使用官方 CDM。Prime Video 公布了支持的浏览器，Linux 播放仅支持标清。 [Widevine 要求](https://developers.google.com/widevine/drm/overview) · [Prime Video 浏览器要求](https://www.primevideo.com/help?csTools=&nodeId=GUX9FYHU5D8LC9EJ)

| Status | English | 日本語 | 简体中文 |
| --- | --- | --- | --- |
| 🟢 [Done] | Validate container, codec and track type during EME configuration selection. Report encrypted playback as unavailable in Media Capabilities until a playback backend exists. | EME 設定の選択時にコンテナ、コーデック、トラック種別を検証する。再生バックエンドができるまで、Media Capabilities は暗号化動画を再生不可と返す。 | 在 EME 配置选择时校验容器、编解码器和轨道类型。在接入播放后端前，Media Capabilities 将加密播放报告为不可用。 |
| 🟢 [Done] | Implement shared `MediaKeys` and temporary Clear Key sessions with `keyids` initialization, license request events, JWK responses, key status and session cleanup. Keep license keys in memory for the session. | 共通の `MediaKeys` と Clear Key 一時セッションを実装。初期化データ `keyids`、ライセンス要求イベント、JWK 応答、鍵状態、セッションの終了処理に対応し、鍵はセッションのメモリ内に保持する。 | 实现通用 `MediaKeys` 和 Clear Key 临时会话，支持 `keyids` 初始化、许可证请求事件、JWK 响应、密钥状态与会话清理。密钥仅保存在会话内存中。 |
| 🟢 [Done] | Carry ciphertext, key ID, IV and subsample sizes for fragmented MP4 `cenc` with inline `senc` into the media process. Validate the metadata and stop before ordinary decoders when the CDM is unavailable. | 断片化 MP4 の `cenc` で、`tenc` の鍵 ID、`senc` の IV とサブサンプルサイズ、暗号化データをメディアプロセスへ渡す。メタデータを検証し、CDM が使えない場合は通常デコーダーの手前で停止する。 | 对包含内联 `senc` 的分片 MP4 `cenc`，将密文、密钥 ID、IV 和子样本大小传给媒体进程。验证元数据，CDM 不可用时在普通解码器前停止。 |
| 🟢 [Done] | Attach and detach `MediaKeys` through `HTMLMediaElement.setMediaKeys()`. Deliver `pssh` from MP4 initialization headers and MSE fragments through `encrypted` events. Clear Key temporary sessions turn Common SystemID version 1 data into license requests. | `HTMLMediaElement.setMediaKeys()` で `MediaKeys` を関連付け・解除できるようにした。MP4 の初期化ヘッダーと MSE フラグメントの `pssh` を `encrypted` イベントで通知する。Clear Key 一時セッションは Common SystemID バージョン1からライセンス要求を生成する。 | 通过 `HTMLMediaElement.setMediaKeys()` 关联和解除 `MediaKeys`。使用 `encrypted` 事件传递 MP4 初始化头和 MSE 分片中的 `pssh`。Clear Key 临时会话使用 Common SystemID 版本 1 数据生成许可证请求。 |
| 🟢 [Done] | Report `waitingforkey` when an encrypted sample blocks playback. Preserve the encrypted payload and its metadata when MSE reissues a codec configuration. Redact initialization data for CORS-cross-origin media. | 暗号化サンプルで再生が止まると `waitingforkey` を通知する。MSE がコーデック設定を再送する際も暗号化データとメタデータを保持する。CORS 上で別オリジンにあたるメディアの初期化データは公開しない。 | 加密样本阻塞播放时触发 `waitingforkey`。MSE 重新传递编解码器配置时保留加密数据及其元数据。对于 CORS 跨源媒体，隐藏初始化数据。 |
| 🟠 [Next] | Resume blocked playback when a connected CDM has a usable key. Expand sample handling to `cbcs`, external sample auxiliary data and key rotation. | 接続した CDM で鍵が利用可能になったら、待機中の再生を再開する。`cbcs`、外部のサンプル補助情報、鍵ローテーションに対応する。 | 在已连接的 CDM 获得可用密钥后恢复等待中的播放。扩展样本处理，支持 `cbcs`、外部样本辅助数据和密钥轮换。 |
| ⭕️ [Pending] | Obtain the provider license, SDK and CDM for the target builds. Integrate the CDM in an isolated helper. Scope sessions to the origin and profile, and honor the provider's output protection and capture rules. | 対象ビルド向けの利用許諾、SDK、CDM を取得後、分離した補助プロセスへ接続する。セッションをオリジンとプロファイルに分離し、提供元の出力保護とキャプチャ制御に従う。 | 取得目标构建所需的许可、SDK 和 CDM 后，将 CDM 接入独立辅助进程。按来源和用户配置隔离会话，并遵守供应商的输出保护及采集规则。 |
| ⭕️ [Pending] | Verify playback, seek, license renewal and output restrictions with authorized service access, starting on macOS. Follow the macOS checks with Linux hardware testing. | 利用許可のあるサービス環境で、再生、シーク、ライセンス更新、出力制限を macOS から確認する。macOS での検証後に Linux 実機で検証する。 | 在获得授权的服务环境中，先在 macOS 验证播放、定位、许可证续期和输出限制，再进行 Linux 真机测试。 |

**Prime Video.** Real playback is pending the authorized Widevine SDK and CDM for Browser, the protected playback path and output policy implementation, and a successful license and playback test with authorized Prime Video access. Keep `com.widevine.alpha` unavailable during this work. The Clear Key session tests exercise the Web API with synthetic license data.

**Prime Video。** Browser 向けに許諾された Widevine SDK と CDM、出力保護を含む再生経路、正規にアクセスできる Prime Video 環境でのライセンス取得と再生確認が揃うまで実再生は保留。検証が済むまで `com.widevine.alpha` は公開しない。Clear Key のセッションテストは合成ライセンスで Web API を検証する。

**Prime Video。** 实际播放等待 Browser 获授权的 Widevine SDK 和 CDM、包含输出保护的播放路径，以及在获授权的 Prime Video 环境中完成许可证获取和播放验证。在此期间不开放 `com.widevine.alpha`。Clear Key 会话测试使用合成许可证验证 Web API。

**macOS verification.** The five targeted WPT files passed all 13 subtests. All 24 selected files matched their expectations, including regular MP4 regressions and a synthetic CENC test for direct media, MSE, and origin restrictions. LibMedia passed all 864 tests and MediaServer passed all 404. The general Media Capabilities WPT retains one known color-space failure. [Upstream WPT revision](https://github.com/web-platform-tests/wpt/tree/078ddfbdf50e1444e3de9f3f47de93bee84e28c0/encrypted-media)

**macOS での検証。** 対象 WPT 5ファイルの13項目がすべて合格した。通常の MP4 の回帰テストと、通常の動画ソース・MSE・オリジン制限を確認する合成 CENC テストを含む、対象24ファイルが期待値に一致した。LibMedia は864件、MediaServer は404件が合格した。一般の Media Capabilities WPT には既知の色空間テスト1件の失敗が残る。 [上流 WPT のリビジョン](https://github.com/web-platform-tests/wpt/tree/078ddfbdf50e1444e3de9f3f47de93bee84e28c0/encrypted-media)

**macOS 验证。** 5 个目标 WPT 文件的 13 项子测试全部通过。所选 24 个文件均符合预期，其中包括普通 MP4 回归测试，以及验证直接媒体源、MSE 和跨源限制的合成 CENC 测试。LibMedia 的 864 项测试和 MediaServer 的 404 项测试全部通过。通用 Media Capabilities WPT 仍有一项已知的色彩空间失败。 [上游 WPT 版本](https://github.com/web-platform-tests/wpt/tree/078ddfbdf50e1444e3de9f3f47de93bee84e28c0/encrypted-media)

## Interface languages · 表示言語 · 界面语言

| Status | English | 日本語 | 简体中文 |
| --- | --- | --- | --- |
| 🟢 [Done] | Choose English, Japanese or Simplified Chinese for browser menus and built-in pages. | メニューと内蔵ページの表示を英語・日本語・簡体字中国語から選択。 | 支持为浏览器菜单和内置页面选择英语、日语或简体中文。 |
| 🔴 [Later] | Extend coverage to diagnostic details and less common dialogs. | 診断の詳細や使用頻度の低いダイアログに翻訳範囲を拡大。 | 扩展对诊断详情和低频对话框的翻译覆盖。 |
