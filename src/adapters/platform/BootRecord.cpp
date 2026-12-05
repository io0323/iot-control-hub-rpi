#include "adapters/platform/BootRecord.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <fstream>
#include <optional>
#include <sstream>
#include <utility>

namespace gw::adapters {

namespace {

constexpr const char* kMarker = "clean-shutdown";
constexpr const char* kOsBootId = "os-boot-id";

std::string error_text(const std::string& what, const std::filesystem::path& path) {
  return what + " " + path.string() + ": " + std::strerror(errno);  // NOLINT(concurrency-mt-unsafe)
}

enum class Read { kOk, kMissing, kUnreadable };

// 1行目を読み、前後の空白を落とす。空なら読めないものとする
Read read_line(const std::filesystem::path& path, std::string& out) {
  struct stat st {};
  if (::stat(path.c_str(), &st) != 0) {
    return errno == ENOENT ? Read::kMissing : Read::kUnreadable;
  }
  std::ifstream in(path);
  if (!in || !S_ISREG(st.st_mode)) {
    return Read::kUnreadable;
  }
  std::getline(in, out);
  const auto first = out.find_first_not_of(" \t\r\n");
  const auto last = out.find_last_not_of(" \t\r\n");
  out = first == std::string::npos ? std::string{} : out.substr(first, last - first + 1);
  return out.empty() ? Read::kUnreadable : Read::kOk;
}

}  // namespace

BootRecord::BootRecord(std::filesystem::path dir, std::filesystem::path os_boot_id_path)
    : dir_(std::move(dir)), os_boot_id_path_(std::move(os_boot_id_path)) {
}

core::boot::ResetEvidence BootRecord::consume() {
  core::boot::ResetEvidence evidence;
  const auto marker = dir_ / kMarker;
  struct stat st {};
  if (::stat(marker.c_str(), &st) == 0) {
    evidence.marker_present = true;
  } else if (errno != ENOENT) {
    evidence.record_unreadable = true;
    errors_.push_back(error_text("stat", marker));
  }

  std::string previous;
  switch (read_line(dir_ / kOsBootId, previous)) {
    case Read::kOk:
      evidence.previous_os_boot = previous;
      break;
    case Read::kMissing:
      break;
    case Read::kUnreadable:
      evidence.record_unreadable = true;
      break;
  }
  std::string current;
  if (read_line(os_boot_id_path_, current) == Read::kOk) {
    evidence.current_os_boot = current;
  }

  // 印は読んだら消す（次に異常で止まったとき、前の印で software と誤らない）
  if (evidence.marker_present) {
    if (::unlink(marker.c_str()) != 0) {
      errors_.push_back(error_text("unlink", marker));
    }
    sync_dir();
  }
  if (evidence.current_os_boot) {
    (void)write_durably(dir_ / kOsBootId, *evidence.current_os_boot + "\n");
  }
  return evidence;
}

bool BootRecord::mark_clean_shutdown() {
  return write_durably(dir_ / kMarker, "clean\n");
}

bool BootRecord::write_durably(const std::filesystem::path& path, const std::string& content) {
  // 一時ファイルに書いて fsync し、rename で置き換える（途中で止まっても半端なファイルを残さない）
  const auto tmp = std::filesystem::path{path.string() + ".tmp"};
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);  // NOLINT
  if (fd < 0) {
    errors_.push_back(error_text("open", tmp));
    return false;
  }
  const bool written =
      ::write(fd, content.data(), content.size()) == static_cast<ssize_t>(content.size()) &&
      ::fsync(fd) == 0;
  if (!written) {
    errors_.push_back(error_text("write", tmp));
  }
  (void)::close(fd);
  if (!written || std::rename(tmp.c_str(), path.c_str()) != 0) {
    if (written) {
      errors_.push_back(error_text("rename", path));
    }
    (void)::unlink(tmp.c_str());
    return false;
  }
  sync_dir();
  return true;
}

void BootRecord::sync_dir() {
  const int fd = ::open(dir_.c_str(), O_RDONLY | O_CLOEXEC);  // NOLINT
  if (fd < 0) {
    errors_.push_back(error_text("open", dir_));
    return;
  }
  if (::fsync(fd) != 0) {
    errors_.push_back(error_text("fsync", dir_));
  }
  (void)::close(fd);
}

}  // namespace gw::adapters
