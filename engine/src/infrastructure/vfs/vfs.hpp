// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "infrastructure/io/file.hpp"
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace gneiss {
class vfs_path {
public:
  static io::result<vfs_path> parse(std::string_view text);
  [[nodiscard]] std::string_view string() const { return text_; }
  [[nodiscard]] std::string_view scheme() const { return string().substr(0, string().find("://")); }
  [[nodiscard]] std::string_view path() const { return string().substr(string().find("://") + 3); }

private:
  explicit vfs_path(std::string text) : text_(std::move(text)) {}
  std::string text_;
};
namespace vfs {
using io::error;
using io::file_handle;
using io::result;
using open_task = caors::task<result<file_handle>>;
struct provider {
  virtual ~provider() = default;
  virtual open_task open(std::string relative) const = 0;
};
using mount_source = std::shared_ptr<const provider>;
struct file_index final : provider {
  using entries = std::map<std::string, file_handle>;
  explicit file_index(entries files) : files_(std::move(files)) {}
  open_task open(std::string relative) const override {
    auto it = files_.find(relative);
    if (it == files_.end())
      co_return caors::unexpected{error::not_found};
    co_return it->second;
  }

private:
  const entries files_;
};

struct memory_entry {
  std::string path;
  io::bytes data;
};
struct package_entry {
  std::string path;
  std::uint64_t offset, length;
};
result<mount_source> memory(io::runtime& runtime, std::vector<memory_entry> entries);
// 只接收已解析的未压缩条目，校验完整索引后一次发布。
result<mount_source> package(const file_handle& parent, const std::vector<package_entry>& entries);
result<std::string> relative_path(std::string_view path);

// 索引可以是独立文件或父文件的子区间，读取及验证成功后才交给挂载表。
caors::task<result<mount_source>> package_async(file_handle parent, file_handle index);
struct mount_id {
  std::uint64_t value{};
  bool operator==(const mount_id&) const = default;
};
class mounts {
public:
  mounts() = default;
  ~mounts() { close(); }
  [[nodiscard]] result<mount_id> mount(std::string_view prefix, int priority, mount_source source);
  [[nodiscard]] result<void> unmount(std::string_view prefix, int priority);
  [[nodiscard]] open_task open(std::string_view path) const;
  [[nodiscard]] result<void> unmount(mount_id id);
  [[nodiscard]] std::uint64_t revision() const;
  void close();

private:
  struct entry {
    std::string prefix;
    int priority;
    mount_source source;
    mount_id id;
  };
  struct table {
    std::uint64_t revision{};
    std::vector<entry> entries;
  };
  result<void> remove(mount_id id, std::string_view prefix, int priority);
  static open_task resolve(std::shared_ptr<const table> snapshot,
                           std::shared_ptr<std::atomic_bool> closed, result<vfs_path> path);
  mutable std::mutex mutex_;
  std::shared_ptr<const table> current_ = std::make_shared<table>();
  std::shared_ptr<std::atomic_bool> closed_ = std::make_shared<std::atomic_bool>(false);
};
} // namespace vfs
} // namespace gneiss
