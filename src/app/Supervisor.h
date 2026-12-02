// 運用のスレッド（詳細設計書 第4章「起動の手順」「ウォッチドッグ」、第7章、FR-06）。1本のスレッドで：
//
// - READY=1：MQTT の接続と購読が終わったら（mark_ready）。接続できなくても起動から3秒で送る
//   （UART だけでも動けるようにする）
// - WATCHDOG=1：core のループが WatchdogSec の半分以内に1周していたときだけ、WatchdogSec の半分ごとに送る
// - sysmon：period ごとに ISysInfoSource から値を取り、inbound に SysmonSample として入れる
//   （入らなければその回は飛ばす。core は待たせない）
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

#include "adapters/platform/Notifier.h"
#include "adapters/platform/SysInfo.h"
#include "core/Core.h"

namespace gw::app {

struct SupervisorStats {
  std::uint64_t watchdog_sent = 0;
  std::uint64_t watchdog_skipped = 0;  // core のループが遅れていて送らなかった回
  std::uint64_t sysmon_samples = 0;
  std::uint64_t sysmon_dropped = 0;  // inbound に入らなかった回
};

class Supervisor {
 public:
  static constexpr std::chrono::seconds kReadyFallback{3};

  Supervisor(adapters::INotifier& notifier, std::optional<std::chrono::microseconds> watchdog,
             adapters::ISysInfoSource& sysinfo, std::chrono::milliseconds sysmon_period,
             std::function<std::chrono::steady_clock::time_point()> last_loop,
             std::function<bool(core::SysmonSample)> push);
  ~Supervisor();
  Supervisor(const Supervisor&) = delete;
  Supervisor& operator=(const Supervisor&) = delete;
  Supervisor(Supervisor&&) = delete;
  Supervisor& operator=(Supervisor&&) = delete;

  void start();
  void stop();
  // MQTT の接続と購読が終わった（1回だけ READY=1）
  void mark_ready();
  [[nodiscard]] bool ready_sent() const { return ready_sent_; }
  [[nodiscard]] SupervisorStats stats() const;

  // 自己監視の値を SysmonSample にする（チャネル名は gw-01 のプロファイル）
  [[nodiscard]] static core::SysmonSample to_sample(const adapters::SysSample& s);

 private:
  void run();

  adapters::INotifier& notifier_;
  std::optional<std::chrono::microseconds> watchdog_;
  adapters::ISysInfoSource& sysinfo_;
  std::chrono::milliseconds sysmon_period_;
  std::function<std::chrono::steady_clock::time_point()> last_loop_;
  std::function<bool(core::SysmonSample)> push_;
  std::atomic<bool> ready_sent_{false};
  std::thread thread_;
  mutable std::mutex mutex_;
  std::condition_variable cv_;
  bool stopping_ = false;
  SupervisorStats stats_;
};

}  // namespace gw::app
