# arrows root M08

[![GitHub stars](https://img.shields.io/github/stars/ryuya0124/arrows-root-m08?style=flat-square&color=e0a500)](https://github.com/ryuya0124/arrows-root-m08/stargazers)
[![GitHub release downloads](https://img.shields.io/github/downloads/ryuya0124/arrows-root-m08/total?style=flat-square&color=007ec6)](https://github.com/ryuya0124/arrows-root-m08/releases)
[![GitHub release](https://img.shields.io/github/v/release/ryuya0124/arrows-root-m08?style=flat-square&color=2da44e)](https://github.com/ryuya0124/arrows-root-m08/releases/latest)
![Android 16](https://img.shields.io/badge/Android-16-168454?style=flat-square&logo=android&logoColor=white)

[English](README.en.md)

FCNT arrows Alpha（M08）向けの一時rootアプリです。KernelSU v3.3.2、KernelSU Next v3.4.2（UAPI 5）またはv3.5.0以上のManager（UAPI 7）を選べます。bootloader解除とbootイメージの書き換えは行いません。rootは再起動で消えます。SuSFSは別の公式モジュールとして導入します。

## できること

- ShizukuのADB shellモードを準備した後、アプリでKernelSUまたはKernelSU Nextの一時rootを起動できます。マネージャーは製品名・UAPI・対応版を表示する一覧から選びます。対応するKernelSU Next ManagerのUAPIを初期選択します。
- SuSFS 2.4.0は公式モジュールを別途導入できます。KOはアプリに同梱せず、画面から公式配布ページを開けます。
- 「全モジュール無効でroot起動」を選ぶと、KernelSUの全モジュールを無効にして起動できます。
- 起動前に選択したManagerの有無・バージョンと端末条件を確認し、現在のrootとSuSFSの検出状態を表示します。
- Shizukuを使わず、PCからADBコマンドで同じ一時root起動を試せます。

対応するのは、Android 16、ビルド`W1VH36H.80-34-2-2-1-12-4`、2026-11-01セキュリティパッチ、カーネル`6.1.157-android14-11-g14047afecd8b-ab16012876`のM08です。異なるfingerprintやパッチは警告後に続行できますが、カーネル・bootloaderロック・SELinuxの確認は必須です。root起動に失敗すると端末が再起動する可能性があります。

## 使い方

1. [リリース](https://github.com/ryuya0124/arrows-root-m08/releases)からAPKをインストールします。
2. [KernelSU Manager v3.3.2](https://github.com/tiann/KernelSU/releases/tag/v3.3.2)、[KernelSU Next Manager v3.4.2（UAPI 5・33355）](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.4.2)、[KernelSU Next Manager v3.5.0以上（UAPI 7・版コード33808以上）](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.5.0)のいずれかをインストールします。Nextは公式署名の通常版とランダムパッケージ名のspoofed版に対応します。
3. [Shizuku](https://shizuku.rikka.app/guide/setup/)をADB shellモードで起動し、アプリに権限を許可します。
4. インストール済みで対応版が一致するManagerだけが一覧に表示されます。KernelSU Next Managerがあれば、そのUAPIを初期選択します。KernelSU Managerだけが見つかった場合はKernelSUを選びます。対応するManagerがなければ起動ボタンは使えません。
5. 「選択したrootを起動」を押します。全モジュールを無効にして起動する場合は専用ボタンを押します。

起動ボタンを押すと、Shizuku経由で選択したManagerのインストールと対応バージョンを確認します。KernelSU Nextのspoofed版は、パッケージ名ではなく公式署名証明書と対応するバージョンで判定します。不足や版違いがあれば画面に表示し、root起動は始めません。独自に再署名したAPKは検出対象外です。

選択したUAPIに対応するKernelSUドライバーと`ksud`を使います。

UAPI 7経路に同梱するドライバーと`ksud`はv3.5.0版です。Manager v3.5.0以降は版名と版コードの下限・公式署名を確認して選べます。将来のManagerが必要UAPIやカーネル側の互換性を変更した場合は、このアプリのドライバー更新が必要です。

rootマネージャーの選択欄にはインストール済みの対応版だけを表示し、通常版とspoofed版は別項目です。両方インストールされていても選んだ方を使用し、NextのLKMロード後にカーネルが認識するManager UIDを選択先へ切り替えて検証します。「端末と環境」には両方のUAPIと版番号を短く表示します。

既にrootが有効な場合、アプリは状態を表示し、現在のrootとモジュールには触れません。SuSFSの状態表示はroot権限でLKMの存在を確認します。

## SuSFS 2.4.0を使う場合

1. 一時rootを起動した状態で、[inforcqb/susfs4ksu-for-lkm v2.4.0-r9](https://github.com/inforcqb/susfs4ksu-for-lkm/releases/tag/v2.4.0-r9)の`susfs_guard_lkm-module-v2.4.0-r9-arm64.zip`をKernelSU Managerのモジュール画面からインストールします。上流ZIPにはM08のKMIに合う`android14-6.1`用KOが含まれます。アプリはこのZIPやKOを配布しません。
2. KernelSU Next Managerの「ソフトリブート」で反映します。v3.5.0のソフトリブートは`post-fs-data`を再実行するため、公式モジュール自身がKOを選んでロードします。このアプリはSuSFSをロードしません。別版のGuardが既にロードされている場合、ソフトリブートではカーネルモジュールが残って二重ロードを避けるため、先に通常再起動してから一時rootとモジュール導入をやり直します。
3. 公式モジュールはLKMのロードを担当し、隠蔽ルールは自動設定しません。必要なルールは[公式の制御インターフェース](https://github.com/inforcqb/susfs4ksu-for-lkm/blob/main/PROC_INTERFACES.en.md)に従って設定します。

旧版の内蔵Guardは削除しました。実際のロード結果はKernelSU Managerのモジュール表示と`/data/adb/modules/susfs_guard_lkm/load.log`で確認します。[上流の導入説明](https://github.com/inforcqb/susfs4ksu-for-lkm)も参照してください。

以後、通常再起動するたびに一時rootを起動してからManagerのソフトリブートを行うと、外部SuSFSモジュールの`post-fs-data`が実行されます。一時rootの`late-load`だけでは実行されません。

全モジュール無効起動は各モジュールに`disable`ファイルを作ります。再起動後も無効状態が残るため、再び使う際はManagerで個別に有効にしてください。

## Shizukuを使わない場合

PCのADB shellから同梱ツールを使用できます。ソース入りZIPを展開し、[ADB手順](docs/ADB.md)に従ってください。`manager --next`と`manager --next7`で各版のManager検出だけを確認でき、`--spoofed`でランダムパッケージ名の版を明示的に選べます。`check`で端末条件も事前確認できます。起動する場合だけ`run`を実行します。

開発・ビルド・技術的な制約は[開発者向け文書](docs/DEVELOPMENT.md)にあります。画面はMaterial 3と日本語・英語に対応しています。

## 開発を応援する

このプロジェクトが役に立ったら、[GitHub Sponsors](https://github.com/sponsors/ryuya0124) で開発を応援していただけるとうれしいです。

[![開発を応援する](https://img.shields.io/badge/Sponsor-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/ryuya0124)
