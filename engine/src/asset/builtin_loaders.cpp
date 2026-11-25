// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "builtin_codecs.hpp"
#include <algorithm>
#include <gneiss/engine/asset/type_guids.hpp>
#include <gneiss/engine/core/meta/registration.hpp>
#include <gneiss/engine/core/serialization/builtin_registration.hpp>

namespace gneiss::asset {
namespace {
async::task<result<meta::any>> load_material(load_context context) {
  auto bytes = co_await context.reader.read_async();
  if (!bytes)
    co_return bytes.error();
  auto source = decode_material_source(context.type.registry(), *bytes);
  if (!source)
    co_return source.error().error;
  material output{std::move(source->parameters), {}};
  for (std::size_t i = 0; i < source->textures.size(); ++i) {
    const auto id = source->textures[i].id();
    if (id.is_nil())
      continue;
    const auto found = std::ranges::find(context.required, id, &loaded_version::id);
    if (found == context.required.end())
      co_return error::dependency_failed;
    output.textures[i] = snapshot<texture>::from(*found);
    if (!output.textures[i])
      co_return error::dependency_failed;
  }
  for (const auto& dependency : context.required)
    if (std::ranges::none_of(source->textures,
                             [&](const auto& ref) { return ref.id() == dependency->id; }))
      co_return error::dependency_failed;
  co_return meta::any::make<material>(context.type.registry(), std::move(output));
}
}
error register_builtin_loaders(const meta::registry_ref& registry) {
  auto status = detail::register_material_source(registry);
  if (status.failed())
    return status;
  status = meta::registration::type<texture>(registry)
               .guid(texture_type_guid)
               .name("texture")
               .metadata(loader_ops{detail::load_texture})
               .commit();
  if (status.failed())
    return status;
  status = meta::registration::type<material>(registry)
               .guid(material_type_guid)
               .name("material")
               .metadata(loader_ops{load_material})
               .commit();
  return status;
}
result<meta::registry_ref> create_builtin_loader_registry() {
  auto registry = meta::create_registry();
  auto status = serialization::register_builtin_types(registry);
  if (status.failed())
    return status;
  status = register_builtin_loaders(registry);
  if (status.failed())
    return status;
  status = meta::freeze(registry);
  if (status.failed())
    return status;
  return registry;
}
}
