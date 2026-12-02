# arrows root M08 開発者向け文書

[利用者向けREADME](../README.md)

## 対象と実装方針

FCNT arrows Alpha（M08）の2026-11-01パッチ、build `W1VH36H.80-34-2-2-1-12-4`、kernel `6.1.157-android14-11-g14047afecd8b-ab16012876`に固定した一時root実装。bootloader解除、bootイメージの書き換え、パーティション変更は行わない。rootとKernelSU LKMは再起動で消える。

Shizuku UserServiceはADB shellの`uid=2000`、`u:r:shell:s0`で実行する。アプリは機種、fingerprint、セキュリティパッチ、カーネル、bootloaderのロック状態、SELinux Enforcingを照合する。既にKernelSUが動作中なら変更せず成功とする。未root時はKernelSU Manager v3.3.1（32680）も確認する。起動ごとの試行記録を残し、同じboot IDで危険な経路を自動再試行しない。

## root取得の流れ

1. `native/timer.c`の`leak`で現在の起動のKASLR slideを測る。
2. `native/m08_ko_patch.c`が公式KernelSU v3.3.1 KOをそのslide用に修正する。`track_throne`の`init_cred`参照、`setenforce`呼び出しのNOP、227シンボル解決、vermagic修正を出力で確認する。
3. `timer checkko`で絶対アドレスを再確認し、`timer capload`でLKMをロードする。
4. `ksud late-load --allow-shell`を実行する。`su -c id`のuid 0 / `u:r:ksu:s0`とSELinux Enforcingを確認する。起動固有のパッチ済みKOはロード後に削除する。

公式配布のKOはGKI 6.1.166向けであり、M08の6.1.157と同じビルドではない。GKI build 16012876の検証済みシンボルを使い、端末の起動ごとに一時コピーを修正する。KernelSUの配布物をリポジトリ内で改変していない。

## 再現ビルド

macOSのAndroid SDK、NDK r30（`30.0.16248370`）、JDK 17が必要。NDKの場所は`ANDROID_NDK_HOME`で指定できる。

```bash
bash scripts/build-native.sh
JAVA_HOME=/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home bash ./gradlew assembleDebug
python3 scripts/package.py
```

`scripts/make-symbols.py`は検証済みの226 GKIシンボルと`init_cred`から`syms.txt`を生成する。`app/src/main/assets`のKOと`ksud`は公式KernelSU v3.3.1配布物で、アプリは使用前にSHA-256を検証する。

| asset | 公式配布物 | SHA-256 |
| --- | --- | --- |
| `kernelsu-original.ko` | `lkm-aarch64-android14-6.1_kernelsu.ko` | `27d45be86a68e03aa9d8e103fe229c66245f5c3ddccd236e52272131ad156f0e` |
| `ksud` | `ksud-aarch64-linux-android` | `049491e2b4cc0a6c913d3920cb90b8c94c9e8ca96c0ee92818293304973bfb1b` |

公式配布：[KernelSU v3.3.1リリース](https://github.com/tiann/KernelSU/releases/tag/v3.3.1)／[対応ソース](https://github.com/tiann/KernelSU/tree/v3.3.1)。配布ZIPにはソース、APK、README、この文書、SHA-256一覧を含める。

## 実機検証と限界

- 既にroot中のM08にAPKをインストールし、Shizuku許可、接続、状態表示、現在のrootを維持する経路を確認した。
- 同梱ARM64パッチャーを実機shellで実行し、227シンボル修正と`timer checkko`の一致を確認した。検証用ファイルは削除済み。
- 2026-12-03にM08を再起動し、未rootを確認後、ShizukuをADB shellモードで起動した。v0.3.0のボタンを1回押し、アプリログで`PATCHED=227 MISSING=0`、`report=1 load_ret=0`、`STATE=SUCCESS`を確認した。同じboot IDのまま`su -c id`が`uid=0(root)` / `u:r:ksu:s0`、SELinuxがEnforcing、`kernelsu` LKMがロード済みで、KernelSU Manager v3.3.1も動作中だった。
- v0.3.1は成功後の端末状態表示のみ修正し、同じ端末へ上書きインストールして`KernelSU root: active`表示とroot維持を確認した。v0.3.1で未rootからの一連の実行は未確認。

root取得の成功はこの1台、このビルドでの1回。別個体、OTA後、毎回の成功率は未検証。カーネル内部の脆弱性と起動固有のアドレスに依存し、失敗時は端末が再起動する可能性がある。

## 出典とライセンス

`native/timer.c`と`native/kbuilds*`はローカルのTimerRoot作業から採用。元のTimerRootのMITライセンスは`native/LICENSE`に含む。`native/m08_ko_patch.c`は[上流のMITコード](https://github.com/woshigenm/CVE-2026-98260/commit/a3626e92f241df7fd438705da12de81f39ae669b)に基づく。アプリ独自コードはルートの`LICENSE`（MIT）に従う。

KernelSUの`ksud`はGPL-3.0、kernelはGPL-2.0。対応するライセンス全文は`third_party/`に、対応ソースは上記の公式v3.3.1タグにある。stock ROM、bootイメージ、端末固有の鍵やダンプはこのリポジトリに含めない。
