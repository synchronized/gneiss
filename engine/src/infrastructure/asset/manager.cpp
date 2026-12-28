// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/profiling/profiling.h>
#include <gneiss/infrastructure/asset/manager.h>
#include <gneiss/infrastructure/reflection/generation.h>
#include <unordered_set>
#include <utility>

namespace gneiss::asset {
// 每次生产独占一个节点。等待边和等待者编号限控制域，数据域只读捕获身份。
struct detail::operation {
  enum span_id : std::uint64_t {
    root = 1,
    read,
    decode,
    open_file,
    read_all,
    header,
    prefix,
    chunk,
    first_waiter
  };
  operation_ptr waiting;
  std::uint64_t registry{};
  std::shared_ptr<caors::trace_buffer> buffer;
  caors::capture_id session{};
  std::uint64_t trace{}, attempt{}, next_waiter{first_waiter};
  caors::span_token production{}, reading{};

  caors::trace_context context(std::uint64_t span) const noexcept {
    auto parent = span >= open_file && span <= chunk ? read : root;
    return {trace, span, span == root ? 0u : static_cast<std::uint64_t>(parent), attempt};
  }
  caors::span_token begin(std::string_view name, std::uint64_t span) const noexcept {
    return buffer ? buffer->begin_span(session, name, context(span)) : caors::span_token{};
  }
  void end(caors::span_token token) const noexcept {
    if (token)
      buffer->end_span(token);
  }
  void mark(std::string_view name, std::uint64_t span = root) const noexcept {
    if (buffer)
      buffer->instant(session, name, context(span));
  }
  // 一个生产最多各执行一次打开、整读、头部、前缀或块请求，子区间归入读取阶段。
  struct interval {
    const operation& owner;
    caors::span_token token;
    interval(const operation& op, std::string_view name, std::uint64_t span)
        : owner(op), token(op.begin(name, span)) {}
    interval(const interval&) = delete;
    void close() noexcept { owner.end(std::exchange(token, {})); }
    ~interval() { close(); }
  };

  void start(const std::shared_ptr<caors::trace_buffer>& sink, caors::capture_id capture,
             std::uint64_t number) noexcept {
    if (!sink || !capture)
      return;
    // 同一引擎实例内多个项目可共用缓冲，Attempt 仅在所属管理器内唯一。
    static std::atomic_uint64_t sequence{};
    trace = sequence.fetch_add(1, std::memory_order_relaxed) + 1;
    attempt = number;
    buffer = sink;
    session = capture;
    production = begin("asset.production", root);
  }
  void finish(std::string_view name) noexcept {
    mark(name);
    end(production);
  }
};

void manager::ticket::join() noexcept {
  if (active->buffer) {
    span = active->next_waiter++;
    waiter = active->begin("asset.wait", span);
  }
}
void manager::ticket::finish(std::string_view event) noexcept {
  if (active && waiter) {
    active->end(std::exchange(waiter, {}));
    active->mark(event, span);
  }
}
// 未提交给执行器的惰性任务也须结清。移动后原凭据不再拥有 active。
manager::ticket::~ticket() { finish("asset.wait.abandoned"); }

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
                                        encoding format, detail::operation_ptr op) {
  CAORS_PROFILE_SCOPE("asset.decode");
  detail::operation::interval decoding{*op, "asset.decode", detail::operation::decode};
  auto value = ops.build()(*generation, block ? block->view() : bytes.view(), format);
  if (value)
    op->mark("asset.candidate", detail::operation::decode);
  co_return std::move(value);
}

