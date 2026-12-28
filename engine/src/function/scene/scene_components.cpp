// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/integration/math_type_declaration.h>
#include <gneiss/function/scene/mesh_renderer.h>
#include <gneiss/resource/scene/graph.h>
namespace gneiss {
asset::result<ecs::stamp> mesh_renderer::apply(ecs::entity_store& entities, asset::manager& assets,
                                               ecs::stamp expected, std::size_t slot,
                                               std::span<const change> edits) {
  using enum asset::error;
  if (!entities.at_structural_boundary())
    return caors::unexpected{busy};
  mesh_renderer next;
  if (entities.version<mesh_renderer>(expected.entity) != expected ||
      !entities.inspect<mesh_renderer>(expected.entity, [&](const auto& value) { next = value; }))
    return caors::unexpected{stale};
  if (slot > next.additional_surfaces.size())
    return caors::unexpected{bounds};
  const auto& source = slot ? next.additional_surfaces[slot - 1] : next.surface;
  // 材质与局部贴图必须属于同一项目，即使另一个项目登记了相同 GUID。
  if (auto current = source.try_snapshot()) {
    auto resident = assets.find_resident(source.reference(), current->profile());
    if (!resident || resident->get() != current->get())
      return caors::unexpected{wrong_target};
  }
  asset::material_overrides values;
  if (next.overrides && next.overrides->contains(slot))
    values = next.overrides->at(slot);
  auto changed = values.apply(assets, source, "surface", edits);
  if (!changed)
    return caors::unexpected{changed.error()};
  if (!*changed)
    return expected;
  auto slots = next.overrides ? std::make_shared<slot_values>(*next.overrides)
                              : std::make_shared<slot_values>();
  if (values.values().empty())
    slots->erase(slot);
  else
    slots->insert_or_assign(slot, std::move(values));
  next.overrides = slots->empty() ? nullptr : std::move(slots);
  if (!entities.replace(expected, std::move(next)))
    return caors::unexpected{stale};
  return *entities.version<mesh_renderer>(expected.entity);
}

bool register_scene_components(caors::meta::registry_builder& types) {
  if (types.type<mesh_renderer>(mesh_renderer_description::component_type)
          .capability<scene::preparation>({scene::preparation::describe<mesh_renderer>()})
          .capability<ecs::component>({ecs::component_adapter::describe<mesh_renderer>(
              ecs::component_role::authoring, true)})
          .commit()
          .failed())
    return false;
  return scene::register_transforms(types, ecs::component_adapter::describe<caors::transform>(
                                               ecs::component_role::authoring, true));
}
}
