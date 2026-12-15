// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <atomic>
#include <caors/async/runtime.h>
#include <caors/core/byte_buffer.h>
#include <cstdint>
#include <optional>

namespace gneiss::io {
enum class error {
  invalid,
  not_found,
  closed,
  cancelled,
  range,
  truncated,
  limit,
  budget,
  failed,
  unsupported,
  version,
  busy
};
template <class T> using result = caors::result<T, error>;
using bytes = caors::shared_byte_buffer;
using read_task = caors::task<result<bytes>>;

[[nodiscard]] bool reserve_for_append(caors::byte_buffer& output, std::size_t added,
                                      std::size_t limit) noexcept;

// 文件只保留轻量的接纳状态和预算，不持有宿主或执行器。
struct limits {
  limits(std::size_t capacity, std::size_t maximum) : budget(capacity), max_read(maximum) {}
  caors::memory_budget budget;
  const std::size_t max_read;
  std::atomic_bool closed{};
};
class runtime {
public:
  explicit runtime(std::size_t capacity = 64u << 20, std::size_t max_read = 64u << 20)
      : state_(std::make_shared<limits>(capacity, max_read)) {}
  runtime(const runtime&) = delete;
  runtime& operator=(const runtime&) = delete;
  ~runtime() { close(); }
  void close() noexcept { state_->closed = true; }
  [[nodiscard]] auto state() const noexcept { return state_; }

private:
  std::shared_ptr<limits> state_;
};

// 仅提示排队顺序，不影响接纳、在途操作和完成顺序。
enum class priority { background, normal, urgent };
struct file_capabilities {
  bool known_size{}, random_access{}, read_all{};
};
// 返回至多 count 字节，空区间表示 EOF。后端必须自行保活在途写入。
struct source {
  virtual bool random_access() const noexcept { return true; }
  virtual bool read_all() const noexcept { return true; }
  virtual ~source() = default;
  virtual read_task read_some(std::uint64_t offset, std::size_t count, priority) const = 0;
};

class file_handle {
public:
  file_handle() = default;
  file_handle(std::shared_ptr<limits> state, std::shared_ptr<const source> input,
              std::optional<std::uint64_t> size);
  static file_handle memory(std::shared_ptr<limits> state, bytes data);
  [[nodiscard]] bool valid() const { return state_ && input_; }
  void reset() noexcept { *this = {}; }
  [[nodiscard]] file_capabilities capabilities() const noexcept {
    return valid() ? caps_ : file_capabilities{};
  }
  [[nodiscard]] auto size() const { return valid() ? size_ : std::nullopt; }
  [[nodiscard]] result<file_handle> subrange(std::uint64_t offset, std::uint64_t count) const;
  [[nodiscard]] read_task read_at_async(std::uint64_t offset, std::size_t count,
                                        priority hint = priority::normal) const;
  [[nodiscard]] read_task read_all_async(std::size_t limit, priority hint = priority::normal) const;

private:
  static read_task read(file_handle file, std::uint64_t offset, std::size_t count, bool until_eof,
                        priority hint);
  std::shared_ptr<limits> state_;
  std::shared_ptr<const source> input_;
  std::optional<std::uint64_t> size_;
  std::uint64_t base_{};
  file_capabilities caps_;
};
} // namespace gneiss::io
