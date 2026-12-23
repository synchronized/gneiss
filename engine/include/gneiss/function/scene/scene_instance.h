// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <concepts>
#include <gneiss/function/ecs/entity_store.h>
#include <gneiss/function/scene/preparation.h>
#include <gneiss/function/world/world.h>
#include <gneiss/infrastructure/asset/manager.h>
#include <gneiss/resource/scene/graph.h>
#include <span>
#include <stop_token>

namespace gneiss::scene {
// 只在启动时借用项目服务。跨挂起点仅持有注册代、请求端点和由项目排空的资产操作。
template <class T>
concept scene_project = requires(T& p, const world& world) {
  { p.owns(world) } -> std::same_as<bool>;
  { p.reflection() } -> std::same_as<generation_ptr>;
  { p.assets() } -> std::same_as<asset::manager&>;
};
struct object_info {
  object_address address;
  std::string name;
  bool enabled;
};
struct instantiated {
  guid instance_id;
};
enum class failure { wrong_world, load, invalid_graph, identity, component, full, closed };
enum class unload_status { invalid, draining, released };
// Game 域任务持有至最后一次访问结束。停止只作用于场景订阅者。
class activity {
  friend class instance;
  std::shared_ptr<std::stop_source> group_;
  explicit activity(std::shared_ptr<std::stop_source> group) : group_(std::move(group)) {}

public:
  [[nodiscard]] std::stop_token token() const { return group_->get_token(); }
};
class prepared;
// 可复制的非拥有访问入口。Ticket 只保留本次提交的身份，不保活 World、模板或组件。
class instance {
  friend class prepared;
  struct index {
    guid id;
    mutable bool closing{};
    mutable std::weak_ptr<std::stop_source> active;
    bool available() const { return !closing && active.expired(); }
    std::weak_ptr<const reflection_generation> generation;
    std::map<object_address, std::size_t> objects;
    std::vector<std::size_t> roots;
    struct binding {
      caors::stable_type_id type;
      std::size_t ordinal;
    };
    std::map<component_address, binding> components;
    struct link {
      std::size_t object;
      std::optional<binding> component;
    };
    std::map<std::pair<object_address, guid>, link> links;
  };
  std::optional<ecs::stamp> current(const ecs::entity_store&, ecs::entity_id, index::binding) const;
  std::shared_ptr<const index> index_;
  ecs::endpoint owner_;
  ecs::ticket result_;
  instance(std::shared_ptr<const index> positions, ecs::endpoint owner, ecs::ticket result)
      : index_(std::move(positions)), owner_(std::move(owner)), result_(std::move(result)) {}

public:
  [[nodiscard]] auto status() const { return result_.status(); }
  [[nodiscard]] bool cancel() const { return result_.cancel(); }
  [[nodiscard]] guid id() const {
    return status() == ecs::outcome::committed ? index_->id : guid{};
  }
  [[nodiscard]] ecs::entity_id find(const ecs::entity_store&, const object_address&) const;
  /// Game 域内解析声明对象持有的引用。document_path 借用至返回，必须是声明对象路径的前缀。
  /// 场景根传空路径。声明对象失效、基准无效或目标不存在时返回空实体，不回退到其他作用域。
  [[nodiscard]] ecs::entity_id resolve(const ecs::entity_store&, const object_address& declaring,
                                       std::span<const guid> document_path,
                                       object_reference reference) const;
  [[nodiscard]] std::optional<ecs::stamp> find(const ecs::entity_store&,
                                               const component_address&) const;
  [[nodiscard]] std::vector<ecs::entity_id> authored_roots(const ecs::entity_store&) const;
  struct bound_target {
    ecs::entity_id entity;
    std::optional<ecs::stamp> component;
  };
  [[nodiscard]] std::optional<bound_target> bound(const ecs::entity_store&, const object_address&,
                                                  guid slot) const;
  [[nodiscard]] std::optional<activity> admit(const ecs::entity_store&) const;
  [[nodiscard]] unload_status try_unload(ecs::entity_store&) const;
  bool unload(ecs::entity_store& data) const { return try_unload(data) == unload_status::released; }
};
// 单次使用。队列满时保留整批，成功移交后不可再投递。
class prepared {
  generation_ptr generation_;
  instance view_;
  std::unique_ptr<ecs::command_buffer> commands_;
  prepared(generation_ptr generation, instance view, std::unique_ptr<ecs::command_buffer> commands)
      : generation_(std::move(generation)), view_(std::move(view)), commands_(std::move(commands)) {
  }
  using candidates = std::map<const component_record*, ecs::component_adapter::candidate>;
  static caors::result<prepared, failure>
  build(generation_ptr, ecs::endpoint, const graph&, bool,
        std::shared_ptr<const instance::index> previous = {}, candidates ready = {});
  template <class T>
  static caors::task<caors::result<instance, failure>>
  load(generation_ptr generation, ecs::endpoint endpoint, asset::manager& assets,
       asset::variant profile, caors::task<asset::result<asset::snapshot<T>>> loading,
       std::shared_ptr<const instance::index> previous) {
    auto snapshot = co_await std::move(loading);
    if (!snapshot)
      co_return caors::unexpected{failure::load};
    // 快照与注册代覆盖全部挂起点。所有领域准备成功后才创建结构事务。
    auto& objects = (*snapshot)->objects;
    candidates ready;
    for (auto& obj : objects)
      for (auto& part : obj.components) {
        auto* entry = generation->components.find(part.type);
        if (!entry || !entry->ops.persistent())
          co_return caors::unexpected{failure::component};
        auto domain = entry->type.template capability<preparation>().operations();
        if (auto prepare_part = domain.prepare) {
          if (domain.type != entry->ops.type())
            co_return caors::unexpected{failure::component};
          auto plan = generation->plans.find(entry->description);
          if (!plan || !entry->description.same_context_type(plan->root_type()))
            co_return caors::unexpected{failure::component};
          auto candidate = co_await prepare_part(*entry, *plan, part.data, assets, profile);
          if (!candidate)
            co_return caors::unexpected{failure::component};
          ready.emplace(&part, std::move(*candidate));
        }
      }
    auto request = build(std::move(generation), std::move(endpoint), objects,
                         std::is_same_v<T, prefab_asset>, std::move(previous), std::move(ready));
    if (!request)
      co_return caors::unexpected{request.error()};
    auto admission = request->submit();
    if (admission != ecs::admission::accepted)
      co_return caors::unexpected{admission == ecs::admission::full ? failure::full
                                                                    : failure::closed};
    co_return request->view();
  }
  template <class T>
  static auto start(scene_project auto& project, world& world, asset::ref<T> source,
                    asset::variant profile, const instance* old)
      -> caors::result<caors::join_handle<caors::result<instance, failure>>, caors::submit_error> {
    if (!project.owns(world) || world.stopping() || world.faulted() || source.empty() ||
        (old && (!old->id() || world.entities().requests() != old->owner_)))
      return caors::unexpected{caors::submit_error::invalid};
    return world.spawn(load<T>(project.reflection(), world.entities().requests(), project.assets(),
                               profile, project.assets().load_async(source, profile),
                               old ? old->index_ : nullptr));
  }

public:
  [[nodiscard]] instance view() const { return view_; }
  [[nodiscard]] ecs::admission submit();
  [[nodiscard]] bool commit(ecs::entity_store&);
  template <class T>
    requires(std::is_same_v<T, scene_asset> || std::is_same_v<T, prefab_asset>)
  static caors::result<prepared, failure> prepare(scene_project auto& project, world& world,
                                                  const T& source) {
    if (!project.owns(world) || world.stopping() || world.faulted())
      return caors::unexpected{failure::wrong_world};
    return build(project.reflection(), world.entities().requests(), source.objects,
                 std::is_same_v<T, prefab_asset>);
  }
  template <class T>
    requires(std::is_same_v<T, scene_asset> || std::is_same_v<T, prefab_asset>)
  static caors::result<prepared, failure> prepare_replacement(scene_project auto& project,
                                                              world& world, const T& source,
                                                              const instance& old) {
    if (!project.owns(world) || world.stopping() || world.faulted() || !old.id() ||
        world.entities().requests() != old.owner_)
      return caors::unexpected{failure::wrong_world};
    return build(project.reflection(), world.entities().requests(), source.objects,
                 std::is_same_v<T, prefab_asset>, old.index_);
  }
  template <class T>
    requires(std::is_same_v<T, scene_asset> || std::is_same_v<T, prefab_asset>)
  static auto instantiate_async(scene_project auto& project, world& world, asset::ref<T> source,
                                asset::variant profile = 0)
      -> caors::result<caors::join_handle<caors::result<instance, failure>>, caors::submit_error> {
    return start(project, world, source, profile, nullptr);
  }
  /// 在 Game 域提交替换。异步准备期间旧实例仍可用，回放时复核其成员和访问者。
  /// 任务成功仅表示已入队，最终结果由返回实例的 status() 给出。
  template <class T>
    requires(std::is_same_v<T, scene_asset> || std::is_same_v<T, prefab_asset>)
  static auto replace_async(scene_project auto& project, world& world, asset::ref<T> source,
                            const instance& old, asset::variant profile = 0) {
    return start(project, world, source, profile, &old);
  }
};
}
