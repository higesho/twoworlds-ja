# トゥー・ワールド シリーズ 日本語化プロジェクト

トゥー・ワールド（Two Worlds）シリーズを日本語で遊べるようにする、非公式のファンメイド日本語化プロジェクトです。
Steam で販売されている「Two Worlds - Epic Edition」と「Two Worlds II」に対応しています。
開発元・販売元とは関係ありません。

- サイト（作品の紹介・入れ方）: https://higesho.github.io/twoworlds-ja/
- ダウンロード: [リリース](https://github.com/higesho/twoworlds-ja/releases)

## 作品一覧

| 作品 | 状態 | ダウンロード |
|---|---|---|
| [トゥー・ワールド](https://higesho.github.io/twoworlds-ja/tw1/)（Two Worlds - Epic Edition） | 公開中 | [TwoWorlds_JP.zip](https://github.com/higesho/twoworlds-ja/releases/tag/twoworlds-v1.0) |
| [トゥー・ワールド II](https://higesho.github.io/twoworlds-ja/tw2/)（Two Worlds II） | 公開中 | [TwoWorlds2_JP.zip](https://github.com/higesho/twoworlds-ja/releases/tag/tw2-v1.0) |

入れ方と外し方は、サイトをご覧ください。
パッチは、ゲームのファイルを書き換えません。配布物には原作のプログラムやデータは入っていません。

## ソース

`src/` は、トゥー・ワールドの日本語化 DLL（`winmm.dll`）のソースです。Visual Studio 2022 の `build.bat` でビルドします（`build.bat test` は確認用の版）。

DLL は exe の中の位置を固定値で持たず、起動時に `sigs.h` のパターンで探します。`sigs.h` は `mksig.py`（Python と pefile が必要）が Steam 版の `TwoWorlds.exe`（1.7）から作ります。`proxy.c` と `winmm.def` は `gen_proxy.py` が Windows の `winmm.dll` から作ります。

`src/tw2/` は、トゥー・ワールド II の日本語化 DLL のソースです。同じく `build.bat` でビルドします（MinHook は `src/minhook/` を使います）。DLL は exe の中の位置を持たず、ファイルを開く Windows の関数（インポートを名前で探して差し替え）だけを使って、ゲームの文章ファイルを訳を入れたものに差し替えます。

## ご意見・誤訳の報告

誤訳や不自然な訳に気づいたら、Issues で教えてください。

## クレジット・権利

- Two Worlds・Two Worlds II の権利は Reality Pump／TopWare Interactive にあります。ゲームの画像・文章の権利は原作の権利者にあります。
- トゥー・ワールドの文字の表示には BIZ UD明朝（Copyright 2022 The BIZ UDMincho Project Authors、SIL Open Font License 1.1）を使っています。トゥー・ワールド II はゲームに入っている日本語版用のフォントを使います。
- 関数のフックに MinHook（Copyright (C) 2009-2017 Tsuda Kageyu、BSD 2-Clause License）を使っています。
