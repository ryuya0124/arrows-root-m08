# arrows root M08

[English](README.en.md)

FCNT arrows Alpha（M08）向けの一時rootアプリです。KernelSU v3.3.2、KernelSU Next v3.4.2のUAPI 5版・UAPI 7版を選び、必要ならSuSFS Guard LKMもロードできます。bootloader解除とbootイメージの書き換えは行いません。rootは再起動で消えます。

## できること

- ShizukuのADB shellモードを準備した後、アプリでKernelSUまたはKernelSU Nextの一時rootを起動できます。マネージャーは製品名・UAPI・対応版を表示する一覧から選びます。対応するKernelSU Next ManagerのUAPIを初期選択します。
- root起動時にSuSFS Guard LKMを一緒にロードできます。初期設定はオンで、ロード後はアプリに検出状態を表示します。
- 「全モジュール無効でroot起動」を選ぶと、KernelSUの全モジュールを無効にして起動できます。
- 起動前に選択したManagerの有無・バージョンと端末条件を確認し、現在のrootとSuSFS Guardの状態を表示します。
- Shizukuを使わず、PCからADBコマンドで同じ一時root起動を試せます。

対応するのは、Android 16、ビルド`W1VH36H.80-34-2-2-1-12-4`、2026-11-01セキュリティパッチ、カーネル`6.1.157-android14-11-g14047afecd8b-ab16012876`のM08です。異なるfingerprintやパッチは警告後に続行できますが、カーネル・bootloaderロック・SELinuxの確認は必須です。root起動に失敗すると端末が再起動する可能性があります。

## 使い方

1. [リリース](https://github.com/ryuya0124/arrows-root-m08/releases)からAPKをインストールします。
2. [KernelSU Manager v3.3.2](https://github.com/tiann/KernelSU/releases/tag/v3.3.2)か[KernelSU Next Manager v3.4.2](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.4.2)をインストールします。NextのUAPI 5はリリース版`33355`、UAPI 7は[公式CIビルド](https://github.com/KernelSU-Next/KernelSU-Next/actions/runs/49091211103)`33764`に固定しています。どちらも公式の通常版とspoofed版に対応します。
3. [Shizuku](https://shizuku.rikka.app/guide/setup/)をADB shellモードで起動し、アプリに権限を許可します。
4. インストール済みで対応版が一致するManagerだけが一覧に表示されます。KernelSU Next Managerがあれば、そのUAPIを初期選択します。KernelSU Managerだけが見つかった場合はKernelSUを選びます。対応するManagerがなければ起動ボタンは使えません。SuSFS Guardはオンです。
5. 「選択したrootを起動」を押します。全モジュールを無効にして起動する場合は専用ボタンを押します。

起動ボタンを押すと、Shizuku経由で選択したManagerのインストールと対応バージョンを確認します。KernelSU Nextのspoofed版は、パッケージ名ではなく公式署名証明書と対応するバージョンで判定します。不足や版違いがあれば画面に表示し、root起動は始めません。独自に再署名したAPKは検出対象外です。

選択したUAPIに対応するKernelSUドライバーと`ksud`を使います。

rootマネージャーの選択欄にはインストール済みの対応版だけを表示し、通常版とspoofed版は別項目です。両方インストールされていても選んだ方を使用し、NextのLKMロード後にカーネルが認識するManager UIDを選択先へ切り替えて検証します。「端末と環境」には両方のUAPIと版番号を短く表示します。

既にrootが有効な場合、アプリは状態を表示し、現在のrootとモジュールには触れません。SuSFSの状態表示はroot権限でGuardの存在を確認します。SuSFSの設定操作は対応する`ksud`やSuSFS向けツールから行います。公式KernelSU ManagerにはSuSFS専用の設定画面はありません。

全モジュール無効起動は各モジュールに`disable`ファイルを作ります。再起動後も無効状態が残るため、再び使う際はManagerで個別に有効にしてください。

## Shizukuを使わない場合

PCのADB shellから同梱ツールを使用できます。ソース入りZIPを展開し、[ADB手順](docs/ADB.md)に従ってください。`manager --next`と`manager --next7`で各版のManager検出だけを確認でき、`check`で端末条件も事前確認できます。起動する場合だけ`run`を実行します。

開発・ビルド・技術的な制約は[開発者向け文書](docs/DEVELOPMENT.md)にあります。画面はMaterial 3と日本語・英語に対応しています。

## 開発を応援する

このプロジェクトが役に立ったら、[GitHub Sponsors](https://github.com/sponsors/ryuya0124) で開発を応援していただけるとうれしいです。

[![開発を応援する](https://img.shields.io/badge/Sponsor-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/ryuya0124)
