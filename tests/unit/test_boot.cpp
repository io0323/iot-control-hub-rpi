// gw-01 の BOOT（共通仕様 第6章・v0.2.5 #51・#52、詳細設計書 第4章「リセット要因」）
// - decide_reset_reason：印の有無 × OS の起動の同じ／違う、初回、読めない
// - BootRecord：状態ディレクトリの印と OS の boot_id の記録（一時ディレクトリ）
// - Core：最初の接続で state → BOOT の順、再接続では BOOT を出さない
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "adapters/platform/BootRecord.h"
#include "core/Core.h"
#include "core/boot/ResetReason.h"
#include "core/common/Clock.h"
#include "core/common/Ids.h"
#include "core/uart/Profile.h"

namespace b = gw::core::boot;
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

b::ResetEvidence evidence(bool marker, std::optional<std::string> previous,
                          std::optional<std::string> current, bool unreadable = false) {
  return b::ResetEvidence{marker, unreadable, std::move(previous), std::move(current)};
}

void expect_reason(const b::BootReason& r, std::string_view reset, std::string_view platform) {
  EXPECT_EQ(r.reset_reason, reset);
  EXPECT_EQ(r.platform_reason, platform);
}

}  // namespace

TEST(ResetReason, MarkerMeansSoftwareWhetherOrNotTheOsRebooted) {
  expect_reason(b::decide_reset_reason(evidence(true, "os-a", "os-a")), b::kSoftware,
                b::kCleanShutdown);
  expect_reason(b::decide_reset_reason(evidence(true, "os-a", "os-b")), b::kSoftware,
                b::kCleanShutdown);
}

TEST(ResetReason, NoMarkerSameOsBootIsWatchdog) {
  expect_reason(b::decide_reset_reason(evidence(false, "os-a", "os-a")), b::kWatchdog,
                b::kSameOsBoot);
}

TEST(ResetReason, NoMarkerNewOsBootIsPowerOn) {
  expect_reason(b::decide_reset_reason(evidence(false, "os-a", "os-b")), b::kPowerOn,
                b::kNewOsBoot);
}

TEST(ResetReason, FirstBootWithoutAPreviousRecordIsPowerOn) {
  expect_reason(b::decide_reset_reason(evidence(false, std::nullopt, "os-a")), b::kPowerOn,
                b::kFirstBoot);
}

TEST(ResetReason, UnreadableRecordsAreUnknown) {
  expect_reason(b::decide_reset_reason(evidence(false, std::nullopt, "os-a", true)), b::kUnknown,
                b::kRecordUnreadable);
  expect_reason(b::decide_reset_reason(evidence(false, "os-a", std::nullopt)), b::kUnknown,
                b::kOsBootUnreadable);
}

