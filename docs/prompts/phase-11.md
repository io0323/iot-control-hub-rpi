# Phase 11：共通仕様 v0.2.9 への追随

作業は main から次のフェーズ番号のブランチ（例：phase-N/v0.2.9）を切って行い、完了したら gh で PR を作ってください。

あなたは iot-control-hub-rpi（作品03、gw-01）の実装担当です。まず CLAUDE.md を読んでください。
目的は、共通仕様 v0.2.9 に追随することです。直すのは2点です。CR-2（#67）と、送信待ちキューの追い出しの数え漏れ（#69 に記載）。
CR-1（#66）と DATA_DROPPED の count の数え方（#69）は、今の実装が合っていることを確かめるだけです。

## はじめに読むもの
iot-common-spec v0.2.9 の CHANGELOG、open-questions #66〜#69（特に #69 の注記と、作品03 の追い出しの件）、キットの検査 request_ack_limited
読み終えたら「変えるもの・変えないもの・不明点」を短く報告してから始めてください。

## 作業（コミットを分ける）
1. chore：submodule と iotspec のキットを v0.2.9 にする
2. feat（CR-2 #67）：機器の cmd/ack が limited・applied を返したとき、要求元への request/ack（done）に limited・applied を写す。
   limited が false、または cmd/ack に無いときは仕様どおりにする
3. fix（#69）：満杯の送信待ちキューから古い telemetry を追い出したとき、その件数を DATA_DROPPED（source=mqtt_out）の count と、
   品質の件数 queue_dropped の両方に入れる。追い出しと、満杯で新しい電文を入れられなかった場合とを、同じ数え方にそろえる
4. docs：設計書、open-questions、CHANGELOG

## テスト
- 単体：
  - limited true の cmd/ack → request/ack done に limited・applied が写る。limited false・欠落のときの扱い
  - キューを満杯にして古い telemetry を追い出すと、mqtt_out の count と queue_dropped が追い出した件数だけ増える。event は追い出さない（既存の方針どおり）
- 確認：CLOCK_SKEW・DATA_DROPPED・DEVICE_OFFLINE・DEVICE_ONLINE の detail が v0.2.9 の Schema（必須）に合う。DATA_DROPPED の count が #69 どおり
- 契約テスト：v0.2.9 のキットで iotspec-contract --role gw-01 が全部合格する
- 品質ゲート、障害注入、CI がすべて通る

## PR
タイトル：「共通仕様 v0.2.9 に追随（request/ack に limited・applied、追い出しの数え漏れ）」。マージとタグ付けは私が行います（予定は v0.9.7）。

## 止まって相談すること
契約テストがこの2点以外の理由で落ちるとき／detail や count が v0.2.9 と合わないと分かったとき／
追い出しを数えると、既存の queue_dropped の意味（画面や /health の表示）が変わってしまうとき
