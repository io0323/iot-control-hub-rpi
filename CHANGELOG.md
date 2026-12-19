# CHANGELOG

作品03（iot-control-hub-rpi、gw-01）の変更の記録。版は CMake の `VERSION` とタグ `vX.Y.Z` で、マージ後に io が付ける。
v0.9.2 までの変更は各 PR（#1〜#10）を参照。

## v0.9.9（Phase 13：inbound に入れられなかった MQTT の電文）

open-questions #66 の io の決定（2026-12-19）に合わせる。

### 修正

- MQTT の受信側（mqtt-loop）が200ms 待っても inbound に入れられず捨てた電文を、DATA_DROPPED（source `inbound`）の count に入れる。
  count は UART の telemetry の追い出しとの合計で、前回知らせてからの増分。知らせ方（空きができてから1件にまとめる）は v0.9.8 のまま
- `queue_dropped` と gwctl stats（`inbound_dropped`・`inbound_evicted`）は変わらない

### 決定・記録

- #66 を決定にした。共通仕様 次の版の候補（#67）の `inbound` の文面を、捨てた電文の両方を含むように直した

### テスト

- 単体：CoreRunnerTest 1件（追い出しと入らなかった電文の合計が、count と queue_dropped で一致する）。障害注入の UART の連続送信は、count の合計を両方の和と比べる

## v0.9.8（Phase 12：inbound の追い出しの数え漏れ）

open-questions #65 の io の決定（2026-12-19）に合わせる。

### 修正

- 満杯の inbound から追い出した UART の telemetry を、品質の件数 `queue_dropped`、gwctl stats と統計のログの `inbound_evicted`（新しい項目）、
  DATA_DROPPED（source `inbound`）の count に入れる。それまでは数えていたが、どこにも出していなかった
- 知らせは mqtt-out と同じく、inbound に空きができてから1件にまとめる。count は inbound について前回知らせてからの増分（共通仕様 v0.2.9 #69）

### 決定・記録

- #65 を決定にした。mqtt-out の分を空きができてから1件にまとめる動き（v0.9.7）はそのまま
- 共通仕様 次の版の候補：DATA_DROPPED の source の既知の値に `inbound` を足す（#67、文書だけ）
- 未決：mqtt-loop が inbound に入れられず捨てた電文も count に入れるか（#66）

### テスト

- 単体：CoreRunnerTest 2件、QueueStats 1件（QueueDropped を置き換え）。障害注入：UART の連続送信で、count の合計が追い出した件数と一致する。負荷試験の破棄 0 件の判定に `inbound_evicted` を足した

## v0.9.7（Phase 11：共通仕様 v0.2.9 への追随）

共通仕様 v0.2.8・v0.2.9（open-questions #65〜#69）に合わせる。作品03 で直したのは CR-2（#67）と、#69 に書かれた数え漏れ。

### 変更

- 共通仕様とキットを v0.2.9 にした（IOTSPEC_REF。キットに request_ack_limited があることを scripts/check-iotspec.py で確かめる）
- **CR-2（#67）**：request の指令の cmd/ack（done）にある `limited`・`applied` を、request/ack の done にそのまま写す。
  無ければ付けない。承認の done と、done 以外の status にも付けない

### 修正

- **追い出しの数え漏れ（#69）**：満杯の mqtt-out から追い出した telemetry を、入らなかった電文と同じに数える。
  DATA_DROPPED（source `mqtt_out`）の count、品質の件数 `queue_dropped`、gwctl stats と統計のログの `mqtt_out_dropped` に入る
- mqtt-out の DATA_DROPPED は、キューに空きができてから1件にまとめて知らせる（知らせ自身が telemetry を追い出して知らせを増やすのを防ぐ）

### 確かめたこと（変更なし）

- CR-1（#66）：CLOCK_SKEW・DATA_DROPPED・DEVICE_OFFLINE・DEVICE_ONLINE の detail は v0.2.9 の Schema に合う
- #69：DATA_DROPPED の count は source ごとに独立した、前回知らせてからの増分

### テスト

- 単体：CoreRequestTest 3件、CoreRunnerTest 2件、QueueDropped 1件。CoreMqttTest で発行した電文を Schema で検証する。契約テスト v0.2.9 の gw-01 全12件

## v0.9.6（Phase 10：cmd の期限と TIMED_OUT を同じ時刻から作る）

結合テスト（iot-system-integration）の findings F2：v0.9.5 で、failed の request/ack が最初の cmd の送信から
11.995秒（エンベロープの ts で比べて）で出た。共通仕様 第4章（v0.2.7 #60）は expires_at＋2秒（最初の送信＋12秒）を過ぎてから。

### 原因

- expires_at は送信のときの system 時刻＋10秒、TIMED_OUT は steady の送信時刻＋12秒で、別の時計・別の時点から作っていた。
  cmd・failed の ts もそれぞれ発行のときに system 時刻を読む。Docker の VM では system が steady より120秒で約12ms ずれ、
  その分だけ ts で12秒を割った（expires_at と cmd の ts を別に読むことによる ms の差も最大1ms）

### 変更

- 最初の送信で system 時刻を1回だけ読み、cmd の ts・expires_at（＋10秒）・TIMED_OUT の期限（＋12秒）をその値から作る
- 待つのは steady のまま。TIMED_OUT にする直前に system 時刻でも expires_at＋2秒を過ぎたかを確かめ、まだなら残りを待ち直す（その間の ack は使う）
- failed の request/ack と COMMAND_FAILED の ts は、TIMED_OUT を確かめた system 時刻より前にしない
- request の再送（2秒×3回）・UART の TIMED_OUT（＋8秒）は変えない。詳細設計 第6章「指令の期限と TIMED_OUT」、open-questions #64

### テスト