class BootRecordTest : public ::testing::Test {
 protected:
  void SetUp() override {
    dir_ = fs::temp_directory_path() /
           ("gw-boot-" + std::to_string(::testing::UnitTest::GetInstance()->random_seed()) + "-" +
            ::testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(dir_);
    fs::create_directories(dir_ / "state");
    os_boot("11111111-aaaa");
  }
  void TearDown() override { fs::remove_all(dir_); }

  void os_boot(const std::string& id) { std::ofstream(dir_ / "os_boot_id") << id << "\n"; }
  b::BootReason next_start() {
    gw::adapters::BootRecord record(dir_ / "state", dir_ / "os_boot_id");
    auto reason = b::decide_reset_reason(record.consume());
    EXPECT_TRUE(record.errors().empty()) << record.errors().front();
    return reason;
  }
  void clean_stop() {
    gw::adapters::BootRecord record(dir_ / "state", dir_ / "os_boot_id");
    EXPECT_TRUE(record.mark_clean_shutdown());
  }

  fs::path dir_;
};

TEST_F(BootRecordTest, FirstStartThenCrashThenCleanStopThenPowerLoss) {
  expect_reason(next_start(), b::kPowerOn, b::kFirstBoot);
  // 印なしで起動し直す（クラッシュ・ウォッチドッグ）
  expect_reason(next_start(), b::kWatchdog, b::kSameOsBoot);
  // 正常に止めてから起動する（systemctl restart）。印は読んだら消える
  clean_stop();
  EXPECT_TRUE(fs::exists(dir_ / "state" / "clean-shutdown"));
  expect_reason(next_start(), b::kSoftware, b::kCleanShutdown);
  EXPECT_FALSE(fs::exists(dir_ / "state" / "clean-shutdown"));
  expect_reason(next_start(), b::kWatchdog, b::kSameOsBoot);
  // OS が起動し直した（電源断）
  os_boot("22222222-bbbb");
  expect_reason(next_start(), b::kPowerOn, b::kNewOsBoot);
  // 正常に止めてから OS を起動し直した（意図した再起動）
  clean_stop();
  os_boot("33333333-cccc");
  expect_reason(next_start(), b::kSoftware, b::kCleanShutdown);
  EXPECT_FALSE(fs::exists(dir_ / "state" / "os-boot-id.tmp"));
}

TEST_F(BootRecordTest, UnreadableRecordIsUnknownAndUnreadableOsBootIdIsNotRecorded) {
  // 前回の記録が読めない（空のファイル）
  std::ofstream(dir_ / "state" / "os-boot-id") << "";
  expect_reason(next_start(), b::kUnknown, b::kRecordUnreadable);
  // 読めない記録は今回の起動で書き直されるので、次はふつうに判定できる
  expect_reason(next_start(), b::kWatchdog, b::kSameOsBoot);
  // いまの OS の boot_id が読めない（/proc が無い環境など）：記録は前のまま残る
  fs::remove(dir_ / "os_boot_id");
  expect_reason(next_start(), b::kUnknown, b::kOsBootUnreadable);
  os_boot("11111111-aaaa");
  expect_reason(next_start(), b::kWatchdog, b::kSameOsBoot);
}

TEST_F(BootRecordTest, MarkerFailsWhenTheDirectoryIsMissing) {
  gw::adapters::BootRecord record(dir_ / "missing", dir_ / "os_boot_id");
  EXPECT_FALSE(record.mark_clean_shutdown());
  EXPECT_FALSE(record.errors().empty());
}

TEST(CoreBoot, FirstConnectPublishesStateThenBootOnce) {
  gw::core::VirtualClock clock{*gw::core::parse_ts("2026-12-08T06:00:00.000Z")};
  gw::core::SequentialIdGenerator ids{clock};
  namespace u = gw::core::uart;
  gw::core::Core core{gw::core::CoreConfig{"home",
                                           "gw-01",
                                           u::load_profile(GW_PROFILES_DIR, "gw-01"),
                                           u::load_profile(GW_PROFILES_DIR, "mcu-c-01"),
                                           "0.9.3",
                                           "0badcafe",
                                           {},
                                           {},
                                           {},
                                           b::BootReason{"watchdog", "same_os_boot"}},
                      clock, ids};
  const auto first = core.step(gw::core::MqttConnected{});
  ASSERT_EQ(first.mqtt.size(), 2U);
  EXPECT_EQ(first.mqtt[0].topic, "iot/v1/home/gw-01/state");
  EXPECT_EQ(first.mqtt[1].topic, "iot/v1/home/gw-01/event");
  const auto boot = json::parse(first.mqtt[1].payload);
  EXPECT_EQ(boot["device_id"], "gw-01");
  EXPECT_EQ(boot["boot_id"], "0badcafe");
  EXPECT_EQ(boot["seq"], 0);  // event の seq は state と別に数える
  EXPECT_EQ(boot["payload"]["code"], "BOOT");
  EXPECT_EQ(boot["payload"]["severity"], "info");
  EXPECT_EQ(boot["payload"]["detail"],
            (json{{"reset_reason", "watchdog"}, {"platform_reason", "same_os_boot"}}));
  // 再接続では state だけ
  const auto again = core.step(gw::core::MqttConnected{});
  ASSERT_EQ(again.mqtt.size(), 1U);
  EXPECT_EQ(again.mqtt[0].topic, "iot/v1/home/gw-01/state");
}
