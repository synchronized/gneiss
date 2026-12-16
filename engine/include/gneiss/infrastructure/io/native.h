// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/config.h>
#if GNEISS_HAS_NATIVE_IO
#include <functional>
#include <gneiss/infrastructure/io/file.h>
#include <string>
namespace gneiss::io {
class native_loop {
public:
  explicit native_loop(runtime& owner);
  ~native_loop();
  native_loop(const native_loop&) = delete;
  native_loop& operator=(const native_loop&) = delete;
  using opener = std::function<caors::task<result<file_handle>>(std::string, std::size_t)>;
  [[nodiscard]] opener open_file() const;
  void close() noexcept;
  [[nodiscard]] bool close_failed() const noexcept;
  [[nodiscard]] bool stopped() const noexcept;

private:
  struct worker;
  std::shared_ptr<worker> loop_;
};
} // namespace gneiss::io
#endif
