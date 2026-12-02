// 自己監視の値の取得（詳細設計書 第7章 ISysInfoSource、FR-06）。
// Raspberry Pi 固有の処理はここ（温度のファイル）だけ（NFR-10）。
//
// - ProcfsSysInfo(root)：{root}/sys/class/thermal/thermal_zone0/temp（ミリ度）、{root}/proc/stat
//   （前回からの差で CPU 使用率）、{root}/proc/meminfo（MemTotal・MemAvailable）、statvfs(disk_path)。
//   読めない値は nullopt（gw-01 の telemetry では quality fault）。温度のファイルが無い環境
//   （コンテナ・CI）では cpu_temp だけ fault になる
// - FakeSysInfo：テストと macOS 用。値を手で入れる
#pragma once

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>

namespace gw::adapters {

struct SysSample {
  std::optional<double> cpu_temp;   // degC
  std::optional<double> cpu_usage;  // pct
  std::optional<double> mem_used;   // pct
  std::optional<double> disk_used;  // pct
};

class ISysInfoSource {
 public:
  ISysInfoSource() = default;
  ISysInfoSource(const ISysInfoSource&) = delete;
  ISysInfoSource& operator=(const ISysInfoSource&) = delete;
  ISysInfoSource(ISysInfoSource&&) = delete;
  ISysInfoSource& operator=(ISysInfoSource&&) = delete;
  virtual ~ISysInfoSource() = default;
  [[nodiscard]] virtual SysSample sample() = 0;
};

class ProcfsSysInfo final : public ISysInfoSource {
 public:
  ProcfsSysInfo(std::filesystem::path root, std::filesystem::path disk_path);
  [[nodiscard]] SysSample sample() override;

 private:
  [[nodiscard]] std::optional<double> cpu_temp() const;
  [[nodiscard]] std::optional<double> cpu_usage();
  [[nodiscard]] std::optional<double> mem_used() const;
  [[nodiscard]] std::optional<double> disk_used() const;

  std::filesystem::path root_;
  std::filesystem::path disk_path_;
  std::optional<std::uint64_t> prev_total_;
  std::optional<std::uint64_t> prev_idle_;
};

class FakeSysInfo final : public ISysInfoSource {
 public:
  void set(SysSample s) {
    const std::lock_guard lock(mutex_);
    sample_ = s;
  }
  [[nodiscard]] SysSample sample() override {
    const std::lock_guard lock(mutex_);
    return sample_;
  }

 private:
  std::mutex mutex_;
  SysSample sample_;
};

}  // namespace gw::adapters
