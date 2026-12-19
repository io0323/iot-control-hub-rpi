# Phase 13：inbound に入れられなかった MQTT の電文（open-questions #66 の決定）

#66：A で決定（2026-12-19、io）。mqtt-loop が inbound に入れられず捨てた電文（inbound_dropped）も、DATA_DROPPED（source inbound）の count に入れる。
#67 の文面も「受信の待ち行列（inbound）で捨てた電文（UART の telemetry の追い出しと、MQTT の受信側が入れられなかった電文）」に直す。
VERSION 0.9.9 で PR まで。
マージ済みの phase-9/v0.2.7 と phase-12/inbound-drops は、CLAUDE.md の決まり（マージ済みは確認なしで削除してよい）に従って削除してよい。
