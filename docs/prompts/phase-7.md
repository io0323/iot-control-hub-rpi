# Phase 7：gw-01 の BOOT

作業は main から次のフェーズ番号のブランチ（例：phase-N/gw-boot）を切って行い、完了したら gh で PR を作ってください。

あなたは iot-control-hub-rpi（作品03、gw-01）の実装担当です。まず CLAUDE.md を読んでください。
目的は、gw-01 が自分の BOOT event を出すようにすることです。

## 経緯
結合テスト（iot-system-integration）の S1 で、gw-01 の BOOT が届かないことが分かりました。
このリポジトリの open-questions #61 は「gw-01 は BOOT・reset_reason を発行しない」と解釈していますが、
共通仕様の第6章は BOOT の発行元を「全て」とし、v0.2.5 #51 はリセット要因の原則を作品03自身にも当てると書いています。仕様を正とします。
はじめに、仕様のこの2か所の文言を確かめて報告してください。文言が読み取りと違えば、作業を止めて報告してください。

## 作業
1. 起動時の BOOT
   - MQTT に接続し、自分の state（online）を出したあとに、gw-01 名義で BOOT event を1回出す（STATE→BOOT の順。作品01と同じ）
   - boot_id はプロセスの起動ごとに新しく作る。seq などエンベロープは既存の発行と同じ規則に従う
   - detail.reset_reason は必須。detail.platform_reason（v0.2.5 #52、任意・空でない文字列）には判定の根拠を入れる
2. reset_reason の判定（#51 の原則：software は意図した再起動だけ、異常による再起動は watchdog）
   - 正常停止の印：SIGTERM などで正常に止まるとき、状態ディレクトリに印を書く（fsync する）。起動時に読んでから消す
   - OS の起動の識別：/proc/sys/kernel/random/boot_id を前回の値と比べる
   - 割り当て：
     印あり → software（systemctl restart、更新、意図した OS 再起動）
     印なし・OS の起動が同じ → watchdog（クラッシュや systemd の watchdog による再起動）
     印なし・OS の起動が違う → power_on（電源断）
     初回起動（前回の記録がない）→ power_on
     記録が読めない → unknown
   - この割り当てを設計書のリセット要因の対応表に書く。この方針で困る点があれば、変えずに報告する
3. open-questions #61 を「取り消し：共通仕様 第6章・v0.2.5 #51 により gw-01 も BOOT を出す」に改める

## テスト
- 単体：判定の5通り（印の有無 × OS の起動の同じ/違う、初回、読めない）
- 結合：起動すると state→BOOT の順で出ることと、Schema に適合すること
- 契約テスト：iotspec-contract --role gw-01 が全部合格すること
  （キットが gw-01 の BOOT を検査していなければ、その旨を報告する。キットの変更は iot-common-spec 側の話なので、ここではしない）

## 完了条件
単体・結合・契約テスト・品質ゲート・CI がすべて通る。CHANGELOG に追記する。
PR タイトル：「gw-01 の BOOT を発行する（共通仕様 第6章・v0.2.5 #51）」
マージとタグ付けは私が行います（予定は v0.9.3）。
