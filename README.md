# TCP3DS

Luma3DS上で動くTCPデバッグコマンド用sysmoduleと、インストール・起動用の3DSXランチャーです。固有ID `0004013000F1D402` を使うため、既存のsystemタイトルは置き換えません。

## ビルド

devkitPro MSYS2で実行します。

```sh
export DEVKITPRO=/opt/devkitpro
export DEVKITARM="$DEVKITPRO/devkitARM"
make
```

`tcp3ds.3dsx` にsysmodule CXIをRomFSとして同梱します。sysmoduleだけ作る場合は `make sysmodule` を使います。

## 起動

1. Luma3DS設定で **Enable loading external FIRMs and modules** を有効にします。
2. Homebrew Launcherから `tcp3ds.3dsx` を起動します。
3. ランチャーがCXIを `sdmc:/luma/sysmodules/0004013000F1D402.cxi` に配置し、Lumaの `pm:app` を通じて起動します。
4. 起動後はTCPポート4950で接続を待ち受けます。ランチャー画面に3DSの現在のIPアドレスも表示されます。Wi-Fi未接続などで取得できない場合は、その状態を表示します。

ランチャーはLuma固有の `svcControlService` を使います。Luma3DSの外部モジュール機能を前提とし、実機での起動・通信確認はまだ行っていません。

## Pythonクライアント

```sh
python python/tcp3ds.py 192.168.1.42
```

```python
from tcp3ds import TCP3DS

with TCP3DS("192.168.1.42") as debugger:
    print(debugger.command("ping"))
    print(debugger.command("echo", b"hello"))
```

### GUIからARコードを送信

```sh
python python/tcp3ds_gui.py
```

3DSのIPアドレスを入力し、`現在のタイトルID取得`で対象IDを読み込むか、16桁のIDを直接入力します。CTRPF形式のARコードを貼り付けて`ARコードを送信・実行`を押すと、その場で一度実行されます。`実行中プロセス一覧`はタイトルID取得時の確認に使えます。GUIはTkinterを使うため、Tkinter対応のPythonが必要です。

## コマンド拡張

ハンドラは `int handler(const uint8_t *args, size_t args_len, uint8_t *reply, size_t reply_cap, size_t *reply_len)` で実装し、`tcp3ds_register("name", handler)` で登録します。最大32コマンド、名前は最大31文字です。引数と返答はバイナリで扱えます。

既定コマンドは `ping`、`help`、`title.current`、`title.list`、`ar.exec` です。要求は4バイトのビッグエンディアン長と `コマンド名 + 改行 + 引数` で構成し、最大4096バイトです。返答は同じ形式の長さ接頭辞に `OK\n` または `ER\n` と本文を続けます。`title.current` は実行中の通常アプリ（タイトルIDの上位32ビットが`00040000`）を検索し、最も後に起動したプロセスの16桁タイトルIDを返します。該当アプリがない場合は理由を返します。`title.list` はsysmoduleから見えるPID、タイトルID、取得結果を一覧表示します。

## CTRPF形式コードの直接実行

`ar.exec`はCTRPF形式の`XXXXXXXX YYYYYYYY`行を受信し、指定タイトルの実行中プロセスへ直接適用します。CTRPFは不要です。メモリ読み書き、条件比較、ループ、オフセット／データレジスタ、パッチデータ、算術／ビット演算、メモリコピー／検索、乱数命令を処理します。条件モード、16ビット比較マスク、データ付き命令（E0／FE）も扱います。

FDフックとF0 ASMルーチンは対象外です。これらはゲームプロセス内でコードを実行またはフックする仕組みを必要とするため、sysmoduleからの単発実行には含めていません。未定義の命令や不正なコード行はエラーになります。各要求は受信時に一度実行され、CTRPFのように毎フレーム繰り返す常駐チートではありません。

```python
from tcp3ds import TCP3DS

title_id = "0004000000123400"  # 対象ゲームの16桁タイトルID
code_text = "[Example]\n08000000 12345678\n"

with TCP3DS("192.168.1.42") as debugger:
    title_id = debugger.current_title_id()
    print("current title:", title_id)
    print(debugger.ar_execute(title_id, code_text))
```

返答の`executed=N`は処理した命令数です。対象タイトルが起動中である必要があります。1要求は最大4096バイトです。誤ったコードはゲームを停止させることがあるため、対象ゲーム向けに確認したコードだけを送信してください。
