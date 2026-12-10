# CHANGELOG

作品03（iot-control-hub-rpi、gw-01）の変更の記録。版は CMake の `VERSION` とタグ `vX.Y.Z` で、マージ後に io が付ける。
v0.9.2 までの変更は各 PR（#1〜#10）を参照。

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
