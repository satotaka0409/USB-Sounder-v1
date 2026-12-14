---
title: Cursor と KiCad を MCP で連携させて回路・基板設計をする(Windows)
tags:
  - KiCad
  - Cursor
  - MCP
  - 基板設計
  - AI
private: true
---

## はじめに

USB-Sounder-v1 の回路設計と PCB 設計は、**KiCad と Cursor を MCP でつないで**進めています。
Cursor の AI(Agent モード)が、KiCad の基板の状態を読み取ったり、MCP のツールを通して操作したりできる環境です。

導入手順は、VS Code + GitHub Copilot で同じ構成を作った [AIを使用した基板設計(hikaru さん、note)](https://note.com/fast_holly7538/n/n408afb28909c) を参考にしました。この記事は、それを **Cursor 向けに読み替えた手順**と、このプロジェクトでの使い方をまとめたものです。

```text
Cursor(Agent モード)
      ↓
MCP(stdio)
      ↓
KiCAD-MCP-Server(Node.js + Python)
      ↓
KiCad
```

## 必要なもの

| ソフト | 用途 |
| --- | --- |
| KiCad | 回路図・基板の設計。KiCad 付属の Python(pcbnew)を MCP サーバーが使う |
| Cursor | AI エディタ(MCP クライアント) |
| Git for Windows | MCP サーバーの取得 |
| Node.js(LTS) | MCP サーバーの実行 |

使う MCP サーバーは [mixelpixx/KiCAD-MCP-Server](https://github.com/mixelpixx/KiCAD-MCP-Server) です。

## 1. MCP サーバーを入れる

ターミナル(PowerShell)で、MCP サーバーを置く場所を作って取得します。

```powershell
cd C:\
mkdir MCP
cd MCP
git clone https://github.com/mixelpixx/KiCAD-MCP-Server.git kicad-mcp-server
cd kicad-mcp-server
```

セットアップのスクリプトを実行します。

```powershell
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass
.\setup-windows.ps1
```

- 1 行目は、このウィンドウだけスクリプトの実行を許可します(`-Scope Process` なので、閉じれば元に戻ります)。
- 最後のサマリーで、KiCad・pcbnew・Node.js・Python 依存・ビルドがすべて `[OK]` になれば成功です。
- 確認:

```powershell
Test-Path C:\MCP\kicad-mcp-server\dist\index.js
```

`True` ならビルド済みです。Node.js が無いと、ビルドが `[ERROR]` になります。Node.js を入れて、ターミナル(Cursor)を開き直してから、スクリプトを再実行してください。

## 2. Cursor に MCP サーバーを登録する

Cursor の MCP 設定は **`mcp.json`** に書きます。元の記事の VS Code 用(`.vscode/mcp.json`、キーは `servers`)とは、置き場所とキー名が違います。

| | VS Code | Cursor |
| --- | --- | --- |
| 置き場所 | `<プロジェクト>/.vscode/mcp.json` | `<プロジェクト>/.cursor/mcp.json`(このプロジェクトだけ)、または `%USERPROFILE%\.cursor\mcp.json`(全体) |
| ルートのキー | `servers` | `mcpServers` |

プロジェクト直下に `.cursor/mcp.json` を作り、次のように書きます。

```json
{
  "mcpServers": {
    "KiCAD-MCP-Server": {
      "command": "node",
      "args": [
        "C:\\MCP\\kicad-mcp-server\\dist\\index.js"
      ],
      "env": {
        "NODE_ENV": "production",
        "PYTHONPATH": "C:\\Program Files\\KiCad\\10.0\\bin\\Lib\\site-packages",
        "LOG_LEVEL": "info",
        "KICAD_AUTO_LAUNCH": "false",
        "KICAD_MCP_DEV": "0"
      }
    }
  }
}
```

### 注意点(元の記事で引っかかった箇所)

- **`args` は絶対パスにする。** `dist/index.js` のような相対パスだと、開いているプロジェクトの下を探して `Cannot find module` になります。
- **`PYTHONPATH` は、使っている KiCad のバージョンに合わせる。** KiCad 10 なら `...\KiCad\10.0\...`、KiCad 9 なら `9.0` です。
- JSON 内の `\` は `\\` と二重にします。

## 3. Cursor で有効にする

1. Cursor の設定(`Ctrl + Shift + J`)から、**MCP**(Tools & MCP)を開きます。
2. `KiCAD-MCP-Server` が一覧に出て、有効(緑)になっていることを確認します。出ないときや変更したときは、いったんオフ・オンして読み込み直すか、Cursor を再起動します。
3. ツールの一覧に KiCad 用のツールが出ていれば接続できています。

## 4. 動作確認

先に KiCad を起動してプロジェクトを開き、PCB Editor で `.kicad_pcb` を開いておきます。
Cursor のチャットを **Agent モード**にして、読み取りだけを頼みます。

```text
現在開いている基板のサイズ、フットプリント数、配線数を確認してください。
基板には変更を加えないでください。
```

基板を開かずに頼むと、`No board is loaded` のような応答が返ります。これはエラーではなく、MCP 経由で KiCad の状態が返ってきている(接続は成功している)ということです。

## このプロジェクトでの使い方

### 1. 仕様書を `.cursor/rules` に置いて、AI に読ませる

MCP は「KiCad を触る手」で、「何を作るか」は仕様書で伝えます。仕様はルールファイル(`.cursor/rules/*.mdc`)に書いておき、AI に常に参照させます。

```text
.cursor/rules/
  AI_CONTEXT_INDEX.mdc   … 仕様書を探す入口(目的別の参照先)
  USB-Sounder.mdc        … 製品の動作、モード、電源
  CH32V305CCT6.mdc       … MCU のピン番号
  TAC5212.mdc / SD-CARD.mdc / W25Q16JV.mdc / SSD1306.mdc / ...
```

- ファイルの先頭に `alwaysApply: true` を書くと、毎回の会話に含まれます。
- **同じ内容は 1 か所だけに書き**、他からはリンクで参照します(ピン番号は `CH32V305CCT6.mdc` が正、など)。更新が 1 か所で済み、食い違いが起きません。
- 索引(`AI_CONTEXT_INDEX.mdc`)に「どの話題はどのファイルを見るか」を書いておくと、参照漏れが減ります。
- 回答には、参照した文書名を明示させます。

### 2. 回路の変更は「仕様書 → KiCad → ファームウェア」の順に揃える

たとえば「PC4 を SD カードの抜き差し検出に使う」と決めたときは、次のようにそろえます。

1. 仕様書(MCU のピン表、SD カードの文書)を更新する。
2. KiCad の回路図・基板に反映する(MCP を使うか、手で直す)。
3. ファームウェアのピン定義とコードに反映する。

同じ AI が仕様書とコードの両方を見ているので、ピン番号や極性(Low アクティブなど)の食い違いに気づきやすくなります。

### 3. MCP に任せる作業と、自分でやる作業

- 任せやすい: 部品やネットの一覧の取得、基板の寸法や配線数の確認、規則に沿った変更の下書き、仕様書との突き合わせ。
- 自分でやる: 部品の配置とアートワークの最終判断、ERC / DRC の結果の確認、発注前のチェック。
- 変更を頼むときは、まず「**読み取りだけ**」で現状を確認させてから、変更を指示します。変更前に Git でコミットしておくと、戻せて安心です。

## トラブルシューティング

| 症状 | 原因と対策 |
| --- | --- |
| `PSSecurityException` でスクリプトが動かない | `Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass` を実行してから、もう一度実行する |
| セットアップで `Node.js: [ERROR] Not Found` | Node.js を入れ、ターミナル(Cursor)を開き直して `node --version` を確認し、スクリプトを再実行する |
| `Cannot find module '...dist\index.js'` | `args` を絶対パスにする |
| pcbnew が読み込めない | `PYTHONPATH` の KiCad のバージョンが、入っているものと合っているか確認する |
| `No board is loaded` | KiCad の PCB Editor で基板を開いてからやり直す(MCP 自体は動いている) |
| MCP サーバーが一覧に出ない・緑にならない | `.cursor/mcp.json` の JSON の書式(カンマ・`\\`)を確認し、Cursor を再起動する |

## おわりに

KiCad で設計を進めながら、Cursor の AI に仕様書の確認や基板の読み取りを頼める環境ができました。仕様書をルールファイルとして一元管理しておくと、回路・基板・ファームウェアの食い違いを減らせます。

## 参考

- [AIを使用した基板設計(hikaru さん、note)](https://note.com/fast_holly7538/n/n408afb28909c)(VS Code + GitHub Copilot 版の導入手順)
- [mixelpixx/KiCAD-MCP-Server](https://github.com/mixelpixx/KiCAD-MCP-Server)
