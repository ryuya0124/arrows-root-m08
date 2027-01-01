# arrows root M08 開発者向け文書

[利用者向けREADME](../README.md)／[ADB手順](ADB.md)

## 構成

対象はFCNT M08の`6.1.157-android14-11-g14047afecd8b-ab16012876`、Android 16、2026-11-01セキュリティパッチ。BLU、bootイメージ、パーティションは変更しない。Shizuku UserServiceまたはADB shellのuid 2000から一時的なroot取得を試行する。既存rootが検出された場合はロードせず状態だけを返す。

起動する実装はKernelSU v3.3.2、KernelSU Next v3.4.2のUAPI 5版とv3.5.0のUAPI 7ドライバーから選ぶ。前者には`me.weishu.kernelsu` v3.3.2（32767）、Next UAPI 5には標準版`com.rifsxd.ksunext`または公式spoofed版（33355）、Next UAPI 7には公式署名のv3.5.0以上・版コード33808以上の通常版またはspoofed版を要求する。spoofed版のパッケージ名はビルド時にランダム化されるため、Shizuku shell UIDのPackageManagerからインストール済みパッケージを列挙し、公式署名証明書のSHA-256 `79e590113c4c4c0c222978e413a5faa801666957b1212a328e46c00c69821bf7`を照合する。再署名APKは受け付けない。画面で選んだ通常版またはspoofed版の実パッケージを使用する。選択は対応するKO、`ksud`、Nextの`late-load --package-name`に反映し、LKMロード後は`m08_manager_select`で選択先のapp IDをカーネルへ設定して読み戻す。SuSFS KOは同梱せず、公式v2.4.0モジュールへ案内する。

## 起動経路

1. アプリはShizuku UserService接続後にPackageManagerで選択したManagerのインストール・署名・`versionName`・`longVersionCode`を確認する。起動前とパイプライン内の両方で検査し、検出した実パッケージ名をNextの`ksud late-load --package-name`へ渡す。UserServiceもuid、カーネル、bootloaderロック、SELinux、fingerprint、セキュリティパッチ、アセットのSHA-256を再検査する。fingerprintとパッチだけは警告後に明示的に続行できる。
2. boot IDごとに1回の試行記録を作り、`timer leak`でKASLR slideを測る。
3. `m08_ko_patch`で選択した公式KOをM08のvermagicと現在のslideに合わせる。`track_throne`の`init_cred`参照と`setenforce`呼び出しを修正し、KernelSUは244、Next UAPI 5は229、Next UAPI 7は250シンボルを解決する。
4. `timer checkko`で絶対アドレスを照合し、`timer capload`でKOをロードする。ロード用の起動固有KOは削除する。Nextを選んだ場合は選択したManagerのapp IDをカーネルへ設定・検証する。
5. 全モジュール無効起動の場合は`disable_modules.sh mark`を実行する。次に選択した`ksud late-load --allow-shell`を実行する。spoofed版では選択したManagerのランチャーIntentを解決して起動する。必要に応じて無効化の印を再確認し、最後に`su -c id`とSELinux Enforcingを確認する。

`timer checkko`は未解決シンボルの残存を拒否し、KernelSU 243＋`init_cred`、Next UAPI 5の228＋`init_cred`、Next UAPI 7の249＋`init_cred`のアドレスを照合する。警告画面では起動モードを固定し、boot IDが変わった場合は続行を拒否する。

公式KernelSU KOのvermagicはM08と異なる。`m08_ko_patch`は元ファイルを改変せず一時コピーを修正する。シンボルの照合はこのカーネルビルドに固定している。SuSFSモジュールは別リポジトリから導入し、rootアプリは読み込まない。

