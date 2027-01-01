# Shizukuを使わないADB手順

[README](../README.md)／[English](ADB.en.md)

PCのADB shell（uid 2000）でアプリと同じ同梱ツールを使います。bootloader解除とbootイメージ書き換えは行いません。`run`は失敗時に端末が再起動する可能性があります。同じ起動中の再試行はしないでください。既にrootが有効な場合は何も変更しません。

1. [リリース](https://github.com/ryuya0124/arrows-root-m08/releases)のソース入りZIPを展開し、`arrows-root-m08`ディレクトリを開きます。
2. [KernelSU Manager v3.3.2](https://github.com/tiann/KernelSU/releases/tag/v3.3.2)、[KernelSU Next Manager v3.4.2（UAPI 5）](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.4.2)、[KernelSU Next Manager v3.5.0以上（UAPI 7）](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.5.0)のいずれかを端末にインストールします。
3. USBまたはワイヤレスデバッグを許可して、M08のシリアルを指定します。

```sh
adb devices
SERIAL='ここにM08のシリアル'
adb -s "$SERIAL" shell id
adb -s "$SERIAL" shell 'mkdir -p /data/local/tmp/arrowsroot-m08'
adb -s "$SERIAL" push app/src/main/assets/. /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" push scripts/adb-assets.sha256 scripts/adb-root-device.sh /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" shell 'chmod 700 /data/local/tmp/arrowsroot-m08 && chmod 700 /data/local/tmp/arrowsroot-m08/timer /data/local/tmp/arrowsroot-m08/m08_ko_patch /data/local/tmp/arrowsroot-m08/m08_manager_select /data/local/tmp/arrowsroot-m08/ksud-ksu /data/local/tmp/arrowsroot-m08/ksud-next /data/local/tmp/arrowsroot-m08/ksud-next7'
```

`id`が`uid=2000(shell)`であることを確認します。まずManagerの検出だけを確認できます。KernelSU Nextは公式署名の標準版とspoofed版の両方に対応します。`--spoofed`を付けると、通常版もインストールされている場合にspoofed版を明示的に選べます。

```sh
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh manager --next'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh manager --next7'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh manager --next7 --spoofed'
```

次のいずれかの組み合わせで、`check`が`Preflight passed`を返した場合だけ`run`を実行します。SuSFSのKOはこのリポジトリには含まれません。

```sh
# KernelSU
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run'

# KernelSU Next UAPI 5
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check --next'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run --next'

# KernelSU Next UAPI 7
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check --next7'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run --next7'
```

全モジュールを無効にする場合は`run`に`--disable-modules`を追加します。従来の`--susfs`は、旧版Guardを誤ってロードしたと思い込まないよう、外部モジュールの案内を出して実行前に停止します。fingerprintまたはセキュリティパッチの警告を確認して続行する場合は、`check`と`run`の両方に`--ignore-device-warning`を付けます。カーネル、bootloaderロック、SELinuxの確認は解除されません。

ランダムパッケージ名のManagerで起動する場合は、`check`と`run`の**両方**へ`--spoofed`を追加します。UAPI 7の同梱KOと`ksud`はv3.5.0です。Managerはv3.5.0以上かつ版コード33808以上を受け入れますが、将来のManagerが必要UAPIを変更した場合は同梱ドライバーを更新する必要があります。

`manager`はroot取得と端末条件の確認を行わず、Managerだけを調べます。`check`はroot取得を始めず、端末条件、Manager、ファイルのSHA-256、同じ起動での試行記録を確認します。スクリプトは[`scripts/adb-root-device.sh`](../scripts/adb-root-device.sh)にあります。`KernelSU root is already active`なら`run`は不要です。

SuSFS 2.4.0の導入は[READMEの手順](../README.md#susfs-240を使う場合)に従ってください。KernelSU Managerで[inforcqbの公式ZIP v2.4.0-r9](https://github.com/inforcqb/susfs4ksu-for-lkm/releases/tag/v2.4.0-r9)をインストールし、Managerのソフトリブートで反映します。旧Guardがロード済みの場合は先に通常再起動が必要です。ロード失敗時は`/data/adb/modules/susfs_guard_lkm/load.log`を確認してください。
