# arrows root M08

FCNT arrows Alpha（M08）用の**一時rootアプリ**です。KernelSUを起動します。bootloaderの解除やbootイメージの書き換えは行いません。rootは端末を再起動すると消えます。

> **実験版**：対応するM08で未rootからの起動に1回成功しています。失敗時に端末が再起動する可能性があります。別の個体や更新後の動作は未確認です。

## 対応端末

次の条件を**すべて**満たす端末専用です。アプリも起動前に端末情報を確認し、一致しなければ処理を止めます。

| 項目 | 対応する値 |
| --- | --- |
| 機種 | FCNT arrows Alpha（M08） |
| Android | 16 |
| ビルド | `W1VH36H.80-34-2-2-1-12-4` |
| セキュリティパッチ | 2026-11-01 |
| カーネル | `6.1.157-android14-11-g14047afecd8b-ab16012876` |

OTAなどでビルドやカーネルが変わった場合は使用できません。

## 準備と使い方

1. [リリースページ](https://github.com/ryuya0124/arrows-root-m08/releases/tag/v0.3.1)からAPKをインストールします。
2. [KernelSU Manager v3.3.1（32680）](https://github.com/tiann/KernelSU/releases/tag/v3.3.1)をインストールします。
3. [Shizuku](https://shizuku.rikka.app/guide/setup/)をワイヤレスデバッグまたはADBの**shellモード**で起動します。rootモードのShizukuでは動作しません。
4. arrows root M08を開き、初回はShizukuの権限を許可します。「root と KernelSU を起動」を押します。
5. 「KernelSU動作中」と`STATE=SUCCESS`を確認します。KernelSU Managerでも動作状態を確認できます。

再起動後はrootが消えます。再び使う際はShizukuをshellモードで起動し直してから、アプリを実行してください。既にKernelSUが動作中なら、アプリは現在のrootを維持します。

## 動かない場合

- Shizukuに接続できない：Shizukuが起動中か、shellモードかを確認してください。
- 対応端末の確認に失敗した：OS更新や端末情報を確認してください。対象外の環境で実行しないでください。
- 実行に失敗した：アプリの実行ログを保存してください。同じ起動中は自動再試行しません。

実機でのroot取得成功は**v0.3.0で1回**確認しました。v0.3.1は成功後の状態表示を修正し、実機で`KernelSU root: active`とrootの維持を確認しています。v0.3.1の未rootからの再実行は未検証です。

開発・ビルド手順、内部動作、詳しい検証結果、出典とライセンスは[開発者向け文書](docs/DEVELOPMENT.md)を参照してください。画面はMaterial 3に対応しています。
