# iot-control-hub-rpi

作品03（gw-01）：IoT デバイス統合管理・監視システム（C++ × Raspberry Pi）。

作品01（mcu-c-01、UART）と作品02（mcu-cpp-01、MQTT）のデータを集め、生存とデータ品質を見張り、ルールで判断して
指令を出す。作品04（app-01）からの要求を優先度で調停して指令に変え、結果を返す。履歴は SQLite に残し、
systemd のもとで自分の状態（CPU 温度・使用率、メモリ、ディスク）も監視する。

- **対応する共通仕様：iot-common-spec v0.2.9**（トピックは `iot/v1/...`）。契約テスト `iotspec-contract --role gw-01` の全チェックに合格
- 設計：[要件定義・基本設計書](docs/design/01-requirements-basic-design.md)、[詳細設計書](docs/design/02-detailed-design.md)、
  [未決事項](docs/open-questions.md)、[テスト仕様（要件とテストの対応）](docs/test-spec.md)
- 現在のフェーズ：Phase 13（inbound に入れられなかった MQTT の電文の数え方）まで。次は実機フェーズ

## 構成（スレッドとキュー）

```mermaid
flowchart LR
  subgraph iot-gw
    UIO["uart-io<br/>（termios、COBS＋CRC）"]
    ML["mqtt-loop<br/>（libmosquitto、検証）"]
    CORE["core<br/>（スレッドなし：step・on_timer）<br/>台帳・生存・品質・ルール・調停・指令"]
    TX["mqtt-tx<br/>（送信制限・保持・QoS1 の確認）"]
    HIS["history<br/>（SQLite WAL、一括書き込み）"]
    ADM["admin<br/>（UNIX ソケット）"]
    OPS["supervisor<br/>（READY・WATCHDOG・自己監視）"]
  end
  MCU1["作品01<br/>mcu-c-01"] <-->|UART| UIO
  BRK[("Mosquitto")] <--> ML
  UIO -->|"inbound 4096"| CORE
  ML -->|"inbound"| CORE
  ADM -->|"inbound"| CORE
  OPS -->|"inbound（10秒ごとの計測）"| CORE
  CORE -->|"uart-out 64"| UIO
  CORE -->|"mqtt-out 4096"| TX
  CORE -->|"history 8192"| HIS
  TX --> BRK
  OPS -.->|"NOTIFY_SOCKET"| SD["systemd"]
  CLI["gwctl"] <--> ADM
```

- core はどのキューにも try_push だけで入れる（待たない）。入れられなければ数えて捨て、DATA_DROPPED で知らせる（mqtt-out・inbound は追い出した telemetry も数える）
- 受信スレッド（uart-io・mqtt-loop）から core への inbound だけは短く待つ
- WATCHDOG=1 は supervisor が送る。core のループが WatchdogSec の半分以内に1周しているときだけ

## できること

| フェーズ | 内容 |
| --- | --- |
| 1 | UART（115200bps、COBS＋CRC-16）を `mcu-c-01` 名義の telemetry・event・state・cmd/ack に変換（ゴールデン35件で参照実装と一致）。gw-01 の state・LWT、送信制限、QoS 1 の確認待ち、切断中の保持 |
| 2 | MQTT の購読と JSON Schema の検証、デバイス台帳（静的＋state による自動登録）、生存監視、データ品質（重複・欠番・stale・時刻ずれ・遅延） |
| 3 | 作品04 の request を許可リストで判定して指令に変換、調停（safety ＞ manual ＞ auto ＞ schedule）、指令管理（2秒×3回の再送、TIMED_OUT・FAILED） |
| 4 | ルールエンジン（all・any・not、for、hysteresis、cooldown、時刻帯、stale は「不明」）、アクション4種、システムモード（NORMAL・ALERT・EMERGENCY）、SIGHUP の再読込 |
| 5 | 履歴DB（SQLite WAL、90日、書けないときは1万件まで保持）、起動時の復元、gwctl |
| 6 | systemd（Type=notify、ウォッチドッグ、専用ユーザー、LoadCredential）、自己監視（cpu_temp・cpu_usage・mem_used・disk_used、HOST_RESOURCE_HIGH・NORMAL）、障害注入、負荷試験 |

