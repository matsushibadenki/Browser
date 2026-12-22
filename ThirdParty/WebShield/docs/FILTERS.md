# フィルターの配信と更新

## 同梱フィルター

0.5.0 では広告43・追跡35の計78ドメインを対象に、既定設定で80件のルールを適用します。標準設定では第三者リソースに適用されます。例えば LINE ヤフー広告のタグ配信ホスト、バリューコマースのバナー配信ホスト、第三者のアクセス解析スクリプトが対象です。[LINE ヤフーの広告配信仕様](https://portal.yadui.business.yahoo.co.jp/partnerportal/30544102/index.html) · [バリューコマースの広告コード仕様](https://help.valuecommerce.ne.jp/aff/ad/adspace/01/) · [Fathom の埋め込み仕様](https://usefathom.com/docs/script/embed)

候補に挙がった AdGuard Japanese は GPL-3.0-only、EasyList・EasyPrivacy は GPL・CC BY-SA のデュアルライセンスです。同梱リストは各サービスの配信仕様を参照して選んだホスト名の集合です。[AdGuard の日本語フィルター仕様](https://github.com/AdguardTeam/KnowledgeBase/blob/master/docs/general/ad-filtering/adguard-filters.md) · [AdGuardFilters のライセンス](https://github.com/AdguardTeam/AdguardFilters/blob/master/package.json) · [EasyList のライセンス](https://easylist.to/pages/licence.html)

Facebook のログイン用 SDK と Meta Pixel は同じ配信ホストを使います。Plausible も追跡用のスクリプト・収集 API と共有ダッシュボードを同じホストで提供します。これらの同梱ルールは追跡に使われるパスとリソース種別を指定します。Meta Pixel の計測画像と Index Exchange の広告スクリプトを追加し、OneTrust の同意設定に影響するドメイン一括遮断を外しました。強力プロファイルの「外部スクリプト」は従来どおり独立して適用されます。[Meta のログイン SDK](https://developers.facebook.com/docs/javascript/quickstart/v2.0) · [Shopify の Meta Pixel 実装資料](https://help.shopify.com/en/manual/promoting-marketing/pixels/custom-pixels/code) · [Plausible Events API](https://plausible.io/docs/events-api) · [Plausible の共有ダッシュボード](https://plausible.io/docs/embed-dashboard) · [OneTrust の同意設定 API](https://developer.onetrust.com/onetrust/reference/getrealtimepreferences) · [Google の広告配信ライブラリ一覧](https://developers.google.com/publisher-ads-audits/reference/audits/script-injected-tags)

## 配信元を登録して更新する

1. 配信元から配信元 ID、P-256 公開鍵（PEM）、SHA-256 フィンガープリントを受け取ります。
2. 管理画面の「フィルター更新」から「配信元を登録」を選択し、ID と公開鍵を入力します。確認画面のフィンガープリントを配信元が示した値と照合します。
3. 「更新設定」に配信元の更新 JSON を直接返す HTTPS URL を保存します。「今すぐ確認」で取得し、1日1回の自動確認はチェックボックスで有効にします。Safari の起動時にスケジュールが復元され、期限を過ぎた確認も再開します。
4. ファイルで受け取った更新は「署名付き更新を読み込む」から選択できます。どちらの方法でも、署名と配信元 ID が一致し、受理済みの最大版番号を上回ると適用されます。
5. 適用後に問題がある場合は「前の版に戻す」を選択します。古いファイルの再適用を防ぐため、受理済みの最大版番号は保持されます。配信元を削除すると、同梱フィルターに戻ります。

HTTPS 取得では Cookie やリファラーを送信せず、リダイレクトは拒否します。配信先は JSON を直接返す URL を使用してください。最終確認の日時と結果は「更新設定」に表示されます。確認中に URL を変更した場合は、変更前の取得結果を破棄します。

フィルターの配信元と版は端末内に保存されます。通常の設定バックアップを復元しても、現在の配信元とフィルターは維持されます。Safari の動的ルール上限を超える更新や適用に失敗した更新は拒否され、確定済みのフィルターが維持されます。起動時に有効な追加フィルターを読み込めない場合は、直前の版を試し、それも読み込めなければ同梱版に戻ります。旧版設定の読み込みでは、拡充後のフィルターが上限を超える場合に限り同梱フィルターの縮小版へ戻し、管理画面に状態を表示します。[Safari の動的ルール API](https://developer.apple.com/documentation/safariservices/blocking-content-with-your-safari-web-extension)

## 配信側で更新を作る

署名する JSON に、配信元 ID、単調に増加する整数の版番号、追加する広告・追跡ドメインを指定します。ドメインのみを指定し、国際化ドメイン名は ASCII の Punycode 表記にします。上限は合計256ドメイン・ファイル全体128 KiBです。組み込みのパス指定ルールや同意処理をドメイン一括遮断で上書きする項目は、署名付きパックの合成時に除外します。

```json
{
  "format": 1,
  "source": "publisher.example",
  "version": 1,
  "ads": ["ads.example"],
  "trackers": ["analytics.example"]
}
```

新しい配信元を作成する場合は P-256 の鍵ペアを生成し、登録に使う公開鍵とフィンガープリントを取得します。

```sh
openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:prime256v1 -out private.pem
openssl pkey -in private.pem -pubout -out public.pem
openssl pkey -pubin -in public.pem -outform DER | openssl dgst -sha256
```

P-256 秘密鍵で署名するには次のコマンドを実行します。受信側には配信元 ID、公開鍵、フィンガープリントと更新ファイルを渡します。

```sh
node Tools/sign-filter-pack.cjs payload.json private.pem > release-1.json
```

更新ファイルは `payload` と `signature` を Base64URL で格納した JSON です。署名対象は入力 JSON の UTF-8 バイト列です。署名は ECDSA P-256 / SHA-256 の64バイトの `r || s` 形式です。[Web Crypto の署名検証](https://developer.mozilla.org/en-US/docs/Web/API/SubtleCrypto/verify)

## 回帰検証

```sh
node --test Tests/*.test.cjs
Tests/run-https-smoke.sh
Tests/run-webkit-smoke.sh
Tests/run-catalogue-comparison.sh
```

Node のテストでは、異なる配信元、不正な署名、版の再適用、Safari のルール更新失敗、保存失敗、適用後にアプリが終了した状態からの復旧を再現します。ローカル HTTPS テストでは署名付きファイルの取得とリダイレクトの拒否を検証します。テスト用証明書は Node の検証プロセスでのみ信頼します。

WebKit のテストは、macOS と Xcode が利用できる環境でループバックアドレス上の固定ページを使用します。広告・追跡リソースを遮断した状態でログイン・決済画面の操作とサイト自身のスクリプトが維持されること、移動先の例外の追加と削除、ページ単位の保護停止を確認します。検証した WebKit 27.2 では、API が動的ルール上限30,000件を返しました。Safari では自動確認の登録と HTTPS 接続に失敗した場合の版の維持も確認しました。

### 0.5.0 の比較結果

遮断対象9件と、通すべきログイン・決済・ダッシュボード・同意設定など7件を、WebKit 27.2 の同じ固定ページで比較しました。実サービスに接続せず、ループバックの検証用サーバーがそれぞれの応答を再現します。遮断漏れは遮断対象が読み込まれた件数、誤遮断は通すべきリクエストが読み込まれなかった件数です。

| 候補 | 動的ルール | 遮断漏れ | 誤遮断 |
| --- | ---: | ---: | ---: |
| 0.4.0 同梱 | 77 | 2 | 4 |
| ドメイン一括の追加候補 | 79 | 0 | 5 |
| 0.5.0 採用候補 | 80 | 0 | 0 |

選定後のルールで1サイトだけ「トラッカー」を許可すると117件になります。そのサイトで追跡用6件が許可され、広告3件は遮断されました。別サイトには既定の遮断が適用されました。
