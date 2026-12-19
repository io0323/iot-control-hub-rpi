// CoreRunner の mqtt-out・inbound で捨てた電文の数え方（v0.2.9 #69、open-questions #65・#66）：
// 追い出した telemetry と、入らなかった新しい電文を、DATA_DROPPED（source=mqtt_out）の count と
// 品質の件数 queue_dropped に同じように入れる
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "adapters/mqtt/MqttIngest.h"
#include "adapters/mqtt/SchemaValidator.h"
#include "app/CoreRunner.h"
#include "app/QueueStats.h"
#include "app/UartIo.h"
#include "core/Core.h"
#include "core/common/Clock.h"
#include "core/common/Ids.h"
#include "core/uart/FrameCodec.h"
#include "core/uart/Profile.h"
#include "pty_pair.h"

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
  // その source の DATA_DROPPED だけの count
  static std::optional<int> drop_count(const MqttTx& tx, const std::string& source) {
    const auto m = Json::parse(tx.payload);
    if (!m.contains("payload") || m["payload"].value("code", "") != "DATA_DROPPED" ||
        m["payload"]["detail"]["source"] != source) {
      return std::nullopt;
    }
    return m["payload"]["detail"]["count"].get<int>();
  }
  // 空になるまで取り出し、source の count を集める
  std::vector<int> drain_counts(const std::string& source = "mqtt_out") {
    std::vector<int> counts;
    while (const auto tx = mqtt_out.pop_until(std::chrono::steady_clock::now() + 1500ms)) {
      if (const auto count = drop_count(*tx, source)) {
        counts.push_back(*count);
      }
    }
    return counts;
  }
  std::uint64_t quality_count() {
    return gw::app::queue_dropped(0, gw::app::UartIoStats{}, runner.stats(),
                                  gw::app::MqttTxStats{});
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

// inbound が満杯の間は知らせず、空いたら増分を1件にまとめる
TEST_F(CoreRunnerTest, InboundEvictionsAreReportedOnceAfterTheQueueHasRoom) {
  gw::core::BoundedQueue<gw::core::Inbound> in{4};
  gw::core::BoundedQueue<MqttTx> out{64};
  gw::app::CoreRunner r{core, clock, in, uart_out, out, [] {}};
  // 管理要求の応答は core のスレッドで返る：そこで次を足し、ループの先頭では必ず満杯にしておく
  const auto refill = [&in] {
    return in.try_push(gw::core::Inbound{gw::core::AdminRequest{1, "rules", Json::object()}});
  };
  std::atomic<std::uint64_t> evicted{0};
  std::atomic<bool> refilled{true};
  r.set_inbound_lost([&] { return evicted.load(); });
  r.on_admin_reply([&](const gw::core::AdminReply&) {
    if (evicted < 20) {
      ++evicted;  // 満杯の間に追い出しが続く
      refilled = refilled && refill();
    }
  });
  while (refill()) {
  }
  std::thread t([&r] { r.run(); });
  EXPECT_TRUE(until([&] { return evicted == 20 && in.size() == 0; }));
  EXPECT_TRUE(until([&] { return out.size() > 0; }));
  std::this_thread::sleep_for(50ms);
  evicted = 23;  // 次の知らせは増分だけ（inbound が空でも1秒以内に知らせる）
  EXPECT_TRUE(until([&] { return out.size() > 1; }));
  in.close();
  t.join();
  EXPECT_TRUE(refilled);
  std::vector<int> counts;
  while (const auto tx = out.try_pop()) {
    if (const auto count = drop_count(*tx, "inbound")) {
      counts.push_back(*count);
    }
  }
  EXPECT_EQ(counts, (std::vector<int>{20, 3}));
}

// UartIo と CoreRunner をつなぎ、pty から送った telemetry の追い出しを数える
TEST_F(CoreRunnerTest, EvictedUartTelemetryReachesDataDroppedQueueDroppedAndGwctl) {
  PtyPair pty;
  gw::core::BoundedQueue<gw::core::Inbound> in{4};
  gw::core::BoundedQueue<MqttTx> out{64};
  gw::app::UartIo io(pty.path(), 115200, in, uart_out, clock);
  gw::app::CoreRunner r{core, clock, in, uart_out, out, [] {}};
  r.set_inbound_lost([&] { return gw::app::inbound_lost(0, io.stats()); });
  io.start();
  ASSERT_TRUE(until([&] { return in.size() == 1; }));  // UartLinkUp（追い出されない）
  constexpr int kFrames = 10;
  for (int n = 0; n < kFrames; ++n) {
    pty.write(u::encode_frame(u::Telemetry{static_cast<std::uint16_t>(n), 1000, 2500, 0, 1, 0}));
  }
  ASSERT_TRUE(until([&] { return io.stats().frames_in == kFrames; }));
  ASSERT_TRUE(until([&] { return io.stats().evicted_telemetry == 7; }));  // 3件だけ残る
  std::thread t([&r] { r.run(); });
  EXPECT_TRUE(until([&] { return out.size() > 0; }));
  io.stop();
  in.close();
  t.join();
  const auto uart = io.stats();
  EXPECT_EQ(uart.evicted_telemetry, 7U);
  int total = 0;
  int notices = 0;
  while (const auto tx = out.try_pop()) {
    if (const auto count = drop_count(*tx, "inbound")) {
      total += *count;
      ++notices;
    }
  }
  EXPECT_EQ(total, 7);  // count の合計＝追い出した件数
  EXPECT_EQ(notices, 1);
  EXPECT_EQ(gw::app::queue_dropped(0, uart, r.stats(), gw::app::MqttTxStats{}), 7U);
  EXPECT_EQ(gw::app::queue_stats(0, uart, r.stats())["inbound_evicted"], 7);
}

// 満杯の inbound に、MQTT の受信側が入れられなかった電文（200ms 待って捨てる）と、
// UART の telemetry の追い出しの両方があるとき、count はその合計になる（#66）
TEST_F(CoreRunnerTest, MqttMessagesThatDoNotFitAreCountedWithUartEvictions) {
  PtyPair pty;
  gw::core::BoundedQueue<gw::core::Inbound> in{4};
  gw::core::BoundedQueue<MqttTx> out{64};
  gw::adapters::SchemaValidator validator(std::string{GW_IOTSPEC_DIR} + "/schemas");
  gw::adapters::MqttIngest ingest(
      validator, {"gw-01", "mcu-c-01"}, clock, [&in](gw::core::Inbound msg) {
        return in.push_for(std::move(msg), gw::adapters::MqttIngest::kInboundWait);
      });
  gw::app::UartIo io(pty.path(), 115200, in, uart_out, clock);
  gw::app::CoreRunner r{core, clock, in, uart_out, out, [] {}};
  r.set_inbound_lost(
      [&] { return gw::app::inbound_lost(ingest.stats().inbound_dropped, io.stats()); });
  io.start();
  ASSERT_TRUE(until([&] { return in.size() == 1; }));  // UartLinkUp（追い出されない）
  for (int n = 0; n < 5; ++n) {                        // 3件が残り、2件を追い出す
    pty.write(u::encode_frame(u::Telemetry{static_cast<std::uint16_t>(n), 1000, 2500, 0, 1, 0}));
  }
  ASSERT_TRUE(until([&] { return io.stats().evicted_telemetry == 2; }));
  std::ifstream file(std::string{GW_IOTSPEC_DIR} + "/samples/valid/state__online.json");
  const std::string state{std::istreambuf_iterator<char>(file), {}};
  for (int n = 0; n < 3; ++n) {
    ingest.handle(gw::adapters::MqttMessage{"iot/v1/home/mcu-cpp-01/state", state, false});
  }
  ASSERT_EQ(ingest.stats().inbound_dropped, 3U);
  std::thread t([&r] { r.run(); });
  const auto reported = [&] { return out.size() > 0 && in.size() == 0; };
  EXPECT_TRUE(until(reported));
  io.stop();
  in.close();
  t.join();
  std::vector<int> counts;
  while (const auto tx = out.try_pop()) {
    if (const auto count = drop_count(*tx, "inbound")) {
      counts.push_back(*count);
    }
  }
  EXPECT_EQ(counts, std::vector<int>{5});  // 1件にまとめる
  const auto dropped = ingest.stats().inbound_dropped;
  EXPECT_EQ(gw::app::queue_dropped(dropped, io.stats(), r.stats(), gw::app::MqttTxStats{}), 5U);
  const auto queues = gw::app::queue_stats(dropped, io.stats(), r.stats());  // gwctl は内訳のまま
  EXPECT_EQ(queues["inbound_dropped"], 3);
  EXPECT_EQ(queues["inbound_evicted"], 2);
}

TEST(QueueStats, SumsQueuesAndHeldButNotRateLimit) {
  gw::app::UartIoStats uart;
  uart.evicted_telemetry = 4;
  uart.dropped_while_closed = 1000;  // 閉じている間の送信（キューの満杯ではない）
  gw::app::CoreRunnerStats runner;
  runner.mqtt_evicted = 2;
  runner.mqtt_rejected = 3;
  runner.history_dropped = 5;
  gw::app::MqttTxStats tx;
  tx.dropped_telemetry_disconnected = 10;
  tx.dropped_telemetry_before_connect = 20;
  tx.dropped_held = 30;
  tx.dropped_telemetry_rate = 1000;  // 送信制限で捨てた分は含めない
  EXPECT_EQ(gw::app::inbound_lost(100, uart), 104U);
  EXPECT_EQ(gw::app::queue_dropped(100, uart, runner, tx), 169U);
  EXPECT_EQ(gw::app::queue_stats(100, uart, runner), (Json{{"inbound_dropped", 100},
                                                           {"inbound_evicted", 4},
                                                           {"mqtt_out_dropped", 5},
                                                           {"history_dropped", 5},
                                                           {"heartbeat_skipped", 0}}));
}