gwctl（`admin.socket` の UNIX ドメインソケット）：

```sh
gwctl devices | rules | stats | reload | approve
gwctl cmd mcu-cpp-01 set_actuator id=fan_main level=900 --lease 60   # 優先度 manual
gwctl diag mcu-c-01                                                  # GET_DIAG を送り DIAG を表示
gwctl --version                                                      # gwctl の版と git のコミット（iot-gw のものは stats の process）
gwctl --json devices                                                 # 応答の JSON のまま
```

## 動かし方

### 開発（macOS・Linux の手元）

```sh
make test                 # ビルドと ctest（単体＋ゴールデン）。PRESET=asan-ubsan・tsan も
iot-gw --config config/gateway.yaml [--uart /dev/ttyUSB0]
```

依存：libmosquitto、yaml-cpp、nlohmann/json、spdlog（無ければ FetchContent）、GoogleTest・SQLite（FetchContent）。
一覧は [scripts/deps-apt.txt](scripts/deps-apt.txt) と [Brewfile](Brewfile)。macOS で Xcode のライセンスが未同意なら
`DEVELOPER_DIR=/Library/Developer/CommandLineTools` を付ける。

設定の例は [config/](config/)（gateway・devices・requests・rules）。MQTT のパスワードは `$CREDENTIALS_DIRECTORY/mqtt_password`
（systemd）か環境変数 `IOTSPEC_MQTT_PASSWORD`。設定の誤りは理由を表示して終了コード 2。

### コンテナ（Debian bookworm・GCC 12。CI と同じ）

```sh
make IN_DOCKER=1 test     # ビルドと ctest
make lint tables          # clang-format／clang-tidy、対応表の照合
make contract             # 契約テスト（Mosquitto を起動）
make integration          # 結合テスト（iotspec-sim の代役・作品02 のホスト版）
make coverage             # core の行カバレッジ（80% 以上）
make fault                # 障害注入（pytest）
make fault-systemd        # 障害注入（systemd を PID 1 で動かすコンテナ、本番と同じユニット）
make load                 # 負荷試験（LOAD_SECONDS=300 が既定。1時間版は LOAD_SECONDS=3600）
```

### 実機（Raspberry Pi OS、未確認：実機フェーズで行う）

```sh
cmake --preset release -B build/release && cmake --build build/release
sudo scripts/install.sh build/release
sudo install -m 0600 /dev/stdin /etc/iot-gw/credentials/mqtt_password <<< 'gw-01 のパスワード'
sudoedit /etc/iot-gw/gateway.yaml     # mqtt.host、uart.path（/dev/ttyAMA0）、timezone
sudo systemctl start iot-gw
systemctl status iot-gw; journalctl -u iot-gw -f
```

[scripts/install.sh](scripts/install.sh) が入れるもの：

- `/usr/local/bin/iot-gw`・`gwctl`
- [deploy/systemd/iot-gw.service](deploy/systemd/iot-gw.service)：基本設計 第8章のユニットに、RuntimeDirectory と StateDirectory を足したもの
- sysusers（ユーザー iotgw、補助グループ dialout）と tmpfiles（`/etc/iot-gw`、`credentials` は 0700）
- [deploy/etc/iot-gw/](deploy/etc/iot-gw/) の設定の例（既にあれば上書きしない）

管理ソケットは `/run/iot-gw/gwctl.sock`、履歴DB は `/var/lib/iot-gw/history.db`。

## 障害注入の結果

基本設計 第8章「障害と対応」の全項目。`make fault`（pytest、[tests/fault](tests/fault)）と `make fault-systemd`
（[scripts/fault-systemd.sh](scripts/fault-systemd.sh)）。手元（Docker Desktop、aarch64）で計測。

