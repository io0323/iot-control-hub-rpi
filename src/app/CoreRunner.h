// core のスレッド（詳細設計書 第4章の CoreRunner）。
//   while: msg = inbound.pop_until(core.next_deadline())（最大1秒で切り上げる）
//          out = step(msg) / on_timer(now)、dispatch(out)（各キューに try_push）
// inbound が閉じられて空になったら、core.shutdown()（gw-01 の offline の state）を送り、
// mqtt-out と uart-out を閉じて終わる。
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>

#include "core/Core.h"
#include "core/common/BoundedQueue.h"
#include "core/common/Clock.h"

namespace gw::app {

struct CoreRunnerStats {
  std::uint64_t heartbeat_skipped = 0;  // uart-out が満杯で飛ばした HEARTBEAT
  std::uint64_t cmd_requeued = 0;       // uart-out が満杯で送信待ちに戻した CMD
  std::uint64_t mqtt_evicted = 0;       // mqtt-out から追い出した telemetry
  std::uint64_t mqtt_rejected = 0;      // 満杯の mqtt-out に入らなかった新しい電文
  std::uint64_t history_dropped = 0;  // history キューがあふれて捨てた行（#41 の順）

  // mqtt-out で捨てた電文：追い出しと入らなかった分を同じに数える（v0.2.9 #69、open-questions #65）。
  // DATA_DROPPED（source=mqtt_out）の count の合計と、品質の件数 queue_dropped に入る
  [[nodiscard]] std::uint64_t mqtt_dropped() const { return mqtt_evicted + mqtt_rejected; }
};

class CoreRunner {
 public:
  CoreRunner(core::Core& core, const core::IClock& clock,
             core::BoundedQueue<core::Inbound>& inbound, core::BoundedQueue<core::UartTx>& uart_out,
             core::BoundedQueue<core::MqttTx>& mqtt_out, std::function<void()> uart_notify);

  void run();
  [[nodiscard]] CoreRunnerStats stats() const;
  // core のループが最後に1周した時刻（ウォッチドッグ：詳細設計書 第4章）
  [[nodiscard]] std::chrono::steady_clock::time_point last_loop() const {
    return std::chrono::steady_clock::time_point{
        std::chrono::steady_clock::duration{last_loop_.load()}};
  }
  // 統計のログ（core のスレッドで kStatsInterval ごとと終了時に呼ぶ。他のスレッドの統計も読める）
  // ルールの reconnect（uart・mqtt）。CoreRunner のスレッドから呼ぶ
  void on_reconnect(std::function<void(bool uart, bool mqtt)> handler) {
    reconnect_handler_ = std::move(handler);
  }
  // history キュー（Phase 5）。満杯なら open-questions #41 の順に捨て、DATA_DROPPED で知らせる。
  // 終了時に閉じる（history スレッドが書き切って終わる）
  void set_history(core::BoundedQueue<core::history::HistoryRecord>* queue) { history_ = queue; }
  // inbound から追い出した UART の telemetry の累計（UartIo の evicted_telemetry）。
  // DATA_DROPPED（source=inbound）で知らせる（open-questions #65）
  void set_inbound_evicted(std::function<std::uint64_t()> count) {
    inbound_evicted_ = std::move(count);
  }
  // gwctl への応答（admin スレッドに渡す）
  void on_admin_reply(std::function<void(const core::AdminReply&)> handler) {
    admin_handler_ = std::move(handler);
  }
  void on_stats(std::function<void(const core::Core&, bool final)> handler) {
    stats_handler_ = std::move(handler);
  }
  static constexpr std::chrono::seconds kStatsInterval{60};  // open-questions #15（io の決定）

 private:
  void dispatch(core::Outputs out);
  // mqtt-out で捨てた件数を知らせる。満杯の間は待ち、空きができてから1件にまとめる
  // （知らせの event がまた telemetry を追い出し、知らせが知らせを生むのを防ぐ）
  void report_mqtt_dropped();
  // inbound から追い出した件数も同じに、空きができてから1件にまとめて知らせる
  void report_inbound_evicted();

  core::Core& core_;
  const core::IClock& clock_;
  core::BoundedQueue<core::Inbound>& inbound_;
  core::BoundedQueue<core::UartTx>& uart_out_;
  core::BoundedQueue<core::MqttTx>& mqtt_out_;
  std::function<void()> uart_notify_;
  std::function<void(const core::Core&, bool)> stats_handler_;
  std::function<void(bool, bool)> reconnect_handler_;
  std::function<void(const core::AdminReply&)> admin_handler_;
  core::BoundedQueue<core::history::HistoryRecord>* history_ = nullptr;
  std::uint64_t mqtt_dropped_unreported_ = 0;  // 前回知らせてから mqtt-out で捨てた件数
  std::function<std::uint64_t()> inbound_evicted_;
  std::uint64_t inbound_evicted_reported_ = 0;  // 知らせた分までの累計
  std::atomic<std::chrono::steady_clock::rep> last_loop_{
      std::chrono::steady_clock::now().time_since_epoch().count()};
  mutable std::mutex stats_mutex_;
  CoreRunnerStats stats_;
};

}  // namespace gw::app
