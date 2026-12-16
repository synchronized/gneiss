// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "application/scene_instance.hpp"

namespace gneiss::scene {
ecs::entity_id instance::find(const ecs::scheduler& data, const object_address& address) const {
  if (!id() || data.requests() != owner_)
    return {};
  auto it = index_->objects.find(address);
  if (it == index_->objects.end())
    return {};
  auto entity = result_.created(it->second);
  return data.scene(entity) == id() ? entity : ecs::entity_id{};
}
ecs::entity_id instance::resolve(const ecs::scheduler& data, const object_address& declaring,
                                 origin base, object_address reference) const {
  if (!find(data, declaring))
    return {};
  if (base == origin::local)
    reference.instance_path.insert(reference.instance_path.begin(), declaring.instance_path.begin(),
                                   declaring.instance_path.end());
  return find(data, reference);
}
std::optional<ecs::stamp> instance::find(const ecs::scheduler& data,
                                         const component_address& address) const {
  auto entity = find(data, address.object);
  if (!entity)
    return {};
  auto it = index_->components.find(address);
  if (it == index_->components.end())
    return {};
  auto installed = result_.installed(it->second.ordinal);
  auto generation = index_->generation.lock();
  if (!installed || !generation)
    return {};
  auto* entry = generation->components.find(it->second.type);
  if (!entry)
    return {};
  auto now = ecs::component_adapter::version(*entry, data, entity);
  if (!now || now->instance != installed->instance)
    return {};
  return now;
}
std::vector<ecs::entity_id> instance::authored_roots(const ecs::scheduler& data) const {
  std::vector<ecs::entity_id> roots;
  if (id() && owner_ == data.requests())
    for (auto index : index_->roots) {
      auto entity = result_.created(index);
      if (data.scene(entity) == id())
        roots.push_back(entity);
    }
  return roots;
}
bool instance::unload(ecs::scheduler& data) const {
  return id() && owner_ == data.requests() && data.destroy_members(id());
}
caors::result<prepared, failure> prepared::build(generation_ptr generation, ecs::endpoint endpoint,
                                                 const graph& objects, bool single_root) {
  auto layout = validate(objects, single_root);
  if (!layout || objects.empty())
    return caors::unexpected{failure::invalid_graph};
  auto identity = guid::v4();
  if (!identity)
    return caors::unexpected{failure::identity};
  auto positions = std::make_shared<instance::index>();
  positions->generation = generation;
  positions->id = *identity;
  positions->objects = std::move(layout->index);
  positions->roots = std::move(layout->roots);
  ecs::transaction tx;
  std::vector<ecs::transaction::pending> targets;
  targets.reserve(objects.size());
  for (std::size_t i = 0; i < objects.size(); ++i)
    targets.push_back(tx.create(*identity));
  for (std::size_t i = 0; i < objects.size(); ++i) {
    const auto& object = objects[i];
    if (!tx.install(targets[i], object_info{object.address, object.name, object.enabled}))
      return caors::unexpected{failure::component};
    for (auto& component : object.components) {
      auto* entry = generation->components.find(component.type);
      if (!entry || !entry->ops.persistent())
        return caors::unexpected{failure::component};
      auto plan = generation->plans.find(entry->description);
      if (!plan || !ecs::component_adapter::restore(*entry, tx, targets[i], *plan, component.data))
        return caors::unexpected{failure::component};
      positions->components.emplace(
          component_address{object.address, component.instance_id},
          instance::index::binding{component.type, positions->components.size()});
    }
  }
  for (auto i : layout->ordered)
    if (auto& parent = objects[i].parent)
      if (!tx.parent(targets[i], targets[positions->objects.at(*parent)]))
        return caors::unexpected{failure::invalid_graph};
  tx.emit(instantiated{*identity});
  auto commands = std::make_unique<ecs::command_buffer>();
  auto result = commands->submit(std::move(tx));
  return prepared{std::move(generation),
                  instance{std::move(positions), std::move(endpoint), std::move(result)},
                  std::move(commands)};
}
ecs::admission prepared::submit() {
  if (!commands_)
    return ecs::admission::empty;
  auto status = view_.owner_.submit(std::move(*commands_));
  if (status == ecs::admission::accepted) {
    commands_.reset();
    generation_.reset();
  }
  return status;
}
bool prepared::commit(ecs::scheduler& data) {
  if (!commands_ || view_.owner_ != data.requests())
    return false;
  auto ok = data.commit(*commands_);
  if (commands_->empty()) {
    commands_.reset();
    generation_.reset();
  }
  return ok && view_.status() == ecs::outcome::committed;
}
}
