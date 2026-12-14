# arrows root M08 開発者向け文書

[利用者向けREADME](../README.md)／[ADB手順](ADB.md)

## 構成

対象はFCNT M08の`6.1.157-android14-11-g14047afecd8b-ab16012876`、Android 16、2026-11-01セキュリティパッチ。BLU、bootイメージ、パーティションは変更しない。Shizuku UserServiceまたはADB shellのuid 2000から一時的なroot取得を試行する。既存rootが検出された場合はロードせず状態だけを返す。

起動する実装はKernelSU v3.3.2またはKernelSU Next v3.4.2から選ぶ。前者には`me.weishu.kernelsu` v3.3.2（32767）、後者には`com.rifsxd.ksunext` v3.4.2（33355）を要求する。選択はManagerの検出だけでなく、KO、`ksud`、Nextの`late-load --package-name`に反映する。SuSFS Guard LKM v2.3.0-gkiは任意で選択し、どちらの`ksud insmod`経路でも同じGuardをロードする。公式KernelSU ManagerにはSuSFS専用UIがなく、アプリ内のスイッチはGuardのロードだけを制御する。

## 起動経路

1. uid、カーネル、bootloaderロック、SELinux、fingerprint、セキュリティパッチ、Manager版、アセットのSHA-256を検査する。fingerprintとパッチだけは警告後に明示的に続行できる。
2. boot IDごとに1回の試行記録を作り、`timer leak`でKASLR slideを測る。
3. `m08_ko_patch`で選択した公式KOをM08のvermagicと現在のslideに合わせる。`track_throne`の`init_cred`参照と`setenforce`呼び出しを修正し、KernelSUは244、Nextは229シンボルを解決する。
4. `timer checkko`で絶対アドレスを照合し、`timer capload`でKOをロードする。ロード用の起動固有KOは削除する。
5. SuSFSを選択した場合はGuardを同様にパッチし、97シンボルを解決して`timer checkko`で確認した後、選択した`ksud insmod`でロードする。`/sys/module/susfs_guard_lkm`を確認して起動固有KOを削除する。
6. 全モジュール無効起動の場合は`disable_modules.sh mark`を実行する。次に選択した`ksud late-load --allow-shell`を実行し、必要に応じて無効化の印を再確認する。最後に`su -c id`とSELinux Enforcingを確認する。

`timer checkko`は未解決シンボルの残存を拒否し、KernelSU 243＋`init_cred`、Next 228＋`init_cred`、Guard 97のアドレスを照合する。`timer capload`はGuardを受け付けない。警告画面では起動モードとSuSFS設定を固定し、boot IDが変わった場合は続行を拒否する。

公式KOのvermagicはM08と異なる。`m08_ko_patch`は元ファイルを改変せず一時コピーを修正する。ただしvermagicとシンボルが一致してもカーネル内部ABIやフックの互換性は保証できない。SuSFS GuardはGKI 6.1.166向けの配布物であり、M08の6.1.157での実ロードは未確認。現在のrootを保持するため、今回の更新では`timer leak`、`timer capload`、Guardロード、再起動を実機で実行していない。

## ソースと再現ビルド

- [KernelSU v3.3.2](https://github.com/tiann/KernelSU/releases/tag/v3.3.2)：`kernelsu-ksu-original.ko`、`ksud-ksu`
- [KernelSU Next v3.4.2](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.4.2)：`kernelsu-next-original.ko`、`ksud-next`、`susfs-guard-original.ko`
- [SuSFS Guard v2.3.0](https://github.com/inforcqb/susfs4ksu-for-lkm/releases/tag/ver2.3.0)：Guardの上流ソース
- [vmlinux-to-elf](https://github.com/marin-m/vmlinux-to-elf)：stock Imageのkallsyms抽出に使用

全アセットのSHA-256は[`scripts/adb-assets.sha256`](../scripts/adb-assets.sha256)にある。276個のカーネルシンボルを`native/ksu_syms_ab16012876.h`に保持し、`scripts/make-symbols.py`が`init_cred`を加えた277件の`syms.txt`を生成する。stock `Image-6.1.157-ab16012876`（SHA-256 `9d6df641a20f79b85800e9404177618b2ac9928e12e2527a829ec4a89f81f16e`）から102631件のkallsymsを抽出し、276件全ての名前とアドレスが一致した。stock Image自体は配布しない。

macOSのAndroid SDK、NDK r30（`30.0.16248370`）、JDK 17を使用する。NDKの場所は`ANDROID_NDK_HOME`で変更できる。署名済みリリースには`~/.android/keystores/arrows-root-m08-signing.properties`または`ARROWS_ROOT_SIGNING_PROPS`を使う。

```bash
bash scripts/build-native.sh
JAVA_HOME=/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home ./gradlew assembleRelease
python3 scripts/package.py
```

## 確認した範囲

ホスト上で3種類のKOをパッチした結果はそれぞれ`PATCHED=244/229/97 MISSING=0`。M08上では`timer checkko`が3つの修正済みKOを指定slideで受け付け、異なるslideを拒否した。検査用KOは削除済み。Gradleの`assembleDebug`は成功した。端末のboot IDは`3ba3cf9d-341b-4081-91fe-659efc092f15`のままで、`su -c id`はuid 0、`u:r:ksu:s0`を返した。

旧版のKernelSU v3.3.1での未rootからの起動履歴はあるが、新版2種類とSuSFSの実ロード結果には外挿しない。ADBスクリプトの`run`も未rootからは未実行。UIのGuard検出はモジュールの存在だけを示す。

## ライセンス

`native/timer.c`と`native/kbuilds*`はローカルのTimerRoot作業から採用し、MITライセンスを`native/LICENSE`に含める。`native/m08_ko_patch.c`は[上流のMITコード](https://github.com/woshigenm/CVE-2026-98260/commit/a3626e92f241df7fd438705da12de81f39ae669b)に基づく。アプリ独自コードはルートの`LICENSE`（MIT）。KernelSUとKernelSU Nextの`ksud`はGPL-3.0、kernelとGuardはGPL-2.0。ライセンス全文は`third_party/`に含める。stock ROM、bootイメージ、個人データや端末固有の鍵は配布しない。
