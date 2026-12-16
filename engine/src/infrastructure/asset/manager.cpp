// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "infrastructure/asset/manager.hpp"
#include "infrastructure/reflection/generation.hpp"
#include <unordered_set>
#include <utility>

namespace gneiss::asset {
namespace {
using detail::entry;
using detail::pinned;
// 只沿实际所有权边遍历。候选是新版本，唯一可能新增的入边来自目标条目。
bool reaches(const detail::version& candidate, const entry& target) {
  std::vector<const detail::version*> stack{&candidate};
  std::unordered_set<const detail::version*> visited;
  while (!stack.empty()) {
    auto* v = stack.back();
    stack.pop_back();
    if (!visited.insert(v).second)
      continue;
    for (auto& dep : v->retained.live) {
      if (dep->owner.get() == &target)
        return true;
      if (dep->owner->current)
        stack.push_back(dep->owner->current.get());
    }
    for (auto& dep : v->retained.fixed)
      stack.push_back(dep.get());
  }
  return false;
}

vfs::open_task packed_file(io::file_handle file) { co_return std::move(file); }
chunk_task reject_chunk(error reason) { co_return caors::unexpected{reason}; }
caors::task<loader_ops::payload> decode(std::shared_ptr<const reflection_generation> generation,
                                        loader_ops ops, io::bytes bytes, std::optional<chunk> block,
                                        encoding format) {
  co_return ops.build()(*generation, block ? block->view() : bytes.view(), format);
}

// 移出旧版本后在锁外销毁。失去发布资格的结果仍可交给原目标的等待者。
void publish(std::uint64_t& publication, entry& item, std::uint64_t attempt, std::uint64_t revision,
             const result<pinned>& outcome, std::optional<io::error> cause = {}) {
  if (item.attempt != attempt || item.state == phase::removed || item.state == phase::closed)
    return;
  item.pending.reset();
  item.active.reset();
  pinned previous;
  std::lock_guard lock(item.mutex);
  if (outcome) {
    item.publication = ++publication;
    previous = std::exchange(item.current, *outcome);
    item.state = phase::idle;
    item.last_error.reset();
  } else {
    item.state = phase::failed;
    item.last_error = failure{outcome.error(), revision, attempt, cause};
  }
}
}
void detail::entry::retire(phase reason) {
  pending.reset();
  active.reset();
  pinned previous;
  std::lock_guard lock(mutex);
  previous = std::move(current);
  publication = 0;
  state = reason;
  last_error.reset();
}
manager::manager(std::shared_ptr<const reflection_generation> generation, vfs::mounts& files,
                 caors::scope& tasks, caors::executor_ref game, caors::executor_ref data,
                 std::size_t capacity, std::size_t chunk_capacity)
    : generation_(std::move(generation)), files_(files), tasks_(tasks), game_(game), data_(data),
      budget_(capacity), chunks_(tasks, game, data, chunk_capacity), closed_(!generation_) {}

result<void> manager::set_source(caors::guid id, source location) {
  if (closed_)
    return caors::unexpected{error::closed};
  auto path = vfs_path::parse(location.path);
  if (!id || !path || path->path().empty() || !location.revision || !location.limit)
    return caors::unexpected{error::invalid};
  auto loader = generation_->loaders.find(location.type);
  if ((location.format != encoding::json && location.format != encoding::messagepack) || !loader ||
      loader->ops.layout())
    return caors::unexpected{error::unsupported};
  location.path = path->string();
  const key k{id, location.profile};
  if (location.expected || !valid_dependencies(location.dependencies))
    return caors::unexpected{error::invalid};
  auto found = records_.find(k);
  if (found == records_.end()) {
    records_.emplace(k, record{std::move(location), false, {}});
    return {};
  }
  auto& row = found->second;
  if (row.location.expected)
    return caors::unexpected{error::invalid};
  if (row.location.type != location.type)
    return caors::unexpected{error::type_mismatch};
  if (location.revision <= row.location.revision)
    return caors::unexpected{error::stale};
  row.location = std::move(location);
  row.removed = false;
  refresh(id, row);
  return {};
}

// 每次安装完整替换索引管理的键，保留独立登记的工具输入。预检期间不触碰共享条目。
result<void> manager::install_index(const io::bytes& data, const caors::sha256_digest& trusted) {
  if (closed_)
    return caors::unexpected{error::closed};
  auto parsed = read_index(data, trusted);
  if (!parsed)
    return caors::unexpected{parsed.error()};
  for (const auto& [k, row] : parsed->rows)
    if (row.path.starts_with("package://"))
      return caors::unexpected{error::wrong_target};
  return replace(std::move(*parsed), {});
}
// 同一个挂载代内，只有路径和验证输入都相同时才共享开包。完成后由读取者保留文件。
result<package_open> manager::open_package(std::string_view path, package_descriptor descriptor,
                                           io::bytes registry) {
  if (closed_)
    return caors::unexpected{error::closed};
  auto parsed = vfs_path::parse(path);
  if (!parsed || parsed->path().empty())
    return caors::unexpected{error::invalid};
  if (registry.view().size() > (4u << 20))
    return caors::unexpected{error::bounds};
  open_key request{
      std::string(parsed->string()), files_.revision(),       descriptor.size,
      descriptor.index_size,         descriptor.index_digest, *caors::sha256(registry.view())};
  auto found = opening_.find(request);
  if (found != opening_.end())
    return found->second;
  if (opening_.size() >= 8)
    return caors::unexpected{error::busy};
  auto pair = caors::make_completion<result<package_ref>>(tasks_);
  if (!pair)
    return caors::unexpected{error::busy};
  auto job = tasks_.spawn(open_package_file(request, files_.open(path), descriptor,
                                            std::move(registry), std::move(pair->first)),
                          game_);
  if (!job)
    return caors::unexpected{error::busy};
  opening_.emplace(std::move(request), pair->second);
  return std::move(pair->second);
}
caors::task<void> manager::open_package_file(open_key request, vfs::open_task opening,
                                             package_descriptor descriptor, io::bytes registry,
                                             caors::completion_source<result<package_ref>> done) {
  auto finish = [&](result<package_ref> value) {
    opening_.erase(request);
    if (closed_)
      (void)done.try_set_value(caors::unexpected{error::closed});
    else
      (void)done.try_set_value(std::move(value));
  };
#if CAORS_HAS_EXCEPTIONS
  try {
#endif
    auto file = co_await std::move(opening);
    if (!file)
      co_return finish(caors::unexpected{error::read});
    auto job =
        tasks_.spawn(package::open_async(std::move(*file), descriptor, std::move(registry)), data_);
    if (!job)
      co_return finish(caors::unexpected{error::busy});
    auto opened = co_await std::move(*job).observe();
    if (!opened)
      co_return finish(caors::unexpected{error::cancelled});
    finish(std::move(*opened));
#if CAORS_HAS_EXCEPTIONS
  } catch (const caors::operation_cancelled&) {
    finish(caors::unexpected{error::cancelled});
  } catch (...) {
    finish(caors::unexpected{error::read});
  }
#endif
}
result<void> manager::install_package(const package_ref& candidate) {
  if (closed_)
    return caors::unexpected{error::closed};
  if (!candidate)
    return caors::unexpected{error::invalid};
  return replace(candidate->registry_, candidate);
}
result<void> manager::replace(index parsed, package_ref files) {
  if (parsed.generation <= index_generation_)
    return caors::unexpected{error::stale};
  auto next = records_;
  for (auto& [k, location] : parsed.rows) {
    if (!generation_->loaders.find(location.type))
      return caors::unexpected{error::unsupported};
    auto old = next.find(k);
    if (old == next.end()) {
      next.emplace(k, record{std::move(location), false, {}});
      continue;
    }
    auto& row = old->second;
    if (!row.location.expected)
      return caors::unexpected{error::invalid};
    if (row.location.type != location.type)
      return caors::unexpected{error::type_mismatch};
    if (!row.removed && row.location == location)
      continue;
    if (location.revision <= row.location.revision)
      return caors::unexpected{error::stale};
    row.location = std::move(location);
    row.removed = false;
  }
  for (auto& [k, row] : next)
    if (row.location.expected && !parsed.rows.contains(k)) {
      row.removed = true;
      row.item.reset();
    }
  packed_.swap(files);
  records_.swap(next);
  index_generation_ = parsed.generation;
  for (auto& [k, old] : next) {
    if (!old.item)
      continue;
    auto& row = records_.at(k);
    if (row.removed)
      old.item->retire(phase::removed);
    else if (row.location.revision != old.location.revision)
      refresh(k.first, row);
  }
  return {};
}
void manager::refresh(caors::guid id, record& row) {
  if (row.item) {
    // 每次新的定位使旧操作失去发布权。无驻留需求时延迟到下次显式请求。
    auto& item = *row.item;
    item.attempt = 0;
    item.pending.reset();
    item.active.reset();
    {
      std::lock_guard lock(item.mutex);
      item.state = phase::idle;
    }
    if (item.demand.load())
      (void)ensure(id, row);
  }
}
result<const manager::record*> manager::lookup(key id, caors::type_id type) const {
  if (closed_)
    return caors::unexpected{error::closed};
  if (!id.first)
    return caors::unexpected{error::invalid};
  auto it = records_.find(id);
  if (it == records_.end())
    return caors::unexpected{error::missing};
  if (it->second.removed)
    return caors::unexpected{error::removed};
  auto descriptor = generation_->loaders.find(type);
  if (!descriptor || descriptor->stable != it->second.location.type)
    return caors::unexpected{error::type_mismatch};
  return &it->second;
}
result<manager::record*> manager::lookup(key id, caors::type_id type) {
  auto found = std::as_const(*this).lookup(id, type);
  if (!found)
    return caors::unexpected{found.error()};
  return &records_.find(id)->second;
}
result<void> manager::remove(caors::guid id, variant profile) {
  if (closed_)
    return caors::unexpected{error::closed};
  auto it = records_.find({id, profile});
  if (it == records_.end())
    return caors::unexpected{error::missing};
  auto& row = it->second;
  if (row.removed)
    return caors::unexpected{error::removed};
  row.removed = true;
  if (auto item = std::exchange(row.item, {}))
    item->retire(phase::removed);
  return {};
}
std::size_t manager::collect() {
  std::size_t count{};
  for (auto& [k, row] : records_)
    if (row.item && evict(k.first, k.second))
      ++count;
  chunks_.trim();
  return count;
}
bool manager::evict(caors::guid id, variant profile) {
  auto it = records_.find({id, profile});
  if (it == records_.end() || !it->second.item)
    return false;
  auto& item = it->second.item;
  if (item->demand.load() || item->pending)
    return false;
  item.reset();
  return true;
}
vfs::open_task manager::open(key k, const source& target) const {
  if (packed_ && target.expected)
    return packed_file(packed_->files_.at(k));
  return files_.open(target.path);
}
chunk_task manager::read_fixed(const detail::pinned& value, std::uint32_t id) {
  if (closed_)
    return reject_chunk(error::closed);
  if (!value || !value->storage || value->storage->owner != owner_)
    return reject_chunk(error::invalid);
  auto& data = *value->storage;
  if (!id || id > data.parts.size())
    return reject_chunk(error::bounds);
  auto part = data.parts[id - 1];
  auto file = data.file.subrange(part.offset, part.stored);
  if (!file)
    return reject_chunk(error::bounds);
  auto target = data.location;
  target.limit = part.stored;
  return chunks_.read(value->id, target, packed_file(std::move(*file)), part);
}
chunk_task manager::read_chunk_async(key target, std::uint32_t chunk_id) {
  if (closed_)
    return reject_chunk(error::closed);
  if (chunk_id != 1)
    return reject_chunk(error::unsupported);
  auto found = records_.find(target);
  if (found == records_.end())
    return reject_chunk(error::missing);
  if (found->second.removed)
    return reject_chunk(error::removed);
  const auto& location = found->second.location;
  if (auto loader = generation_->loaders.find(location.type); loader && loader->ops.layout())
    return reject_chunk(error::unsupported);
  return chunks_.read(target.first, location, open(target, location));
}
void manager::close() {
  if (closed_)
    return;
  closed_ = true;
  chunks_.close();
  for (auto& [id, row] : records_)
    if (row.item)
      row.item->retire(phase::closed);
  records_.clear();
  packed_.reset();
}

result<manager::ticket> manager::ensure(caors::guid id, record& row) {
  if (!row.item)
    row.item = std::make_shared<entry>();
  auto& item = *row.item;
  if (item.current && item.current->revision == row.location.revision)
    return ticket{item.current, {}};
  if (item.pending)
    return ticket{{}, item.pending, item.active};
  const auto attempt = ++next_attempt_;
  item.attempt = attempt;
  auto pair = caors::make_completion<result<pinned>>(tasks_);
  if (pair) {
    auto operation = std::make_shared<detail::operation>();
    operation->registry = index_generation_;
    auto job = tasks_.spawn(produce(row.item, operation, attempt, id, row.location,
                                    open({id, row.location.profile}, row.location),
                                    std::move(pair->first)),
                            game_);
    if (job) {
      item.active = std::move(operation);
      item.pending.emplace(std::move(pair->second));
      std::lock_guard lock(item.mutex);
      item.state = phase::loading;

      return ticket{{}, item.pending, item.active};
    }
  }
  publish(next_publication_, item, attempt, row.location.revision, caors::unexpected{error::busy});
  return caors::unexpected{error::busy};
}

caors::task<result<void>> manager::prepare(const dependency& dep, detail::operation& parent,
                                           detail::retention& retained,
                                           std::vector<pinned>& temporary) {
  if (closed_)
    co_return caors::unexpected{error::closed};
  // 已捕获的文件和版本可以完成。切代后尚未解析的依赖不得借用新表。
  if (parent.registry != index_generation_)
    co_return caors::unexpected{error::stale};
  auto found = records_.find(dep.target);
  if (found == records_.end())
    co_return caors::unexpected{error::missing};
  auto& row = found->second;
  if (row.removed)
    co_return caors::unexpected{error::removed};
  if (row.location.type != dep.type)
    co_return caors::unexpected{error::type_mismatch};
  auto child = ensure(dep.target.first, row);
  if (!child)
    co_return caors::unexpected{child.error()};
  auto live = dep.ownership == binding::live ? std::make_shared<detail::lease>(row.item) : nullptr;
  if (dep.when != stage::deferred) {
    auto value = child->current;
    if (!value) {
      for (auto* node = child->active.get(); node; node = node->waiting.get())
        if (node == &parent)
          co_return caors::unexpected{error::wait_cycle};
      parent.waiting = child->active;
      struct guard {
        detail::operation& op;
        ~guard() { op.waiting.reset(); }
      } cleanup{parent};
      auto observed = co_await child->pending->observe();
      if (!observed)
        co_return caors::unexpected{error::cancelled};
      const auto& outcome = **observed;
      if (!outcome)
        co_return caors::unexpected{outcome.error()};
      value = *outcome;
    }
    if (dep.ownership == binding::pinned)
      retained.fixed.push_back(std::move(value));
    else
      temporary.push_back(std::move(value));
  }
  if (live) {
    if (live->owner->state == phase::removed)
      co_return caors::unexpected{error::removed};
    if (dep.when != stage::deferred && !live->owner->current)
      co_return caors::unexpected{error::stale};
    retained.live.push_back(std::move(live));
  }
  co_return result<void>{};
}

caors::task<void> manager::produce(entry_ptr item, detail::operation_ptr operation,
                                   std::uint64_t attempt, caors::guid id, source target,
                                   vfs::open_task opening,
                                   caors::completion_source<result<pinned>> done) {
  auto finish = [&](result<pinned> outcome, std::optional<io::error> cause = {}) {
    if (closed_)
      outcome = caors::unexpected{error::closed};
    // 过期结果仅交给固定等待者，没有条目指向新版本，因而不增加成环的入边。
    if (outcome && item->attempt == attempt && item->state != phase::removed &&
        reaches(**outcome, *item))
      outcome = caors::unexpected{error::retention_cycle};
    publish(next_publication_, *item, attempt, target.revision, outcome, cause);
    (void)done.try_set_value(std::move(outcome));
  };
  // 项目生产者没有外部 join_handle。异常必须交付给共享结果，避免成为未观察的根任务错误。
#if CAORS_HAS_EXCEPTIONS
  try {
#endif
    // 在发起读取前覆盖未来输出，依赖也只尝试一次，避免互等。
    auto ops = generation_->loaders.find(target.type)->ops;
    auto charge = budget_.try_reserve(
        ops.size() +
        (ops.layout() ? sizeof(detail::stream_storage) + 16 * sizeof(stream_part) : 0));
    if (!charge)
      co_return finish(caors::unexpected{error::budget});
    io::bytes payload;
    std::optional<chunk> block;
    std::shared_ptr<detail::stream_storage> storage;
    if (ops.layout()) {
      if (!target.expected)
        co_return finish(caors::unexpected{error::unsupported});
      auto file = co_await std::move(opening);
      if (!file)
        co_return finish(caors::unexpected{error::read}, file.error());
      if (file->size() != target.limit)
        co_return finish(caors::unexpected{error::bounds});
      auto head = co_await file->read_at_async(0, 112);
      if (!head)
        co_return finish(caors::unexpected{error::read}, head.error());
      auto length = prefix_size(head->view(), target.limit);
      if (!length)
        co_return finish(caors::unexpected{length.error()});
      auto prefix = co_await file->read_at_async(0, *length);
      if (!prefix)
        co_return finish(caors::unexpected{error::read}, prefix.error());
      auto header = read_prefix(prefix->view(), id, target);
      if (!header)
        co_return finish(caors::unexpected{header.error()});
      payload = std::move(header->metadata);
      storage = std::make_shared<detail::stream_storage>(owner_, std::move(*file),
                                                         source{target.type,
                                                                target.revision,
                                                                {},
                                                                target.limit,
                                                                target.format,
                                                                target.profile,
                                                                target.expected},
                                                         std::move(header->parts));
      target.dependencies = std::move(header->dependencies);
    } else if (target.expected) {
      auto content = co_await chunks_.read(id, target, std::move(opening));
      if (!content)
        co_return finish(caors::unexpected{content.error()});
      block.emplace(std::move(*content));
      target.dependencies = block->owner_->dependencies;
    } else {
      auto file = co_await std::move(opening);
      if (!file)
        co_return finish(caors::unexpected{error::read}, file.error());
      auto bytes = co_await file->read_all_async(target.limit);
      if (!bytes)
        co_return finish(caors::unexpected{error::read}, bytes.error());
      payload = std::move(*bytes);
    }
    caors::memory_budget::reservation document_charge;
    if (ops.is_document()) {
      document_charge = budget_.try_reserve(block ? block->view().size() : payload.view().size());
      if (!document_charge)
        co_return finish(caors::unexpected{error::budget});
    }
    detail::retention retained;
    std::vector<pinned> temporary;
    auto prepare_stage = [&](stage when) -> caors::task<result<void>> {
      for (auto& dep : target.dependencies) {
        if (dep.need == requirement::reference || dep.when != when)
          continue;
        auto ready = co_await prepare(dep, *operation, retained, temporary);
        if (!ready && (dep.need == requirement::required || ready.error() == error::cancelled ||
                       ready.error() == error::stale || ready.error() == error::closed))
          co_return caors::unexpected{ready.error()};
      }
      co_return result<void>{};
    };
    auto ready = co_await prepare_stage(stage::before_decode);
    if (!ready)
      co_return finish(caors::unexpected{ready.error()});
    auto build = tasks_.spawn(
        decode(generation_, ops, std::move(payload), std::move(block), target.format), data_);
    if (!build)
      co_return finish(caors::unexpected{error::busy});
    auto candidate = co_await std::move(*build).observe();
    if (!candidate)
      co_return finish(caors::unexpected{error::cancelled});
    if (!*candidate || (storage && !ops.layout()(candidate->get(), storage->parts)))
      co_return finish(caors::unexpected{error::decode});
    for (auto when : {stage::before_publish, stage::deferred}) {
      auto prepared = co_await prepare_stage(when);
      if (!prepared)
        co_return finish(caors::unexpected{prepared.error()});
    }
    for (auto& live : retained.live)
      if (live->owner->state == phase::removed)
        co_return finish(caors::unexpected{error::removed});
    finish(std::make_shared<const detail::version>(
        generation_, std::move(charge), std::move(document_charge), id, target.revision,
        target.profile, attempt, std::move(retained), std::move(*candidate), std::move(storage)));
#if CAORS_HAS_EXCEPTIONS
  } catch (const caors::operation_cancelled&) {
    finish(caors::unexpected{error::cancelled});
  } catch (...) {
    finish(caors::unexpected{error::read}, io::error::failed);
  }
#endif
}
} // namespace gneiss::asset
