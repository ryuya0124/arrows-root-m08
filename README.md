# arrows root M08

[English](README.en.md)

FCNT arrows Alpha（M08）用の**一時rootアプリ**です。KernelSUを起動します。bootloaderの解除やbootイメージの書き換えは行いません。rootは端末を再起動すると消えます。

> **実験版**：対応するM08で未rootからの起動を実機確認済みです。失敗時に端末が再起動する可能性があります。別の個体や更新後の動作は未確認です。

## 対応端末

次の条件を**すべて**満たす端末向けです。アプリは端末情報を確認し、ビルドやセキュリティパッチが異なる場合は警告を表示します。

| 項目 | 対応する値 |
| --- | --- |
| 機種 | FCNT arrows Alpha（M08） |
| Android | 16 |
| ビルド | `W1VH36H.80-34-2-2-1-12-4` |
| セキュリティパッチ | 2026-11-01 |
| カーネル | `6.1.157-android14-11-g14047afecd8b-ab16012876` |

カーネル、bootloaderのロック状態、SELinuxが対応条件を満たさない場合は続行できません。ビルドやセキュリティパッチが変わった端末で警告を無視して続行する操作は、動作未確認のため危険です。

## 準備と使い方

1. [リリースページ](https://github.com/ryuya0124/arrows-root-m08/releases)からAPKをインストールします。
2. [KernelSU Manager v3.3.1（32680）](https://github.com/tiann/KernelSU/releases/tag/v3.3.1)をインストールします。
3. [Shizuku](https://shizuku.rikka.app/guide/setup/)をワイヤレスデバッグまたはADBの**shellモード**で起動します。未rootからのroot起動にはshellモードが必要です。
4. arrows root M08を開き、初回はShizukuの権限を許可します。Shizukuが後から起動した場合も自動接続します。既にrootが有効なら、ボタンを押さずに「KernelSU動作中」と表示します。
5. 未rootなら通常は「root と KernelSU を起動」を押します。KernelSUの全モジュールを無効にして起動したい場合は「全モジュール無効でroot起動」を押します。完了後に「KernelSU動作中」と`STATE=SUCCESS`を確認します。

「全モジュール無効でroot起動」は各モジュールに無効化の印を付けてからKernelSUを起動します。無効化は再起動後も残ります。再び有効にする場合はKernelSU Managerで個別に戻してください。既にKernelSUが動作中なら、どちらのボタンも現在のrootを維持し、モジュールの状態を変更しません。

再起動後はrootが消えます。再び使う際はShizukuをshellモードで起動し直してください。画面は端末の言語に合わせて日本語または英語で表示されます。

## Shizukuを使わないADB手順

Shizukuを使いたくない場合は、PCのADB shellから同じ同梱ツールを実行できます。**ソース入りZIP**を展開し、M08のシリアルを指定して、`check`で条件を確認してから`run`を実行します。アプリのボタンやShizukuの権限は不要です。

```sh
SERIAL='ここにM08のシリアル'
adb -s "$SERIAL" shell id
adb -s "$SERIAL" shell 'mkdir -p /data/local/tmp/arrowsroot-m08'
adb -s "$SERIAL" push app/src/main/assets/. /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" push scripts/adb-assets.sha256 scripts/adb-root-device.sh /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" shell 'chmod 700 /data/local/tmp/arrowsroot-m08 && chmod 700 /data/local/tmp/arrowsroot-m08/timer /data/local/tmp/arrowsroot-m08/m08_ko_patch /data/local/tmp/arrowsroot-m08/ksud'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check'
```

`check`で`Preflight passed`と表示された場合だけ、次を実行します。`KernelSU root is already active`なら実行不要です。

```sh
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run'
```

`id`は`uid=2000(shell)`である必要があります。`run`はroot取得を始め、失敗時には端末が再起動する可能性があります。全モジュール無効起動と端末情報の警告を明示的に無視するオプション、各コマンドの説明は[ADB手順](docs/ADB.md)にあります。

## 動かない場合

- Shizukuに接続できない：Shizukuが起動中か、shellモードかを確認してください。
- 端末情報が一致しない：実行ログの差異を確認してください。「警告を無視して続行」はビルドとセキュリティパッチの警告に限ります。カーネルなどの必須確認は解除されません。
- 実行に失敗した：アプリの実行ログを保存してください。同じ起動中は自動再試行しません。

未rootからのroot取得はv0.3.0で実機確認済みです。v0.4.0で追加した警告の続行操作と全モジュール無効起動は、未rootからの実機実行は未検証です。詳しい検証範囲は開発者向け文書に記載しています。

開発・ビルド手順、内部動作、詳しい検証結果、出典とライセンスは[開発者向け文書](docs/DEVELOPMENT.md)を参照してください。画面はMaterial 3に対応しています。
