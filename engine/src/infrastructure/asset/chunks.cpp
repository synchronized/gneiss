// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <gneiss/infrastructure/asset/chunks.h>

namespace gneiss::asset {
namespace {
chunk_task reject(error reason) { co_return caors::unexpected{reason}; }
}
bool chunk_service::evict_one() {
  auto old = std::find_if(slots_.begin(), slots_.end(), [](auto& item) { return item.ready; });
  if (old == slots_.end())
    return false;
  slots_.erase(old);
  return true;
}
void chunk_service::trim() {
  slots_.remove_if([](auto& item) { return item.ready; });
}
void chunk_service::close() {
  closed_ = true;
  trim();
}
chunk_task chunk_service::observe(completion readers) {
  auto value = co_await readers.observe();
  if (!value)
    co_return caors::unexpected{error::cancelled};
  co_return **value;
}
chunk_task chunk_service::read(caors::guid id, const source& target, vfs::open_task opening,
                               std::optional<stream_part> part) {
  if (closed_)
    return reject(error::closed);
  if (!target.expected)
    return reject(error::unsupported);
  for (auto it = slots_.begin(); it != slots_.end(); ++it) {
    const auto& other = it->target;
    // 相同逻辑内容也必须验证各自的容器身份，不能用旧文件掩盖损坏的新版。
    if (it->part.has_value() == part.has_value() && (!part || it->part->id == part->id) &&
        other.expected == target.expected && it->id == id && other.type == target.type &&
        other.profile == target.profile && other.format == target.format &&
        other.limit == target.limit && other.revision == target.revision) {
      slots_.splice(slots_.end(), slots_, it);
      return observe(it->readers);
    }
  }
  if (!target.limit || target.limit > capacity_.limit())
    return reject(error::budget);
  constexpr std::size_t max_slots = 256;
  if (slots_.size() >= max_slots && !evict_one())
    return reject(error::busy);
  auto charge = capacity_.try_reserve(target.limit);
  while (!charge && evict_one())
    charge = capacity_.try_reserve(target.limit);
  if (!charge)
    return reject(error::budget);
  auto pair = caors::make_completion<result<chunk>>(tasks_);
  if (!pair)
    return reject(error::busy);
  auto it = slots_.insert(slots_.end(), slot{id, target, part, std::move(pair->second)});
  auto job = tasks_.spawn(
      produce(it, std::move(opening), std::move(charge), std::move(pair->first)), game_);
  if (!job) {
    slots_.erase(it);
    return reject(error::busy);
  }
  return observe(it->readers);
}

chunk_task chunk_service::verify(io::bytes input, caors::guid id, source target,
                                 std::optional<stream_part> part,
                                 caors::memory_budget::reservation charge) {
  auto checked =
      part ? decode_part(input, *part, &capacity_) : read_loose(input, id, target, &capacity_);
  if (checked && checked->payload.view().empty())
    co_return caors::unexpected{error::unsupported};
  if (!checked)
    co_return caors::unexpected{checked.error()};
  // 解压后的缓冲已独立持有预算，退还读取前的预留。
  if (checked->decoded) {
    charge = {};
    co_return chunk{std::make_shared<const chunk::backing>(
        std::move(charge), std::move(checked->payload), std::move(checked->dependencies))};
  }
  // 缓存持有独立副本，避免小块长期固定 IO 工作缓冲或整个包。
  co_return chunk{std::make_shared<const chunk::backing>(std::move(charge),
                                                         io::bytes::copy(checked->payload.view()),
                                                         std::move(checked->dependencies))};
}
caors::task<void> chunk_service::produce(std::list<slot>::iterator item, vfs::open_task opening,
                                         caors::memory_budget::reservation charge,
                                         caors::completion_source<result<chunk>> done) {
  auto finish = [&](result<chunk> value) {
    if (closed_)
      value = caors::unexpected{error::closed};
    if (value)
      item->ready = true;
    else
      slots_.erase(item);
    (void)done.try_set_value(std::move(value));
  };
#if CAORS_HAS_EXCEPTIONS
  try {
#endif
    auto file = co_await std::move(opening);
    if (!file)
      co_return finish(caors::unexpected{error::read});
    auto limit = item->target.limit;
    if (file->size() && *file->size() != limit)
      co_return finish(caors::unexpected{error::bounds});
    auto bytes = co_await file->read_all_async(limit);
    if (!bytes)
      co_return finish(caors::unexpected{error::read});
    auto job = tasks_.spawn(
        verify(std::move(*bytes), item->id, item->target, item->part, std::move(charge)), data_);
    if (!job)
      co_return finish(caors::unexpected{error::busy});
    auto value = co_await std::move(*job).observe();
    if (!value)
      co_return finish(caors::unexpected{error::cancelled});
    finish(std::move(*value));
#if CAORS_HAS_EXCEPTIONS
  } catch (const caors::operation_cancelled&) {
    finish(caors::unexpected{error::cancelled});
  } catch (...) {
    finish(caors::unexpected{error::read});
  }
#endif
}
}
