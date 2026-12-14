# arrows root M08

[English](README.en.md)

FCNT arrows Alpha（M08）向けの一時rootアプリです。KernelSU v3.3.2またはKernelSU Next v3.4.2を選び、必要ならSuSFS Guard LKMもロードできます。bootloader解除とbootイメージの書き換えは行いません。rootは再起動で消えます。

対応するのは、Android 16、ビルド`W1VH36H.80-34-2-2-1-12-4`、2026-11-01セキュリティパッチ、カーネル`6.1.157-android14-11-g14047afecd8b-ab16012876`のM08です。異なるfingerprintやパッチは警告後に続行できますが、カーネル・bootloaderロック・SELinuxの確認は必須です。root起動に失敗すると端末が再起動する可能性があります。

## 使い方

1. [リリース](https://github.com/ryuya0124/arrows-root-m08/releases)からAPKをインストールします。
2. [KernelSU Manager v3.3.2](https://github.com/tiann/KernelSU/releases/tag/v3.3.2)か[KernelSU Next Manager v3.4.2](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.4.2)をインストールします。
3. [Shizuku](https://shizuku.rikka.app/guide/setup/)をADB shellモードで起動し、アプリに権限を許可します。
4. アプリでManagerと同じKernelSUの種類を選びます。SuSFS Guardを使う場合はスイッチをオンにします。
5. 「選択したrootを起動」を押します。全モジュールを無効にして起動する場合は専用ボタンを押します。

既にrootが有効な場合、アプリは状態を表示し、現在のrootとモジュールには触れません。SuSFSの状態表示はGuardのモジュールが見えるかだけを示します。SuSFSの設定操作は各Managerではなく、対応する`ksud`やSuSFS向けツールから行います。公式KernelSU ManagerにはSuSFS専用の設定画面はありません。

全モジュール無効起動は各モジュールに`disable`ファイルを作ります。再起動後も無効状態が残るため、再び使う際はManagerで個別に有効にしてください。

## Shizukuを使わない場合

PCのADB shellから同梱ツールを使用できます。ソース入りZIPを展開し、[ADB手順](docs/ADB.md)に従ってください。`check`で事前確認してから、起動する場合だけ`run`を実行します。

開発・ビルド・技術的な制約は[開発者向け文書](docs/DEVELOPMENT.md)にあります。画面はMaterial 3と日本語・英語に対応しています。
