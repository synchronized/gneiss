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
  std::map<guid, operation> entries;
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
    co_return version_ref{std::make_shared<loaded_version>(loaded_version{id, std::move(*value)})};
  }

  static async::task<result<version_ref>> load(std::shared_ptr<state> owner, guid id,
                                               std::stop_token stop) {
    if (owner->closing || stop.stop_requested())
      co_return error::cancelled;
    if (!owner->registry || !meta::is_frozen(owner->registry))
      co_return error::invalid_state;
    if (const auto found = owner->entries.find(id); found != owner->entries.end()) {
      co_return co_await found->second.wait(std::move(stop));
    }
    auto reader = owner->storage.open(id);
    if (!reader)
      co_return reader.error();
    auto job = produce(owner, std::move(*reader));
    const auto op = owner->entries.try_emplace(id).first->second;
    const auto status = op.start(std::move(job));
    if (status.failed())
      co_return status;
    co_return co_await op.wait(std::move(stop));
  }

  static async::task<void> drain(std::shared_ptr<state> owner) {
    std::vector<operation> pending;
    for (const auto& entry : owner->entries)
      pending.push_back(entry.second);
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
async::task<void> manager::shutdown_async() {
  state_->closing = true;
  return state::drain(state_);
}
}