[inforcqb/susfs4ksu-for-lkm v2.4.0-r9](https://github.com/inforcqb/susfs4ksu-for-lkm/releases/tag/v2.4.0-r9)の公式ZIPをKernelSU Managerから導入する。KernelSU Next v3.5.0の`late-load`は`post-fs-data`を実行しないが、Managerの`soft-reboot`実装は`on_post_fs_data()`を呼ぶ。このためインストール後のソフトリブートでモジュールがロードされる。ただし既存Guard LKMはソフトリブートでは残るので、版の切り替え前には通常再起動が必要。公式モジュールはLKMのロードのみ担当し、隠蔽ルールは設定しない。

## ソースと再現ビルド

- [KernelSU v3.3.2](https://github.com/tiann/KernelSU/releases/tag/v3.3.2)：`kernelsu-ksu-original.ko`、`ksud-ksu`
- [KernelSU Next v3.4.2](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.4.2)：UAPI 5の`kernelsu-next-original.ko`、`ksud-next`
- [KernelSU Next v3.5.0](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.5.0)：UAPI 7の`kernelsu-next7-original.ko`、`ksud-next7`
- [SuSFS Guard v2.4.0-r9](https://github.com/inforcqb/susfs4ksu-for-lkm/releases/tag/v2.4.0-r9)：アプリには同梱しない別モジュール
- [vmlinux-to-elf](https://github.com/marin-m/vmlinux-to-elf)：初回のstock Imageのkallsyms抽出に使用

全アセットのSHA-256は[`scripts/adb-assets.sha256`](../scripts/adb-assets.sha256)にある。296個のカーネルシンボルを`native/ksu_syms_ab16012876.h`に保持し、`scripts/make-symbols.py`が`init_cred`を加えた297件の`syms.txt`を生成する。stock `Image-6.1.157-ab16012876`（SHA-256 `9d6df641a20f79b85800e9404177618b2ac9928e12e2527a829ec4a89f81f16e`）から102631件のkallsymsを抽出し、296件全ての名前とアドレスが一致した。stock Image自体は配布しない。

macOSのAndroid SDK、NDK r30（`30.0.16248370`）、JDK 17を使用する。NDKの場所は`ANDROID_NDK_HOME`で変更できる。署名済みリリースには`~/.android/keystores/arrows-root-m08-signing.properties`または`ARROWS_ROOT_SIGNING_PROPS`を使う。

```bash
bash scripts/build-native.sh
JAVA_HOME=/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home ./gradlew assembleRelease
python3 scripts/package.py
```

## 確認した範囲

ホスト上で3種類のKOをパッチした結果はそれぞれ`PATCHED=244/229/97 MISSING=0`。M08上では`timer checkko`が3つの修正済みKOを指定slideで受け付け、異なるslideを拒否した。

2026-12-14、boot ID `a3203e3a-9cfd-44bc-8130-1a132fa924a1`の未root状態からADB経路のKernelSU v3.3.2＋Guardを起動した。`capload`は`report=1 load_ret=0 enforce=1`、Guardの`insmod`も成功。v0.5.0のshell権限によるGuard存在確認はself-hideで失敗し、スクリプトは`late-load`前に停止した。既存のrootを使って同じbootで`ksud-ksu late-load --allow-shell`だけ実行し、Managerに`32767-7`の動作中を確認した。Guardはroot権限で存在を確認し、`ksud-next susfs version/variant/features/support`が`v2.3.0`、`GKI`、主要機能、`Supported`を返した。

次のboot ID `2ee094b2-e3e8-42c9-95e4-19fbd7dd080b`でADB経路のKernelSU Next v3.4.2＋Guardを起動した。`capload`、Guardのロード、`ksud-next late-load`を含むスクリプト全体が`SUCCESS`で完了した。`su -c id`はuid 0／`u:r:ksu:s0`、SELinuxはEnforcing、Guardはroot権限で検出され、`ksud-next susfs`は`v2.3.0`／`GKI`／`Supported`を返した。実機のNext ManagerにもSuSFS v2.3.0 GKIの対応表示が出た。

boot ID `fa495e2d-c461-4d95-8542-5d2b3e8e215b`では未rootからアプリのボタン経路を実行した。Shizukuをshell uid 2000で起動し、初期選択のNext＋Guardで起動した結果、再起動せずuid 0／`u:r:ksu:s0`、SELinux Enforcing、Guard検出、`ksud-next susfs version` v2.3.0／`support` Supportedを確認した。Shizukuの再接続でUserServiceが作り直されると実行状態がIDLEに戻る問題は、既存rootを観測してSUCCESSにする処理で修正した。更新版アプリでは実機の表示が「KernelSU動作中」、SuSFS Guard「検出済み」、`STATE=SUCCESS`になった。

この端末のShizuku 13.6.0のADBスターターは圧縮済みAPK内の`librish.so`を直接読み込めず、`UnsatisfiedLinkError`で停止した。検証時は抽出済み`lib/arm64/librish.so`を`-Dshizuku.library.path`に指定してshellユーザーからサーバーを起動した。root起動後に重複したShizukuサーバーは両プロセスを停止して単一サーバーで再接続した。UIのGuard表示はroot権限でモジュールの存在を確認するもので、個々のSuSFSフックの挙動までは判定しない。

v0.5.1ではボタン押下時のManager確認も追加した。実機の両Managerは要求版と一致した。API 37エミュレーターにManagerを入れず、初期選択のNextでボタンを押すと「Install KernelSU Next Manager v3.4.2 (33355) first.」と表示され、Shizukuやroot起動に進まなかった。

v0.5.2では公式v3.4.2の通常版・spoofed版APKを取得し、`apksigner`で両者の証明書SHA-256が一致すること、`aapt`でspoofed版のパッケージ名が`kqvdie.zeykvw.hpbcyd`、版が`v3.4.2-spoofed (33355)`であることを確認した。API 37エミュレーターではこのAPKを一時インストールし、`am start -n kqvdie.zeykvw.hpbcyd/.ui.MainActivity`で起動できた。暗黙的な`am start -a MAIN -c LAUNCHER -p ...`は起動できなかったため、アプリではPackageManagerが解決した明示的コンポーネントを使用する。デバッグビルドだけにパッケージ列挙権限を与えた計測テストは`ManagerDiscovery`から`kqvdie.zeykvw.hpbcyd`と`v3.4.2-spoofed`を返して成功した。アダプティブアイコンはエミュレーターのランチャーで表示を確認した。

v0.5.3ではADBスクリプトにもspoofed版の検出を追加した。`manager --next`はカーネル条件やroot状態に触れずManagerだけを調べる。候補を版コード33355で絞り、版名`v3.4.2-spoofed`と、同梱`ksud-next debug get-sign`が返す署名証明書SHA-256を検証する。`ksud-next`自体のSHA-256も固定値と照合する。API 37エミュレーターで公式spoofed版のランダムなパッケージ名を検出し、同じAPKをデバッグ鍵で再署名したものは拒否した。M08実機では標準版Managerを検出した。いずれの確認もroot取得処理は実行していない。ADB経路でspoofed版を使ったroot起動は未検証。

v0.5.9では`ksu_syms_ab16012876.h`に277件あるシンボルの件数定義が276に固定されていた問題を修正した。旧版でUAPI 5＋SuSFS Guardを試すと、KOのパッチは`PATCHED=229/97 MISSING=0`だが、Guardの`vsnprintf`が検査範囲から外れ、ロード前の`checkko`で失敗した。件数を配列長から計算する修正版では同じbootのUAPI 5とGuardの両KOが`checkko match`になった。次のboot ID `bcc03605-23eb-4584-9d27-4ede79f43e77`でアプリからUAPI 5の公式spoofed Manager（`kqvdie.zeykvw.hpbcyd`）＋Guardを起動し、再起動なしでuid 0／`u:r:ksu:s0`、SELinux Enforcing、Guard検出、`ksud-next susfs version` v2.3.0／`support` Supportedを確認した。カーネルのManager app IDと選択したAPKのUIDは10556で一致し、Manager画面は「動作中」およびバージョン`33355-5`を表示した。

2026-12-22、UAPI 7通常版（`com.rifsxd.ksunext`、33764）ではKOロード後に`su -c`が`/system/bin/su: No such file or directory`となり、旧パイプラインが停止した。loader子プロセスによるManager ID切替は実際には成功していたが、確認行が親プロセスの出力へ伝わらず、アプリは誤って「ID未確認」と表示していた。子の結果を`child_report`で親へ渡し、UAPI 7だけ後半処理を`ksud debug su`のrootシェルから実行するように変更した。UAPI 5と通常KernelSUは従来の`su -c`を使う。boot ID `52dd2c3c-2197-45e3-9adc-d7987a1ac3a9`でv0.5.13-testからUAPI 7＋Guardが動作し、`su -c id`はuid 0／`u:r:ksu:s0`、SELinuxはEnforcing、Guardはrootから検出され、`ksud-next7 susfs version`はv2.3.0を返した。選択したManagerのUIDとカーネルのManager app IDはどちらも10540で一致した。

SuSFS Guard v2.4.0-r8は別リポジトリのプレリリースにある。Android 14 / 6.1向けKOの未解決シンボル146件のうち22件が当時のM08シンボル表になかった。配布側は一部機能に`susfs_insmod -p`を必要と記している。v0.5.11までのアプリ同梱Guardは、実機で起動確認済みのKernelSU Next v3.4.2リリース付属v2.3.0だった。

### v0.5.12: KernelSU Next v3.5.0経路

2027-01-01に公式v3.5.0（Manager 33808、UAPI 7）の通常版・spoofed版、Android 14 / 6.1用KO、`ksud`を取得した。両Manager APKの署名証明書SHA-256は`79e590113c4c4c0c222978e413a5faa801666957b1212a328e46c00c69821bf7`で一致する。spoofed版の配布APKは`buyhri.zvhewl.nqjmpc`、`v3.5.0-spoofed (33808)`だった。Managerの判定は正式版名v3.5.0以上・版コード33808以上・同署名とし、画面に実際の版を表示する。アプリ内のUAPI 7 KOと`ksud`はv3.5.0固定。将来のManagerがUAPIを変更した場合は同梱バイナリの更新が必要になる。

stock M08 Imageの埋め込みkallsymsから不足シンボルを回収した。新しいKOは`TRACK_THRONE=patched`、`NOENFORCE=patched`、`PATCHED=250 MISSING=0`となり、M08上の`timer checkko`も通過した。API 37のarm64エミュレーターでは通常版とspoofed版の同時インストール、アプリの署名・版判定、ADBスクリプトの各Manager指定を確認した。M08実機ではboot ID `9bff63c5-cc65-4701-a201-705c3f720f80`で通常版v3.5.0、boot ID `41a7ddc2-438b-4211-9e70-c88015c550cd`でspoofed版v3.5.0をロードし、どちらもuid 0／`u:r:ksu:s0`、SELinux Enforcingを確認した。spoofed版ではManager画面に動作中・`33808-7`が出て、カーネルのManager app IDは選択先UID 10559だった。後者は旧Guard v2.3.0のロードも成功したが、最終構成から同梱Guardを削除した。`ksud debug su`はlate-load後にuid 2000を返す場合があったため、最終的なroot判定とモジュール無効化の再確認は`su -c`を使用する。

SuSFSは公式[inforcqb v2.4.0-r9](https://github.com/inforcqb/susfs4ksu-for-lkm/releases/tag/v2.4.0-r9)の別モジュールへ変更した。配布ZIPのSHA-256は`d9061b64b7f4e99e36bb1690d24b8252372fd14c40cc6dea8ed4ac223f12d126`で、`android14-6.1`のKOを含む。実機の通常再起動後、boot ID `15366bbd-18cd-439a-807d-e92f59f58949`で旧Guardがないことを確認し、spoofed Manager 3.5.0からrootを起動した。公式ZIPを`ksud module install`で導入し、同Managerと同じ`ksud soft-reboot`を実行した。boot IDは変わらず、公式`load.log`は`android14-6.1 (auto)`、`resolved 146/146; unresolved 0`、`loaded (auto)`を記録した。`ksud-next7 susfs version`は`v2.4.0`、`support`は`Supported`、rootはuid 0／`u:r:ksu:s0`、SELinuxはEnforcingだった。rootアプリは公式モジュールのロード処理を呼ばない。

## ライセンス

`native/timer.c`と`native/kbuilds*`はローカルのTimerRoot作業から採用し、MITライセンスを`native/LICENSE`に含める。`native/m08_ko_patch.c`は[上流のMITコード](https://github.com/woshigenm/CVE-2026-98260/commit/a3626e92f241df7fd438705da12de81f39ae669b)に基づく。アプリ独自コードはルートの`LICENSE`（MIT）。KernelSUとKernelSU Nextの`ksud`はGPL-3.0、kernelとGuardはGPL-2.0。ライセンス全文は`third_party/`に含める。stock ROM、bootイメージ、個人データや端末固有の鍵は配布しない。
