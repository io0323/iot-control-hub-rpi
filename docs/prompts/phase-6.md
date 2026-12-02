# 作品03 フェーズ 6：systemd・自己監視・障害注入・負荷試験・仕上げ

## Phase 5 への回答（先に片付ける）

PR #5 は io がマージする。マージを確かめてから `phase-5/history-gwctl` をローカルとリモートで削除し、main から `phase-6/ops-hardening` を切る。

- #41〜#43・#45〜#50：決定のまま。devices テーブルの actuators 列（v2 の移行）も承認
- #44：**1点直す**。EMERGENCY のまま再起動すると、EMERGENCY に入れたルールは idle（値がまだ無い）で始まるので、今の「回復＝そのルールがすべて idle」だと、高温のままでも起動直後の承認が通ってしまう。再起動で引き継いだ EMERGENCY では、そのルールの条件が good の値で「偽」と評価されるまでは「回復していない」とする（不明は回復ではない）。ルールが分からないとき（reason がルールの id でない）は、承認だけで戻す。単体テストを足し、このフェーズの最初のコミットにする

## はじめに読むもの

- 要件定義・基本設計書：FR-05・06、NFR-01〜04・06・07・08・10、第8章すべて（障害と対応、systemd ユニット、テスト方針、受け入れ基準）
- 詳細設計書：第4章（起動の手順、ウォッチドッグ）、第7章（INotifier・ISysInfoSource）、第9章（fault-injection・load のジョブ）、第10章の Phase 6 の行、第11章 Q6・Q8
- iot-common-spec v0.2.3：gw-01 のプロファイル（自己監視の4チャネル）、spec.md 第6章の HOST_RESOURCE_HIGH・NORMAL
- PR #5 の説明の「Phase 6 への申し送り」

読み終えたら「作るもの・作らないもの・不明点」を短く報告してから始める。

## 決まっていること

- systemd のユニットは基本設計 第8章のものに、`RuntimeDirectory=iot-gw`（管理ソケット）と `StateDirectory=iot-gw`（DB）を足す。`ProtectSystem=strict` のまま動くこと。専用ユーザー iotgw、補助グループ dialout、`LoadCredential=` でパスワード
- INotifier は libsystemd を使わず `$NOTIFY_SOCKET` へのデータグラムを自作する。READY=1 は詳細設計書 第4章の条件。WATCHDOG=1 は core のループが WatchdogSec の半分以内に1周したときだけ。終了時は STOPPING=1
- 自己監視：ISysInfoSource（ProcfsSysInfo(root) と FakeSysInfo）。cpu_temp・cpu_usage・mem_used・disk_used を10秒ごとに gw-01 の telemetry で発行する（取得失敗は quality fault）。温度のファイルが無い環境（コンテナ・CI）では cpu_temp だけ fault になることを許す
- HOST_RESOURCE_HIGH・NORMAL：しきい値は gateway.yaml（既定：cpu_temp warning 70・critical 80、mem_used warning 85・critical 95、disk_used warning 85・critical 95、解除はしきい値から 5 下）。遷移ごとに1件、detail は `{channel, value, threshold}`（v0.2.3）。この値はルールの入力にもなる（gw-01 のチャネルとして DeviceRegistry に入る）
- 障害注入は基本設計 第8章の表の全項目（ブローカー停止、UART の切断、デバイス無応答、不正・破損メッセージ、キュー満杯、DB 書き込み失敗・ディスク満杯、ハングアップ、異常終了）。どれも「検知」と「対応」の列どおりになることを確かめる
- ハングアップと異常終了は、systemd を PID 1 で動かすコンテナで、本番と同じユニットを使って確かめる（core を止めるテスト用の入口、または SIGSTOP。SIGKILL から5秒以内に再起動し、直前に確定した履歴が残ること：NFR-04）
- 負荷試験：NFR-01（毎秒100件で、イベント受信から指令送信までの p99 が100ms以内）、NFR-02（毎秒200件でキューが満杯にならない。CI は5分、手動実行と1時間版を用意）、NFR-03 の RSS と CPU は PC での参考値。結果は表にして README に載せる
- Q6（キューの容量・切断中の保持件数）は負荷試験の結果で見直し、変えるなら理由を open-questions に書く。Q8 は実機フェーズへ持ち越す

