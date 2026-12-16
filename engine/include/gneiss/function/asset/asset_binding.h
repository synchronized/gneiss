// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/function/ecs/scheduler.h>
#include <gneiss/function/world/world_runtime.h>
#include <gneiss/infrastructure/asset/manager.h>

namespace gneiss {
// 一个槽只保存当前选择和它的固定版本结果。每次请求（含同一选择重试）都更新槽修订。
template <class T> struct asset_slot {
  asset::ref<T> source;
  asset::variant profile{};
  std::optional<asset::snapshot<T>> value;
  std::optional<asset::error> failure;
};
// 描述只记录逻辑引用。变更来源会使旧快照和诊断失效，具体加载由宿主显式提交。
template <class T> struct ecs::component_traits<asset_slot<T>> {
  using description = asset::ref<T>;
  static constexpr bool atomic_update = true;
  static description capture(const asset_slot<T>& slot) noexcept { return slot.source; }
  static std::optional<description> prepare_update(const asset_slot<T>&,
                                                   description source) noexcept {
    return source;
  }
  static void commit_update(asset_slot<T>& slot, description source) noexcept {
    if (slot.source == source)
      return;
    slot.source = source;
    slot.value.reset();
    slot.failure.reset();
  }
};
struct asset_delivery {
  ecs::admission admitted;
  ecs::ticket completion;
};
namespace detail {
template <class T>
caors::task<asset_delivery>
deliver_asset(ecs::endpoint inbox, std::shared_ptr<const ecs::stamp> expected, asset_slot<T> slot,
              caors::task<asset::result<asset::snapshot<T>>> load) {
  if (!expected->entity)
    co_return asset_delivery{ecs::admission::empty, {}};
  auto result = co_await std::move(load);
  if (result)
    slot.value = std::move(*result);
  else
    slot.failure = result.error();
  ecs::command_buffer commands;
  auto completion = commands.replace(*expected, std::move(slot));
  auto accepted = inbox.submit(std::move(commands));
  co_return asset_delivery{accepted, std::move(completion)};
}
}
// 在所属项目 Game 域提交。任务只带拥有型结果和邮箱，World 关闭不会取消共享生产者。
template <class T>
[[nodiscard]] caors::result<caors::join_handle<asset_delivery>, caors::submit_error>
load_slot(world_runtime& world, asset::manager& assets, ecs::entity_id id, asset::ref<T> source,
          asset::variant profile = 0) {
  if (world.stopping() || world.faulted())
    return caors::unexpected{caors::submit_error::closed};
  auto& data = world.entities();
  auto expected = data.version<asset_slot<T>>(id);
  if (source.empty() || !expected || expected->revision == UINT64_MAX)
    return caors::unexpected{caors::submit_error::invalid};
  asset_slot<T> slot{source, profile, {}, {}};
  auto target = std::make_shared<ecs::stamp>();
  auto task =
      detail::deliver_asset(data.requests(), target, slot, assets.load_async(source, profile));
  auto started = world.spawn(std::move(task));
  if (!started)
    return caors::unexpected{started.error()};
  // Game 执行器由宿主轮询，提交成功后在首次执行前发布意图。
  if (!data.replace(*expected, std::move(slot)))
    return caors::unexpected{caors::submit_error::invalid};
  *target = *data.version<asset_slot<T>>(id);
  return started;
}
}
