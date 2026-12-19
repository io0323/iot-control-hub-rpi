// CoreRunner の mqtt-out の追い出しと数え方（v0.2.9 #69、open-questions #65）：
// 追い出した telemetry と、入らなかった新しい電文を、DATA_DROPPED（source=mqtt_out）の count と
// 品質の件数 queue_dropped に同じように入れる
#include <gtest/gtest.h>

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "app/CoreRunner.h"
#include "core/Core.h"
#include "core/common/Clock.h"
#include "core/common/Ids.h"
#include "core/uart/Profile.h"

namespace u = gw::core::uart;
using gw::core::Json;
using gw::core::MqttTx;
using namespace std::chrono_literals;

namespace {

MqttTx item(const std::string& kind, int n) {
  return MqttTx{"iot/v1/home/mcu-c-01/" + kind, Json{{"n", n}}.dump(), 1, false, "mcu-c-01", kind};
}

class CoreRunnerTest : public ::testing::Test {
 protected:
  static constexpr std::size_t kCapacity = 4;

  void start() {
    thread_ = std::thread([this] { runner.run(); });
  }
  void TearDown() override {
    inbound.close();
    if (thread_.joinable()) {
      thread_.join();
    }
  }
  static bool until(const std::function<bool()>& done) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!done()) {
      if (std::chrono::steady_clock::now() >= deadline) {
        return false;
      }
      std::this_thread::sleep_for(1ms);
    }
    return true;
  }
  // gw-01 の event を1件出させる（履歴の破棄の知らせを使う）
  bool emit_event() {
    return inbound.try_push(gw::core::Inbound{gw::core::HistoryDropped{1, "history"}});
  }
  std::optional<MqttTx> pop() { return mqtt_out.pop_until(std::chrono::steady_clock::now() + 3s); }
  // mqtt_out の DATA_DROPPED だけの count
  static std::optional<int> mqtt_out_count(const MqttTx& tx) {
    const auto m = Json::parse(tx.payload);
    if (!m.contains("payload") || m["payload"].value("code", "") != "DATA_DROPPED" ||
        m["payload"]["detail"]["source"] != "mqtt_out") {
      return std::nullopt;
    }
    return m["payload"]["detail"]["count"].get<int>();
  }
  // 空になるまで取り出し、mqtt_out の count を集める
  std::vector<int> drain_counts() {
    std::vector<int> counts;
    while (const auto tx = mqtt_out.pop_until(std::chrono::steady_clock::now() + 1500ms)) {
      if (const auto count = mqtt_out_count(*tx)) {
        counts.push_back(*count);
      }
    }
    return counts;
  }
  std::uint64_t quality_count() {
    return gw::app::queue_dropped(0, runner.stats(), gw::app::MqttTxStats{});
  }

  gw::core::SystemClock clock;
  gw::core::SequentialIdGenerator ids{clock};
  gw::core::Core core{gw::core::CoreConfig{"home",
                                           "gw-01",
                                           u::load_profile(GW_PROFILES_DIR, "gw-01"),
                                           u::load_profile(GW_PROFILES_DIR, "mcu-c-01"),
                                           "0.1.0",
                                           "0badcafe",
                                           {},
                                           {},
                                           {},
                                           std::nullopt},
                      clock, ids};
  gw::core::BoundedQueue<gw::core::Inbound> inbound{64};
  gw::core::BoundedQueue<gw::core::UartTx> uart_out{64};
  gw::core::BoundedQueue<MqttTx> mqtt_out{kCapacity};
  gw::app::CoreRunner runner{core, clock, inbound, uart_out, mqtt_out, [] {}};

 private:
  std::thread thread_;
};

}  // namespace

TEST_F(CoreRunnerTest, EvictedTelemetryIsCountedInDataDroppedAndQueueDropped) {
  ASSERT_TRUE(mqtt_out.try_push(item("event", 0)));
  for (int n = 1; n < 4; ++n) {
    ASSERT_TRUE(mqtt_out.try_push(item("telemetry", n)));
  }
  ASSERT_TRUE(emit_event());
  ASSERT_TRUE(emit_event());
  start();
  ASSERT_TRUE(until([&] { return runner.stats().mqtt_evicted == 2; }));
  // 満杯の間は知らせない：知らせ自身が残りの telemetry を追い出して増え続けない
  std::this_thread::sleep_for(50ms);
  EXPECT_EQ(runner.stats().mqtt_evicted, 2U);
  EXPECT_EQ(runner.stats().mqtt_rejected, 0U);
  EXPECT_EQ(quality_count(), 2U);

  // 古い telemetry（1・2）だけを追い出し、event は残す
  const auto first = pop();
  ASSERT_TRUE(first);
  EXPECT_EQ(first->kind, "event");
  EXPECT_EQ(Json::parse(first->payload)["n"], 0);
  const auto second = pop();
  ASSERT_TRUE(second);
  EXPECT_EQ(second->kind, "telemetry");
  EXPECT_EQ(Json::parse(second->payload)["n"], 3);

  // 空いたら、追い出した件数を1件にまとめて知らせる
  EXPECT_EQ(drain_counts(), std::vector<int>{2});
  EXPECT_EQ(quality_count(), 2U);
}

TEST_F(CoreRunnerTest, RejectedAndEvictedAreCountedTheSameWay) {
  ASSERT_TRUE(mqtt_out.try_push(item("telemetry", 0)));
  for (int n = 1; n < 4; ++n) {
    ASSERT_TRUE(mqtt_out.try_push(item("event", n)));
  }
  for (int i = 0; i < 3; ++i) {
    ASSERT_TRUE(emit_event());  // 1件目は telemetry を追い出し、2・3件目は入らない
  }
  start();
  ASSERT_TRUE(until([&] { return runner.stats().mqtt_rejected == 2; }));
  EXPECT_EQ(runner.stats().mqtt_evicted, 1U);
  EXPECT_EQ(quality_count(), 3U);
  for (int n = 1; n < 4; ++n) {  // event は追い出されない
    const auto tx = pop();
    ASSERT_TRUE(tx);
    EXPECT_EQ(Json::parse(tx->payload)["n"], n);
  }
  EXPECT_EQ(drain_counts(), std::vector<int>{3});

  // 次の知らせは、前回からの増分だけ（累計ではない）
  for (int n = 0; n < 4; ++n) {
    ASSERT_TRUE(mqtt_out.try_push(item("telemetry", n)));
  }
  ASSERT_TRUE(emit_event());
  ASSERT_TRUE(until([&] { return runner.stats().mqtt_evicted == 2; }));
  EXPECT_EQ(drain_counts(), std::vector<int>{1});
  EXPECT_EQ(quality_count(), 4U);
}

TEST(QueueDropped, SumsInboundMqttOutAndHeldButNotRateLimit) {
  gw::app::CoreRunnerStats runner;
  runner.mqtt_evicted = 2;
  runner.mqtt_rejected = 3;
  gw::app::MqttTxStats tx;
  tx.dropped_telemetry_disconnected = 10;
  tx.dropped_telemetry_before_connect = 20;
  tx.dropped_held = 30;
  tx.dropped_telemetry_rate = 1000;  // 送信制限で捨てた分は含めない
  EXPECT_EQ(gw::app::queue_dropped(100, runner, tx), 165U);
}
