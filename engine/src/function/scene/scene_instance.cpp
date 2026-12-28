// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <gneiss/function/scene/scene_instance.h>

namespace gneiss::scene {
ecs::entity_id instance::find(const ecs::entity_store& data, const object_address& address) const {
  if (!id() || data.requests() != owner_)
    return {};
  auto it = index_->objects.find(address);
  if (it == index_->objects.end())
    return {};
  auto entity = result_.created(it->second);
  return data.group(entity) == id() ? entity : ecs::entity_id{};
}
ecs::entity_id instance::resolve(const ecs::entity_store& data, const object_address& declaring,
                                 std::span<const guid> document_path,
                                 object_reference reference) const {
  if (!find(data, declaring) || document_path.size() > declaring.instance_path.size() ||
      !std::equal(document_path.begin(), document_path.end(), declaring.instance_path.begin())) {
    return {};
  }
  auto base = document_path;
  if (reference.origin == reference_origin::local) {
    base = declaring.instance_path;
  } else if (reference.origin != reference_origin::document) {
    return {};
  }
  auto& path = reference.address.instance_path;
  path.insert(path.begin(), base.begin(), base.end());
  return find(data, reference.address);
}
std::optional<ecs::stamp> instance::find(const ecs::entity_store& data,
                                         const component_address& address) const {
  auto entity = find(data, address.object);
  if (!entity)
    return {};
  auto it = index_->components.find(address);
  if (it == index_->components.end())
    return {};
  return current(data, entity, it->second);
}
std::optional<ecs::stamp> instance::current(const ecs::entity_store& data, ecs::entity_id entity,
                                            index::binding part) const {
  auto installed = result_.installed(part.ordinal);
  auto generation = index_->generation.lock();
  if (!installed || !generation)
    return {};
  auto* entry = generation->components.find(part.type);
  if (!entry)
    return {};
  auto now = ecs::component_adapter::version(*entry, data, entity);
  if (!now || now->instance != installed->instance)
    return {};
  return now;
}
std::vector<ecs::entity_id> instance::authored_roots(const ecs::entity_store& data) const {
  std::vector<ecs::entity_id> roots;
  if (id() && owner_ == data.requests())
    for (auto index : index_->roots) {
      auto entity = result_.created(index);
      if (data.group(entity) == id())
        roots.push_back(entity);
    }
  return roots;
}
std::optional<instance::bound_target> instance::bound(const ecs::entity_store& data,
                                                      const object_address& from, guid slot) const {
  if (!find(data, from))
    return {};
  auto it = index_->links.find({from, slot});
  if (it == index_->links.end())
    return {};
  auto target = result_.created(it->second.object);
  if (data.group(target) != id())
    return {};
  auto binding = it->second.component;
  if (!binding)
    return bound_target{target, {}};
  auto part = current(data, target, *binding);
  if (!part)
    return {};
  return bound_target{target, part};
}
std::optional<activity> instance::admit(const ecs::entity_store& data) const {
  if (!data.at_structural_boundary() || !id() || owner_ != data.requests() || index_->closing)
    return {};
  for (auto& entry : index_->objects) {
    if (data.group(result_.created(entry.second)) != id())
      continue;
    auto group = index_->active.lock();
    if (!group) {
      group = std::make_shared<std::stop_source>();
      index_->active = group;
    }
    return activity{std::move(group)};
  }
  return {};
}
unload_status instance::try_unload(ecs::entity_store& data) const {
  if (!data.at_structural_boundary() || !id() || owner_ != data.requests())
    return unload_status::invalid;
  index_->closing = true;
  if (auto group = index_->active.lock()) {
    if (!group->stop_requested())
      group->request_stop();
    return unload_status::draining;
  }
  return data.destroy_group(id()) ? unload_status::released : unload_status::invalid;
}
caors::result<prepared, failure> prepared::build(generation_ptr generation, ecs::endpoint endpoint,
                                                 const graph& objects, bool single_root,
                                                 std::shared_ptr<const instance::index> previous,
                                                 candidates ready) {
  auto layout = validate(objects, single_root);
  if (!layout || objects.empty() || !resolved_links(objects))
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
  if (previous)
    tx.replace_group(previous->id,
                     caors::unique_function<bool()>{[previous] { return previous->available(); }});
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
      if (entry->type.capability<preparation>().operations().prepare) {
        auto it = ready.find(&component);
        if (it == ready.end() || !ecs::component_adapter::install_prepared(*entry, tx, targets[i],
                                                                           std::move(it->second)))
          return caors::unexpected{failure::component};
      } else {
        auto plan = generation->plans.find(entry->description);
        if (!plan ||
            !ecs::component_adapter::restore(*entry, tx, targets[i], *plan, component.data))
          return caors::unexpected{failure::component};
      }
      positions->components.emplace(
          component_address{object.address, component.instance_id},
          instance::index::binding{component.type, positions->components.size()});
    }
  }
  for (auto& obj : objects)
    for (auto& [slot, target] : obj.links) {
      instance::index::link link{positions->objects.at(target.object), {}};
      if (target.component_id)
        link.component = positions->components.at(target);
      positions->links.emplace(std::pair{obj.address, slot}, link);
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
bool prepared::commit(ecs::entity_store& data) {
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
