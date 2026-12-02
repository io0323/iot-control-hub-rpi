// 運用（Phase 6）：SystemdNotifier（$NOTIFY_SOCKET へのデータグラム）、ウォッチドッグの判定、
// Supervisor（READY の3秒の代替、WATCHDOG は core のループが健全なときだけ、sysmon）、
// HostResourceMonitor（HOST_RESOURCE_HIGH・NORMAL の遷移。open-questions #53）、ProcfsSysInfo（fixture）
#include <gtest/gtest.h>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

#include "adapters/platform/Notifier.h"
#include "adapters/platform/SysInfo.h"
#include "app/Supervisor.h"
#include "core/sysmon/HostResourceMonitor.h"

using namespace std::chrono_literals;
namespace s = gw::core::sysmon;

namespace {

// 受け側のデータグラムソケット（systemd の代わり）
class FakeNotifySocket {
 public:
  FakeNotifySocket() {
    path_ = "/tmp/gw-notify-" + std::to_string(::getpid()) + ".sock";
    ::unlink(path_.c_str());
    fd_ = ::socket(AF_UNIX, SOCK_DGRAM, 0);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path_.c_str(), sizeof(addr.sun_path) - 1);
    EXPECT_EQ(::bind(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)), 0);  // NOLINT
  }
  ~FakeNotifySocket() {
    ::close(fd_);
    ::unlink(path_.c_str());
  }
  FakeNotifySocket(const FakeNotifySocket&) = delete;
  FakeNotifySocket& operator=(const FakeNotifySocket&) = delete;
  FakeNotifySocket(FakeNotifySocket&&) = delete;
  FakeNotifySocket& operator=(FakeNotifySocket&&) = delete;
  [[nodiscard]] const std::string& path() const { return path_; }
  [[nodiscard]] std::string receive() const {
    std::array<char, 256> buf{};
    const auto n = ::recv(fd_, buf.data(), buf.size(), MSG_DONTWAIT);
    return n > 0 ? std::string(buf.data(), static_cast<std::size_t>(n)) : std::string{};
  }

 private:
  std::string path_;
  int fd_ = -1;
};

class RecordingNotifier final : public gw::adapters::INotifier {
 public:
  std::atomic<int> ready_count{0};
  std::atomic<int> watchdog_count{0};
  std::atomic<int> stopping_count{0};
  void ready() override { ++ready_count; }
  void watchdog() override { ++watchdog_count; }
  void stopping() override { ++stopping_count; }
  void status(std::string_view /*text*/) override {}
};

}  // namespace

TEST(SystemdNotifier, SendsDatagramsToNotifySocket) {
  FakeNotifySocket sock;
  gw::adapters::SystemdNotifier n(sock.path(), 10s);
  ASSERT_TRUE(n.enabled());
  n.ready();
  EXPECT_EQ(sock.receive(), "READY=1");
  n.watchdog();
  EXPECT_EQ(sock.receive(), "WATCHDOG=1");
  n.status("running");
  EXPECT_EQ(sock.receive(), "STATUS=running");
  n.stopping();
  EXPECT_EQ(sock.receive(), "STOPPING=1");
  EXPECT_EQ(n.sent(), 4);
  EXPECT_EQ(n.watchdog_interval(), std::chrono::microseconds{10s});
  // $NOTIFY_SOCKET が無ければ何もしない
  gw::adapters::SystemdNotifier off("", std::nullopt);
  EXPECT_FALSE(off.enabled());
  off.ready();
  EXPECT_EQ(off.sent(), 0);
  // 届かない先（相手がいない）は数えない
  gw::adapters::SystemdNotifier gone("/tmp/gw-notify-nobody.sock", std::nullopt);
  gone.ready();
  EXPECT_EQ(gone.sent(), 0);
}

