# foo_qobuz — foobar2000用 Qobuz ストリーミングプラグイン (Windows)

> [!NOTE]
> **翻訳について**: 本フォークで追加・変更した部分は自動翻訳です。不自然な表現や誤りがあるかもしれません。日本語を母語とする方による、より良い翻訳を歓迎します。Issue または Pull Request でお寄せください。内容が異なる場合は [英語版](README.md) が正しいものとします。
>
> *The parts this fork added or changed were translated automatically. Native speakers are very welcome to send better translations.*

[Qobuz](https://www.qobuz.com/) の音楽を foobar2000 上で直接高音質ストリーミング再生できるプラグインです。豊富なメタデータ表示、アルバムアートの閲覧、最大 192 kHz / 24-bit のハイレゾ音源再生に対応しています。

> [!IMPORTANT]
> **対応プラットフォームについて**: **Windows** 用のプラグインです（Windows 10 / 11、32-bit および 64-bit）。yasudaz 氏のフォークは Windows 専用でした。本フォークは Linux 上でもビルドでき、Linux では Wine を通じて動作します。**macOS 環境はサポートされません（非対応）**。

![Columns UI のタブに追加した Qobuz Search と、右クリックメニューの Qobuz の操作](screenshots/updateQobuzLibrary.png)

---

## 本フォークの新機能

- **Qobuz のお気に入りと「ローカル」ライブラリ**:
  - **Add Album to Library** でアルバムを小さな `.qobuz` ファイル（1 曲 1 ファイル）として保存します。**保存されるのは JSON 形式の曲情報のみで、ローカルの音声ファイルではありません。再生はすべてストリーミングです。**
  - Album List などのライブラリビューアに表示されます。再生は Qobuz からのストリーミングです。
  - Qobuz でお気に入り登録したアルバム、アーティスト、曲を同期できます。
  - ファイルの再生には本プラグインと有効な契約が必要です。
- **お気に入り登録**:
  - アルバムや曲を右クリックすると、その曲、アルバム、アーティストを Qobuz のお気に入りに登録できます。
- **検索パネル**:
  - **Qobuz Search** をタブなどとしてレイアウトに追加できます。標準の UI と Columns UI の両方で使えます。**View → Qobuz → Search…** のポップアップも引き続き使えます。
  - どちらも標準コントロールを使用し、システムの配色と foobar2000 のフォント、ダークモードに従います。幅の狭いパネルでは入力欄が折り返されます。
- **検索の改善**:
  - キーワード、アーティスト、タイトル、レーベルで検索。1 つの欄だけに入力した場合は、Qobuz でその項目のみを検索します。
  - **Narrow results** パネルで、取得済みの結果をテキスト、ジャンル、レーベル、発売年の範囲、音質で絞り込み。入力中に反映され、大文字・小文字とアクセント記号を区別しません。従来の「Hi-Res only」チェックボックスに代わるものです。
  - カラムヘッダーの右クリックで表示カラムを選択（ジャンル、レーベル、作曲者、ISRC、UPC など）。
  - カラム幅はウィンドウサイズに合わせて伸縮します。
  - 1 回の検索で最大 1,000 件を取得します（Qobuz の上限）。
- **アルバム詳細画面のトラックリスト**:
  - アルバムの全曲を表示します。ダブルクリックで再生し、右クリックで検索結果と同じ操作ができます。
- **配信が終了した曲**:
  - 30 秒のサンプルを再生する代わりに、再生不可として表示します。
- **再生できない曲**:
  - Qobuz に拒否された曲はスキップし、5 分間は再度問い合わせません。リピート再生中にほかに再生できる曲がなければ、再生を停止します。
- **カバー画像の保存**:
  - 保存したアルバムのカバーは、そのフォルダに `qobuz-cover-….jpg` として保存され、ダウンロードは 1 回だけです。そのフォルダに保存済みの曲がなくなると、カバーも削除されます。
- **再生レポート**:
  - 再生した曲と再生時間を Qobuz に送信できます。初期設定では送信しません。
- **Linux でのビルドに再対応**:
  - 原作者による Linux でのビルド環境は yasudaz 氏のフォークで動作しなくなっていました。
- **テスト**:
  - ライブラリ機能の追加に合わせた新しい「機能」です。バイブコーディング（AI による生成）で作成しました。[テスト](#テスト)を参照してください。

---

## yasudaz 氏のフォークで追加された機能

本フォークの土台である [yasudaz/fb2k-qobuz-plus](https://github.com/yasudaz/fb2k-qobuz-plus) 0.1.4 の機能です。

- **アルバム詳細プロパティ画面 (`Album Properties...`)**:
  - アルバムの全メタデータ（タイトル、アーティスト、作曲者、レーベル、ジャンル、リリース日、UPC、オーディオ仕様、収録曲数・総時間、著作権表記）を一覧表示。
  - ウィンドウサイズと連動して拡大縮小する、上詰めの正方形アルバムアート表示。
  - 単独アートビューアを開く「Show Album Art」ボタン。
  - スクロール可能な「Credits & Performers（クレジット・演奏者一覧）」表示。
  - レビュー・解説文（Description / Review）のリッチな HTML レンダリング表示（クリーンなテキストフォールバック機能付き）。
  - アルバムの全曲をワンクリックでプレイリストに追加できる「Add to Playlist」ボタン、Qobuz 公式アルバムページを開く「Open in Web」ボタン。

  ![アルバム詳細画面](screenshots/qobuzAlbumProperties.png)

- **トラック詳細プロパティ画面 (`Track Properties...`)**:
  - トラックの全メタデータ（タイトル、アーティスト、作曲者、楽曲名(Work)、アルバム情報、レーベル、ジャンル、リリース日、UPC、仕様、トラック/ディスク番号、ISRC、ReplayGain ゲイン・ピーク値、著作権表記、演奏者・クレジット）を詳細表示。
  - プレイリスト追加、アルバムアート表示、Web 表示ボタンを完備。
- **単独アルバムアートビューア (`Show Album Art`)**:
  - 右クリックメニューや各プロパティ画面から起動可能。リサイズ可能な単独ウィンドウで高解像度のアートワークをじっくり鑑賞できます。
- **検索ダイアログの大幅刷新 (`View → Qobuz → Search…`)**:
  - **起動時のデフォルトを「アルバム検索（Albums）」に変更**（トラック検索への切り替えもワンクリック）。
  - カラムヘッダー（Title, Artist, Album/Tracks, Year/Date, Hi-Res, Quality）のクリックによる並び替え（ソート機能）。
  - 最大検索結果件数の設定（Preferences）。
  - 検索ボックスでの **Enter キー入力による即時検索実行**。
  - 検索結果からプレイリストに追加した際、トラック番号やディスク番号、タイトルなどのメタデータが即座に正しく反映されるよう修正。
- **マルチモニター・4K 高DPI 拡大表示への完全対応**:
  - ピクセル固定値を廃止し、OS のダイアログ単位（`MapDialogRect`）による動的寸法算出を導入。
  - **4K 高解像度ディスプレイ（150%、175%、200%拡大など）** においても、文字の潰れ・見切れ・コントロールの重なりが一切発生しません。
  - 4K ディスプレイ ↔ フルHD ディスプレイ（100%）間をウィンドウ移動させた場合でも、リアルタイムに解像度を自動追従して再配置されます（`WM_DPICHANGED` 対応）。

---

## 主な機能

- **検索機能**: **View → Qobuz → Search…** からアーティスト、アルバム、トラックをキーワード検索
- **プロパティ確認**: 検索結果からアルバムやトラックの詳細情報をダイアログで確認
- **単独アートビューア**: カバーアートのみを大きなウィンドウで閲覧
- **プレイリスト連携**: 検索結果から選択した楽曲やアルバム全体をアクティブなプレイリストに追加、または即座に再生
- **充実したメタデータ**: タイトル、アーティスト、アルバム、作曲者、楽曲、トラック/ディスク番号、年代、ジャンル、レーベル、ISRC、UPC、著作権、クレジット、ReplayGain をサポート
- **ハイレゾストリーミング**: ご契約の Qobuz サブスクリプションプランに応じて、最大 192 kHz / 24-bit FLAC をロスレス再生
- **Qobuz URL の直接再生**: Web ブラウザの Qobuz 共有 URL を foobar2000 にドラッグ＆ドロップまたは貼り付けで即座に再生
  - トラック URL: `https://open.qobuz.com/track/<id>`
  - アルバム URL: `https://play.qobuz.com/album/<id>`, `https://open.qobuz.com/album/<id>`
  - プレイリスト URL: `https://play.qobuz.com/playlist/<id>`, `https://open.qobuz.com/playlist/<id>`, `https://www.qobuz.com/<locale>/playlists/<slug>/<id>`
- トラックは `qobuz://track/<id>` 形式の URI として扱われ、foobar2000 のプレイリストファイル（`.fpl`, `.m3u8`）に保存可能

---

## 動作要件

- **OS**: Windows 10 または Windows 11（32-bit または 64-bit）
  - *※ Linux では Wine 上で動作します。macOS 環境はサポートされません。*
- **foobar2000**: v2.0 以上（32-bit / 64-bit）
- **Qobuz アカウント**: 有効な Qobuz アカウント（CD音質・ハイレゾFLAC 再生には Studio または Sublime プランの契約が必要です）

---

## 設定方法

foobar2000 のメニューから **File → Preferences → Tools → Qobuz** を開きます。

### 1. Auth token（認証トークン・必須）

ご自身の Qobuz アカウントを識別するための認証トークンを設定します：

1. Web ブラウザで [Qobuz Web Player](https://play.qobuz.com/) にログインします。
2. キーボードの **F12** キーを押して開発者ツールを開きます。
3. **Application**（または「ストレージ」）タブ → **Local Storage** → `https://play.qobuz.com` を選択します。
4. キー一覧から `user_auth_token` を探し、その値をコピーします。
5. foobar2000 の設定画面にある **Auth token** 欄に貼り付け、**Apply** をクリックします。

*(※ [qobuz-dl](https://github.com/Sei969/qobuz-dl) を利用している場合は、`~/.config/qobuz-dl/config.ini` 内の `auth_token` からも取得できます)*

### 2. Audio quality（再生音質）

ストリーミング再生の最大音質を選択します：

| 設定項目 | フォーマットID | 仕様 |
|---|---|---|
| **Studio Master** | 27 | 24-bit FLAC、最大 192 kHz |
| **Hi-Res** | 7 | 24-bit FLAC、最大 96 kHz |
| **CD Quality** | 6 | 16-bit FLAC、44.1 kHz |
| **MP3 320 kbps** | 5 | 320 kbps MP3 |

### 3. Max search results（最大検索件数）

検索クエリごとに取得する最大件数を設定します（初期値: 1,000件、設定可能範囲: 1〜1,000件）。

### 4. Advanced overrides（詳細設定・通常は空欄で可）

プラグイン起動時に Qobuz Web Player から最新の `app_id` と署名用シークレットキーを自動取得します。通常は空欄のままで動作します。自動取得に失敗した場合のみ手動入力してください。

### 5. Qobuz Hearted and 'Local' Library（お気に入りと「ローカル」ライブラリ）

**File → Preferences → Tools → Qobuz → Library** を開きます。

![ライブラリの設定ページ](screenshots/libraryConfig.png)

1. **Library folder** を選び、**Apply** をクリックします。普段の音楽フォルダでも構いません。先にアルバムを追加した場合は、プラグインがフォルダを尋ねます。
2. 未登録の場合は、同じフォルダを **Preferences → Media Library** にも追加します。必要な場合は、プラグインがそのページを開くか尋ねます。

最初に何かを保存したときに、その中に `Qobuz` フォルダが作られます。次の 2 種類が同じフォルダに入ります。

- **Qobuz でお気に入り登録したもの**: foobar2000 で登録したものは、下でチェックした種類であればすぐに保存されます。Qobuz 側で登録したものは、**Sync now** または **View → Qobuz → Sync hearts to library** を実行したときに取り込まれます。
- **自分で追加したアルバム**（**Add Album to Library**）: 同期で削除されることはありません。

どちらも Qobuz への小さなリンクファイルで、音楽ファイルではありません。音楽は常にストリーミング再生されます。

`%qobuz_source%` を列に追加すると、`hearted`、`added`、またはその両方が表示されます。自分で追加したものを一覧にするには、`qobuz_source IS added` で検索します。

foobar2000 がフォルダをまだ監視していない場合は、設定ページに表示されます。

同期する対象は自由に組み合わせられます。

foobar2000 でお気に入りに登録すると、チェックした種類は同期なしですぐに保存されます。Qobuz 側で登録したものは **Sync now** で取り込みます。

- **Albums**: お気に入りのアルバム。
- **Artists**: お気に入りアーティストの全リリース。ゲスト参加のみの作品は含みません。初回は数分かかることがあります。
- **Songs**: お気に入りの曲のみ。アルバムまたは同じ録音がライブラリにある場合は省略されます。

登録を解除するかチェックを外すと、次の同期で削除されます。すべてのチェックを外した場合は、同期の前に確認が表示されます。自分でも追加したアルバムは残り、（フォルダ構成に `%qobuz_source%` を使っていない限り）ファイルも移動しません。同期で Qobuz アカウントが変更されることはありません。

削除の前に、アルバムや曲がまだ Qobuz にあるかを確認します。配信が終了したものは再生不可として残ります。ただし、同じ録音の別リリースをお気に入りにしている場合、配信が終了した曲はそれに置き換わります。削除するには **Remove from Qobuz Library** を使います。

設定を変更して **Apply** を押すと、`Qobuz` フォルダの移動、フォルダ構成の反映、同期をまとめて行うかどうかを一度だけ確認します。2 つのライブラリが統合されることはありません。移動先にすでに `Qobuz` フォルダがある場合や別のドライブの場合は、移動せずにその旨を表示します。その場合は自分で移動すると、プラグインはその場所から処理を続けます。

- **Rebuild folders**: 保存済みアルバムを現在のフォルダ構成に合わせて移動します。
- **Refresh details**: 全アルバムの情報を Qobuz から再取得します。
- Album List でアーティスト、アルバム、フォルダを右クリックし、**Qobuz** を開くと、選択した範囲だけを操作できます。
  - **Update from Qobuz**: 選択したアルバムの情報を再取得します。
  - **Get New Releases by This Artist**: 未保存のリリースを追加します。自分で追加したものとして扱われるため、同期で削除されることはありません。
  - **Remove from Qobuz Library**: 確認のうえ、選択したアルバムを削除します。お気に入りのものは、次の同期で戻らないように、チェックした種類について Qobuz の登録も解除します。お気に入りを読み取れない場合は何も削除しません。**Artists** にチェックがある場合、お気に入りアーティストの作品は、Qobuz でそのアーティストの登録を解除するまで同期のたびに戻ります。
  - 3 つとも現在のライブラリフォルダが対象です。それ以外の場所にあるファイルは変更せず、その旨を表示します。
- プラグインがファイルを移動または改名しても、プレイリストはそのまま使えます。自分で移動したファイルは対象外です。

### 6. Play reports（再生レポート）

*普段聴いているアーティストをぜひ応援してください！*

**View → Qobuz → Play reports...** を開きます。チェックを入れた項目だけが送信されます。

![再生レポートの設定ページ](screenshots/playReports.png)

- **What you play**: 曲の半分、または 4 分を聴いた時点で送信します。Qobuz の曲番号、開始時刻、音質、アカウント番号を含みます。
- **How long you listened**: 曲の終了時に送信します。Qobuz が発行したストリームのコード、開始時刻、再生した秒数、本プラグインの名前とバージョンを含みます。ほかに常に同じ値の項目が 3 つあります（空のセッションコード、オンライン: はい、ローカルファイル: いいえ）。

設定ページの各項目に、送信内容を確認できるリンクがあります。

アーティストの実績として数えられる可能性を高めるには、両方にチェックを入れてください。Qobuz 公式プレーヤーも両方を送信しており、[2018 年の Qobuz の説明書](https://web.archive.org/web/20180611030533/https://github.com/Qobuz/api-documentation#reporting-of-audio-streams)には、アプリはすべての再生を報告しなければならないと書かれていました。ただし、Qobuz は集計方法を公開していません。どちらの場合も、Qobuz は配信した曲を把握できます。送信できなかったレポートは保存され、後で再送されます。Qobuz が受け取っても応答が届かなかった場合は、2 回送信されます。

### うまく動かないとき

Qobuz の設定ページで **Detailed log** にチェックを入れて、もう一度試してください。**View → Console** に Qobuz への全リクエストと同期の結果が表示されます。トークン、アカウント番号、ストリームのコードは含まれません。検索語とライブラリフォルダは表示されます。

### 再生できなくなった曲

配信が終了した曲に対して、Qobuz は 30 秒のサンプルを返します。プラグインはこれを再生失敗として扱い、そのアルバムだけを Qobuz に確認します。

- 配信終了の曲は削除されず、再生不可として記録されます。アルバムごとに 1 回通知します。
- `%qobuz_status%` を列に追加すると `unavailable` と表示されます。
  - 再生エラーを避けるには、プラグイン「Skip Track」（`foo_skip`）を設定して使ってください。
- 一覧にするには、ライブラリで `qobuz_status IS unavailable` を検索します。
- 配信が再開された場合は、**Update from Qobuz** または再生で記録が消えます。

### フォルダ構成の書き方

**Folder structure** はフォルダ名とファイル名の型です。曲ごとに内容が埋め込まれます。

- `%名前%` は曲情報に置き換わります。`%album artist%` は `Avicii` になります。
- `/` で新しいフォルダになります。最後の `/` より後ろがファイル名です。
- `[ ]` の中は、情報がない場合に省略されます。
- `$left(%date%,4)` は先頭 4 文字です。`2013-09-13` は `2013` になります。
- `$num(%tracknumber%,2)` は 2 桁に揃えます。`1` は `01` になります。
- その他の文字はそのまま使われます。

初期設定の内訳:

| 部分 | 結果 |
| --- | --- |
| `%album artist%/` | `Avicii\` |
| `[$left(%date%,4) - ]%album%/` | `2013 - True\` |
| `[$if(%totaldiscs%,%discnumber%-,)]` | 複数枚組の 2 枚目は `2-`、1 枚の場合は何も付きません |
| `$num(%tracknumber%,2) - %title%` | `01 - Wake Me Up` |

使える項目: `%album artist%`、`%artist%`、`%album%`、`%title%`、`%tracknumber%`、`%discnumber%`、`%totaldiscs%`、`%date%`、`%genre%`、`%label%`、`%composer%`。

コピーして使える例:

| 構成 | 結果 |
| --- | --- |
| `%genre%/%album artist%/%album%/$num(%tracknumber%,2) - %title%` | `Dance\Avicii\True\01 - Wake Me Up` |
| `%album artist% - %album%/$num(%tracknumber%,2). %title%` | `Avicii - True\01. Wake Me Up` |
| `$left(%date%,4)/%album artist% - %album%/$num(%tracknumber%,2) - %title%` | `2013\Avicii - True\01 - Wake Me Up` |
| `$upper($left(%album artist%,1))/%album artist%/%album%/$num(%tracknumber%,2) - %title%` | `A\Avicii\True\01 - Wake Me Up` |
| `%label%/%album artist% - %album%/$num(%tracknumber%,2) - %title%` | `PRMD\Avicii - True\01 - Wake Me Up` |

入力欄の下に結果の例が表示されます。**Apply** を押すと、保存済みアルバムも移動するかを確認します。**Reset page** で初期値に戻ります。Library folder の欄も空になります。

---

## 使い方ガイド

1. **検索ダイアログを開く**:
   - メニューの **View → Qobuz → Search…** を選択します。
   - 検索ワード（アーティスト名、アルバム名、曲名）を入力し、**Enter** キーを押すか「Search」ボタンをクリックします。
2. **検索結果の確認**:
   - 初期状態では「Albums（アルバム検索）」が選択されています。「Tracks」ラジオボタンでトラック検索に切り替えることも可能です。
   - カラムヘッダー（Release 年、音質、タイトル等）をクリックして昇順・降順に並び替えできます。
   - 「▼ Narrow results」をクリックすると結果を絞り込めます。「Clear」で解除します。
3. **右クリックコンテキストメニュー**:
   - **Add to Playlist**: 選択したトラックまたはアルバム内の全曲を現在のプレイリストに追加します。
   - **Play Now**: プレイリストに追加して即座に再生を開始します。
   - **Add Album to Library**: アルバムを Qobuz ライブラリフォルダに保存します。
   - **Heart Track**、**Heart Album**、**Heart Artist**: Qobuz のお気に入りに登録します。
   - **Album Properties...**: アルバムの詳細情報画面を開きます。
   - **Track Properties...** *(Tracks 検索時)*: トラックの詳細情報画面を開きます。
   - **Show Album Art**: 高解像度のアルバムアート単体ビューアを開きます。
   - **Open in Web**: Qobuz のウェブサイトでトラックまたはアルバムを開きます。
   - 検索結果の下のボタンと、アルバム・トラックの詳細画面からも同じ操作ができます。foobar2000 の右クリックメニューの **Qobuz** からは、**Add to Playlist** と **Play Now** 以外の操作ができます。
4. **アルバムからのドリルダウン**:
   - Albums モードでアルバム項目をダブルクリックすると、そのアルバムの収録曲一覧がトラックリストとして展開表示されます。

### 検索をタブとして追加する

標準の UI:

1. **View → Layout → Enable layout editing mode** をオンにします。
2. プレイリストを右クリックし、**Replace UI Element...** から **Tabs** を選びます。
3. タブバーを右クリックし、**Add New Tab** を選びます。
4. 空のタブを右クリックし、**Add New UI Element...** から **Utility** の **Qobuz Search** を選びます。
5. 編集モードをオフにします。

Columns UI:

1. **Preferences → Display → Columns UI → Layout** を開きます。
2. **Tab stack** を右クリックします。ない場合は **Insert panel → Splitters** で追加します。
3. **Insert panel → Panels → Qobuz Search** を選びます。
4. **Apply** をクリックします。

---

## Windows 上でのビルド方法

### 必要な環境

- Visual Studio 2022（「C++ によるデスクトップ開発」ワークロードをインストール）
- CMake ≥ 3.24
- Windows 10/11 SDK（10.0.19041.0 以降）
- C++20 対応コンパイラ（foobar2000 SDK の要求仕様）

foobar2000 SDK、Columns UI SDK、JSON ライブラリは CMake の構成時に自動的にダウンロードされ、`.deps/` フォルダに展開されます。

### ビルドコマンド

リポジトリのルートディレクトリでコマンドプロンプトまたは PowerShell を開きます：

#### 64-bit (x64) Release ビルド:
```bat
cmake -B build-msvc -A x64
cmake --build build-msvc --config Release
:: 出力ファイル: build-msvc/Release/foo_qobuz.dll
```

#### 32-bit (x86) Release ビルド:
```bat
cmake -B build-msvc-x86 -A Win32
cmake --build build-msvc-x86 --config Release
:: 出力ファイル: build-msvc-x86/Release/foo_qobuz.dll
```

### コンポーネントパッケージ (`.fb2k-component`) の作成

32-bit と 64-bit の両方をビルドした後、以下のコマンドで統合パッケージを作成できます：

```bat
cmake -DFOO_DLL="build-msvc/Release/foo_qobuz.dll" ^
      -DEXTRA_DLL="build-msvc-x86/Release/foo_qobuz.dll" ^
      -DOUTPUT="foo_qobuz.fb2k-component" ^
      -DARCH_X86=FALSE ^
      -P cmake/package_component.cmake
```

## Linux でのビルド

CMake 3.24 以降、make、LLVM（clang-cl、lld-link、llvm-rc）、[xwin](https://github.com/Jake-Shadle/xwin) が必要です。最初のコマンドは Windows SDK をダウンロードします。`--accept-license` は、その Microsoft ライセンスに同意するものです。

```sh
xwin --accept-license --arch x86 --arch x86_64 --cache-dir .deps/xwin-cache splat --output .deps/xwin
cmake --preset linux-cross
cmake --build build-clang --parallel
cmake --preset linux-cross-x86
cmake --build build-clang-x86 --parallel
cmake -DFOO_DLL=build-clang/foo_qobuz.dll -DEXTRA_DLL=build-clang-x86/foo_qobuz.dll -DOUTPUT=foo_qobuz.fb2k-component -DARCH_X86=FALSE -P cmake/package_component.cmake
```

## テスト

テストはバイブコーディング（AI による生成）で作成しました。ライブラリ機能の追加に合わせて本フォークで新しく加えたもので、検索、お気に入り、再生レポートも対象です。

単体テストは Linux でのみ動作します。CMake と C++20 対応コンパイラが必要です。foobar2000 は不要です。GitHub では `main` へのプッシュ、プルリクエスト、リリースのたびに実行されます。

```sh
cmake -S tests -B build-tests
cmake --build build-tests
ctest --test-dir build-tests
```

エンドツーエンドテストは、一時的な foobar2000 でお気に入りのアルバムと曲を同期し（アーティストは対象外）、保存した曲がすべて表示されるかを確認します。Qobuz アカウントは読み取るだけです。

- PowerShell 7.4、sqlite3、インストール済みの 64-bit 版 foobar2000、認証トークンを書いたファイルが必要です。Linux では Wine も必要です。
- foobar2000 は `Program Files`、Linux では `/usr/share/foobar2000` から探します。別の場所にある場合は `-Foobar <フォルダ>` を追加してください。
- アカウントに、お気に入りのアルバムまたは曲が 1 つ以上必要です。
- Windows では、先に foobar2000 を終了してください。
- `-Dll` には、ビルドした 64-bit 版プラグインを指定します。Windows では `build-msvc/Release/foo_qobuz.dll` です。

```sh
pwsh tests/end_to_end.ps1 -Dll build-clang/foo_qobuz.dll -TokenFile token.txt
```

---

## インストール手順

1. [Releases](../../releases) から `foo_qobuz.fb2k-component` をダウンロードします。
2. foobar2000 のメニューから **File → Preferences → Components** を開きます。
3. **Install…** ボタンをクリックし、ダウンロードしたファイルを選択します。
4. **OK** をクリックし、メッセージに従って foobar2000 を再起動します。
5. 再起動後、**File → Preferences → Tools → Qobuz** を開き、Auth Token を設定してください。

---

## 謝辞

オリジナルのプラグインを開発し、オープンソースとして公開してくださった原作者 **Carl Kittelberger (icedream)** 氏に心より感謝申し上げます。本フォークはその優れた基盤の上に成り立っています。

検索画面、アルバム・トラックの詳細画面、アートビューア、現在の Qobuz Web プレーヤーへの対応を追加した **[yasudaz](https://github.com/yasudaz/fb2k-qobuz-plus)** 氏にも感謝申し上げます。

---

## 告白

はい、このリポジトリ `foo_qobuz_plus_plus` には、バイブコーディング（AI による生成）で作成した機能があります。

---

## ライセンス

本プロジェクトは **GNU General Public License v3.0 or later** ([GPL-3.0-or-later](LICENSE)) の下で公開されています。

[JSON for Modern C++](https://github.com/nlohmann/json)（Copyright (c) 2013-2023 Niels Lohmann、[MIT License](https://github.com/nlohmann/json/blob/v3.11.3/LICENSE.MIT)）を使用しています。

*Qobuz は Xandrie SA の登録商標です。本プロジェクトは有志による独立した開発であり、Qobuz 公式とは一切提携・推奨関係にありません。*