// 移出旧版本后在锁外销毁。失去发布资格的结果仍可交给原目标的等待者。
bool publish(std::uint64_t& publication, entry& item, std::uint64_t attempt, std::uint64_t revision,
             const result<pinned>& outcome, std::optional<io::error> cause = {}) {
  if (item.attempt != attempt || item.state == phase::removed || item.state == phase::closed)
    return false;
  CAORS_PROFILE_SCOPE("asset.publish");
  item.pending.reset();
  item.active.reset();
  pinned previous;
  std::lock_guard lock(item.mutex);
  if (outcome) {
    CAORS_PROFILE_PLOT("asset.published_attempt", attempt);
    item.publication = ++publication;
    previous = std::exchange(item.current, *outcome);
    item.state = phase::idle;
    item.last_error.reset();
  } else {
    item.state = phase::failed;
    item.last_error = failure{outcome.error(), revision, attempt, cause};
  }
  return true;
}
}
void detail::entry::retire(phase reason) {
  pending.reset();
  active.reset();
  pinned previous;
  std::lock_guard lock(mutex);
  previous = std::move(current);
  publication = 0;
  target_revision = 0;
  attempt = 0;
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
void manager::refresh(caors::guid id, record& row) {
  if (row.item) {
    // 每次新的定位使旧操作失去发布权。无驻留需求时延迟到下次显式请求。
    auto& item = *row.item;
    item.pending.reset();
    item.active.reset();
    {
      std::lock_guard lock(item.mutex);
      item.target_revision = row.location.revision;
      item.attempt = 0;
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
  CAORS_PROFILE_SCOPE("asset.start");
  const auto attempt = ++next_attempt_;
  CAORS_PROFILE_PLOT("asset.started_attempt", attempt);
  {
    std::lock_guard lock(item.mutex);
    item.target_revision = row.location.revision;
    item.attempt = attempt;
    item.state = phase::loading;
  }
  auto pair = caors::make_completion<result<pinned>>(tasks_);
  if (pair) {
    auto operation = std::make_shared<detail::operation>();
    operation->registry = index_generation_;
    operation->start(trace_, session_, attempt);
    auto job = tasks_.spawn(produce(row.item, operation, attempt, id, row.location,
                                    open({id, row.location.profile}, row.location),
                                    std::move(pair->first)),
                            game_);
    if (job) {
      item.active = std::move(operation);
      item.pending.emplace(std::move(pair->second));
      return ticket{{}, item.pending, item.active};
    }
    operation->finish("asset.rejected");
  }
  publish(next_publication_, item, attempt, row.location.revision, caors::unexpected{error::busy});
  return caors::unexpected{error::busy};
}

caors::task<result<void>> manager::prepare(const dependency& dep, detail::operation& parent,
                                           std::vector<pending_live>& leases,
                                           std::vector<pinned>& fixed,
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
      fixed.push_back(std::move(value));
    else
      temporary.push_back(std::move(value));
  }
  if (live) {
    if (live->owner->state == phase::removed)
      co_return caors::unexpected{error::removed};
    if (dep.when != stage::deferred && !live->owner->current)
      co_return caors::unexpected{error::stale};
    leases.emplace_back(dep.need, std::move(live));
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
    operation->end(std::exchange(operation->reading, {}));
    bool accepted = publish(next_publication_, *item, attempt, target.revision, outcome, cause);
    operation->finish(closed_     ? "asset.closed"
                      : !accepted ? "asset.superseded"
                      : outcome   ? "asset.published"
                                  : "asset.failed");
    CAORS_PROFILE_SCOPE("asset.deliver");
    CAORS_PROFILE_PLOT("asset.completed_attempt", attempt);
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
    operation->reading = operation->begin("asset.read", detail::operation::read);
    if (ops.layout()) {
      if (!target.expected)
        co_return finish(caors::unexpected{error::unsupported});
      detail::operation::interval file_wait{*operation, "asset.io.open",
                                            detail::operation::open_file};
      auto file = co_await std::move(opening);
      file_wait.close();
      if (!file)
        co_return finish(caors::unexpected{error::read}, file.error());
      if (file->size() != target.limit)
        co_return finish(caors::unexpected{error::bounds});
      detail::operation::interval head_wait{*operation, "asset.io.header",
                                            detail::operation::header};
      auto head = co_await file->read_at_async(0, 112);
      head_wait.close();
      if (!head)
        co_return finish(caors::unexpected{error::read}, head.error());
      auto length = prefix_size(head->view(), target.limit);
      if (!length)
        co_return finish(caors::unexpected{length.error()});
      detail::operation::interval prefix_wait{*operation, "asset.io.prefix",
                                              detail::operation::prefix};
      auto prefix = co_await file->read_at_async(0, *length);
      prefix_wait.close();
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
      detail::operation::interval content_wait{*operation, "asset.io.chunk",
                                               detail::operation::chunk};
      auto content = co_await chunks_.read(id, target, std::move(opening));
      content_wait.close();
      if (!content)
        co_return finish(caors::unexpected{content.error()});
      block.emplace(std::move(*content));
      target.dependencies = block->owner_->dependencies;
    } else {
      detail::operation::interval file_wait{*operation, "asset.io.open",
                                            detail::operation::open_file};
      auto file = co_await std::move(opening);
      file_wait.close();
      if (!file)
        co_return finish(caors::unexpected{error::read}, file.error());
      detail::operation::interval bytes_wait{*operation, "asset.io.read_all",
                                             detail::operation::read_all};
      auto bytes = co_await file->read_all_async(target.limit);
      bytes_wait.close();
      if (!bytes)
        co_return finish(caors::unexpected{error::read}, bytes.error());
      payload = std::move(*bytes);
    }
    operation->end(std::exchange(operation->reading, {}));
    caors::memory_budget::reservation document_charge;
    if (ops.is_document()) {
      document_charge = budget_.try_reserve(block ? block->view().size() : payload.view().size());
      if (!document_charge)
        co_return finish(caors::unexpected{error::budget});
    }
    detail::retention retained;
    std::vector<pending_live> leases;
    std::vector<pinned> temporary;
    auto prepare_stage = [&](stage when) -> caors::task<result<void>> {
      for (auto& dep : target.dependencies) {
        if (dep.need == requirement::reference || dep.when != when)
          continue;
        auto ready = co_await prepare(dep, *operation, leases, retained.fixed, temporary);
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
        decode(generation_, ops, std::move(payload), std::move(block), target.format, operation),
        data_);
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
    // 等待其他依赖时条目可能被移除。按原声明复核，不追随同键重新登记的新条目。
    for (auto& [need, live] : leases) {
      if (live->owner->state != phase::removed)
        retained.live.push_back(std::move(live));
      else if (need == requirement::required)
        co_return finish(caors::unexpected{error::removed});
    }
    finish(std::make_shared<const detail::version>(
        generation_, std::move(charge), std::move(document_charge), id, target.revision,
        target.profile, attempt, std::move(retained), std::move(*candidate), std::move(storage),
        ops.type()));
#if CAORS_HAS_EXCEPTIONS
  } catch (const caors::operation_cancelled&) {
    finish(caors::unexpected{error::cancelled});
  } catch (...) {
    finish(caors::unexpected{error::read}, io::error::failed);
  }
#endif
}
} // namespace gneiss::asset
