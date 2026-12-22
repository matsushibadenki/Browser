# Browser roadmap · ブラウザのロードマップ · 浏览器路线图

## Performance · 性能 · 性能

| Status | English | 日本語 | 简体中文 |
| --- | --- | --- | --- |
| 🟢 [Done] | Run opt-in dedicated workers in jillclimb. Keep page JavaScript on LibJS JIT. | 指定した専用 Worker で jillclimb を実行。ページの JavaScript は LibJS JIT で実行。 | 指定的专用 Worker 使用 jillclimb，网页 JavaScript 使用 LibJS JIT。 |
| 🟢 [Done] | Run Number arithmetic and comparisons directly even after the jillclimb heap is initialized. | jillclimb のヒープ初期化後も Number の演算と比較を直接実行。 | jillclimb 堆初始化后直接执行 Number 运算与比较。 |
| 🟢 [Done] | Establish a Speedometer 3.1 baseline across five macOS browsers. | macOS 上の5ブラウザで Speedometer 3.1 の基準値を測定。 | 测量五款 macOS 浏览器的 Speedometer 3.1 基准成绩。 |
| 🟢 [Done] | Profile Perf Dashboard and TodoMVC-Vue, reuse ICU word iterators, and remove the JIT's liveness seed sort. | 2スイートの実行をプロファイルし、ICU の単語境界イテレータを再利用。JIT の生存解析で開始点のソートを省略。 | 分析两个项目的运行，复用 ICU 单词边界迭代器，并省去 JIT 活跃性分析起点的排序。 |
| 🟠 [Next] | Investigate callbacks targeting inactive documents during the full Speedometer run. | Speedometer の全スイート実行中に、非アクティブな文書へのコールバックが発生する経路を調べる。 | 排查完整运行 Speedometer 时发生的非活动文档回调。 |
| 🟠 [Next] | Measure jillclimb compilation, realm startup and bytecode execution separately on arithmetic, object and promise workloads. | 数値演算、オブジェクト操作、Promise で、コンパイル・実行環境の初期化・実行を個別に計測する。 | 对算术、对象操作与 Promise 分别测量编译、运行环境初始化和执行耗时。 |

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

## Interface languages · 表示言語 · 界面语言

| Status | English | 日本語 | 简体中文 |
| --- | --- | --- | --- |
| 🟢 [Done] | Choose English, Japanese or Simplified Chinese for browser menus and built-in pages. | メニューと内蔵ページの表示を英語・日本語・簡体字中国語から選択。 | 支持为浏览器菜单和内置页面选择英语、日语或简体中文。 |
| 🔴 [Later] | Extend coverage to diagnostic details and less common dialogs. | 診断の詳細や使用頻度の低いダイアログに翻訳範囲を拡大。 | 扩展对诊断详情和低频对话框的翻译覆盖。 |
