// キューで捨てた件数のまとめ（詳細設計書 第3章「捨てた電文の数え方」）。
// 品質の件数 queue_dropped（v0.2.3 #45）と、gwctl stats の queues を同じ値から作る
#pragma once

#include <cstdint>

#include "app/CoreRunner.h"
#include "app/MqttTxWorker.h"
#include "app/UartIo.h"
#include "core/common/Envelope.h"

namespace gw::app {

// inbound で捨てた電文：UART の telemetry の追い出しと、mqtt-loop が入れられなかった電文
// （open-questions #65・#66）。DATA_DROPPED（source=inbound）の count の合計と、queue_dropped に入る
[[nodiscard]] std::uint64_t inbound_lost(std::uint64_t inbound_timeouts, const UartIoStats& uart);

// キュー（inbound・mqtt-out）と切断中の保持で捨てた電文。送信制限（レート）で捨てたものは含めない。
// inbound_timeouts：mqtt-loop が200ms 待っても inbound に入らず捨てた電文（MqttIngest）
[[nodiscard]] std::uint64_t queue_dropped(std::uint64_t inbound_timeouts, const UartIoStats& uart,
                                          const CoreRunnerStats& runner, const MqttTxStats& tx);

// gwctl stats の process.queues
[[nodiscard]] core::Json queue_stats(std::uint64_t inbound_timeouts, const UartIoStats& uart,
                                     const CoreRunnerStats& runner);

}  // namespace gw::app
