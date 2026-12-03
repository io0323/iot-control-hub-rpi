# 作品03 フェーズ 6b：履歴の書き込み失敗で ALERT に入る（open-questions #59、2026-12-02 io の決定 A）

タグ v0.2.4 が付いたら、作品03（main から phase-6b/history-alert）

- IOTSPEC_REF を v0.2.4 にし、#59 を A で実装する
  - 履歴の書き込みが失敗した時点で ALERT に入る（すでに ALERT・EMERGENCY なら変えない。EMERGENCY を ALERT に下げない）
  - 書き込みが回復し、ALERT に入れたルールも無ければ NORMAL に戻る。ルールが残っていれば ALERT のまま、ルールの解除で戻る（#29）
  - キュー満杯は ALERT に入れない（第8章の「候補」。DATA_DROPPED のまま）
- 単体テスト、障害注入の「ディスク満杯」に ALERT への遷移と NORMAL への戻りの確認を足す。README の障害注入の表と docs/test-spec.md を更新
- 完了条件は Phase 6 と同じ。PR まで
