// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "asset/builtin_codecs.hpp"
#include <gneiss/engine/core/meta/registration.hpp>
#include <gneiss/engine/core/serialization/json.hpp>
#include <gneiss/engine/core/serialization/policy.hpp>
#include <gneiss/engine/function/asset/loaders/png_decoder.hpp>
#include <gneiss/engine/resource/builtin_resource_registration.hpp>
#include <gneiss/engine/resource/material/material_description.hpp>
#include <gneiss/engine/resource/texture/texture_ktx2.hpp>

namespace gneiss::asset {
namespace detail {
async::task<result<meta::any>> load_texture(load_context context) {
  auto bytes = co_await context.reader.read_async();
  if (!bytes)
    co_return bytes.error();
  texture output;
  switch (context.reader.descriptor().encoding) {
  case loose_encoding::png: {
    auto image = decode_png(*bytes);
    if (!image)
      co_return image.error().error;
    if (image->has_srgb_chunk)
      output.transfer = texture_transfer::srgb;
    output.levels.push_back({image->width, image->height, std::move(image->pixels)});
    break;
  }
  case loose_encoding::ktx2: {
    auto image = decode_texture_ktx2(*bytes);
    if (!image) {
      if (image.error().error == texture_ktx2_error::out_of_memory)
        co_return error::out_of_memory;
      if (image.error().error == texture_ktx2_error::unsupported_container)
        co_return error::unsupported;
      co_return error::invalid_argument;
    }
    output.transfer = image->transfer;
    output.levels = std::move(image->levels);
    break;
  }
  default:
    co_return error::unsupported;
  }
  co_return meta::any::make<texture>(context.type.registry(), std::move(output));
}
error register_material_source(const meta::registry_ref& registry) {
  auto status = register_material_parameter_types(registry);
  if (status.failed())
    return status;
  return meta::registration::type<material_source>(registry)
      .name("material_source")
      .property<&material_source::parameters>(property_id{1}, "parameters")
      .property<&material_source::textures>(property_id{2}, "textures")
      .metadata(serialization::object_policy{.reject_unknown_fields = true})
      .commit();
}
}
result<material_source, serialization::diagnostic>
decode_material_source(const meta::registry_ref& registry, std::span<const std::byte> bytes) {
  auto source =
      serialization::json::decode<material_source>(serialization::read_context{registry}, bytes);
  if (!source)
    return source;
  auto diagnostic = validate_material_parameters(source->parameters);
  if (diagnostic.error.failed()) {
    diagnostic.path.insert(0, "/parameters");
    return diagnostic;
  }
  return source;
}
}
