# CHANGELOG

作品03（iot-control-hub-rpi、gw-01）の変更の記録。版は CMake の `VERSION` とタグ `vX.Y.Z` で、マージ後に io が付ける。
v0.9.2 までの変更は各 PR（#1〜#10）を参照。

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
