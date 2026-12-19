#include "app/CoreRunner.h"

#include <algorithm>
#include <chrono>

#include <spdlog/spdlog.h>

#include "core/common/Topics.h"
#include "core/history/RetryBuffer.h"

namespace gw::app {

namespace {
// pop_until の待ちは最大1秒で切り上げる（第4章「ウォッチドッグ」）
constexpr std::chrono::seconds kMaxWait{1};
}  // namespace

CoreRunner::CoreRunner(core::Core& core, const core::IClock& clock,
                       core::BoundedQueue<core::Inbound>& inbound,
                       core::BoundedQueue<core::UartTx>& uart_out,
                       core::BoundedQueue<core::MqttTx>& mqtt_out,
                       std::function<void()> uart_notify)
    : core_(core),
      clock_(clock),
      inbound_(inbound),
      uart_out_(uart_out),
      mqtt_out_(mqtt_out),
      uart_notify_(std::move(uart_notify)) {
}

CoreRunnerStats CoreRunner::stats() const {
  const std::lock_guard lock(stats_mutex_);
  return stats_;
}

void CoreRunner::run() {
  dispatch(core_.start());
  auto next_stats = clock_.steady_now() + kStatsInterval;
  for (;;) {
    report_inbound_evicted();
    auto deadline = clock_.steady_now() + kMaxWait;
    if (const auto next = core_.next_deadline()) {
      deadline = std::min(deadline, *next);
    }
    auto msg = inbound_.pop_until(deadline);
    if (msg) {
      dispatch(core_.step(*msg));
    } else if (inbound_.closed() && inbound_.size() == 0) {
      break;
    }
    dispatch(core_.on_timer(clock_.steady_now()));
    last_loop_ = std::chrono::steady_clock::now().time_since_epoch().count();
    if (stats_handler_ && clock_.steady_now() >= next_stats) {
      stats_handler_(core_, false);
      next_stats = clock_.steady_now() + kStatsInterval;
    }
  }
  dispatch(core_.shutdown());
  if (stats_handler_) {
    stats_handler_(core_, true);
  }
  mqtt_out_.close();
  uart_out_.close();
  if (history_ != nullptr) {
    history_->close();  // history スレッドが残りを書き切って終わる（第3章「終了」）
  }
}

void CoreRunner::dispatch(core::Outputs out) {
  for (const auto& line : out.logs) {
    spdlog::info("{}", line);
  }
  if (admin_handler_) {
    for (const auto& reply : out.admin) {
      admin_handler_(reply);
    }
  }
  if (history_ != nullptr) {
    std::uint64_t dropped = 0;
    for (auto& record : out.history) {
      if (history_->try_push(record)) {
        continue;
      }
      // 満杯：区分の小さいものから、同じ区分では古いものから捨てる（#41）
      bool pushed = false;
      for (int t = 0; t <= static_cast<int>(record.tier) && !pushed; ++t) {
        const auto tier = static_cast<core::history::Tier>(t);
        pushed = history_->try_push_evicting(record, [tier](const auto& item) {
          return item.tier == tier;
        }) == core::PushResult::kEvicted;
      }
      ++dropped;  // 追い出した1件、または入れられなかった新しい1件
    }
    if (dropped > 0) {
      {
        const std::lock_guard lock(stats_mutex_);
        stats_.history_dropped += dropped;
      }
      (void)inbound_.try_push(core::Inbound{core::HistoryDropped{dropped, "history_queue"}});
    }
  }
  if ((out.reconnect_uart || out.reconnect_mqtt) && reconnect_handler_) {
    reconnect_handler_(out.reconnect_uart, out.reconnect_mqtt);
  }
  bool uart_pushed = false;
  for (auto& tx : out.uart) {
    const bool is_cmd = std::holds_alternative<core::uart::Cmd>(tx.frame);
    core::uart::Cmd cmd;
    if (is_cmd) {
      cmd = std::get<core::uart::Cmd>(tx.frame);
    }
    if (uart_out_.try_push(std::move(tx))) {
      uart_pushed = true;
      continue;
    }
    const std::lock_guard lock(stats_mutex_);
    if (is_cmd) {
      core_.requeue_uart_cmd(cmd);  // 入らない CMD は送信待ちに残す
      ++stats_.cmd_requeued;
    } else {
      ++stats_.heartbeat_skipped;  // HEARTBEAT はその回を飛ばす
    }
  }
  if (uart_pushed && uart_notify_) {
    uart_notify_();
  }
  for (auto& tx : out.mqtt) {
    // 満杯なら古い telemetry を追い出す。telemetry が無いときは新しい方を捨てる（第3章）
    const auto result = mqtt_out_.try_push_evicting(
        std::move(tx), [](const core::MqttTx& item) { return item.kind == core::kKindTelemetry; });
    const std::lock_guard lock(stats_mutex_);
    if (result == core::PushResult::kEvicted) {
      ++stats_.mqtt_evicted;
      ++mqtt_dropped_unreported_;
    } else if (result == core::PushResult::kRejected) {
      ++stats_.mqtt_rejected;
      ++mqtt_dropped_unreported_;
    }
  }
  report_mqtt_dropped();
}

void CoreRunner::report_inbound_evicted() {
  // 次を取り出す前に見る：取り出した直後は満杯が続いていても1件空くので、空きとは言えない
  if (!inbound_evicted_ || inbound_.size() >= inbound_.capacity()) {
    return;
  }
  const auto total = inbound_evicted_();
  if (total == inbound_evicted_reported_) {
    return;
  }
  const auto count = total - inbound_evicted_reported_;
  inbound_evicted_reported_ = total;
  // inbound を通さず core に直接渡す（満杯に戻っても知らせを失わない）
  dispatch(core_.step(core::Inbound{core::HistoryDropped{count, "inbound"}}));
}

void CoreRunner::report_mqtt_dropped() {
  // mqtt-out に入れるのは core だけなので、ここで空きがあれば知らせは追い出さずに入る
  if (mqtt_dropped_unreported_ == 0 || mqtt_out_.size() >= mqtt_out_.capacity()) {
    return;
  }
  // 破棄数を公開する（基本設計 第8章「キュー満杯」、open-questions #54・#65）。
  // inbound が満杯で失われた分は繰り越さない（共通仕様 第6章、v0.2.9 #69）
  (void)inbound_.try_push(
      core::Inbound{core::HistoryDropped{mqtt_dropped_unreported_, "mqtt_out"}});
  mqtt_dropped_unreported_ = 0;
}

}  // namespace gw::app
