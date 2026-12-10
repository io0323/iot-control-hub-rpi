# Phase 10：cmd の期限と TIMED_OUT を同じ時刻から作る（結合テスト F2）

作業は main から次のフェーズ番号のブランチ（例：phase-N/timeout-clock）を切って行い、完了したら gh で PR を作ってください。

あなたは iot-control-hub-rpi（作品03、gw-01）の実装担当です。まず CLAUDE.md を読んでください。
目的は、結合テストの findings F2 を直すことです。

## 経緯
v0.9.5 で、failed の request/ack が最初の cmd の送信から 11.995秒で出た（エンベロープの ts で比べて）。
仕様（第4章、v0.2.7 #60）は「expires_at＋2秒（最初の送信＋12秒）を過ぎてから TIMED_OUT」。
推定の原因：CommandManager.cpp の transmit_mqtt・mqtt_deadline で、expires_at は system_now()＋10秒、TIMED_OUT は steady clock の送信時刻＋12秒と、
別々の時点・別々の時計から作っている。まず原因を確かめて報告してください。

## 直し方
- 最初の送信の時点で system clock を1回だけ読み、その値から expires_at（＋10秒）と TIMED_OUT の期限（＋12秒）を作る。エンベロープの ts もその値と矛盾しないようにする
- 待つのは steady clock でよい。ただし TIMED_OUT（failed）を出す直前に、system clock でも expires_at＋2秒を過ぎたことを確かめ、まだなら残りを待ち直す
  （NTP で system clock が補正されても、ts で見て仕様を守るため）
- failed の request/ack の ts が、必ず expires_at＋2秒より後になること

## テスト
- 単体：時計を差し替えられる形で、次を確かめる
  - 期限ちょうど・1ms 前では出ない
  - system clock が送信後に後ろへ動いた場合も、前へ動いた場合も、ts で見て expires_at＋2秒より前に failed が出ない
  - 12秒までに届いた ack で done になる
- 結合：再送を使い切る流れを繰り返し（例：50回）、failed の ts − 最初の cmd の ts ≥ 12.000秒 を全部の回で満たす
- 契約テスト（v0.2.7、--role gw-01）、品質ゲート、障害注入、CI がすべて通る

## PR
タイトル：「cmd の期限と TIMED_OUT を同じ時刻から作る（結合テスト F2、#60）」。マージとタグ付けは私が行います（予定は v0.9.6）。

## 止まって相談すること
原因が推定と違い、直すと他の時刻の扱い（request の再送 5秒×3回など）に影響が出るとき
