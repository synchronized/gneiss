// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include <gneiss/engine/asset/manager.hpp>
#include <gneiss/engine/async/shared_operation.hpp>
#include <gneiss/engine/core/meta/registry.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>
#include <limits>
#include <map>

namespace gneiss::asset {
struct manager::state {
  loose_storage storage;
  meta::registry_ref registry;
  using operation = async::shared_operation<version_ref>;
  struct entry {
    std::shared_ptr<detail::publication> slot = std::make_shared<detail::publication>();
    guid type;
    std::optional<operation> attempt;
  };
  std::map<guid, entry> entries;
  std::vector<operation> superseded;
  std::uint64_t revision{};
  bool closing{};
  state(loose_storage source, meta::registry_ref types)
      : storage(std::move(source)), registry(std::move(types)) {}

  static async::task<result<version_ref>> produce(std::shared_ptr<state> owner, loose_reader reader,
                                                  std::uint64_t target) {
    const auto id = reader.descriptor().id;
    const auto type = meta::resolve(owner->registry, reader.descriptor().type);
    const auto* loader = type.extension<loader_ops>();
    if ((loader == nullptr) || (loader->load_async == nullptr)) {
      co_return error::unsupported;
    }
    std::vector<version_ref> required;
    for (const auto dependency : reader.descriptor().required) {
      auto loaded = co_await load(owner, dependency, {});
      if (!loaded) {
        co_return loaded.error();
      }
      required.push_back(std::move(*loaded));
    }
    if (owner->closing || owner->revision != target) {
      co_return error::cancelled;
    }
    auto value = co_await loader->load_async(
        {.type = type, .reader = std::move(reader), .required = std::move(required)});
    if (owner->closing || owner->revision != target) {
      co_return error::cancelled;
    }
    if (!value) {
      co_return value.error();
    }
    if (!value->owns_value() || value->type() != type) {
      co_return error::invalid_argument;
    }
    version_ref version =
        std::make_shared<loaded_version>(loaded_version{.id = id, .value = std::move(*value)});
    owner->entries.at(id).slot->current.store(version);
    co_return version;
  }

  static result<operation> start(const std::shared_ptr<state>& owner, guid id) {
    if (const auto found = owner->entries.find(id); found != owner->entries.end()) {
      const auto& attempt = found->second.attempt;
      if (attempt) {
        return *attempt;
      }
    }
    auto reader = owner->storage.open(id);
    if (!reader) {
      return reader.error();
    }
    auto& cached = owner->entries[id];
    cached.type = reader->descriptor().type;
    auto job = produce(owner, std::move(*reader), owner->revision);
    auto op = cached.attempt.emplace();
    const auto status = op.start(std::move(job));
    if (status.failed()) {
      return status;
    }
    return op;
  }

  static async::task<result<version_ref>> load(std::shared_ptr<state> owner, guid id,
                                               std::stop_token stop) {
    if (owner->closing || stop.stop_requested()) {
      co_return error::cancelled;
    }
    if (!owner->registry || !meta::is_frozen(owner->registry)) {
      co_return error::invalid_state;
    }
    const auto target = owner->revision;
    auto op = start(owner, id);
    if (!op) {
      co_return op.error();
    }
    auto outcome = co_await op->wait(std::move(stop));
    if (owner->closing || owner->revision != target) {
      co_return error::cancelled;
    }
    co_return outcome;
  }

  static async::task<void> drain(std::shared_ptr<state> owner) {
    auto pending = owner->superseded;
    for (const auto& [id, cached] : owner->entries) {
      if (cached.attempt) {
        pending.push_back(*cached.attempt);
      }
    }
    for (const auto& op : pending) {
      (void)co_await op.wait();
    }
    owner->entries.clear();
    owner->superseded.clear();
  }
};

manager::manager(loose_storage storage, meta::registry_ref registry)
    : state_(std::make_shared<state>(std::move(storage), std::move(registry))) {}
manager::~manager() { state_->closing = true; }
async::task<result<version_ref>> manager::load_async(guid id, std::stop_token stop) const {
  return state::load(state_, id, std::move(stop));
}
result<std::shared_ptr<detail::publication>> manager::reserve(const std::shared_ptr<state>& owner,
                                                              guid id, type_id expected) {
  if (owner->closing) {
    return error::cancelled;
  }
  if (!owner->registry || !meta::is_frozen(owner->registry)) {
    return error::invalid_state;
  }
  const auto reader = owner->storage.open(id);
  if (!reader) {
    return reader.error();
  }
  if (meta::resolve(owner->registry, reader->descriptor().type).id() != expected) {
    return error::invalid_argument;
  }
  return owner->entries[id].slot;
}
async::task<result<version_ref>> manager::load_version(std::shared_ptr<state> owner, guid id,
                                                       std::stop_token stop) {
  return state::load(std::move(owner), id, std::move(stop));
}
void manager::collect_garbage() {
  std::erase_if(state_->superseded, [](const auto& op) { return op.ready(); });
  std::erase_if(state_->entries, [](const auto& pair) {
    const auto& cached = pair.second;
    return cached.slot->handles.load() == 0 && (!cached.attempt || cached.attempt->ready());
  });
}
error manager::apply_build(loose_storage storage) {
  auto owner = state_;
  if (owner->closing) {
    return error::cancelled;
  }
  if (!owner->registry || !meta::is_frozen(owner->registry)) {
    return error::invalid_state;
  }
  if (storage.revision() == owner->storage.revision()) {
    return error::success;
  }
  if (owner->revision == std::numeric_limits<std::uint64_t>::max()) {
    return error::invalid_state;
  }

  std::vector<guid> refresh;
  for (const auto& [id, cached] : owner->entries) {
    const auto next = storage.open(id);
    if (next && next->descriptor().type != cached.type) {
      return error::invalid_argument;
    }
    if (next &&
        (cached.slot->handles.load() != 0 || (cached.attempt && !cached.attempt->ready()))) {
      refresh.push_back(id);
    }
  }
  std::erase_if(owner->superseded, [](const auto& op) { return op.ready(); });
  owner->superseded.reserve(owner->superseded.size() + owner->entries.size());
  for (auto& [id, cached] : owner->entries) {
    if (cached.attempt && !cached.attempt->ready()) {
      owner->superseded.push_back(*cached.attempt);
    }
    cached.attempt.reset();
  }
  owner->storage = std::move(storage);
  const auto target = ++owner->revision;
  for (const auto id : refresh) {
    if (owner->closing || owner->revision != target) {
      return error::cancelled;
    }
    // 依赖可能已在前一个驻留的加载中启动，共享同一构建的操作。
    (void)state::start(owner, id);
  }
  return error::success;
}
error manager::load_status(guid id) const {
  if (state_->closing) {
    return error::cancelled;
  }
  const auto found = state_->entries.find(id);
  if (found == state_->entries.end()) {
    return error::not_found;
  }
  const auto& attempt = found->second.attempt;
  return attempt ? attempt->status() : error::not_found;
}
async::task<void> manager::shutdown_async() {
  state_->closing = true;
  return state::drain(state_);
}
}
