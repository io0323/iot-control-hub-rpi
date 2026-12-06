# Phase 8：共通仕様 v0.2.6 への追随

作業は main から次のフェーズ番号のブランチ（例：phase-N/v0.2.6）を切って行い、完了したら gh で PR を作ってください。

あなたは iot-control-hub-rpi（作品03、gw-01）の実装担当です。まず CLAUDE.md を読んでください。
目的は、共通仕様 v0.2.6 に追随することです。この作品で直すのは CR-3（#56）です。
CR-2（#55、reason は target_offline）と CR-4（#57、最初の CMD より前に HEARTBEAT）は v0.9.3 で満たしている見込みなので、キットで確かめてください。

## はじめに読むもの
iot-common-spec v0.2.6 の CHANGELOG、open-questions #54〜#58（特に #56 の「待つ間の扱い」と「GET_STATUS を使い切ったときの扱い」）、
キットの検査 startup_heartbeat_get_status・uart_recovery_get_status・boot_after_online
読み終えたら「変えるもの・変えないもの・不明点」を短く報告してから始めてください。

## 作業（コミットを分ける）
1. chore：submodule と iotspec のキットを v0.2.6 にする
2. feat（CR-3 #56）：回線断で offline にした UART デバイスが有効なフレーム（COBS と CRC が正しく、長さと種別が妥当なもの）を再び送ってきたら、
   GET_STATUS で STATE を求め、STATE を受けて online に戻し、そのあと DEVICE_ONLINE を出す。
   待つ間の扱いと、GET_STATUS を使い切ったときの扱いは #56 のとおりにする。壊れたフレームは回線が戻った証拠にしない
3. docs：設計書（UART の監視・状態遷移の章）、このリポジトリの open-questions、CHANGELOG

## テスト
- 単体：回復→GET_STATUS→STATE→online→DEVICE_ONLINE の順、待つ間は offline のまま、使い切ったときの扱い、壊れたフレームでは動かない
- 結合：このリポジトリの結合テストで、断と回復の流れを確かめる
- 契約テスト：v0.2.6 のキットで iotspec-contract --role gw-01 が全部合格する（CR-2・CR-4 を満たしていることの確認を含む）
- 品質ゲート、障害注入（fault・fault-systemd）、CI がすべて通る

## PR
タイトル：「共通仕様 v0.2.6 に追随（UART デバイスを STATE で online に戻す）」
本文：変えたもの、CR-2・CR-4 を確かめた結果、契約テストの結果、新しい論点。マージとタグ付けは私が行います（予定は v0.9.4）。

## 止まって相談すること
契約テストが CR-3 以外の理由で落ちるとき（特に CR-2・CR-4 が満たされていなかったとき）／#56 から動きが一意に決まらないとき
