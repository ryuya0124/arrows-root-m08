# Shizukuを使わないADB手順

[README](../README.md)／[English](ADB.en.md)

PCのADB shell（uid 2000）でアプリと同じ同梱ツールを使います。bootloader解除とbootイメージ書き換えは行いません。`run`は失敗時に端末が再起動する可能性があります。同じ起動中の再試行はしないでください。既にrootが有効な場合は何も変更しません。

1. [リリース](https://github.com/ryuya0124/arrows-root-m08/releases)のソース入りZIPを展開し、`arrows-root-m08`ディレクトリを開きます。
2. [KernelSU Manager v3.3.2](https://github.com/tiann/KernelSU/releases/tag/v3.3.2)か[KernelSU Next Manager v3.4.2](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.4.2)を端末にインストールします。
3. USBまたはワイヤレスデバッグを許可して、M08のシリアルを指定します。

```sh
adb devices
SERIAL='ここにM08のシリアル'
adb -s "$SERIAL" shell id
adb -s "$SERIAL" shell 'mkdir -p /data/local/tmp/arrowsroot-m08'
adb -s "$SERIAL" push app/src/main/assets/. /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" push scripts/adb-assets.sha256 scripts/adb-root-device.sh /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" shell 'chmod 700 /data/local/tmp/arrowsroot-m08 && chmod 700 /data/local/tmp/arrowsroot-m08/timer /data/local/tmp/arrowsroot-m08/m08_ko_patch /data/local/tmp/arrowsroot-m08/ksud-ksu /data/local/tmp/arrowsroot-m08/ksud-next /data/local/tmp/arrowsroot-m08/ksud-next7'
```

`id`が`uid=2000(shell)`であることを確認します。まずManagerの検出だけを確認できます。KernelSU Nextは標準版と公式spoofed版の両方に対応し、spoofed版は版コード・版名と同梱`ksud-next`による署名証明書のSHA-256で判定します。

```sh
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh manager --next'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh manager --next7'
```

次のどちらかの組み合わせで、`check`が`Preflight passed`を返した場合だけ`run`を実行します。`--susfs`はSuSFS Guardもロードします。

```sh
# KernelSU
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check --susfs'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run --susfs'

# KernelSU Next UAPI 5
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check --next --susfs'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run --next --susfs'

# KernelSU Next UAPI 7
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check --next7 --susfs'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run --next7 --susfs'
```

SuSFSが不要な場合は両コマンドから`--susfs`を外します。全モジュールを無効にする場合は`run`に`--disable-modules`を追加します。fingerprintまたはセキュリティパッチの警告を確認して続行する場合は、`check`と`run`の両方に`--ignore-device-warning`を付けます。カーネル、bootloaderロック、SELinuxの確認は解除されません。

`manager`はroot取得と端末条件の確認を行わず、Managerだけを調べます。`check`はroot取得を始めず、端末条件、Manager、ファイルのSHA-256、同じ起動での試行記録を確認します。スクリプトは[`scripts/adb-root-device.sh`](../scripts/adb-root-device.sh)にあります。`KernelSU root is already active`なら`run`は不要です。
