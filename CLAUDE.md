# iot-control-hub-rpi（作品03：gw-01）

IoT ポートフォリオの作品03（C++ × Raspberry Pi、ゲートウェイ）。作品01（UART）・作品02（MQTT）のデータを集め、
ルールで判断して指令を出し、作品04の要求を調停する。共通仕様は iot-common-spec（タグ v0.2.9）。
Phase 11（共通仕様 v0.2.9：request/ack の limited・applied、追い出しの数え漏れ）まで済み。次は実機フェーズ（README「実機フェーズで残っていること」）。

## 正とするもの（食い違ったら上を優先する）
1. iot-common-spec v0.2.9 の `docs/spec.md`・`schemas/`・`profiles/`・`uart/golden/` と、参照実装
   `iotspec.uart.bridge`。合否は契約テスト `iotspec-contract --role gw-01` で決まる
2. `docs/design/02-detailed-design.md`（詳細設計書）
3. `docs/design/01-requirements-basic-design.md` の第0章
4. `docs/design/01-requirements-basic-design.md` の第1〜8章（socat・WSL・Paho・Python 製シミュレータの記述は古い）

## 判断の約束
- 仕様・設計書に書かれていないことを独断で決めない。`docs/open-questions.md` に「論点・選択肢・推奨案」を書き、
  その件に関わる作業を止めて報告する（キューの容量・タイムアウトなどの値も同じ）
- 共通仕様の変更が要るときは、作品03で吸収せず iot-common-spec への変更案にする
- C++ の UartBridge は bridge.py と同じ単位でクラスを分け、対応する Python の名前をコメントに書く

## 技術スタック
- C++20、CMake ≥ 3.25 ＋ Ninja、コンパイラの下限は GCC 12（AppleClang も通す）。`std::format`・`std::jthread` は使わない
- core（`src/core`、gw_core）：nlohmann/json・yaml-cpp だけ。OS に触れない。`#ifdef __linux__` は書かない
- adapters（`src/adapters`）：libmosquitto（自作の IMqttClient 経由）、termios、シグナル。app（`src/app`）：スレッドの組み立て
- ログは spdlog（stderr、1行1イベントの key=value）。テストは GoogleTest
- 依存パッケージの一覧は `scripts/deps-apt.txt`（Linux）と `Brewfile`（macOS）の1か所。`deploy/Dockerfile.dev` と CI が使う
- iot-common-spec の版は `cmake/IotSpec.cmake` の `IOTSPEC_REF` だけで決める（CI の環境変数と食い違うと失敗）

## コマンド
- `make build` / `make test` / `make golden`：手元（macOS・Linux）でビルド・ctest（`PRESET=asan-ubsan`・`tsan` なども）
- `make IN_DOCKER=1 test`：開発用コンテナ（Debian bookworm・GCC 12）で同じことをする（CI はこれ）
- `make tables`：`gw-dump-tables` の出力を `tools/check_tables.py` で iotspec と突き合わせる（コンテナ）
- `tools/gen_quality_vectors.py`：データ品質のテストベクタ（tests/data）を iotspec で作り直す
- `make lint`：clang-format の差分なし・clang-tidy の警告ゼロ（コンテナ、clang 15）。`make format` で整形
- `make contract`：Mosquitto（iot-common-spec の deploy/mosquitto）と iot-gw を起動して契約テスト（コンテナ）
- `make integration`：結合テスト（pytest、tests/integration）。iotspec-sim の代役と作品02 のホスト版（WORK02_REF に固定）
- `make coverage`：core の行カバレッジ（gcovr、80% 以上）
- `make fault`：障害注入（pytest、tests/fault）。ブローカー停止は TCP の中継、UART の抜き差しは pty とシンボリックリンク
- `make fault-systemd`：systemd を PID 1 で動かすコンテナ（deploy/Dockerfile.systemd）に本番と同じユニットを入れ、
  起動・SIGKILL・SIGSTOP（ウォッチドッグ）・ディスク満杯・再読込・停止を確かめる（ホストで実行、結果は build/fault-systemd.md）
- `make load`：負荷試験（release、tools/loadgen と tests/load）。`LOAD_SECONDS`（既定300、1時間版は3600）。
  負荷用のユーザー load-NN は scripts/gen-load-passwd.sh が別の Mosquitto 設定に足す。結果は build/load-results.{json,md}
- テスト・要件の対応は `docs/test-spec.md`。テストを足したら表も直す
- macOS で Xcode のライセンスが未同意なら `DEVELOPER_DIR=/Library/Developer/CommandLineTools` を付ける

## 規約
- 時刻を読む処理は IClock を注入する（steady は継続時間、system はエンベロープの ts）。テストは VirtualClock
- 数値・コード値・上限は `src/core/common/Constants.h`・`Topics.h`・`core/uart/Mapping.h` に集める
- core はどのキューにも try_push だけで入れる（D4）。受信スレッド → core の向きだけが待ってよい
- 運用：READY=1 は MQTT の接続のあと（つながらなくても3秒）。WATCHDOG=1 は core のループが WatchdogSec の半分以内に
  1周したときだけ（Supervisor）。gw-01 の BOOT は state（online）のあとに1回、reset_reason は状態ディレクトリの正常停止の印と OS の boot_id で決める（詳細設計 第4章）。パスワードは LoadCredential。ユニットは ProtectSystem=strict のまま動かす
- 追跡のログ（NFR-08）：`event=mqtt_in msg_id`、`event=rule_fired ... trigger_msg_id`、`event=cmd_issued cmd_id ... trigger_msg_id`、
  `event=mqtt_out kind=cmd cmd_id`。負荷試験がこの形で延滞を求めるので、変えるなら tests/load も直す
- Docker：このリポジトリのイメージ・ビルドキャッシュ以外（ほかのプロジェクトのイメージ・ボリューム）には触らない
- 各フェーズは main から `phase-N/<名前>` を切り、完了条件のコマンドと CI 全ジョブが通ってから PR にする。マージは io が行う
- io がマージしたことを確かめた作業ブランチは、確認なしで削除してよい（ローカルとリモート）。main とマージされていないブランチは対象外
- タグを付けるときは先に CMake の VERSION をそろえる（CI が scripts/check-version-tag.sh で確かめる）
- フェーズのプロンプトは `docs/prompts/phase-N.md` に写しを置く
