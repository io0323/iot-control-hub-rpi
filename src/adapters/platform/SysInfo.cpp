#include "adapters/platform/SysInfo.h"

#include <sys/statvfs.h>

#include <fstream>
#include <sstream>
#include <string>
#include <utility>

namespace gw::adapters {

namespace {

constexpr double kMilliDegrees = 1000.0;
constexpr double kPercent = 100.0;

std::optional<std::string> read_file(const std::filesystem::path& path) {
  const std::ifstream in(path);
  if (!in) {
    return std::nullopt;
  }
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}

}  // namespace

ProcfsSysInfo::ProcfsSysInfo(std::filesystem::path root, std::filesystem::path disk_path)
    : root_(std::move(root)), disk_path_(std::move(disk_path)) {
}

SysSample ProcfsSysInfo::sample() {
  return SysSample{cpu_temp(), cpu_usage(), mem_used(), disk_used()};
}

std::optional<double> ProcfsSysInfo::cpu_temp() const {
  const auto text = read_file(root_ / "sys/class/thermal/thermal_zone0/temp");
  if (!text) {
    return std::nullopt;
  }
  try {
    return std::stod(*text) / kMilliDegrees;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

std::optional<double> ProcfsSysInfo::cpu_usage() {
  const auto text = read_file(root_ / "proc/stat");
  if (!text) {
    return std::nullopt;
  }
  // "cpu  user nice system idle iowait irq softirq steal ..."
  std::istringstream in(*text);
  std::string label;
  in >> label;
  if (label != "cpu") {
    return std::nullopt;
  }
  std::uint64_t total = 0;
  std::uint64_t idle = 0;
  std::uint64_t v = 0;
  for (int i = 0; i < 8 && (in >> v); ++i) {
    total += v;
    if (i == 3 || i == 4) {
      idle += v;  // idle と iowait
    }
  }
  if (total == 0) {
    return std::nullopt;
  }
  std::uint64_t d_total = total;
  std::uint64_t d_idle = idle;
  if (prev_total_ && prev_idle_ && total > *prev_total_) {
    d_total = total - *prev_total_;
    d_idle = idle - *prev_idle_;
  }
  prev_total_ = total;
  prev_idle_ = idle;
  return kPercent * static_cast<double>(d_total - d_idle) / static_cast<double>(d_total);
}

std::optional<double> ProcfsSysInfo::mem_used() const {
  const auto text = read_file(root_ / "proc/meminfo");
  if (!text) {
    return std::nullopt;
  }
  std::istringstream in(*text);
  std::string key;
  std::optional<double> total;
  std::optional<double> available;
  double value = 0;
  std::string unit;
  while (in >> key >> value) {
    std::getline(in, unit);
    if (key == "MemTotal:") {
      total = value;
    } else if (key == "MemAvailable:") {
      available = value;
    }
  }
  if (!total || !available || *total <= 0) {
    return std::nullopt;
  }
  return kPercent * (1.0 - *available / *total);
}

std::optional<double> ProcfsSysInfo::disk_used() const {
  struct statvfs st {};
  if (::statvfs(disk_path_.c_str(), &st) != 0 || st.f_blocks == 0) {
    return std::nullopt;
  }
  return kPercent * (1.0 - static_cast<double>(st.f_bavail) / static_cast<double>(st.f_blocks));
}

}  // namespace gw::adapters
