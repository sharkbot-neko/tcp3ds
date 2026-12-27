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
4. 起動後はTCPポート4950で接続を待ち受けます。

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

## コマンド拡張

ハンドラは `int handler(const uint8_t *args, size_t args_len, uint8_t *reply, size_t reply_cap, size_t *reply_len)` で実装し、`tcp3ds_register("name", handler)` で登録します。最大32コマンド、名前は最大31文字です。引数と返答はバイナリで扱えます。

既定コマンドは `ping`、`echo`、`help` です。要求は4バイトのビッグエンディアン長と `コマンド名 + 改行 + 引数` で構成し、最大4096バイトです。返答は同じ形式の長さ接頭辞に `OK\n` または `ER\n` と本文を続けます。

現在のデバッグコマンドは疎通・echo・helpのみです。ゲームのメモリを調べるには、対象ゲーム側の3GXとの共有APIを追加する必要があります。
