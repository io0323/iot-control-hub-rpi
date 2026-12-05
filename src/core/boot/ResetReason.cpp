#include "core/boot/ResetReason.h"

namespace gw::core::boot {

namespace {
BootReason reason(std::string_view reset, std::string_view platform) {
  return BootReason{std::string{reset}, std::string{platform}};
}
}  // namespace

BootReason decide_reset_reason(const ResetEvidence& evidence) {
  if (evidence.marker_present) {
    return reason(kSoftware, kCleanShutdown);
  }
  if (evidence.record_unreadable) {
    return reason(kUnknown, kRecordUnreadable);
  }
  if (!evidence.previous_os_boot) {
    return reason(kPowerOn, kFirstBoot);
  }
  if (!evidence.current_os_boot) {
    return reason(kUnknown, kOsBootUnreadable);
  }
  if (*evidence.previous_os_boot == *evidence.current_os_boot) {
    return reason(kWatchdog, kSameOsBoot);
  }
  return reason(kPowerOn, kNewOsBoot);
}

}  // namespace gw::core::boot
