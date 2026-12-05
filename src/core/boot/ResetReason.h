// gw-01 自身の BOOT の reset_reason の判定（共通仕様 第6章 BOOT、v0.2.5 #51・#52。詳細設計書 第4章「リセット要因」）。
// 証拠（正常停止の印・OS の起動の識別）は adapters の BootRecord が集める。ここは OS に触れず、割り当てだけを持つ。
//
//   印あり                         → software（systemctl restart・更新・意図した OS 再起動）
//   前回の記録が読めない           → unknown
//   前回の記録がない（初回）       → power_on
//   いまの OS の起動が分からない   → unknown
//   印なし・OS の起動が同じ        → watchdog（クラッシュ・systemd のウォッチドッグによる再起動）
//   印なし・OS の起動が違う        → power_on（電源断）
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace gw::core::boot {

inline constexpr std::string_view kEventBoot = "BOOT";  // 共通仕様 第6章

// detail.reset_reason（共通仕様 common.schema.json の reset_reason）
inline constexpr std::string_view kSoftware = "software";
inline constexpr std::string_view kWatchdog = "watchdog";
inline constexpr std::string_view kPowerOn = "power_on";
inline constexpr std::string_view kUnknown = "unknown";

// detail.platform_reason（判定の根拠。v0.2.5 #52：空でない文字列、値は列挙しない）
inline constexpr std::string_view kCleanShutdown = "clean_shutdown_marker";
inline constexpr std::string_view kSameOsBoot = "same_os_boot";
inline constexpr std::string_view kNewOsBoot = "new_os_boot";
inline constexpr std::string_view kFirstBoot = "no_previous_record";
inline constexpr std::string_view kRecordUnreadable = "record_unreadable";
inline constexpr std::string_view kOsBootUnreadable = "os_boot_id_unreadable";

struct ResetEvidence {
  bool marker_present = false;     // 前回の正常停止の印がある
  bool record_unreadable = false;  // 印・前回の OS の起動の記録が読めない
  std::optional<std::string>
      previous_os_boot;  // 前回の起動時に記録した OS の boot_id（ない：初回）
  std::optional<std::string> current_os_boot;  // いまの OS の boot_id（ない：読めない）
};

struct BootReason {
  std::string reset_reason;
  std::string platform_reason;
};

[[nodiscard]] BootReason decide_reset_reason(const ResetEvidence& evidence);

}  // namespace gw::core::boot
