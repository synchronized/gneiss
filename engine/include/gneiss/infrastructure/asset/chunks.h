// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/async/completion.h>
#include <gneiss/infrastructure/asset/artifact.h>
#include <list>

namespace gneiss::asset {
// 切片与整块共享同一份凭证。视图只在快照有效期内可借用。
class chunk {
  struct backing {
    caors::memory_budget::reservation charge;
    io::bytes bytes;
    std::vector<dependency> dependencies;
  };
  friend class chunk_service;
  friend class manager;
  std::shared_ptr<const backing> owner_;
  std::span<const std::byte> data_;
  explicit chunk(std::shared_ptr<const backing> owner)
      : owner_(std::move(owner)), data_(owner_->bytes.view()) {}

public:
  [[nodiscard]] std::span<const std::byte> view() const noexcept {
    return owner_ ? data_ : std::span<const std::byte>{};
  }
  [[nodiscard]] result<chunk> slice(std::size_t offset, std::size_t length) const {
    if (!owner_ || offset > data_.size() || length > data_.size() - offset)
      return caors::unexpected{error::bounds};
    auto copy = *this;
    copy.data_ = data_.subspan(offset, length);
    return copy;
  }
};
using chunk_task = caors::task<result<chunk>>;
// 项目控制域独占队列。流式块按版本和块号合并读取。
class chunk_service {
  using completion = caors::shared_operation<result<chunk>>;
  struct slot {
    caors::guid id;
    source target;
    std::optional<stream_part> part;
    completion readers;
    bool ready{};
  };
  std::list<slot> slots_;
  caors::scope& tasks_;
  caors::executor_ref game_, data_;
  caors::memory_budget capacity_;
  bool closed_{};
  bool evict_one();
  static chunk_task observe(completion readers);
  chunk_task verify(io::bytes input, caors::guid id, source target, std::optional<stream_part> part,
                    caors::memory_budget::reservation charge);
  caors::task<void> produce(std::list<slot>::iterator item, vfs::open_task opening,
                            caors::memory_budget::reservation charge,
                            caors::completion_source<result<chunk>> done);

public:
  chunk_service(caors::scope& tasks, caors::executor_ref game, caors::executor_ref data,
                std::size_t capacity)
      : tasks_(tasks), game_(game), data_(data), capacity_(capacity) {}
  [[nodiscard]] chunk_task read(caors::guid id, const source& target, vfs::open_task opening,
                                std::optional<stream_part> part = {});
  [[nodiscard]] std::size_t used() const noexcept { return capacity_.used(); }
  void trim();
  void close();
};
}