TEST(SystemdNotifier, FromEnvironment) {
  ::setenv("NOTIFY_SOCKET", "/run/systemd/notify", 1);
  ::setenv("WATCHDOG_USEC", "10000000", 1);
  ::setenv("WATCHDOG_PID", std::to_string(::getpid()).c_str(), 1);
  auto n = gw::adapters::SystemdNotifier::from_environment();
  EXPECT_TRUE(n.enabled());
  EXPECT_EQ(n.watchdog_interval(), std::chrono::microseconds{10'000'000});
  ::setenv("WATCHDOG_PID", "1", 1);  // ほかのプロセス宛て
  EXPECT_EQ(gw::adapters::SystemdNotifier::from_environment().watchdog_interval(), std::nullopt);
  ::unsetenv("NOTIFY_SOCKET");
  ::unsetenv("WATCHDOG_USEC");
  ::unsetenv("WATCHDOG_PID");
  EXPECT_FALSE(gw::adapters::SystemdNotifier::from_environment().enabled());
}

TEST(Watchdog, HealthyOnlyWithinHalfTheInterval) {
  const auto t0 = std::chrono::steady_clock::time_point{};
  EXPECT_TRUE(gw::adapters::watchdog_healthy(t0, t0 + 4999ms, 10s));
  EXPECT_FALSE(gw::adapters::watchdog_healthy(t0, t0 + 5000ms, 10s));
}

TEST(Supervisor, WatchdogOnlyWhileCoreLoopIsHealthyAndSysmonSamples) {
  RecordingNotifier notifier;
  gw::adapters::FakeSysInfo sysinfo;
  sysinfo.set(gw::adapters::SysSample{std::nullopt, 12.5, 40.0, 50.0});
  std::atomic<std::int64_t> last_loop{std::chrono::steady_clock::now().time_since_epoch().count()};
  std::atomic<bool> loop_alive{true};
  std::vector<gw::core::SysmonSample> samples;
  std::mutex m;
  gw::app::Supervisor sup(
      notifier, std::chrono::microseconds{400ms}, sysinfo, 300ms,
      [&] {
        if (loop_alive) {
          last_loop = std::chrono::steady_clock::now().time_since_epoch().count();
        }
        return std::chrono::steady_clock::time_point{
            std::chrono::steady_clock::duration{last_loop.load()}};
      },
      [&](gw::core::SysmonSample s) {
        const std::lock_guard lock(m);
        samples.push_back(std::move(s));
        return true;
      });
  sup.start();
  std::this_thread::sleep_for(1200ms);
  EXPECT_GE(notifier.watchdog_count.load(), 2);
  {
    const std::lock_guard lock(m);
    ASSERT_GE(samples.size(), 2U);
    EXPECT_EQ(samples[0].readings[0].first, "cpu_temp");
    EXPECT_FALSE(samples[0].readings[0].second.has_value());  // 取れなかった値は fault
    EXPECT_EQ(samples[0].readings[1].second, 12.5);
  }
  // core のループが止まった：WATCHDOG=1 を送らない（systemd が止めて起動し直す）
  loop_alive = false;
  std::this_thread::sleep_for(500ms);
  const int before = notifier.watchdog_count.load();
  std::this_thread::sleep_for(1000ms);
  EXPECT_EQ(notifier.watchdog_count.load(), before);
  EXPECT_GE(sup.stats().watchdog_skipped, 1U);
  // 接続できなくても3秒で READY=1（1回だけ）
  std::this_thread::sleep_for(600ms);
  EXPECT_EQ(notifier.ready_count.load(), 1);
  sup.mark_ready();
  EXPECT_EQ(notifier.ready_count.load(), 1);
  sup.stop();
}

TEST(Supervisor, ReadyWhenSubscribedBeforeTheFallback) {
  RecordingNotifier notifier;
  gw::adapters::FakeSysInfo sysinfo;
  gw::app::Supervisor sup(
      notifier, std::nullopt, sysinfo, 10s, [] { return std::chrono::steady_clock::now(); },
      [](const gw::core::SysmonSample&) { return false; });
  sup.start();
  sup.mark_ready();
  EXPECT_TRUE(sup.ready_sent());
  EXPECT_EQ(notifier.ready_count.load(), 1);
  sup.stop();
  EXPECT_EQ(notifier.watchdog_count.load(), 0);  // WatchdogSec が無ければ送らない
}

