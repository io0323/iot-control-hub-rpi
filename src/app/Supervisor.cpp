#include "app/Supervisor.h"

#include <algorithm>
#include <utility>

#include <spdlog/spdlog.h>

namespace gw::app {

namespace {
constexpr std::chrono::milliseconds kTick{200};
}  // namespace

Supervisor::Supervisor(adapters::INotifier& notifier,
                       std::optional<std::chrono::microseconds> watchdog,
                       adapters::ISysInfoSource& sysinfo, std::chrono::milliseconds sysmon_period,
                       std::function<std::chrono::steady_clock::time_point()> last_loop,
                       std::function<bool(core::SysmonSample)> push)
    : notifier_(notifier),
      watchdog_(watchdog),
      sysinfo_(sysinfo),
      sysmon_period_(sysmon_period),
      last_loop_(std::move(last_loop)),
      push_(std::move(push)) {
}

Supervisor::~Supervisor() {
  stop();
}

void Supervisor::start() {
  thread_ = std::thread([this] { run(); });
}

void Supervisor::stop() {
  {
    const std::lock_guard lock(mutex_);
    stopping_ = true;
    cv_.notify_all();
  }
  if (thread_.joinable()) {
    thread_.join();
  }
}

void Supervisor::mark_ready() {
  if (!ready_sent_.exchange(true)) {
    notifier_.ready();
    spdlog::info("event=ready");
  }
}

SupervisorStats Supervisor::stats() const {
  const std::lock_guard lock(mutex_);
  return stats_;
}

core::SysmonSample Supervisor::to_sample(const adapters::SysSample& s) {
  return core::SysmonSample{{{"cpu_temp", s.cpu_temp},
                             {"cpu_usage", s.cpu_usage},
                             {"mem_used", s.mem_used},
                             {"disk_used", s.disk_used}}};
}

void Supervisor::run() {
  using Clock = std::chrono::steady_clock;
  const auto started = Clock::now();
  auto next_sysmon = started + sysmon_period_;
  auto next_watchdog = started;
  for (;;) {
    {
      std::unique_lock lock(mutex_);
      if (cv_.wait_for(lock, kTick, [&] { return stopping_; })) {
        return;
      }
    }
    const auto now = Clock::now();
    if (now - started >= kReadyFallback) {
      mark_ready();  // 接続できなくても3秒で READY（第4章）
    }
    if (const auto* wd = watchdog_ ? &*watchdog_ : nullptr; wd != nullptr && now >= next_watchdog) {
      next_watchdog = now + std::chrono::duration_cast<Clock::duration>(*wd / 2);
      const bool healthy = adapters::watchdog_healthy(last_loop_(), now, *wd);
      if (healthy) {
        notifier_.watchdog();
      }
      const std::lock_guard lock(mutex_);
      ++(healthy ? stats_.watchdog_sent : stats_.watchdog_skipped);
    }
    if (now >= next_sysmon) {
      next_sysmon = now + sysmon_period_;
      const bool pushed = push_ && push_(to_sample(sysinfo_.sample()));
      const std::lock_guard lock(mutex_);
      ++(pushed ? stats_.sysmon_samples : stats_.sysmon_dropped);
    }
  }
}

}  // namespace gw::app
