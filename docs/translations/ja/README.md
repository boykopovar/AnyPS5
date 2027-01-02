[English](../../../README.md) | [Português (Brasil)](../pt-BR/README.md) | [Español](../es/README.md) | [Català](../ca/README.md) | [Français](../fr/README.md) | [Italiano](../it/README.md) | [简体中文](../zh-CN/README.md) | [Русский](../ru/README.md) | [Bahasa Indonesia](../id/README.md) | [Polski](../pl/README.md) | **日本語** | [தமிழ்](../ta/README.md) | [العربية](../ar/README.md) | [Ελληνικά](../el/README.md) | [Türkçe](../tr/README.md) | [עברית](../he/README.md) | [Deutsch](../de/README.md) | [Română](../ro/README.md)

# 概要

実行ファイルを Linux と Windows に自動的に移植するためのツールです。

[**Web コンバーター**](https://boykopovar.github.io/AnyPS5/) - ファイルはお使いのデバイスの中にとどまります。

実行ファイルを対象システムのネイティブな形式に変換する [relinker](../../../core/relinker) と、動的リンクに適した[システムの prx ライブラリ](../../../core/libs/prx)の実装が含まれています。エミュレーションや、別の runtime のプロセスはありません。

[**Discord**](https://discord.gg/x9naWVzC6A)、[使い方](../../user/USAGE.md)、[ビルド手順](../../dev/BUILD.md)、[アーキテクチャ](../../dev/ARCHITECTURE.md)、[プロジェクトの技術的負債](../../dev/TechnicalDebt.md)、[コードスタイルの規約](../../dev/CONVENTIONS.md)、[コントリビュートの方法](../../../CONTRIBUTING.md)

[**開発方針**](../../dev/ProjectDirection.md) - [グラフィックスバックエンドの比較](https://github.com/boykopovar/AnyPS5/discussions/32098), テスト

## 状況

[![libraries](https://boykopovar.github.io/AnyPS5/badge-libraries.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![RDNA2 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![gfx1013 reference shader forms decoded](https://boykopovar.github.io/AnyPS5/badge-shaders-gfx1013.svg)](https://boykopovar.github.io/AnyPS5/progress.html) [![implemented in 7 days](https://boykopovar.github.io/AnyPS5/badge-week.svg)](https://boykopovar.github.io/AnyPS5/history.html)

[![progress map](https://boykopovar.github.io/AnyPS5/progress.svg)](https://boykopovar.github.io/AnyPS5/progress.html)

[進捗の履歴](https://boykopovar.github.io/AnyPS5/history.html)

<sub>* システムライブラリ：これまでにプロジェクトが把握している関数（[core/libs/prx](../../../core/libs/prx) で宣言されているもの）に対する割合であり、PS5 のすべてのシステム関数に対する割合ではありません。宣言される関数が増えるにつれて、総数も増えていきます。</sub>

サポートされていない状態や予期しない状態では、C++ の例外（通常は `std::runtime_error`）が投げられます。どこにも捕捉されない例外は、その `what()` を stderr に出力して、プロセスを終了します。

[シェーダーの再コンパイラー](../../../core/shader/recompiler/Recompiler.cpp)は、SPIR-V を正しく生成します（`ANYPS5_ENABLE_SPIRV_TOOLS` を指定してビルドした場合は、[Spirv-Tools](../../../3rdparty/SPIRV-Tools) で検証されます）。

relinker のみのビルドは、Apple シリコンを含む macOS で動作します。

## 互換性

ゲームごとの状況とテストの報告は、[Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up) のディスカッションに、タイトルごとに 1 つのスレッドとしてまとめられています。 関連サイト [anyps5.gg](https://anyps5.gg).

## テストの実行

[relinker テスト](../../dev/BUILD.md#relinker-only)はサブモジュールや GPU を必要としません。
リポジトリのルートで次を実行してください:

```sh
cmake -S . -B build-relinker -G Ninja -DCMAKE_BUILD_TYPE=Release -DANYPS5_RELINKER_ONLY=ON -DBUILD_TESTING=ON
cmake --build build-relinker
ctest --test-dir build-relinker --output-on-failure
```

完全なテストスイートについては [Build and test](../../../CONTRIBUTING.md#build-and-test) を参照してください。

## AnyPS5 Diagnostics

Python 3.10 以降を使って、実行レポートとパフォーマンストレースをローカルで解析できます。リポジトリのルートで次のコマンドを実行すると、AnyPS5 のビルドやゲームの起動をせずにサンプルを確認できます。

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

この例では最初のフレームの前に処理が異常終了しています。画面で確認するには `python tools/diagnostics.py gui` を実行し、**Open file** を選択します。Tkinter とディスプレイが必要なのは GUI のみです。

[診断ガイド、自動化の例、トレースの取得方法](../../dev/TRACING.md#anyps5-diagnostics)

## 入力のマッピング

アナログスティックとトリガーを含め、SDL でマッピングされたゲームコントローラーに対応しています。キーボードとマウスの操作は、`anyps5-input.ini` ファイルで設定できます。対応しているデバイスと設定の形式については、[入力のマッピング](../../user/INPUT_MAPPING.md)をご覧ください。

## 免責事項

このプロジェクトは、相互運用性、研究、保存、互換性を目的としています。著作権で保護されたソフトウェア、ファームウェア、暗号鍵、プロプライエタリなライブラリを含んでおらず、配布もせず、必要ともしません。このプロジェクトで使用するバイナリが、適用される法律とそれぞれのライセンス条項に従って入手・使用されていることを確認する責任は、ユーザーにあります。

AnyPS5 は独立したプロジェクトであり、Sony Interactive Entertainment と提携しておらず、その認可や支持も受けていません。「PlayStation」と「PS5」は Sony Interactive Entertainment Inc. の商標です。

## ライセンス

このプロジェクトは GNU General Public License version 2 only のもとでライセンスされています。