TEST(HostResourceMonitor, HighOnTheWayUpNormalBelowWarningMinusMargin) {
  s::HostResourceMonitor m;
  EXPECT_FALSE(m.observe("cpu_temp", 69.9));
  auto e = m.observe("cpu_temp", 70.0);
  ASSERT_TRUE(e);
  EXPECT_EQ(e->code, "HOST_RESOURCE_HIGH");
  EXPECT_EQ(e->severity, "warning");
  EXPECT_EQ(e->threshold, 70.0);
  e = m.observe("cpu_temp", 80.0);
  ASSERT_TRUE(e);
  EXPECT_EQ(e->severity, "critical");
  EXPECT_EQ(e->threshold, 80.0);
  EXPECT_FALSE(m.observe("cpu_temp", 75.0));  // critical のまま（80−5 まで）
  EXPECT_EQ(m.level("cpu_temp"), s::Level::kCritical);
  EXPECT_FALSE(m.observe("cpu_temp", 74.9));  // warning に下がる（知らせない）
  EXPECT_EQ(m.level("cpu_temp"), s::Level::kWarning);
  EXPECT_FALSE(m.observe("cpu_temp", 65.0));  // 70−5 まで warning のまま
  e = m.observe("cpu_temp", 64.9);
  ASSERT_TRUE(e);
  EXPECT_EQ(e->code, "HOST_RESOURCE_NORMAL");
  EXPECT_EQ(e->severity, "info");
  EXPECT_EQ(e->threshold, 70.0);
  // 一気に critical、そのまま解除まで下がる
  e = m.observe("disk_used", 96.0);
  ASSERT_TRUE(e);
  EXPECT_EQ(e->severity, "critical");
  e = m.observe("disk_used", 10.0);
  ASSERT_TRUE(e);
  EXPECT_EQ(e->code, "HOST_RESOURCE_NORMAL");
  // しきい値の無いチャネル
  EXPECT_FALSE(m.observe("cpu_usage", 100.0));
}

TEST(ProcfsSysInfo, ReadsAFixtureRoot) {
  const auto root =
      std::filesystem::temp_directory_path() / ("gw-procfs-" + std::to_string(::getpid()));
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root / "proc");
  std::filesystem::create_directories(root / "sys/class/thermal/thermal_zone0");
  const auto write = [&](const char* rel, const std::string& text) {
    std::ofstream(root / rel) << text;
  };
  write("sys/class/thermal/thermal_zone0/temp", "48250\n");
  write("proc/meminfo", "MemTotal:  1000 kB\nMemFree: 100 kB\nMemAvailable:  250 kB\n");
  write("proc/stat", "cpu  100 0 100 700 100 0 0 0 0 0\ncpu0 1 2 3 4\n");
  gw::adapters::ProcfsSysInfo info(root, root);
  auto sample = info.sample();
  EXPECT_DOUBLE_EQ(*sample.cpu_temp, 48.25);
  EXPECT_DOUBLE_EQ(*sample.mem_used, 75.0);
  EXPECT_DOUBLE_EQ(*sample.cpu_usage, 20.0);  // 起動からの累計：(1000−800)/1000
  ASSERT_TRUE(sample.disk_used);
  // 前回からの差：user が 200、idle が 0 増えた → 100%
  write("proc/stat", "cpu  300 0 100 700 100 0 0 0 0 0\n");
  EXPECT_DOUBLE_EQ(*info.sample().cpu_usage, 100.0);
  // 温度のファイルが無い環境（コンテナ・CI）では cpu_temp だけ取れない
  std::filesystem::remove(root / "sys/class/thermal/thermal_zone0/temp");
  sample = info.sample();
  EXPECT_FALSE(sample.cpu_temp);
  EXPECT_TRUE(sample.mem_used);
  gw::adapters::ProcfsSysInfo none(root / "nope", root / "nope");
  sample = none.sample();
  EXPECT_FALSE(sample.cpu_temp || sample.cpu_usage || sample.mem_used || sample.disk_used);
  std::filesystem::remove_all(root);
}
