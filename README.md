# arrows root M08

画面はMaterial 3のDayNightテーマとダイナミックカラーに対応する。

FCNT arrows Alpha (M08) の **2026-11-01 パッチ**、build
`W1VH36H.80-34-2-2-1-12-4`、kernel
`6.1.157-android14-11-g14047afecd8b-ab16012876` 専用の一時 root アプリ。
bootloader の解除、boot イメージの書き込み、パーティション変更は行わない。
root と KernelSU LKM は再起動で消える。

> **実験版:** 同じM08でアプリから未root状態でのKernelSU LKMロードと
> `ksud late-load` が成功済み（2026-12-03、下記の検証範囲を参照）。
> カーネル内部の脆弱性と起動ごとのアドレスに依存し、失敗時は再起動する可能性がある。
> 対象外のビルドでは実行しない。

## 使い方

1. KernelSU Manager **v3.3.1 (32680)** を入れる。
2. Shizuku を **ワイヤレスデバッグまたは ADB の shell モード**で起動する。
   Shizuku を root モードで起動すると、このアプリは拒否する。
3. アプリの「root を取得 / KernelSU を起動」を押し、初回の Shizuku 権限を許可する。
   以後は同じボタンだけで実行する。
4. `KernelSU 動作中` と `SUCCESS` を確認する。KernelSU Manager でも動作状態を確認する。

既に KernelSU が動作中なら、実機の root を維持して終了する。対象の機種、fingerprint、
パッチ、カーネル、BL ロック状態、SELinux、Manager のバージョンが違う場合は中止する。
同じ boot ID で危険な経路を自動再試行しない。失敗後はログを保存して原因を調べる。

## 成功した実機手順との対応

アプリの Shizuku UserService は `uid=2000`、`u:r:shell:s0` で走る。
`native/timer.c` の `leak` で現在の起動の KASLR slide を測る。
`native/m08_ko_patch.c` が公式 KernelSU v3.3.1 KO をその slide 用に修正する。
`track_throne` の `init_cred` 参照、`setenforce` 呼び出しの NOP、
227 シンボル解決、vermagic 修正を出力で確認する。
`timer checkko` が全絶対アドレスを再確認し、`timer capload` で LKM をロードする。
`ksud late-load --allow-shell` の後、`su -c id` の uid 0 / `u:r:ksu:s0` と
SELinux Enforcing を確認する。起動固有のパッチ済み KO はロード後に削除する。

## 再現ビルド

macOS の Android SDK、NDK r30 (`30.0.16248370`)、JDK 17 が必要。
`ANDROID_NDK_HOME` で別の NDK の場所を指定できる。

```bash
bash scripts/build-native.sh
JAVA_HOME=/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home bash ./gradlew assembleDebug
```

`scripts/make-symbols.py` は検証済みの 226 GKI シンボルと `init_cred` から
`syms.txt` を生成する。`app/src/main/assets` の KO と `ksud` は以下の公式
KernelSU v3.3.1 配布物で、アプリが使用前に SHA-256 を検証する。

| asset | 配布物 | SHA-256 |
| --- | --- | --- |
| `kernelsu-original.ko` | `lkm-aarch64-android14-6.1_kernelsu.ko` | `27d45be86a68e03aa9d8e103fe229c66245f5c3ddccd236e52272131ad156f0e` |
| `ksud` | `ksud-aarch64-linux-android` | `049491e2b4cc0a6c913d3920cb90b8c94c9e8ca96c0ee92818293304973bfb1b` |

公式配布: <https://github.com/tiann/KernelSU/releases/tag/v3.3.1>
公式ソース: <https://github.com/tiann/KernelSU/tree/v3.3.1>
上記の KO は GKI 6.1.166 の公式配布物であり、M08 の 6.1.157 と同一のビルドではない。
実機の exact GKI build 16012876 から得たシンボルで起動ごとに修正する。

## 検証範囲

- 既に root 中の M08 で APK をインストールし、Shizuku 許可、接続、状態表示、
  「root 動作中なら何も変更せず成功」の経路を実機確認。
- 同梱の ARM64 パッチャーを実機 shell で実行し、227 シンボル修正、
  `timer checkko` 一致を確認。検証用ファイルは削除済み。
- 2026-12-03、M08を再起動して未rootを確認後、ShizukuをADB shellモードで起動し、
  アプリのボタンを1回押して一連の処理を実行。`PATCHED=227 MISSING=0`、
  `report=1 load_ret=0`、`STATE=SUCCESS` をアプリログで確認。端末側でも同一boot IDのまま
  `su -c id` が `uid=0(root)` / `u:r:ksu:s0`、SELinuxがEnforcing、
  `kernelsu` LKMがロード済み、KernelSU Manager v3.3.1が動作中と確認した。
- 上記はこの1台・このビルド・この起動での成功。別の個体、OTA後、毎回の成功率は未検証。
- 一連のroot取得はv0.3.0で確認。v0.3.1は成功後の端末状態表示のみを修正し、
  同じ端末へ上書きインストールして`KernelSU root: active`表示とroot維持を確認した。
  v0.3.1での未rootからの再実行は、現在のrootを維持するため未実施。

この方法は脆弱性とビルド固有の内部アドレスに依存する。OTA で fingerprint、
カーネル、パッチのいずれかが変わればアプリは停止する。

## 出典とライセンス

`native/timer.c` および `native/kbuilds*` はローカルの TimerRoot 作業から採用。
元の TimerRoot MIT ライセンスは `native/LICENSE` に含む。
`native/m08_ko_patch.c` は
<https://github.com/woshigenm/CVE-2026-98260/commit/a3626e92f241df7fd438705da12de81f39ae669b>
の MIT コードに基づく。アプリ独自コードはルートの `LICENSE` (MIT) に従う。
KernelSU `ksud` はGPL-3.0、`kernel` はGPL-2.0。対応するライセンス全文は
`third_party/` に、対応するソースは上記の公式v3.3.1タグにある。
公式バイナリを改変せず同梱し、端末上の一時コピーを起動ごとに修正する。
stock ROM、bootイメージ、端末固有の鍵やダンプはこのリポジトリに含めない。
