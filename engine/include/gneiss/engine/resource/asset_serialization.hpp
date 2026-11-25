// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/core/serialization/context.hpp>
#include <gneiss/engine/core/serialization/reader.hpp>
#include <gneiss/engine/core/serialization/reference_snapshot.hpp>
#include <gneiss/engine/core/serialization/writer.hpp>
#include <gneiss/engine/resource/asset_object.hpp>
#include <gneiss/engine/resource/asset_uri.hpp>
namespace gneiss::meta::cap {
template <std::derived_from<asset_object> T>
struct model<serialization::cap::reference_snapshot, T> {
  using value_type = T;
  inline static constexpr serialization::cap::reference_snapshot::ops_type ops{
      [](guid type, const void* pointer) -> result<asset_reference_value> {
        const auto& uri = static_cast<const T*>(pointer)->source().uri;
        if (gneiss::validate_uri(uri).failed())
          return error::invalid_argument;
        return asset_reference_value{type, uri};
      }};
};
}

namespace gneiss::detail {

template <class T>
result<void*, serialization::diagnostic> encode_asset_reference(const serialization::write_context&,
                                                                serialization::writer& out,
                                                                const void* pointer) {
  const auto& uri = static_cast<const T*>(pointer)->source().uri;
  if (validate_uri(uri).failed())
    return serialization::diagnostic{.message = "资源引用没有可保存的 URI",
                                     .error = error::invalid_argument};
  auto node = out.object();
  auto text = out.string(uri);
  if (!node || !text || !out.member(node, "$asset", text))
    return serialization::diagnostic{.error = error::out_of_memory};
  return node;
}
template <class T>
result<ref<void>, serialization::diagnostic>
decode_asset_reference(const serialization::read_context& ctx, serialization::reader& input,
                       const void* node) {
  if (!input.is_object(node) || input.size(node) != 1)
    return serialization::diagnostic{.message = "资源引用必须只有 $asset 字段",
                                     .error = error::invalid_argument};
  auto uri = input.member(node, "$asset");
  if (!input.is_string(uri) || validate_uri(input.string(uri)).failed())
    return serialization::diagnostic{.path = "/$asset", .error = error::invalid_argument};
  if (!ctx.references())
    return serialization::diagnostic{.message = "资源引用需要解析上下文",
                                     .error = error::invalid_state};
  return ctx.references()->resolve(runtime_type_of<T>(), input.string(uri), ctx.property_path());
}
}
