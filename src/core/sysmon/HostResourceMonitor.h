// 自己監視の判定（基本設計 FR-06、共通仕様 第6章 HOST_RESOURCE_HIGH・NORMAL、v0.2.3）。
//
// 段は none・warning・critical。上がるとき（none→warning、none→critical、warning→critical）に
// HOST_RESOURCE_HIGH を1件（重大度はその段、threshold はその段のしきい値）。critical→warning の
// 下がりでは出さない。解除（warning のしきい値−clear_margin を下回る）で HOST_RESOURCE_NORMAL を1件
// （threshold は warning のしきい値）。detail は {channel, value, threshold}。open-questions #53
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace gw::core::sysmon {

struct Threshold {
  double warning = 0.0;
  double critical = 0.0;
};

struct HostThresholds {
  std::map<std::string, Threshold> by_channel;
  double clear_margin = 5.0;
  // 既定：cpu_temp warning 70・critical 80、mem_used・disk_used warning 85・critical 95、解除は 5 下
  [[nodiscard]] static HostThresholds defaults();
};

enum class Level : std::uint8_t { kNone, kWarning, kCritical };

struct HostEvent {
  std::string code;      // HOST_RESOURCE_HIGH・HOST_RESOURCE_NORMAL
  std::string severity;  // warning・critical・info
  std::string channel;
  double value = 0.0;
  double threshold = 0.0;
};

class HostResourceMonitor {
 public:
  explicit HostResourceMonitor(HostThresholds thresholds = HostThresholds::defaults())
      : thresholds_(std::move(thresholds)) {}

  // good の値を1つ受ける。段が変わって知らせるべきなら HostEvent
  [[nodiscard]] std::optional<HostEvent> observe(const std::string& channel, double value);
  [[nodiscard]] Level level(const std::string& channel) const;
  [[nodiscard]] const HostThresholds& thresholds() const { return thresholds_; }

 private:
  HostThresholds thresholds_;
  std::map<std::string, Level> levels_;
};

}  // namespace gw::core::sysmon
