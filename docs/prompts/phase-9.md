# Phase 9：共通仕様 v0.2.7 への追随

作業は main から次のフェーズ番号のブランチ（例：phase-N/v0.2.7）を切って行い、完了したら gh で PR を作ってください。

あなたは iot-control-hub-rpi（作品03、gw-01）の実装担当です。まず CLAUDE.md を読んでください。
目的は、共通仕様 v0.2.7 に追随することです。この作品に掛かるのは CR-2（#60）で、CR-1（#59）は文言の整理なので、実装が合っていることを確かめるだけです。

## はじめに読むもの
iot-common-spec v0.2.7 の CHANGELOG、open-questions #59〜#64、spec 第3・4章の該当の節、キットの検査 cmd_expires_at
読み終えたら「変えるもの・変えないもの・不明点」を短く報告してから始めてください。

## 作業（コミットを分ける）
1. chore：submodule と iotspec のキットを v0.2.7 にする
2. feat（CR-2 #60）：MQTT のデバイスに送る cmd に expires_at＝最初の送信＋10秒を付け、再送でも同じ値を使う。
   TIMED_OUT（要求元には failed、reason は #55 の target_offline）は expires_at＋2秒（最初の送信＋12秒）を過ぎてから。それまでに届いた ack は使う
   - ルールの hold の送り直しは、毎回新しい cmd なので、それぞれ新しい expires_at を付ける
   - UART の CMD には付けない（#63）
3. docs：設計書、このリポジトリの open-questions（#23 を「決定：v0.2.7 #59」に）、CHANGELOG

## テスト
- 単体：expires_at が最初の送信＋10秒で再送でも同じ、TIMED_OUT が12秒より前に出ない、12秒までに届いた ack で done になる、UART の CMD には付かない
- 契約テスト：v0.2.7 のキットで iotspec-contract --role gw-01 が全部合格する
- 品質ゲート、障害注入、CI がすべて通る

## PR
タイトル：「共通仕様 v0.2.7 に追随（cmd の期限）」。マージとタグ付けは私が行います（予定は v0.9.5）。

## 止まって相談すること
契約テストが CR-2 以外の理由で落ちるとき／12秒への変更で既存の request の流れ（04→03 の再送 5秒×3回など）と食い違いが出るとき
