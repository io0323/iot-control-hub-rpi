// systemd への通知（詳細設計書 第7章 INotifier、第4章「起動の手順」「ウォッチドッグ」）。
// libsystemd を使わず、$NOTIFY_SOCKET（AF_UNIX のデータグラム。先頭が @ なら抽象名前空間）へ
// "READY=1" などを送る。変数が無ければ何もしない（macOS・開発時）。
#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

namespace gw::adapters {

class INotifier {
 public:
  INotifier() = default;
  INotifier(const INotifier&) = delete;
  INotifier& operator=(const INotifier&) = delete;
  INotifier(INotifier&&) = delete;
  INotifier& operator=(INotifier&&) = delete;
  virtual ~INotifier() = default;

  virtual void ready() = 0;                        // READY=1
  virtual void watchdog() = 0;                     // WATCHDOG=1
  virtual void stopping() = 0;                     // STOPPING=1
  virtual void status(std::string_view text) = 0;  // STATUS=...
};

class SystemdNotifier final : public INotifier {
 public:
  // socket：$NOTIFY_SOCKET の値（空なら何もしない）。watchdog_usec：$WATCHDOG_USEC の値
  SystemdNotifier(std::string socket, std::optional<std::chrono::microseconds> watchdog);
  // 環境変数から作る。WATCHDOG_PID があって自分の pid でなければウォッチドッグは使わない
  [[nodiscard]] static SystemdNotifier from_environment();

  void ready() override { send("READY=1"); }
  void watchdog() override { send("WATCHDOG=1"); }
  void stopping() override { send("STOPPING=1"); }
  void status(std::string_view text) override;

  [[nodiscard]] bool enabled() const { return !socket_.empty(); }
  // WatchdogSec（WATCHDOG_USEC）。無ければ nullopt
  [[nodiscard]] std::optional<std::chrono::microseconds> watchdog_interval() const {
    return watchdog_;
  }
  // 送れた回数（テスト用）
  [[nodiscard]] int sent() const { return sent_; }

 private:
  void send(std::string_view message);

  std::string socket_;
  std::optional<std::chrono::microseconds> watchdog_;
  int sent_ = 0;
};

// ウォッチドッグの判定（第4章）：core のループが WatchdogSec の半分以内に1周していれば健全
[[nodiscard]] inline bool watchdog_healthy(std::chrono::steady_clock::time_point last_loop,
                                           std::chrono::steady_clock::time_point now,
                                           std::chrono::microseconds watchdog) {
  return now - last_loop < watchdog / 2;
}

}  // namespace gw::adapters
