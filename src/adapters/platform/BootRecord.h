// gw-01 の BOOT の reset_reason の証拠を、状態ディレクトリのファイルで残す（詳細設計書 第4章「リセット要因」）。
//
// - clean-shutdown：正常に止まるとき（SIGTERM・SIGINT）に書く印。起動時に読んでから消す
// - os-boot-id：起動時に記録する OS の boot_id（/proc/sys/kernel/random/boot_id）。次の起動で比べる
//
// どちらも書いたら fsync し、ディレクトリも fsync する（電源断で印が消えたり、半端に残ったりしないように）。
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "core/boot/ResetReason.h"

namespace gw::adapters {

inline constexpr const char* kLinuxOsBootIdPath = "/proc/sys/kernel/random/boot_id";

class BootRecord {
 public:
  explicit BootRecord(std::filesystem::path dir,
                      std::filesystem::path os_boot_id_path = kLinuxOsBootIdPath);

  // 前回の印と記録を読み、印を消し、いまの OS の boot_id を記録する。起動時に1回だけ呼ぶ
  [[nodiscard]] core::boot::ResetEvidence consume();
  // 正常停止の印を書く。書けなければ false（errors() に理由）
  bool mark_clean_shutdown();

  // consume・mark_clean_shutdown で起きた誤り（判定には影響しない書き込みの失敗など）
  [[nodiscard]] const std::vector<std::string>& errors() const { return errors_; }

 private:
  bool write_durably(const std::filesystem::path& path, const std::string& content);
  void sync_dir();

  std::filesystem::path dir_;
  std::filesystem::path os_boot_id_path_;
  std::vector<std::string> errors_;
};

}  // namespace gw::adapters
