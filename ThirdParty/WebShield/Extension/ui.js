"use strict";

const UI = (() => {
  const language = browser.i18n.getUILanguage().toLowerCase();
  const locale = language.startsWith("ja") ? 1 : language.startsWith("zh") ? 2 : 0;
  document.documentElement.lang = ["en", "ja", "zh-Hans"][locale];
  const messages = {
    bookmarks: ["Bookmarks", "ブックマーク", "书签"],
    all: ["All bookmarks", "すべてのブックマーク", "全部书签"],
    unsorted: ["Unsorted", "未分類", "未分类"],
    views: ["Library", "ライブラリ", "资料库"],
    sheets: ["Sheets", "シート", "工作表"],
    rules: ["Network rules", "通信ルール", "网络规则"],
    filters: ["Filter updates", "フィルター更新", "过滤器更新"],
    sites: ["Site policies", "サイト別設定", "站点规则"],
    global: ["Default protection", "既定の保護", "默认保护"],
    add: ["Add bookmark", "ブックマークを追加", "添加书签"],
    addTab: ["Save this page", "このページを保存", "保存此页面"],
    newSheet: ["New sheet", "新規シート", "新建工作表"],
    newRule: ["New rule", "新規ルール", "新建规则"],
    newSite: ["Add site", "サイトを追加", "添加站点"],
    edit: ["Edit", "編集", "编辑"],
    remove: ["Remove", "削除", "移除"],
    save: ["Save", "保存", "保存"],
    cancel: ["Cancel", "キャンセル", "取消"],
    close: ["Close", "閉じる", "关闭"],
    search: ["Search name or URL", "名前または URL を検索", "搜索名称或网址"],
    searchEmpty: ["No matches", "該当なし", "未找到匹配项"],
    empty: ["No bookmarks yet", "ブックマークがありません", "还没有书签"],
    emptyRules: ["No custom rules", "カスタムルールがありません", "没有自定义规则"],
    emptySites: ["No site overrides", "サイト別設定がありません", "没有站点自定义设置"],
    emptyPages: ["No page overrides", "ページ別設定がありません", "没有页面自定义设置"],
    title: ["Name", "名前", "名称"],
    url: ["URL", "URL", "网址"],
    sheet: ["Sheet", "シート", "工作表"],
    profile: ["Protection", "保護", "保护"],
    standard: ["Standard", "標準", "标准"],
    lite: ["Light", "軽量", "轻量"],
    strict: ["Strong", "強力", "强力"],
    off: ["Off", "停止", "关闭"],
    inherit: ["Inherit", "継承", "继承"],
    ads: ["Ads", "広告", "广告"],
    trackers: ["Trackers", "トラッカー", "跟踪器"],
    scripts: ["Third-party scripts", "外部スクリプト", "第三方脚本"],
    cosmetic: ["Hide ad placeholders", "広告枠を非表示", "隐藏广告占位"],
    confirmExternal: ["Confirm external navigation", "別ドメインへ移動する前に確認", "前往其他域名前确认"],
    confirmExternalHint: ["Ask before following links or submitting forms to another domain.", "別ドメインへのリンクやフォーム送信は、移動の前に確認します。", "打开其他域名的链接或提交表单前先确认。"],
    navigationAllows: ["Navigation exceptions", "移動の例外", "导航例外"],
    navigationAllowsHint: ["One destination hostname per line. Matches are exact.", "許可するホスト名を1行ずつ入力します。完全一致で適用します。", "每行输入一个目标主机名，仅匹配完全相同的主机名。"],
    host: ["Site domain", "サイトのドメイン", "站点域名"],
    features: ["Controls", "個別制御", "独立控制"],
    allSites: ["All sites", "すべてのサイト", "所有站点"],
    destination: ["Destination domain", "通信先ドメイン", "目标域名"],
    resource: ["Resource", "リソース", "资源"],
    any: ["All resources", "すべてのリソース", "所有资源"],
    script: ["Script", "スクリプト", "脚本"],
    image: ["Image", "画像", "图片"],
    media: ["Media", "メディア", "媒体"],
    font: ["Font", "フォント", "字体"],
    sub_frame: ["Frame", "フレーム", "框架"],
    xmlhttprequest: ["Fetch / XHR", "Fetch / XHR", "Fetch / XHR"],
    websocket: ["WebSocket", "WebSocket", "WebSocket"],
    action: ["Action", "動作", "操作"],
    block: ["Block", "遮断", "拦截"],
    allow: ["Allow", "許可", "允许"],
    page: ["This page", "このページ", "此页面"],
    pages: ["Page policies", "ページ別設定", "页面规则"],
    site: ["Entire site", "サイト全体", "整个站点"],
    pick: ["Hide an element", "要素を隠す", "隐藏元素"],
    pickHint: ["Click an element to hide it · Esc to cancel", "隠す要素をクリック · Esc で中止", "点击要隐藏的元素 · Esc 取消"],
    selectors: ["Hidden elements", "非表示の要素", "已隐藏元素"],
    paused: ["Protection paused", "保護を一時停止中", "保护已暂停"],
    pause: ["Pause on this page", "このページで保護を停止", "暂停此页面的保护"],
    resume: ["Resume protection", "保護を再開", "恢复保护"],
    repair: ["Repair this page", "表示を修復", "修复此页面"],
    repairOptions: ["Choose a repair", "修復方法を選択", "选择修复方式"],
    repairHint: ["Suggestions are based on your current settings. Site changes can include subdomains.", "現在の設定から候補を表示します。サイト単位の変更はサブドメインにも適用されます。", "根据当前设置显示候选项。站点级更改也可能适用于子域名。"],
    repairShowAds: ["Show ad placeholders", "広告枠を再表示", "重新显示广告占位"],
    repairAllowScripts: ["Allow third-party scripts", "外部スクリプトを許可", "允许第三方脚本"],
    repairAllowAds: ["Allow ads", "広告を許可", "允许广告"],
    repairAllowTrackers: ["Allow trackers", "トラッカーを許可", "允许跟踪器"],
    repairAllowRule: ["Allow {n}", "{n} を許可", "允许 {n}"],
    repairEmpty: ["No repair options for this page", "このページに適用できる修復候補がありません", "此页面没有可用的修复选项"],
    repairApply: ["Apply", "適用", "应用"],
    repairApplied: ["Repair applied. Reload to check the page.", "修復を適用しました。再読み込みして確認できます。", "已应用修复。重新加载可检查页面。"],
    repairChanged: ["The page or its settings changed. Reopen the repair options.", "ページまたは設定が変わりました。修復候補を開き直してください。", "页面或设置已更改。请重新打开修复选项。"],
    undoRepair: ["Undo repair", "修復を取り消す", "撤销修复"],
    repairUndone: ["Repair undone. Reload to check the page.", "修復を取り消しました。再読み込みして確認できます。", "已撤销修复。重新加载可检查页面。"],
    undoUnavailable: ["This repair is no longer available to undo.", "この修復は取り消せなくなりました。", "无法再撤销此修复。"],
    network: ["Page connections", "ページの通信先", "页面连接"],
    networkHint: ["Observed page resources may omit blocked requests.", "表示対象はページで観測できるリソースに限られます。", "仅显示页面可以观测到的资源。"],
    noNetwork: ["No external resources observed", "外部リソースの観測なし", "未观察到外部资源"],
    noTab: ["Open a website to manage its protection.", "Web サイトを開くと保護を管理できます。", "打开网站即可管理保护。"],
    denied: ["Allow WebShield on this website in Safari, then reopen the panel.", "Safari でこのサイトへのアクセスを許可し、パネルを開き直してください。", "请在 Safari 中允许 WebShield 访问此站点，然后重新打开面板。"],
    reload: ["Reload page", "ページを再読み込み", "重新加载页面"],
    openManager: ["Open manager", "管理画面を開く", "打开管理器"],
    settings: ["Import and backup", "読み込み・バックアップ", "导入与备份"],
    importHTML: ["Import bookmarks (HTML)", "ブックマークを読み込む（HTML）", "导入书签（HTML）"],
    exportJSON: ["Export backup (JSON)", "バックアップを書き出す（JSON）", "导出备份（JSON）"],
    importJSON: ["Restore backup (JSON)", "バックアップを復元（JSON）", "恢复备份（JSON）"],
    confirmRestore: ["Replace WebShield settings and bookmarks with this backup?", "WebShield の設定とブックマークをこのバックアップで置き換えますか？", "要用此备份替换 WebShield 的设置和书签吗？"],
    confirmSheet: ["Remove this sheet and move its bookmarks to Unsorted?", "このシートを削除し、ブックマークを未分類に移動しますか？", "删除此工作表并将书签移到未分类？"],
    confirmItems: ["Remove the selected bookmarks?", "選択したブックマークを削除しますか？", "移除选中的书签？"],
    confirmSite: ["Reset this site’s profile, controls, and hidden elements?", "このサイトの保護レベル・個別制御・非表示要素をリセットしますか？", "重置此站点的保护级别、独立控制和隐藏元素？"],
    confirmPage: ["Reset this page’s controls and hidden elements?", "このページの制御と非表示要素をリセットしますか？", "重置此页面的控制和隐藏元素？"],
    linkSheet: ["Use this sheet’s default for the site", "シートの既定値をサイトに適用", "将工作表默认值应用到此站点"],
    sheetPolicy: ["Policy applies to linked sites", "関連付けたサイトに適用", "应用于关联站点"],
    policyHint: ["The most specific site policy applies. A linked sheet supplies its default.", "最も具体的なサイト設定が優先されます。関連付けたシートから既定値を継承できます。", "优先应用最具体的站点规则。已关联的工作表可提供默认保护级别。"],
    pageHint: ["Page settings use the URL up to the path.", "ページ設定は URL のパスまでで識別します。", "页面设置以网址的路径为准。"],
    siteHint: ["Site policies include subdomains.", "サイト設定はサブドメインにも適用されます。", "站点规则也适用于子域名。"],
    ruleHint: ["Rules apply to page resources. A page pause takes precedence.", "通信ルールはページのリソースに適用され、ページの保護停止が優先されます。", "规则适用于页面资源，暂停页面保护优先。"],
    privateMode: ["Changes are disabled in private browsing.", "プライベートブラウズでは設定を変更できません。", "无痕浏览时无法修改设置。"],
    invalid: ["Check the values and try again.", "入力内容を確認してください。", "请检查输入后重试。"],
    duplicate: ["This bookmark or rule already exists.", "同じブックマークまたはルールが既にあります。", "相同的书签或规则已存在。"],
    limit: ["Storage limit reached.", "保存できる件数の上限に達しました。", "已达到存储数量上限。"],
    ruleLimit: ["Safari’s network rule limit was reached.", "Safari の通信ルール上限に達しました。", "已达到 Safari 的网络规则上限。"],
    sourceRequired: ["Register the publisher’s public key first.", "先に配信元の公開鍵を登録してください。", "请先登记发布者的公钥。"],
    invalidKey: ["Check the publisher ID and P-256 public key.", "配信元 ID と P-256 公開鍵を確認してください。", "请检查发布者 ID 和 P-256 公钥。"],
    invalidPack: ["The update file is invalid.", "更新ファイルの形式が正しくありません。", "更新文件格式无效。"],
    wrongSource: ["This update is for a different publisher.", "この更新ファイルは別の配信元のものです。", "此更新来自其他发布者。"],
    badSignature: ["The update signature could not be verified.", "更新ファイルの署名を検証できませんでした。", "无法验证更新的签名。"],
    oldRelease: ["This version has already been processed or is older.", "取り込み済み、またはそれ以前の版です。", "此版本已处理或早于已处理的版本。"],
    filterSource: ["Publisher", "配信元", "发布者"],
    filterSourceID: ["Publisher ID", "配信元 ID", "发布者 ID"],
    filterPublicKey: ["Public key (PEM)", "公開鍵（PEM）", "公钥（PEM）"],
    trustSource: ["Register publisher", "配信元を登録", "登记发布者"],
    trustFingerprint: ["Does this SHA-256 fingerprint match the publisher’s key?", "この SHA-256 フィンガープリントは配信元の公開鍵と一致しますか？", "此 SHA-256 指纹与发布者的公钥一致吗？"],
    fingerprint: ["SHA-256 fingerprint", "SHA-256 フィンガープリント", "SHA-256 指纹"],
    bundledFilters: ["Bundled filters", "同梱フィルター", "内置过滤器"],
    reducedFilters: ["Using the smaller bundled list to fit Safari’s rule limit.", "Safari のルール上限に収めるため、同梱フィルターの縮小版を使用しています。", "为满足 Safari 的规则上限，正在使用精简版内置过滤器。"],
    appliedVersion: ["Version {n}", "バージョン {n}", "版本 {n}"],
    filterDomains: ["{n} domains", "{n} ドメイン", "{n} 个域名"],
    installFilter: ["Import signed update", "署名付き更新を読み込む", "导入签名更新"],
    rollbackFilter: ["Restore previous version", "前の版に戻す", "恢复上一版本"],
    confirmRollback: ["Restore the previous working filter?", "直前に有効だったフィルターに戻しますか？", "恢复上一次生效的过滤器？"],
    clearSource: ["Remove publisher", "配信元を削除", "移除发布者"],
    confirmClearSource: ["Remove this publisher and restore the bundled filters?", "配信元を削除して、同梱フィルターに戻しますか？", "移除此发布者并恢复内置过滤器？"],
    filterUpdateHint: ["Check a saved HTTPS URL or import a signed file.", "登録した HTTPS URL から確認するか、署名付きファイルを読み込みます。", "从已保存的 HTTPS 网址检查更新，或导入签名文件。"],
    feedSettings: ["Update settings", "更新設定", "更新设置"],
    feedURL: ["HTTPS update URL", "更新用 HTTPS URL", "HTTPS 更新网址"],
    feedHint: ["Leave the URL empty to remove it.", "URL を空欄にすると登録を解除します。", "留空可移除该网址。"],
    feedNotSet: ["No update URL saved", "更新 URL が未登録です", "尚未保存更新网址"],
    feedAutomatic: ["Check automatically once a day", "1日1回、自動で確認", "每天自动检查一次"],
    checkNow: ["Check now", "今すぐ確認", "立即检查"],
    checkingFeed: ["Checking…", "確認中…", "正在检查…"],
    lastCheck: ["Last checked", "最終確認", "上次检查"],
    feedApplied: ["Update applied", "更新を適用しました", "已应用更新"],
    feedCurrent: ["No newer version available", "新しい版はありません", "没有可用的更新版本"],
    invalidFeed: ["Enter a direct HTTPS URL without credentials or a fragment.", "認証情報やフラグメントを含まない直接の HTTPS URL を入力してください。", "请输入无需认证且不含片段的 HTTPS 直连网址。"],
    feedRequired: ["Save an HTTPS update URL first.", "先に更新用 HTTPS URL を登録してください。", "请先保存 HTTPS 更新网址。"],
    feedChanged: ["The update URL or settings changed during the check.", "確認中に更新 URL または設定が変更されました。", "检查期间更新网址或设置已更改。"],
    feedHttp: ["The server could not provide the update file.", "配信先が更新ファイルを返しませんでした。", "服务器未能提供更新文件。"],
    feedNetwork: ["Could not connect directly to the HTTPS update URL.", "更新用 HTTPS URL に直接接続できませんでした。", "无法直接连接到 HTTPS 更新网址。"],
    feedTimeout: ["The update check timed out.", "更新確認がタイムアウトしました。", "更新检查超时。"],
    scheduleFailed: ["Safari could not schedule automatic checks.", "Safari に自動確認を登録できませんでした。", "Safari 无法安排自动检查。"],
    recoveredPrevious: ["The active filter could not be loaded. WebShield restored the previous version.", "使用中のフィルターを読み込めなかったため、前の版に戻しました。", "当前过滤器无法加载，已恢复上一版本。"],
    recoveredBundled: ["The active filter could not be loaded. WebShield restored the bundled filters.", "使用中のフィルターを読み込めなかったため、同梱フィルターに戻しました。", "当前过滤器无法加载，已恢复内置过滤器。"],
    applyFailed: ["Safari could not apply the settings. Try again.", "Safari が設定を適用できませんでした。もう一度お試しください。", "Safari 无法应用设置，请重试。"],
    updated: ["Saved", "保存しました", "已保存"],
    imported: ["Import complete", "読み込みが完了しました", "导入完成"],
    count: ["{n} bookmarks", "{n} 件のブックマーク", "{n} 个书签"],
    selected: ["{n} selected", "{n} 件を選択中", "已选中 {n} 项"],
    ruleCount: ["{n} active network rules", "通信ルール {n} 件が有効", "{n} 条网络规则已启用"],
    selectAll: ["Select all visible bookmarks", "表示中のブックマークをすべて選択", "选择全部可见书签"],
    move: ["Move to sheet", "シートに移動", "移动到工作表"],
    manage: ["Manage", "管理", "管理"],
    on: ["On", "オン", "启用"],
    source: ["Policy source", "適用元", "规则来源"],
    noSelectors: ["No hidden elements", "非表示の要素はありません", "没有已隐藏元素"]
  };
  const icons = {
    shield: '<path d="M12 22s7-3 7-10V5l-7-3-7 3v7c0 7 7 10 7 10Z"/><path d="m9 12 2 2 4-4"/>',
    grid: '<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M3 9h18m-12 0v11m6-11v11M3 14h18"/>',
    bookmark: '<path d="M6 5a2 2 0 0 1 2-2h8a2 2 0 0 1 2 2v16l-6-4-6 4Z"/>',
    layers: '<path d="m12 3 9 5-9 5-9-5 9-5Zm-9 9 9 5 9-5m-18 4 9 5 9-5"/>',
    network: '<circle cx="12" cy="5" r="2"/><circle cx="5" cy="18" r="2"/><circle cx="19" cy="18" r="2"/><path d="M12 7v5m-7 4v-4h14v4"/>',
    plus: '<path d="M12 5v14M5 12h14"/>',
    search: '<circle cx="10.5" cy="10.5" r="6"/><path d="m15 15 5 5"/>',
    edit: '<path d="m14 6 4 4M5 19l4-1 11-11-4-4L5 14l-1 5h1Z"/>',
    trash: '<path d="M4 7h16M9 7V4h6v3m3 0-1 13H7L6 7m4 4v5m4-5v5"/>',
    arrow: '<path d="M7 17 17 7M7 7h10v10"/>',
    refresh: '<path d="M20 11a8 8 0 1 0-2 6m2-12v6h-6"/>',
    tool: '<path d="M14 6a5 5 0 0 0-6 6l-4 4a2.1 2.1 0 0 0 3 3l4-4a5 5 0 0 0 6-6l-3 3-2-2 3-4Z"/>',
    pointer: '<path d="m5 3 12 11-6 1-3 6-3-18Z"/>',
    info: '<circle cx="12" cy="12" r="9"/><path d="M12 11v5m0-8h.01"/>',
    more: '<path d="M5 12h.01M12 12h.01M19 12h.01" stroke-width="3"/>',
    chevron: '<path d="m9 6 6 6-6 6"/>',
    x: '<path d="m6 6 12 12M18 6 6 18"/>'
  };

  const t = (key, count) => (messages[key]?.[locale] ?? key).replace("{n}", String(count ?? ""));
  const icon = name => `<svg aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round">${icons[name] || ""}</svg>`;
  const $ = selector => document.querySelector(selector);
  function element(name, options = {}) {
    const node = document.createElement(name);
    if (options.className) node.className = options.className;
    if (options.text !== undefined) node.textContent = options.text;
    return node;
  }
  function button(label, glyph, className = "quiet") {
    const node = element("button", {className});
    node.type = "button";
    if (glyph) node.innerHTML = icon(glyph);
    if (className.includes("icon-only")) {
      node.setAttribute("aria-label", label);
      node.title = label;
    } else node.append(document.createTextNode(label));
    return node;
  }
  function select(options, current, label) {
    const node = element("select");
    if (label) node.setAttribute("aria-label", label);
    for (const [value, text] of options) {
      const option = element("option", {text});
      option.value = value;
      node.append(option);
    }
    node.value = current;
    return node;
  }
  const profiles = current => select(["lite", "standard", "strict", "off"].map(key => [key, t(key)]), current, t("profile"));
  function labelFor(label, field) {
    const node = element("label", {className: "field"});
    node.append(element("span", {text: label}), field);
    return node;
  }
  function translate() {
    for (const node of document.querySelectorAll("[data-msg]")) node.textContent = t(node.dataset.msg);
    for (const node of document.querySelectorAll("[data-icon]")) node.innerHTML = icon(node.dataset.icon);
    for (const node of document.querySelectorAll("[data-title]")) {
      const text = t(node.dataset.title);
      node.title = text;
      if (node.matches("button")) node.setAttribute("aria-label", text);
    }
  }
  async function send(payload) {
    try {
      const result = await browser.runtime.sendMessage(payload);
      if (result?.ok) return result.value;
      throw new Error(result?.code ?? "applyFailed");
    } catch (error) {
      throw new Error(messages[error.message] ? error.message : "applyFailed");
    }
  }
  function announce(key, target = "#status", error = false) {
    const status = $(target);
    status.textContent = key ? t(key) : "";
    status.dataset.error = String(error);
    status.hidden = !key;
  }
  return {t, $, element, icon, button, select, profiles, labelFor, translate, send, announce};
})();
