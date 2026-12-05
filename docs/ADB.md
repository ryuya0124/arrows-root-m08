# Shizukuを使わないADB手順

[README](../README.md)／[English](ADB.en.md)

この手順ではShizukuをインストール・起動せず、PCの`adb shell`（uid 2000）で同梱ツールを実行します。アプリのボタンは使いません。root取得の中身はアプリと同じ`timer`、KOパッチャー、KernelSU v3.3.1です。bootloader解除やbootイメージの書き換えは行いません。

**対象はREADMEに記載したM08のカーネルです。** `timer leak`と`timer capload`は失敗時に端末が再起動する可能性があります。実行する起動で1度だけ試行し、失敗・切断・中断後は同じ起動中に再実行しないでください。端末側スクリプトは`attempt.boot`で同じboot IDの再試行を止めます。rootが既に動作中なら何も変更しません。

## 準備

1. [リリース](https://github.com/ryuya0124/arrows-root-m08/releases)の**ソース入りZIP**を展開し、展開された`arrows-root-m08`ディレクトリでターミナルを開きます。以下はmacOS/Linux/WSLのシェル向けです。
2. [KernelSU Manager v3.3.1（32680）](https://github.com/tiann/KernelSU/releases/tag/v3.3.1)を端末にインストールします。
3. 開発者向けオプションのUSBデバッグまたはワイヤレスデバッグでADBを許可します。複数端末を接続している場合は、`adb devices`で**M08のシリアル**を確認します。

```sh
adb devices
SERIAL='ここにM08のシリアル'
adb -s "$SERIAL" shell id
```

`id`に`uid=2000(shell)`が表示されることを確認してください。`adb root`は使いません。

## ファイル配置と事前確認

```sh
adb -s "$SERIAL" shell 'mkdir -p /data/local/tmp/arrowsroot-m08'
adb -s "$SERIAL" push app/src/main/assets/. /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" push scripts/adb-assets.sha256 /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" push scripts/adb-root-device.sh /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" shell 'chmod 700 /data/local/tmp/arrowsroot-m08 && chmod 700 /data/local/tmp/arrowsroot-m08/timer /data/local/tmp/arrowsroot-m08/m08_ko_patch /data/local/tmp/arrowsroot-m08/ksud'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check'
```

`check`はroot取得を始めません。ADB shellのUID、カーネル、bootloaderのロック、SELinux、ビルド、セキュリティパッチ、KernelSU Manager、ファイルのSHA-256、同じ起動での試行記録を確認します。既にrootが有効な場合は早期終了し、残りの確認は行いません。`KernelSU root is already active`ならここで終了です。未rootの場合は`Preflight passed`を確認してから進めてください。スクリプトの内容は[`scripts/adb-root-device.sh`](../scripts/adb-root-device.sh)で確認できます。

## root起動

事前確認が通った場合だけ、次の**いずれか**を実行します。Shizukuは不要です。

```sh
# 通常起動
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run'
```

```sh
# KernelSUの全モジュールを無効にして起動
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run --disable-modules'
```

成功時は`SUCCESS: KernelSU uid 0, SELinux Enforcing`が表示されます。`--disable-modules`は各モジュールの`disable`ファイルを作るため、無効化は再起動後も残ります。KernelSU Managerから個別に再有効化できます。

ビルドfingerprintまたはセキュリティパッチが異なる場合、`check`と`run`は停止します。差異を理解して続ける場合は、**事前確認と実行の両方**に`--ignore-device-warning`を追加します。

```sh
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check --ignore-device-warning'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run --ignore-device-warning'
```

カーネル、bootloader、SELinuxの確認は解除されません。別ビルドでの動作は確認されていません。

このADB経路自体は未rootから実機で実行していません。アプリ経路の確認内容と技術的な詳細は[開発者向け文書](DEVELOPMENT.md)を参照してください。
