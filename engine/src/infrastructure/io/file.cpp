// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <caors/profiling/profiling.h>
#include <gneiss/infrastructure/io/file.h>
#include <limits>
#include <utility>

namespace gneiss::io {
bool reserve_for_append(caors::byte_buffer& output, std::size_t added, std::size_t limit) noexcept {
  if (output.size() > limit || added > limit - output.size())
    return false;
  auto required = output.size() + added;
  auto capacity = output.capacity();
  if (required <= capacity)
    return true;
  auto target = capacity > limit / 2 ? limit : std::max(required, capacity * 2);
  return output.try_reserve(target) || (target > required && output.try_reserve(required));
}
namespace {
class memory_source final : public source {
public:
  explicit memory_source(bytes data) : data_(std::move(data)) {}
  read_task read_some(std::uint64_t offset, std::size_t count, priority) const override {
    CAORS_PROFILE_SCOPE("io.memory.read");
    auto slice = data_.slice(static_cast<std::size_t>(offset), count);
    if (!slice)
      co_return caors::unexpected{error::range};
    co_return std::move(*slice);
  }

private:
  bytes data_;
};
}
file_handle::file_handle(std::shared_ptr<limits> state, std::shared_ptr<const source> input,
                         std::optional<std::uint64_t> size)
    : state_(std::move(state)), input_(std::move(input)), size_(size) {
  if (valid())
    caps_ = {size.has_value(), input_->random_access(), input_->read_all()};
}
file_handle file_handle::memory(std::shared_ptr<limits> state, bytes data) {
  auto size = data.view().size();
  return {std::move(state), std::make_shared<memory_source>(std::move(data)), size};
}

result<file_handle> file_handle::subrange(std::uint64_t offset, std::uint64_t count) const {
  if (!valid())
    return caors::unexpected{error::invalid};
  if (state_->closed)
    return caors::unexpected{error::closed};
  if (!caps_.random_access)
    return caors::unexpected{error::unsupported};
  const auto bound = size_.value_or(UINT64_MAX - base_);
  if (offset > bound || count > bound - offset)
    return caors::unexpected{error::range};
  auto child = *this;
  child.base_ += offset;
  child.size_ = count;
  child.caps_ = {true, true, true};
  return child;
}

// 入口不是协程，调用时即复制句柄，允许任务启动前销毁原句柄。
read_task file_handle::read_at_async(std::uint64_t offset, std::size_t count, priority hint) const {
  return read(*this, offset, count, false, hint);
}
read_task file_handle::read_all_async(std::size_t limit, priority hint) const {
  return read(*this, 0, limit, true, hint);
}
read_task file_handle::read(file_handle file, std::uint64_t offset, std::size_t count,
                            bool until_eof, priority hint) {
  if (!file.valid())
    co_return caors::unexpected{error::invalid};
  if (file.state_->closed)
    co_return caors::unexpected{error::closed};
  if (!(until_eof ? file.caps_.read_all : file.caps_.random_access))
    co_return caors::unexpected{error::unsupported};
  if (until_eof && file.size_) {
    if (*file.size_ > count)
      co_return caors::unexpected{error::limit};
    count = static_cast<std::size_t>(*file.size_);
    until_eof = false;
  }
  if (until_eof)
    count = std::min(count, file.state_->max_read);
  const auto bound = file.size_.value_or(UINT64_MAX - file.base_);
  if (offset > bound || count > bound - offset)
    co_return caors::unexpected{error::range};
  if (count > file.state_->max_read)
    co_return caors::unexpected{error::limit};
  if (!until_eof && !count)
    co_return bytes{};
  caors::byte_buffer output(file.state_->budget);
  auto token = co_await caors::this_coro::cancellation_token{};
  for (;;) {
    if (token.stop_requested())
      co_return caors::unexpected{error::cancelled};
    if (file.state_->closed)
      co_return caors::unexpected{error::closed};
    auto left = count - output.size();
    // 达到上限后只探测一个字节，区分刚好 EOF 与超限。
    auto request = until_eof ? std::min<std::size_t>(left ? left : 1, 65536) : left;
    auto part = co_await file.input_->read_some(file.base_ + offset + output.size(), request, hint);
    if (!part)
      co_return caors::unexpected{part.error()};
    if (token.stop_requested())
      co_return caors::unexpected{error::cancelled};
    if (file.state_->closed)
      co_return caors::unexpected{error::closed};
    auto data = part->view();
    if (data.size() > request)
      co_return caors::unexpected{error::failed};
    if (data.empty()) {
      if (!until_eof)
        co_return caors::unexpected{error::truncated};
      break;
    }
    if (!left)
      co_return caors::unexpected{error::limit};
    if (!until_eof && data.size() == count)
      co_return std::move(*part);
    if (!reserve_for_append(output, data.size(), count))
      co_return caors::unexpected{error::budget};
    output.append(data);
    if (!until_eof && output.size() == count)
      break;
  }
  auto frozen = std::move(output).freeze();
  if (!frozen)
    co_return caors::unexpected{error::budget};
  co_return std::move(*frozen);
}
} // namespace gneiss::io
