// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "function/io/vfs.hpp"
#include <filesystem>

namespace gneiss::io {
// 只接受可信目录。文件打开时有界读取至不可变快照，文件描述符不暴露给调用者。
class native_loop {
public:
  explicit native_loop(runtime& owner);
  ~native_loop();
  native_loop(const native_loop&) = delete;
  native_loop& operator=(const native_loop&) = delete;
  [[nodiscard]] vfs::mount_source directory(std::filesystem::path root, std::size_t max_bytes);
  void close() noexcept;
  [[nodiscard]] bool stopped() const noexcept;

private:
  struct worker;
  struct directory_source;
  std::shared_ptr<worker> loop_;
};
} // namespace gneiss::io
