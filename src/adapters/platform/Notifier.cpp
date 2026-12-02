#include "adapters/platform/Notifier.h"

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <utility>

#include <spdlog/spdlog.h>

namespace gw::adapters {

SystemdNotifier::SystemdNotifier(std::string socket,
                                 std::optional<std::chrono::microseconds> watchdog)
    : socket_(std::move(socket)), watchdog_(watchdog) {
}

SystemdNotifier SystemdNotifier::from_environment() {
  // NOLINTBEGIN(concurrency-mt-unsafe)：スレッドを作る前に main で1回だけ読む
  const char* socket = std::getenv("NOTIFY_SOCKET");
  const char* usec = std::getenv("WATCHDOG_USEC");
  const char* pid = std::getenv("WATCHDOG_PID");
  // NOLINTEND(concurrency-mt-unsafe)
  std::optional<std::chrono::microseconds> watchdog;
  if (usec != nullptr) {
    const long long value = std::strtoll(usec, nullptr, 10);
    const bool mine = pid == nullptr || std::strtoll(pid, nullptr, 10) == ::getpid();
    if (value > 0 && mine) {
      watchdog = std::chrono::microseconds{value};
    }
  }
  return SystemdNotifier{socket != nullptr ? socket : "", watchdog};
}

void SystemdNotifier::status(std::string_view text) {
  std::string message = "STATUS=";
  message += text;
  send(message);
}

void SystemdNotifier::send(std::string_view message) {
  if (socket_.empty()) {
    return;
  }
  sockaddr_un addr{};
  if (socket_.size() >= sizeof(addr.sun_path)) {
    return;
  }
  addr.sun_family = AF_UNIX;
  std::memcpy(addr.sun_path, socket_.data(), socket_.size());
  auto len = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + socket_.size());
  if (socket_.front() == '@') {
    addr.sun_path[0] = '\0';  // 抽象名前空間（Linux）
  } else {
    ++len;  // 終わりの NUL を含める
  }
  const int fd = ::socket(AF_UNIX, SOCK_DGRAM, 0);
  if (fd < 0) {
    return;
  }
  const auto n = ::sendto(fd, message.data(), message.size(), 0,
                          reinterpret_cast<const sockaddr*>(&addr), len);  // NOLINT
  (void)::close(fd);
  if (n == static_cast<ssize_t>(message.size())) {
    ++sent_;
  } else {
    spdlog::debug("event=notify_failed message={}", message);
  }
}

}  // namespace gw::adapters
