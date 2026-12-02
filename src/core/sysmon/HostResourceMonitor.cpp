#include "core/sysmon/HostResourceMonitor.h"

namespace gw::core::sysmon {

namespace {

constexpr double kTempWarning = 70.0;
constexpr double kTempCritical = 80.0;
constexpr double kUsedWarning = 85.0;
constexpr double kUsedCritical = 95.0;

}  // namespace

HostThresholds HostThresholds::defaults() {
  HostThresholds t;
  t.by_channel["cpu_temp"] = Threshold{kTempWarning, kTempCritical};
  t.by_channel["mem_used"] = Threshold{kUsedWarning, kUsedCritical};
  t.by_channel["disk_used"] = Threshold{kUsedWarning, kUsedCritical};
  return t;
}

Level HostResourceMonitor::level(const std::string& channel) const {
  const auto it = levels_.find(channel);
  return it == levels_.end() ? Level::kNone : it->second;
}

std::optional<HostEvent> HostResourceMonitor::observe(const std::string& channel, double value) {
  const auto t = thresholds_.by_channel.find(channel);
  if (t == thresholds_.by_channel.end()) {
    return std::nullopt;  // しきい値を置かないチャネル（cpu_usage）
  }
  const auto& th = t->second;
  const Level before = level(channel);
  // 下がるときはしきい値から clear_margin 下まで今の段に留まる（ヒステリシス）
  const bool below_critical = value < th.critical - thresholds_.clear_margin;
  const bool below_warning = value < th.warning - thresholds_.clear_margin;
  Level after = Level::kNone;
  if (value >= th.critical) {
    after = Level::kCritical;
  } else if (value < th.warning && (before == Level::kNone || below_warning)) {
    after = Level::kNone;
  } else {  // warning 以上、または解除の手前（今の段に留まる）
    after = (before == Level::kCritical && !below_critical) ? Level::kCritical : Level::kWarning;
  }
  levels_[channel] = after;
  if (after == before) {
    return std::nullopt;
  }
  if (after == Level::kNone) {
    return HostEvent{"HOST_RESOURCE_NORMAL", "info", channel, value, th.warning};
  }
  if (static_cast<int>(after) > static_cast<int>(before)) {
    const bool critical = after == Level::kCritical;
    return HostEvent{"HOST_RESOURCE_HIGH", critical ? "critical" : "warning", channel, value,
                     critical ? th.critical : th.warning};
  }
  return std::nullopt;  // critical → warning
}

}  // namespace gw::core::sysmon
