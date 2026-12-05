# 作品03 共通仕様 v0.2.5 への追随

## 始める前に

main から `chore/iotspec-v0.2.5` を切る。iot-common-spec にタグ v0.2.5（dca03c1）があることを確かめる。作品02（io0323/iot-modular-node-esp32）にタグ v0.1.2（9c0e97c、v0.2.5 対応）があることを確かめる。

## はじめに読むもの

- iot-common-spec v0.2.5：CHANGELOG.md の v0.2.5（特に「各作品への影響」の作品03）、open-questions #51〜#53、spec.md 第6章の BOOT の行と第7章の #38、schemas/event.schema.json の BOOT の分岐、samples の event__boot_platform_reason*、profiles/mcu-cpp-01.yaml
- 作品03：cmake/IotSpec.cmake、deploy/Dockerfile.dev、Makefile の WORK02_REF、tests/integration の mcu_cpp_01 の代役を使うテスト（SIGNALS などを Python で組み立てている箇所）、tools/loadgen、tools/gen_quality_vectors.py、config と deploy/etc の devices.yaml・rules.yaml

読み終えたら「変えるもの・変えないもの・不明点」を短く報告してから始める。

## 決まっていること

- 作品03 の電文の扱いは変えない。UART の BOOT の変換では `platform_reason` を付けない（#52。ゴールデン35件が変わらないことで確かめる）
- MQTT で受けた BOOT の `detail.platform_reason` は、診断用の任意の項目として受け流す：スキーマ検証で通し、履歴の events.payload にそのまま残す。制御やルールには使わない。作品03 は他のデバイスの電文を発行し直さないので、転送の経路はない
- #51（異常による再起動は watchdog）は作品03 自身にも当てはまるが、gw-01 は BOOT を発行していないので、当てはまる箇所がないことを確かめて PR に書くだけ。もし発行している箇所があれば止まって相談する
- mcu-cpp-01 のチャネルは devices.yaml の `profile: mcu-cpp-01` 経由でプロファイルから取るので、v0.2.5 に上げれば7チャネルになる。チャネルを列挙して書いている箇所があれば2つ足す

## 変えるもの

1. **版**：IOTSPEC_REF を v0.2.5 に（cmake/IotSpec.cmake・deploy/Dockerfile.dev・CI）。開発用コンテナの iotspec は `uv tool install --reinstall --no-cache` で入れ直し、入った iotspec に BOOT の platform_reason の検査があることを確かめる
2. **作品02 のホスト版**：Makefile の WORK02_REF をタグ v0.1.2（9c0e97c）に。v0.1.2 のビルド手順が変わっていれば合わせる（submodule の扱いなど）
3. **自前のシナリオ**：mcu_cpp_01 の代役に渡す信号（tests/integration・tests/fault・tools/loadgen など、すべての箇所）に `temp_aux`・`humidity_aux` を足す。値は既存の temp_air・humidity と同じ考え方で、ルールの判定に影響しない値にする
4. **受け流しの確認のテスト**
   - スキーマ：v0.2.5 の samples の valid 全件が通り、invalid 全件（platform_reason が文字列でない・空を含む）が拒否される（既存のテストが自動で拾うことを確かめる）
   - 結合：作品02 のホスト版 v0.1.2 の BOOT（`platform_reason: "HOST"`）を受け、履歴の events.payload に platform_reason が残っている。mcu-cpp-01 が temp_aux・humidity_aux 込みで自動登録される
   - 結合：samples/valid/event__boot_platform_reason.json と同じ形の BOOT を mcu-cpp-01 名義で直接発行し、拒否されず履歴に残ることを確かめる（代役は platform_reason を送らないため）
5. **品質のテストベクタ**：tools/gen_quality_vectors.py の --check を v0.2.5 の iotspec で流し、差分がないことを確かめる（差分が出たら作り直して理由を PR に書く）
6. **版と書類**：CMake の VERSION を 0.9.2 に。README の共通仕様の版、docs/test-spec.md に platform_reason の受け流しのテストを足す。open-questions に「v0.2.5 への追随（2026-12-05）」として、#51〜#53 の作品03 への影響と確かめた結果を1行で記録する

## 変えないもの

UART の変換とゴールデン、gw-01 の telemetry・イベント、ルールとモードの振る舞い。

## 完了条件（すべて満たしてから PR）

1. Linux（GCC 12、x86_64・aarch64）と macOS で警告ゼロ、ctest 全件合格。ゴールデン35件・対応表の照合が引き続き合格
2. asan+ubsan・tsan の指摘ゼロ、clang-tidy の警告ゼロ、clang-format の差分なし、core の行カバレッジ 80% 以上
3. 契約テスト `--role gw-01` の全チェックが v0.2.5 で合格
4. 結合テスト（上の新しいテストを含む）と障害注入が手元と CI で合格
5. CI の全ジョブが合格

PR の説明には、完了条件ごとの結果、platform_reason が履歴に残っていることの証拠（DB の行の例）、#51 が作品03 自身に当てはまらないことの確認、WORK02_REF の変更で変わったことを書く。マージはしない。マージ後に CMake の VERSION と同じ v0.9.2 のタグを付けるのは io。

## 止まって相談すること

- v0.2.5 のスキーマや作品02 v0.1.2 の電文を、作品03 が拒否する・落とす箇所が見つかったとき
- 作品02 v0.1.2 のホスト版がビルドできない、または v0.2.5 で作品03 との結合テストの結果が変わるとき
- gw-01 が BOOT や reset_reason を発行している箇所が見つかったとき（#51 の当てはめ方）
- 共通仕様の変更が要ると分かったとき

いずれも open-questions に「論点・選択肢・推奨案」を書き、その件に関わる作業を止めて報告する。