## Phase 6 で作るもの

1. #44 の直し（上）
2. **INotifier**（adapters/platform）と、READY・WATCHDOG・STOPPING の配線
3. **sysmon**（ISysInfoSource、sysmon スレッド、HOST_RESOURCE_HIGH・NORMAL）
4. **systemd のユニットと配置**：`deploy/systemd/iot-gw.service`、専用ユーザーとディレクトリを作る手順（スクリプトまたは sysusers.d・tmpfiles.d）、`/etc/iot-gw/` の設定の例。実機で入れる手順は README に書く（実機での確認はしない）
5. **障害注入**（tests/fault、pytest）：上の全項目。systemd を使う項目は systemd 入りのコンテナで。結果は「障害・注入のしかた・期待する対応・結果」の表で README に載せる
6. **負荷試験**（tools/loadgen と tests/load）：上の NFR-01〜03。延滞は msg_id・cmd_id のログ（NFR-08）から求める
7. **CI**：fault-injection と load（PR では短い版、週次と手動で長い版）のジョブを足す
8. **仕上げの書類**
   - `docs/test-spec.md`：FR-01〜15 と NFR-01〜10 のそれぞれを、確かめるテスト（ファイル名とテスト名）に紐付けた表。紐付かない要件は理由といつ確かめるかを書く（例：NFR-03 の実測は実機フェーズ）
   - README：概要、構成図（スレッドとキュー）、動かし方（開発、コンテナ、実機）、障害注入と負荷試験の結果の表、契約テストと共通仕様の版、受け入れ基準のチェックリストとそれぞれの根拠、実機フェーズで残っていること
   - CLAUDE.md：Phase 6 までの内容に更新する（コマンド、テストの種類、運用の約束）

## Phase 6 で作らないもの

Raspberry Pi 実機での確認と実測（実機フェーズ）、対象外（Web 画面、REST、Prometheus、Yocto、冗長化）。

## 完了条件（すべて満たしてから PR）

1. Linux（GCC 12、x86_64・aarch64）と macOS で警告ゼロ、ctest 全件合格
2. asan+ubsan・tsan の指摘ゼロ、clang-tidy の警告ゼロ、clang-format の差分なし、core の行カバレッジ 80% 以上
3. 契約テスト `--role gw-01` の全チェック合格、これまでの結合テストがすべて合格
4. 障害注入の全項目で、基本設計 第8章の表どおりに復旧する（SIGKILL から5秒以内の再起動と履歴の保持、ウォッチドッグでの再起動を含む）
5. 負荷試験：NFR-01 の p99 が100ms以内、NFR-02 でキューの満杯が0件（CI の短い版と、手元の1時間版を少なくとも1回）。NFR-03 の参考値を記録
6. docs/test-spec.md で FR-01〜15 と NFR がテストに紐付き、README に結果の表がある
7. CI の全ジョブが合格

PR の説明には、完了条件ごとの結果、受け入れ基準（基本設計 第8章）の各項目の状態、実機フェーズへの申し送りを書く。マージはしない。

## 止まって相談すること

- systemd 入りのコンテナが、手元または CI で動かないとき（代わりの確かめ方を推奨案として書く）
- 負荷試験で NFR-01・02 を満たせないとき（設計を変える前に、計測結果と原因の見込みを報告する）
- 障害注入で、基本設計 第8章の表と違う振る舞いにした方がよいと分かったとき
- 手元の Docker の容量が足りないとき（削除してよいのはこのリポジトリのイメージとビルドキャッシュだけ）
- 共通仕様の変更が要ると分かったとき

いずれも open-questions に「論点・選択肢・推奨案」を書き、その件に関わる作業を止めて報告する。
