// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include <gneiss/engine/asset/manager.hpp>
#include <gneiss/engine/async/shared_operation.hpp>
#include <gneiss/engine/core/meta/registry.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>
#include <map>

namespace gneiss::asset {
struct manager::state {
  loose_storage storage;
  meta::registry_ref registry;
  using operation = async::shared_operation<version_ref>;
  struct entry {
    std::shared_ptr<detail::publication> slot = std::make_shared<detail::publication>();
    std::optional<operation> attempt;
  };
  std::map<guid, entry> entries;
  bool closing{};
  state(loose_storage source, meta::registry_ref types)
      : storage(std::move(source)), registry(std::move(types)) {}

  static async::task<result<version_ref>> produce(std::shared_ptr<state> owner,
                                                  loose_reader reader) {
    const auto id = reader.descriptor().id;
    const auto type = meta::resolve(owner->registry, reader.descriptor().type);
    const auto* loader = type.extension<loader_ops>();
    if (!loader || !loader->load_async)
      co_return error::unsupported;
    std::vector<version_ref> required;
    for (const auto dependency : reader.descriptor().required) {
      auto loaded = co_await load(owner, dependency, {});
      if (!loaded)
        co_return loaded.error();
      required.push_back(std::move(*loaded));
    }
    if (owner->closing)
      co_return error::cancelled;
    auto value = co_await loader->load_async({type, std::move(reader), std::move(required)});
    if (owner->closing)
      co_return error::cancelled;
    if (!value)
      co_return value.error();
    if (!value->owns_value() || value->type() != type)
      co_return error::invalid_argument;
    version_ref version = std::make_shared<loaded_version>(loaded_version{id, std::move(*value)});
    owner->entries.at(id).slot->current.store(version);
    co_return version;
  }

  static async::task<result<version_ref>> load(std::shared_ptr<state> owner, guid id,
                                               std::stop_token stop) {
    if (owner->closing || stop.stop_requested())
      co_return error::cancelled;
    if (!owner->registry || !meta::is_frozen(owner->registry))
      co_return error::invalid_state;
    if (const auto found = owner->entries.find(id);
        found != owner->entries.end() && found->second.attempt)
      co_return co_await found->second.attempt->wait(std::move(stop));
    auto reader = owner->storage.open(id);
    if (!reader)
      co_return reader.error();
    auto job = produce(owner, std::move(*reader));
    const auto op = owner->entries[id].attempt.emplace();
    const auto status = op.start(std::move(job));
    if (status.failed())
      co_return status;
    co_return co_await op.wait(std::move(stop));
  }

  static async::task<void> drain(std::shared_ptr<state> owner) {
    std::vector<operation> pending;
    for (const auto& [id, cached] : owner->entries)
      if (cached.attempt)
        pending.push_back(*cached.attempt);
    for (const auto& op : pending)
      (void)co_await op.wait();
    owner->entries.clear();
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
  if (owner->closing)
    return error::cancelled;
  if (!owner->registry || !meta::is_frozen(owner->registry))
    return error::invalid_state;
  const auto reader = owner->storage.open(id);
  if (!reader)
    return reader.error();
  if (meta::resolve(owner->registry, reader->descriptor().type).id() != expected)
    return error::invalid_argument;
  return owner->entries[id].slot;
}
async::task<result<version_ref>> manager::load_version(std::shared_ptr<state> owner, guid id,
                                                       std::stop_token stop) {
  return state::load(std::move(owner), id, std::move(stop));
}
void manager::collect_garbage() {
  std::erase_if(state_->entries, [](const auto& pair) {
    const auto& cached = pair.second;
    return !cached.slot->handles.load() && (!cached.attempt || cached.attempt->ready());
  });
}
async::task<void> manager::shutdown_async() {
  state_->closing = true;
  return state::drain(state_);
}
}