- 単体：CommandManagerTest 4件（期限ちょうど・1ms 前、system が後ろ・前へ動いた場合、待ち直しの間の ack）、CoreRequestTest 1件（failed の ts）
- 結合：test_cmd_timeout_ts（再送を使い切る流れを50回、全部の回で failed の ts − 最初の cmd の ts ≥ 12.000秒）

## v0.9.5（Phase 9：共通仕様 v0.2.7 への追随）

共通仕様 v0.2.7（CR-1〜3、open-questions #59〜#64）に合わせる。作品03 で直したのは CR-2（#60）。

### 変更

- 共通仕様とキットを v0.2.7 にした（IOTSPEC_REF。開発用コンテナのキットに cmd_expires_at があることを scripts/check-iotspec.py で確かめる）
- **CR-2（#60〜#63）**：MQTT のデバイスへの cmd に `expires_at`＝最初の送信＋10秒を付け、再送も同じ値にする。
  再送は今までどおり2秒ごとに3回で、TIMED_OUT（要求元には failed／`target_offline`）は最初の送信＋12秒（expires_at＋2秒）の後。
  それまでに届いた ack を使う。ルールの hold の送り直しはそれぞれ新しい expires_at。UART の CMD には付けず、UART の TIMED_OUT（＋8秒）も変えない。
  対応は詳細設計 第6章「指令の期限と TIMED_OUT」
- 定数 `CMD_EXPIRY_MARGIN_S`・`CMD_EXPIRES_AFTER_S`・`CMD_TIMED_OUT_AFTER_S` を Constants.h に足し、gw-dump-tables で iotspec と照合する

### 確かめたこと（変更なし）

- CR-1（#59）：request から作ったリースは更新しない（このリポジトリの #23 を「決定：v0.2.7 #59」にした）。送り直すのはルールの hold だけ
- 12秒にしても、gwctl cmd の待ち（15秒）と作品04 の待ち（accepted はすぐ、最終結果は60秒）に収まる

### テスト

- 単体：CommandManagerTest 3件追加・1件を12秒に直す、CoreRequestTest（failed は12秒の後）。結合：test_command_request の expires_at の確認。契約テスト v0.2.7 の gw-01 全11件

## v0.9.4（Phase 8：共通仕様 v0.2.6 への追随）

共通仕様 v0.2.6（CR-1〜5、open-questions #54〜#58）に合わせる。作品03 で直したのは CR-3（#56）。

### 変更

- 共通仕様とキットを v0.2.6 にした（IOTSPEC_REF。開発用コンテナが新しいチェックを持つことを scripts/check-iotspec.py で確かめる）
- **CR-3（#56）**：回線断で offline にした UART デバイスから有効なフレーム（COBS・CRC・長さ・種別が正しいもの）を
  再び受けたら GET_STATUS で STATE を求め、STATE を受けるまでは offline のまま。STATE で online の state を出してから DEVICE_ONLINE。
  GET_STATUS は2秒・最大3回の再送で、終わったのに STATE が来なければ次の有効なフレームで求め直す。壊れたフレームでは動かない。
  シリアルポートの切断で offline にした場合も同じ。対応は詳細設計 第5章「生存確認と online への戻し方」
- STATE で online に戻すとき、DEVICE_ONLINE を online の state より先に出していたのを、state → DEVICE_ONLINE の順に直した
- ログ：回復の GET_STATUS を出すと `event=uart_recovery device=… cmd_id=…`

### 確かめたこと（変更なし）

- CR-2（#55）：再送切れは failed／`target_offline`（キットに検査はなく、自前の単体・結合テスト）
- CR-4（#57）：起動後、最初の CMD より前に HEARTBEAT、最初の CMD は GET_STATUS（キットの startup_heartbeat_get_status）
- CR-5（#58）：gw-01 の BOOT は state（online）のあとに1回（キットの boot_after_online）

### テスト

- 単体：CoreRecoveryTest（5件）。結合：tests/integration/test_uart_recovery.py。契約テスト v0.2.6 の gw-01 全10件

## v0.9.3（Phase 7：gw-01 の BOOT）

共通仕様 第6章（BOOT の発行元「全て」）・v0.2.5 #51（「作品03自身にも当てる」）に合わせる。

### 追加

- gw-01 が MQTT に初めてつながったとき、state（online）のあとに自分の名義で BOOT を1回出す。再接続では出さない。
  `detail.reset_reason`（必須）と `detail.platform_reason`（判定の根拠）を付ける
- リセット要因の判定（core の `boot::decide_reset_reason`、adapters の `BootRecord`）。状態ディレクトリに
  正常停止の印（`clean-shutdown`）と前回の OS の boot_id（`os-boot-id`）を fsync して置く。
  印あり → software／印なし・OS の起動が同じ → watchdog／印なし・OS の起動が違う → power_on／初回 → power_on／読めない → unknown。
  対応表は詳細設計 第4章「gw-01 の BOOT とリセット要因」
- 起動時のログ `event=boot reset_reason=… platform_reason=…`、ファイルの誤りは `event=boot_record_error`（warn、起動は止めない）
- テスト：単体（判定の対応表の全6行、BootRecord の起動・停止の流れ、Core の state→BOOT の順）、結合（tests/integration/test_gw_boot.py：
  state→BOOT の順・スキーマ適合・正常停止後の再起動で software）、障害注入（fault-systemd：初回・SIGKILL・SIGSTOP・restart の要因）

### 変更

- docs/open-questions.md #61 の「gw-01 は BOOT を発行しない」を取り消した
- scripts/fault-systemd.sh：ジャーナルの検索を `grep -q` から全部読む形に変えた（一致した時点で抜けると journalctl が SIGPIPE で終わり、pipefail で失敗になるため）