| 障害 | 注入のしかた | 期待する対応（第8章） | 結果 |
| --- | --- | --- | --- |
| ブローカー停止 | iot-gw と Mosquitto の間の TCP の中継を12秒止める（[#52](docs/open-questions.md)） | 指数バックオフで再接続。その間も UART の判定と指令は継続。復帰時に state を再公開し、購読をやり直す | 合格：停止中も mcu-c-01 へのリース更新が DONE、停止中の cmd/ack は保持して復帰後に届く、作品01 は UPSTREAM_LOST を出さない |
| UART の抜き差し | pty を閉じてデバイスファイルを消し、3秒後に新しい pty を張る | ポートを閉じて周期的に再オープン。mcu-c-01 を offline にして event | 合格：DEVICE_OFFLINE と `bridged_by` 付きの offline の state、挿し直しで DEVICE_ONLINE |
| デバイス無応答 | mcu-cpp-01 が ACK を返さない → offline の state | ACK タイムアウトで失敗。offline のデバイス宛の新規指令は即失敗 | 合格：2秒×4回で COMMAND_FAILED（timeout）、offline 後の要求は2秒以内に rejected（target_offline） |
| 不正・破損メッセージ | 不正な JSON・スキーマ違反60件、CRC の合わないフレーム20件 | 破棄してカウンタ加算。同一送信元から大量ならログを抑制 | 合格：mqtt_rejected ≥ 60、uart_discarded ≥ 20、同じ送信元のログは2行以下、正しいフレームは変換し続ける |
| キュー満杯 | キューを小さくして（inbound 16・mqtt-out 8・history 8）ルールを400回発火・解除 | telemetry は破棄、重要メッセージは待機。破棄数を公開 | 合格：破棄数を gwctl stats と DATA_DROPPED（[#54](docs/open-questions.md)）で公開、制御は止まらない |
| UART の連続送信 | inbound を8にして、telemetry のフレームを1000件続けて送る | 古い telemetry を追い出し、破棄数を公開 | 合格：DATA_DROPPED（source inbound）の count の合計が gwctl stats の `inbound_evicted`＋`inbound_dropped` と一致（[#65・#66](docs/open-questions.md)） |
| 起動（NFR-06・07） | systemctl start（Type=notify、ProtectSystem=strict） | 3秒以内に READY=1。専用ユーザー iotgw・補助グループ dialout | 合格：142ms、user=iotgw |
| 管理ソケット（FR-15） | RuntimeDirectory の /run/iot-gw/gwctl.sock に gwctl | 応答する | 合格 |
| 異常終了（NFR-04） | kill -KILL（MainPID） | Restart=on-failure で5秒以内に起動し直し、直前に確定した履歴が残る | 合格：2105ms で再起動、requests 1→1 行 |
| 異常終了後の復元 | 再起動のログ | 未完了の指令を restart で閉じ、直近の要求を読み込む | 合格 |
| ハングアップ | kill -STOP（MainPID） | WATCHDOG=1 が途絶え、systemd が止めて起動し直す | 合格：12081ms で再起動（WatchdogSec=10s） |
| DB 書き込み失敗・ディスク満杯 | StateDirectory の tmpfs を dd で埋める | 書けない間はメモリに保持（最大1万件）して再試行し、制御は止めない。ALERT に入り、空いたら書き込んで NORMAL に戻る | 合格：失敗 3 回、保持 7 件 → 0 件、NORMAL → ALERT → NORMAL |
| 再読込（FR-07） | systemctl reload（SIGHUP） | 3つの設定を読み直して入れ替える | 合格 |
| 正常終了 | systemctl stop（SIGTERM） | STOPPING=1、履歴と mqtt-out を送り切って終わる | 合格 |

DB 書き込みに失敗すると ALERT に入り、回復して ALERT に入れたルールも無ければ NORMAL に戻る（[#59・#60](docs/open-questions.md)、
共通仕様 v0.2.4）。キュー満杯では ALERT に入らない（DATA_DROPPED だけ）。

## 負荷試験の結果

[tools/loadgen](tools/loadgen) が load-01〜load-40 の名義で telemetry を送り、[tests/load](tests/load) が iot-gw のログ
（`event=mqtt_in msg_id` → `event=rule_fired trigger_msg_id` → `event=cmd_issued cmd_id` → `event=mqtt_out kind=cmd`）から
受信から指令送信までの延滞を求める（NFR-08 の ID で結ぶ）。release ビルド、手元（Docker Desktop、aarch64）。

5分版（CI の PR と同じ長さ）：

| 要件 | 条件 | 結果 | 基準 |
| --- | --- | --- | --- |
| NFR-01 応答性 | 毎秒100件・60秒、指令 300 件 | p50 1.0ms・p95 2.0ms・**p99 6.0ms**・最大 10.0ms | p99 ≤ 100ms |
| NFR-02 処理量 | 毎秒200件・300秒（実績 毎秒199.3件、60000 件） | キューの破棄・追い出し **0 件**（p99 3.0ms） | 0 件 |
| NFR-03 資源（PC の参考値） | 毎秒100件 | RSS 最大 11.4MB・CPU 2.4% | Raspberry Pi 5 で RSS 64MB・CPU 10% 以内（実機フェーズ） |
| NFR-03 資源（PC の参考値） | 毎秒200件 | RSS 最大 14.8MB・CPU 4.4% | 同上 |

1時間版（NFR-02、手元、フェーズ 6b）：

| 要件 | 条件 | 結果 | 基準 |
| --- | --- | --- | --- |
| NFR-01 応答性 | 毎秒100件・60秒、指令 300 件 | p50 0.0ms・p95 1.0ms・**p99 3.0ms**・最大 3.0ms | p99 ≤ 100ms |
| NFR-02 処理量 | 毎秒200件・3600秒（実績 毎秒199.9件、720000 件） | キューの破棄・追い出し **0 件**（p99 1.0ms） | 0 件 |
| NFR-03 資源（PC の参考値） | 毎秒100件 | RSS 最大 11.4MB・CPU 1.6% | Raspberry Pi 5 で RSS 64MB・CPU 10% 以内（実機フェーズ） |
| NFR-03 資源（PC の参考値） | 毎秒200件 | RSS 最大 15.0MB・CPU 2.3% | 同上 |

CI（GitHub Actions、ubuntu-24.04・x86_64）の5分版：NFR-01 の p99 1.0ms、NFR-02 の破棄 0 件、RSS 最大 16.0MB・CPU 1.7%（毎秒200件）。
ログの時刻はミリ秒単位なので、1ms 未満の差は 0ms と 1ms に丸まる。

キューの容量（Q6）は第3章の値のまま（inbound 4096・mqtt-out 4096・history 8192・切断中の保持 2000）。
毎秒200件でも破棄は0件で、変える理由がない（[open-questions #6](docs/open-questions.md)）。

## 受け入れ基準（基本設計 第8章）

| 基準 | 状態 | 根拠 |
| --- | --- | --- |
| FR-01〜14 がテスト仕様書に紐付き、結合テストで合格している | 済 | [docs/test-spec.md](docs/test-spec.md)、CI の integration・fault-injection |
| 障害注入の全項目で復旧を確認し、結果を公開している | 済（DB 書き込み失敗の ALERT は Phase 6b で追加：[#59](docs/open-questions.md)） | 上の「障害注入の結果」、CI の fault-injection |
| サニタイザとカバレッジ（NFR-05・09）、aarch64 ビルド（NFR-10）を CI で確認できる | 済 | CI の sanitizers（asan-ubsan・tsan）・coverage・arm64 |
| `iotspec-contract --role gw-01` の全チェックが合格し、CI でも実行されている | 済（v0.2.9） | CI の contract |
| `uart/golden/` の全件で C++ の変換結果が期待エンベロープと一致する | 済（35件） | tests/golden、CI の build-test ほか |
| DIAG を MQTT に流さず履歴に残し、`gwctl diag mcu-c-01` で表示できる | 済 | integration/test_history_gwctl.py: test_gwctl_diag_shows_mcu_c_01_diag_not_on_mqtt |

## 実機フェーズで残っていること

- Raspberry Pi 5 に入れて動かす（`scripts/install.sh` とユニット。コンテナの systemd では確かめた）。Raspberry Pi OS の版と
  コンパイラの下限を決める（Q8、[open-questions #8](docs/open-questions.md)）
- 作品01 を実際の UART（`/dev/ttyAMA0`、dialout）でつなぐ。今の確認は pty と iotspec-sim
- NFR-03（RSS 64MB、CPU 10%）の判定と、NFR-01・02 の実機での値。上の表は PC（コンテナ）での参考値
- 自己監視の cpu_temp（`/sys/class/thermal/thermal_zone0/temp`）を実機で確かめる。コンテナでは読めず quality fault になる
- しきい値（gateway.yaml の sysmon）とキューの容量（Q6）を実機の値で見直す
