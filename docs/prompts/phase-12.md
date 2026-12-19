# Phase 12：inbound の追い出しの数え漏れ（open-questions #65 の決定）

1) タグ v0.9.7
- git fetch --tags --force origin のあと main を最新にし、main の先頭が PR #16 のマージコミット 29e9d24 であること、CMakeLists.txt の版が 0.9.7 であること、タグ v0.9.7 がまだ無いことを確かめる。どれかが違えば止めて報告する
- git tag -a v0.9.7 -m "v0.9.7: 共通仕様 v0.2.9 への追随（request/ack の limited・applied、mqtt-out の追い出しの数え漏れ）" 29e9d24
- push の前に git rev-parse v0.9.7^{commit} が 29e9d24 と一致することを確かめてから git push origin v0.9.7
- マージ済みの phase-11/* ブランチをローカルとリモートから消す

2) open-questions #65 の io の決定（2026-12-19）
- (1) A：mqtt-out の分は、キューに空きができてから1件にまとめて知らせる（今の仮実装のまま決定）
- (2) A：inbound から追い出した UART の telemetry（UartIo の evicted_telemetry）を queue_dropped と gwctl stats に入れ、
  DATA_DROPPED（source "inbound"）を (1) と同じく空きができてから1件にまとめて出す。count は共通仕様 #69 どおり「inbound について前回知らせてからの増分」
- これを main から切った phase-12/inbound-drops で v0.9.8 として直す。open-questions #65 を決定にし、詳細設計 第3章と CHANGELOG を直す。
  テスト：inbound の追い出しが queue_dropped・gwctl・DATA_DROPPED の count に入る、満杯の間に知らせが増えない、count の合計が追い出した件数と一致する
- 完了条件は v0.9.7 と同じ（単体・契約・結合・障害注入、CI の lint・sanitizer・coverage）。CMake の版は最後のコミットで 0.9.8
- 共通仕様の「source の既知の値」に inbound を足すことは、作品03 の open-questions に「共通仕様 次の版の候補（文書だけ）」として書く
- PR を出して止める（マージとタグは io）
