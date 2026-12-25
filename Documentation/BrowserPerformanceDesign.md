# macOS と Linux の高速化設計 · Browser performance design · 浏览器性能设计

[日本語](#ja) · [English](#en) · [简体中文](#zh) · [Roadmap](BrowserRoadmap.md) · [CSV](Speedometer31M4Workloads.csv)

## 実測から決める優先順位 · Priorities from measurements · 根据实测安排优先级

Speedometer 3.1 · Apple M4 · macOS 27.3 · 3 runs × 10 iterations · ms

| Workload | Browser (ladybird) | Chrome | Brave | Browser − Chrome |
| --- | ---: | ---: | ---: | ---: |
| React-Stockcharts-SVG | 93.62 | 45.39 | 48.88 | +48.23 |
| Perf-Dashboard | 57.52 | 24.93 | 26.34 | +32.59 |
| Charts-observable-plot | 59.67 | 29.18 | 30.74 | +30.49 |

[既存の測定条件とバージョン · Original baseline and versions · 原始测试条件和版本](BrowserRoadmap.md#apple-m4-baseline--apple-m4-の実測--apple-m4-基准成绩)

[全20項目の各回平均と中央値 · Session means and medians for all 20 workloads · 全部 20 项的各轮均值及中位数](Speedometer31M4Workloads.csv)

## 実行経路 · Execution paths · 执行路径

| 対象 · Area · 模块 | 共通 · Shared · 共用 | macOS | Linux |
| --- | --- | --- | --- |
| JS / Wasm | [LibJS JIT](../Libraries/LibJS/JIT/ARCHITECTURE.md) · [LibWasm JIT](../Libraries/LibWasm/JIT/ARCHITECTURE.md) | arm64 / x86-64 | x86-64 / arm64 |
| CSS / SVG / Canvas 2D | [LibWeb](LibWebFromLoadingToPainting.md) → [Skia Ganesh](../Services/Compositor/SkiaBackendContext.cpp) | Metal / CPU | Vulkan / CPU |
| WebGL 1 / 2 | [ANGLE](../Services/Compositor/OpenGLContext.cpp) | Metal | OpenGL / EGL |
| WebGPU 🔴 [Later] | [wgpu-core + Naga](https://github.com/gfx-rs/wgpu) | Metal | Vulkan |
| 合成 · Presentation · 合成 | [Compositor](../Services/Compositor/Rust/src/presenting/mod.rs) | [IOSurface / Core Animation](../Services/Compositor/Rust/src/window_server/mod.rs) | [DMA-BUF / Wayland](../UI/Qt/WaylandPageSurface.cpp), Qt / X11 |
| 動画 · Video · 视频 | [LibMediaCodecs](../Libraries/LibMediaCodecs/Rust/src/decoder_registrations.rs) · FFmpeg / dav1d | VideoToolbox | VA-API / Vulkan Video |
| 通信 · Network · 网络 | [RequestServer](../Services/RequestServer/Rust/src/) · libcurl / OpenSSL | HTTP/2, HTTP/3 | HTTP/2, HTTP/3 |

<a id="ja"></a>

## 日本語

**応答性・メモリ効率・省エネを最優先にする。** 入力から画面更新までの時間に加え、起動、ページ表示、動画開始、書き出しに必要なメモリとエネルギーを評価する。
長時間保持されるキャッシュやバッファに上限を設け、再生成できる未使用データを優先して解放する。バックグラウンドでは不要な描画と起床を減らし、再表示時の応答、再生中の音声、ダウンロード、未保存の入力を守る。
上表は設計上の候補を含む。実際に選ばれた経路をビルドと端末ごとに記録する。WebGPU は未実装。

### 1. 最初に何を調べるか

上位3項目は過去の Mac 計測で、各回の平均の中央値を Chrome との時間差順に並べた。
相対差が最大の Perf-Dashboard と、時間差が最大の React-Stockcharts-SVG を区別する。
これらの時間には JavaScript や DOM 操作も含まれる。GPU 単体の処理時間は別途測る。

1. 現行リリースで SVG の初回描画、移動、拡大を別々に記録する。Perf-Dashboard の範囲選択と Observable Plot のグラフ再生成でも同じ計測を行う。
2. 入力、JS、スタイル再計算、レイアウト、描画命令の発行、GPU 実行、表示の各時点を関連付ける。並列に進む時間は重複計上しない。
3. JS の待ちが長ければ JIT のコンパイル待ち・最適化解除・GC 停止を調べる。レイアウトが長ければ変更のない SVG 要素の再計算数を調べる。描画が長ければパスの再構築数とタイルの再描画面積を測る。
4. 最も時間のかかる経路を一つずつ修正する。SVG の再利用は変形、クリップ、ストローク、参照先、フォントと倍率の変更をテストし、座標取得とヒットテストも照合する。

### 2. 描画と GPU の同期

[既存のプロセス分離](ProcessArchitecture.md)を維持する。WebContent は DOM と描画命令を扱い、GPU プロセスがリソースを所有する。
既存の表示面プールに所有者、世代、色空間、更新範囲、書き込み完了と読み取り終了の情報を関連付ける。
表示中の面を上書きせず、メモリ上限に達したら発行側を抑制する。入力イベントや API から観測できる描画操作は捨てない。

- **Canvas 2D** — [CanvasHost](../Services/Compositor/CanvasHost.cpp) は通常の直接表示と、別の面へコピーする経路を持つ。
  `willReadFrequently` の CPU 描画を維持し、[全面コピー](../Services/Compositor/PaintingSurface.cpp)の回数と転送量を測る。
  3840 × 2160、4 バイト/画素の全面転送は 1 回約 31.6 MiB。毎秒60回なら約 1.85 GiB/s 相当の画素量になる。
  部分更新では転送先の前回の世代以降の変更領域をすべて合成する。初回、履歴欠落、サイズ・色空間変更、効果範囲不明時は全面更新する。
- **Linux WebGL** — `OpenGLContext::flush_drawing_buffer()` の `glFinish()` で CPU が待つ時間を測る。
  同じ GPU で形式・配置・同期機能が揃う場合に限り、ANGLE の描画完了を EGL のフェンス FD で渡し、Skia の Vulkan キューで待つ。
  逆方向にも読み取り完了を伝え、所有権移転と画像レイアウト遷移を確認してから再利用する。Wayland への引き渡しと解放は別に追跡する。
  拡張非対応時は現行の同期を使う。途中で失敗した面は完了確認まで隔離し、安全に復旧できなければコンテキストを再作成する。
- **macOS WebGL** — 共有面の `eglWaitUntilWorkScheduledANGLE` と IOSurface を維持する。スケジュール待ち、GPU 完了、Core Animation への引き渡しを別に測る。
  両 OS で読み戻し、MSAA、`preserveDrawingBuffer`、リサイズ、複数タブとコンテキスト喪失を試す。
- **WebGPU** — Rust の合成処理と接続しやすい wgpu-core と Naga を第一候補にする。
  非公開の試作で計算結果の読み戻し、三角形の描画、合成面との共有を順に検証する。
  LibWeb の Window・Worker 用バインディングから命令をまとめて渡し、GPU 側で所有者・世代・長さ・上限を検証する。
  未初期化領域の読み出しを防ぎ、端末喪失時には保留中の処理を仕様どおり終了させる。
  相互運用に大量のコピーが必要なら Dawn と同じ負荷で比較する。既定で両方を組み込まない。

### 3. ブラウザ全体で待ち時間を減らす

| 領域 | 試す変更 | 判断材料 |
| --- | --- | --- |
| 起動・タブ・ストレージ | 初回表示に不要な復元と DB 処理を遅延し、非表示タブのキャッシュを優先回収 | 起動から入力可能まで、復帰時間、メモリピーク、書き込みの耐久性 |
| 通信・広告保護・ダウンロード | サイト分離を守って接続を再利用し、表示に必要な要求を優先。フィルターとディスク書き込みの待ちを分離 | 最初の応答、主要コンテンツ表示、持続転送速度、遮断結果 |
| JS・Wasm・CSS・文字 | 既存の並列 JIT と GC の競合を測り、再計算範囲と文字整形キャッシュの無効化を絞る | 入力遅延、GC 停止、再計算要素数、3言語の改行・字形 |
| 画像・動画・音声 | 表示寸法に合わせた画像デコード、映像の共有面利用、音声再サンプリング時のバッファ再利用 | 最初の映像、コマ落ち、音切れ、同期ずれ、色と出力品質 |
| 印刷・PDF・SVG | レイアウトとベクター命令を共有し、プレビューは表示ページを優先。書き出しは原寸で処理 | 初回プレビュー、総時間、ページ数、印刷参照 WPT と高解像度出力 |
| ビルド | 既存の PGO・LTO を OS と CPU 別に比較し、学習に使わないサイトでも検証 | 起動、応答時間、バイナリ容量、消費電力 |

### 4. 採用条件

下記の共通手順で変更前後を交互に測る。対象に応じて応答時間、メモリ、消費エネルギーのいずれかを主指標に選ぶ。暫定目標は主指標で 5% 以上の改善、他の主要指標の悪化は 3% 以内。
速度が向上しても、メモリやエネルギー消費がこの範囲を超えて悪化する場合は既定化を見送る。ばらつきが差を上回る場合は再測定し、計測できない指標は未測定と記録する。描画不一致、広告保護の後退、クラッシュ、メモリ漏れがあれば既定化しない。
オープンソースの共通処理から OS 提供の API とドライバーを分離する。新規依存は導入時にライセンスと配布条件を確認し、README と配布物の表示を更新する。

<a id="en"></a>

## English

**Make responsiveness, memory efficiency and energy efficiency the top priorities.** Measure input-to-update latency and track the memory and energy used for startup, page loads, media startup and exports.
Bound long-lived caches and buffers and reclaim unused data that can be regenerated first. Reduce unnecessary background painting and wakeups. Protect tab resume latency, active audio, downloads and unsaved input.
The table includes proposed paths. Record the actual backend for every build and device. WebGPU is unimplemented.

### 1. First investigation

The table ranks historical Mac results by the absolute difference between medians of session means.
Perf-Dashboard had the largest relative gap and React-Stockcharts-SVG the largest elapsed time gap.
The workloads include JS and DOM work. Measure GPU time separately.

1. On a current release build, separate the SVG render, pan and zoom steps. Repeat for range selection in Perf-Dashboard and chart regeneration in Observable Plot.
2. Correlate input, JS, style, layout, display list publication, GPU execution and presentation. Count overlapping work only once on the critical path.
3. For JS delays, inspect JIT queue time, deoptimizations and GC pauses. For layout, count unchanged SVG elements revisited. For painting, measure path rebuilds and tile area repainted.
4. Change one bottleneck at a time. Test SVG reuse across transforms, clips, strokes, references, font and scale changes. Verify geometry queries and hit testing.

### 2. Graphics and synchronization

Preserve [process isolation](ProcessArchitecture.md). WebContent handles the DOM and drawing commands. The GPU process owns graphics resources.
Associate each pooled surface with its owner, generation, color space, damage, write completion and last reader release.
Apply backpressure at the memory limit. Protect displayed surfaces, input events and observable API operations.

- **Canvas 2D** — [CanvasHost](../Services/Compositor/CanvasHost.cpp) supports direct presentation and a separate copy path.
  Keep CPU painting for `willReadFrequently`. Count [full copies](../Services/Compositor/PaintingSurface.cpp) and bytes transferred.
  A 3840 × 2160 four-byte surface represents 31.6 MiB per copy, about 1.85 GiB/s at 60 copies per second.
  Accumulate damage since the destination's last generation. Refresh in full on first use, missing history, size or color space changes, or uncertain effect bounds.
- **Linux WebGL** — Time the CPU wait at `glFinish()` in `OpenGLContext::flush_drawing_buffer()`.
  Require matching devices, formats, modifiers and synchronization capabilities. Export an EGL fence FD after ANGLE renders and wait in Skia's Vulkan queue.
  Signal reader completion back to the producer. Verify ownership transfers and image layout transitions before reuse. Track Wayland submission and release separately.
  Retain existing synchronization when unsupported. Quarantine failed transfers until completion is certain, recreating the context if recovery is unsafe.
- **macOS WebGL** — Keep `eglWaitUntilWorkScheduledANGLE` and IOSurface for shared buffers. Measure scheduling, GPU completion and Core Animation handoff separately.
  Test readback, MSAA, `preserveDrawingBuffer`, resize, concurrent tabs and context loss on both systems.
- **WebGPU** — Start with wgpu-core and Naga to integrate with the Rust compositor. Privately prototype compute readback, triangle rendering and surface sharing in that order.
  Batch commands from Window and Worker bindings in LibWeb. Validate owner, generation, size and limits in the GPU process.
  Prevent uninitialized reads and settle pending operations according to the specification on device loss.
  If interop requires substantial copies, compare Dawn on the same workloads. Ship a single default implementation.

### 3. Other work

| Area | Experiment | Measures |
| --- | --- | --- |
| Startup, tabs, storage | Defer nonessential restore and DB work. Evict background tab caches first | Time to input, resume, peak memory, write durability |
| Network, protection, downloads | Reuse connections within isolation boundaries. Prioritize visible resources and separate filter and disk waits | First byte, main content display, sustained throughput, blocking outcomes |
| JS, Wasm, CSS, text | Measure contention between concurrent compilation and GC. Narrow invalidation of styles and shaping caches | Input delay, GC pause, affected elements, line breaks and glyphs in all three languages |
| Images, video, audio | Decode to display size where valid, share video surfaces and reuse resampling buffers | First frame, dropped frames, underruns, A/V drift, color and fidelity |
| Print, PDF, SVG | Reuse layout and vector commands, prioritize visible preview pages and retain full output resolution | First preview, total time, page count, print reference WPT and high-resolution output |
| Build | Compare existing PGO and LTO per OS and CPU on held-out sites | Startup, responsiveness, binary size, power |

### 4. Adoption

Alternate builds using the shared protocol below. Choose response time, memory, or energy as the primary metric for the change. Provisional targets are at least 5% improvement on the primary metric and at most 3% regression on other key metrics.
Keep faster changes off by default if memory or energy use regresses beyond the limit. Repeat noisy comparisons and record unavailable measurements. Reject visual errors, reduced protection, crashes or leaks.
Separate common open-source code from platform APIs and drivers. Review new dependency licenses and distribution terms when integrating them, then update README and shipped notices.

<a id="zh"></a>

## 简体中文

**将响应速度、内存效率和能效列为最高优先级。** 测量从用户输入到画面更新的延迟，评估启动、网页加载、媒体起播和导出所用的内存及能量。
限制长期缓存和缓冲区的大小，优先回收可重新生成的闲置数据。减少不必要的后台绘制和唤醒，保障标签页恢复速度、正在播放的音频、下载以及未保存的输入。
上表包含候选方案。每次测试均记录构建版本和设备实际使用的后端。WebGPU 尚未实现。

### 1. 首轮排查

上表使用以往的 Mac 数据，按各轮平均耗时的中位数与 Chrome 的绝对差值排序。
Perf-Dashboard 的相对差距最大，React-Stockcharts-SVG 的耗时差最大。
这些测试包含 JS 和 DOM 操作，需单独测量 GPU 时间。

1. 使用当前发布构建，分别记录 SVG 首次绘制、平移和缩放。对 Perf-Dashboard 的区间选择和 Observable Plot 的图表重建采用同一方法。
2. 关联输入、JS、样式计算、布局、绘制命令发布、GPU 执行和显示时间。关键路径上重叠的时间只计一次。
3. JS 耗时高时检查 JIT 排队、去优化和 GC 暂停。布局耗时高时统计重复计算的未变更 SVG 元素。绘制耗时高时统计路径重建次数和重绘图块面积。
4. 每次修正一个瓶颈。验证变换、裁剪、描边、引用、字体和缩放变化后的 SVG 复用，核对几何查询和命中测试。

### 2. 图形与同步

保留[进程隔离](ProcessArchitecture.md)。WebContent 负责 DOM 和绘制命令，GPU 进程管理图形资源。
为池中的表面记录所有者、版本、色彩空间、更新区域、写入完成和读取结束状态。
达到内存上限时限制生产速度，避免覆盖正在显示的表面，保留输入事件和 API 可观察到的操作。

- **Canvas 2D** — [CanvasHost](../Services/Compositor/CanvasHost.cpp) 支持直接显示和复制到独立表面。
  保留 `willReadFrequently` 的 CPU 绘制，统计[整面复制](../Services/Compositor/PaintingSurface.cpp)次数和传输量。
  3840 × 2160、每像素 4 字节时，每次约 31.6 MiB，每秒 60 次相当于约 1.85 GiB/s 的像素数据。
  合并目标表面上次更新以来所有版本的变更区域。首次使用、历史缺失、尺寸或色彩空间变化、效果边界未知时完整更新。
- **Linux WebGL** — 测量 `OpenGLContext::flush_drawing_buffer()` 中 `glFinish()` 的 CPU 等待时间。
  仅在设备、格式、内存布局和同步能力匹配时，将 ANGLE 渲染完成的 EGL 栅栏 FD 交给 Skia 的 Vulkan 队列等待。
  向生产者回传读取完成信号，核对所有权转移和图像布局转换后再复用。独立跟踪 Wayland 提交与释放。
  不支持扩展时沿用原有同步方式。传递失败时隔离相关表面，确认完成后才能复用。无法安全恢复时重建上下文。
- **macOS WebGL** — 共享缓冲区继续使用 `eglWaitUntilWorkScheduledANGLE` 和 IOSurface。分别测量调度等待、GPU 完成和 Core Animation 交接。
  两个平台都要验证回读、MSAA、`preserveDrawingBuffer`、尺寸变化、多标签页和上下文丢失。
- **WebGPU** — 首选 wgpu-core 和 Naga，以便接入 Rust 合成器。先在内部原型中依次验证计算结果回读、三角形绘制和表面共享。
  LibWeb 的 Window 和 Worker 绑定批量传输命令。GPU 进程校验所有者、版本、长度和配额。
  禁止读取未初始化的数据，设备丢失时按规范结束待处理操作。
  若互操作需要大量复制，则用相同负载评估 Dawn。默认只集成一种实现。

### 3. 其他优化

| 领域 | 实验方案 | 判断依据 |
| --- | --- | --- |
| 启动、标签页、存储 | 延迟非必要的恢复和数据库工作，优先回收后台标签页缓存 | 可输入时间、恢复时间、内存峰值、写入持久性 |
| 网络、广告防护、下载 | 在隔离范围内复用连接，优先加载可见资源，分别统计过滤和磁盘等待 | 首字节、主要内容显示、持续吞吐量、拦截结果 |
| JS、Wasm、CSS、文字 | 测量并行编译与 GC 的竞争，缩小样式和文字整形缓存的失效范围 | 输入延迟、GC 暂停、重算元素数、三种语言的换行和字形 |
| 图片、视频、音频 | 在允许时按显示尺寸解码，复用视频共享表面和音频重采样缓冲区 | 首帧、掉帧、音频中断、音画同步、色彩和保真度 |
| 打印、PDF、SVG | 复用布局和矢量命令，优先预览可见页，导出保留完整分辨率 | 首次预览、总耗时、页数、打印参考 WPT 和高分辨率输出 |
| 构建 | 按系统和 CPU 比较已有的 PGO、LTO，在未参与训练的网站上验证 | 启动、响应、程序体积、功耗 |

### 4. 采用条件

按下方流程交替测试两个版本。按改动目标选择响应时间、内存或能耗作为主要指标。暂定主要指标至少改善 5%，其他关键指标退化不超过 3%。
即使提速，内存或能耗退化超出上限也暂不默认启用。波动大于差异时复测，无法取得的数据标为未测。出现画面错误、防护退化、崩溃或内存泄漏时不默认启用。
将开源公共代码与系统 API 和驱动分离。引入新依赖时核实许可与分发条件，更新 README 和随附声明。

## 計測手順 · Measurement protocol · 测量流程

| 項目 · Item · 项目 | 日本語 | English | 简体中文 |
| --- | --- | --- | --- |
| A/B | 同じ端末で変更前後を交互に各5回以上。OS、GPU、ドライバー、実際の描画経路、保護設定、電源、画面倍率、リフレッシュレートを固定・記録。初回と再訪を分ける。 | Alternate at least five sessions per build per device. Fix and record OS, GPU, driver, backend, protection, power, scale and refresh rate. Separate cold and warm loads. | 同机交替测试，每个版本至少 5 轮。固定并记录系统、GPU、驱动、实际后端、防护、电源、缩放和刷新率。区分冷启动和再次加载。 |
| Memory · メモリ · 内存 | 同じタブ構成でブラウザと補助プロセスの合計を測る。操作中のピークと、タブを開いたまま待機した後の使用量を記録する。共有メモリの二重計上を避け、GPU メモリを取得できる場合は計測範囲を併記する。 | Measure the browser and its helpers with the same tab set. Report peak memory during the task and retained memory after the open tabs settle. Deduplicate shared memory and report the scope of GPU memory figures where available. | 使用相同的标签页组合，测量浏览器及辅助进程。记录操作峰值与标签页保持打开并稳定后的内存。共享内存避免重复计入，能获取 GPU 内存时注明覆盖范围。 |
| Energy · 省エネ · 能效 | 同じ端末・画面輝度・電源モードで、同じ件数の操作に使ったエネルギー（J）と、同じ時間の待機時の平均電力（W）を測る。計測範囲を記録し、CPU 時間・GPU 時間・起床回数は原因調査に使う。 | With the same device, brightness and power mode, report energy (J) for an equal amount of completed work and mean power (W) over a fixed idle interval. Record what the reading covers. Use CPU time, GPU time and wakeup counts to diagnose changes. | 固定设备、亮度及电源模式，测量完成相同工作量的能耗（J）以及固定空闲区间的平均功率（W）。注明测量范围，并用 CPU 时间、GPU 时间和唤醒次数诊断变化。 |
| Speedometer 3.1 | 新規プロファイルで全20項目を10反復。対象3項目は別に30反復。セッション平均の中央値と範囲を報告。 | Fresh profiles, 10 iterations across all 20 suites. Separately run the three targets for 30 iterations. Report median and range of session means. | 新配置下全部 20 项迭代 10 次，另对重点 3 项迭代 30 次。报告各轮均值的中位数和范围。 |
| 60 / 120 Hz | 連続操作を各回1,000フレーム以上。フレーム間隔の p50・p95・p99 と期限超過率を報告。1周期は 16.67 / 8.33 ms。 | Collect ≥1,000 frames per session of continuous input. Report p50, p95, p99 intervals and missed deadlines. Periods are 16.67 / 8.33 ms. | 连续操作每轮至少 1,000 帧，报告帧间隔 p50、p95、p99 和超期率。周期为 16.67 / 8.33 ms。 |
| Canvas / WebGL | 1080p・4K、更新率 1%・100%、読み戻し有無を分け、転送量、CPU 待機、GPU 時間、表示結果を比較。 | Cross 1080p and 4K with 1% and 100% damage, with and without readback. Compare bytes, CPU waits, GPU time and output. | 组合测试 1080p、4K、1% 和 100% 更新区域以及是否回读。比较字节量、CPU 等待、GPU 时间和画面。 |
| [StatsLog](StatsLog.md) | 診断は別実行。既存の frame は合成面の公開直前。表示時刻は OS の通知で別途測る。取得不能なら未測定と記す。 | Profile in separate runs. The frame event precedes surface publication. Use OS feedback for presentation time and mark unavailable data as missing. | 单独运行诊断。frame 事件在发布表面前记录。显示时间另取系统反馈，无法获取时标为缺失。 |
| [Tests](Testing.md) | WPT、WebGL・WebGPU 適合試験、合成器テストを対象別に実施。CPU 経路、ドライバー非対応、GPU 再起動も確認。 | Run relevant WPT, WebGL and WebGPU conformance suites and compositor tests. Include CPU paths, unsupported drivers and GPU restarts. | 按模块运行 WPT、WebGL 和 WebGPU 一致性测试及合成器测试。覆盖 CPU 路径、驱动不支持和 GPU 重启。 |

[対象3項目の計測例 · Targeted run · 三项专项测试](../Meta/measure-speedometer.py)

```sh
python3 Meta/measure-speedometer.py Build/Speedometer-release-3.1 \
    --ladybird-driver "$DRIVER" --browsers ladybird \
    --suites React-Stockcharts-SVG Perf-Dashboard Charts-observable-plot \
    --iterations 30 --runs 1
```

- [従来の環境構築手順](BrowserRoadmap.md#speedometer-31)に従い、Selenium 環境で各ビルドの `ladybird-driver` の絶対パスを `DRIVER` に指定する。Linux では他ブラウザの起動と環境情報の取得を別途用意する。
- Follow the [original setup](BrowserRoadmap.md#speedometer-31). Set `DRIVER` to each build's absolute `ladybird-driver` path in the Selenium environment. Linux needs separate launchers for other browsers and platform metadata collection.
- 按[原有步骤](BrowserRoadmap.md#speedometer-31)配置 Selenium 环境，将 `DRIVER` 设为各版本 `ladybird-driver` 的绝对路径。Linux 需另行启动其他浏览器并收集平台信息。

## 実装時の参照先 · Integration references · 实现参考

- [Platform features](../Libraries/LibPlatformFeatures/Feature.h) · [System probe](../Services/SystemProbe/) · [Compositor tests](../Tests/Compositor/) · [PGO / LTO](../Meta/CMake/compile_options.cmake)
- [EGL native fence](https://registry.khronos.org/EGL/extensions/ANDROID/EGL_ANDROID_native_fence_sync.txt) · [Vulkan external semaphore FD](https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_external_semaphore_fd.html) · [SYNC_FD](https://docs.vulkan.org/refpages/latest/refpages/source/VkExternalSemaphoreHandleTypeFlagBits.html)
- [HTMLCanvasElement IDL](../Libraries/LibWeb/HTML/HTMLCanvasElement.idl) · [WebGPU specification](https://www.w3.org/TR/webgpu/) · [WebGPU CTS](https://github.com/gpuweb/cts) · [wgpu](https://github.com/gfx-rs/wgpu) · [Dawn](https://dawn.googlesource.com/dawn/+/refs/heads/main/README.md)
