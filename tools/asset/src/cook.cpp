// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "media_import.h"
#include <algorithm>
#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <set>

namespace gneiss::asset::tools {
namespace {
template <class T>
caors::result<source_input, scene::diagnostic>
make_source(caors::guid source, caors::guid id, kind domain,
            caors::result<T, scene::diagnostic> expanded) {
  if (!expanded)
    return caors::unexpected{expanded.error()};
  auto value = scene::encode(*expanded);
  if (value) {
    auto json = caors::serialization::json::encode(*value);
    if (json)
      return source_input{source, id, std::string(json->data(), json->size()), {}, domain};
  }
  return caors::unexpected{scene::diagnostic{scene::conflict::property, id}};
}
struct request {
  const reflection_generation& generation;
  const source_input& input;
  recipe settings;
  caors::stable_type_id type;
  const std::vector<dependency>& ordered;
  caors::sha256_digest signature;
  const shader_plan& shader;
};
outcome<caors::value> import_graph(const request& ctx) {
  auto* descriptor = ctx.generation.loaders.find(ctx.type);
  if (!descriptor || !descriptor->ops.build()(
                         ctx.generation, std::as_bytes(std::span{ctx.input.json}), encoding::json))
    return caors::unexpected{problem::invalid_input};
  auto decoded = caors::serialization::json::decode(ctx.input.json);
  if (!decoded)
    return caors::unexpected{problem::invalid_input};
  return std::move(*decoded);
}
outcome<scene_record> import_scene(const request& ctx) {
  auto decoded = read_scene(ctx.generation, ctx.input.json);
  if (!decoded || (ctx.settings.importer.require_geometry && decoded->record.geometry.empty()))
    return caors::unexpected{problem::invalid_input};
  return decoded->record;
}
outcome<physics_material> import_material(const request& ctx) {
  auto value =
      read_material(ctx.generation, std::as_bytes(std::span{ctx.input.json}), encoding::json);
  if (!value)
    return caors::unexpected{problem::invalid_input};
  return *value;
}
template <class T> outcome<logical_artifact> compile_record(const request& ctx, const T& record) {
  auto plan = ctx.generation.plans.find(ctx.generation.registry.resolve(ctx.type));
  if (!plan)
    return caors::unexpected{problem::invalid_input};
  io::bytes data;
  const auto format = ctx.settings.compiler.format;
  if (format == encoding::json) {
    auto text = [&] {
      if constexpr (std::is_same_v<T, caors::value>)
        return caors::serialization::json::encode(record);
      else
        return caors::serialization::json::encode(*plan, record);
    }();
    if (!text)
      return caors::unexpected{problem::invalid_output};
    data = io::bytes::copy(std::as_bytes(std::span{*text}));
  } else {
    auto binary = [&] {
      if constexpr (std::is_same_v<T, caors::value>)
        return caors::serialization::messagepack::encode(record);
      else
        return caors::serialization::messagepack::encode(*plan, record);
    }();
    if (!binary)
      return caors::unexpected{problem::invalid_output};
    data = io::bytes::copy(binary->view());
  }
  return logical_artifact{ctx.type,    {ctx.input.asset_id, ctx.settings.target.id},
                          format,      std::move(data),
                          ctx.ordered, ctx.settings.compiler.deflate};
}
outcome<product_ref> emit(const request& ctx, logical_artifact&& value) {
  return write_loose(value, ctx.signature);
}
outcome<imported<shader_archive>> import_shader(const request& ctx) {
  auto bytes = ctx.shader.compile();
  if (!bytes)
    return caors::unexpected{bytes.error()};
  auto size = bytes->view().size();
  if (!size || size > UINT32_MAX)
    return caors::unexpected{problem::invalid_output};
  return imported<shader_archive>{{static_cast<std::uint32_t>(size)},
                                  {{semantic::shader_library, std::move(*bytes)}}};
}
auto import_geometry(const request& ctx) { return import_obj(ctx.input.json); }
auto import_audio(const request& ctx) { return import_wav(ctx.input.json); }
auto import_image(const request& ctx) { return import_ppm(ctx.input.json); }
template <class T> outcome<logical_artifact> compile_input(const request& ctx, const T& value) {
  if constexpr (requires { value.chunks; }) {
    auto artifact = compile_record(ctx, value.descriptor);
    if (artifact)
      artifact->chunks = value.chunks;
    return artifact;
  } else
    return compile_record(ctx, value);
}
template <class T> auto build_plan(outcome<T> (*importer)(const request&)) {
  pipeline<request> definition;
  auto decoded = definition.add(importer);
  auto compiled = definition.add(compile_input<T>, {decoded});
  return definition.resolve<product_ref>(definition.add(emit, {compiled}));
}
caors::stable_type_id resolve(const reflection_generation& generation, kind domain) {
  switch (domain) {
  case kind::scene_graph:
    return scene::scene_asset::type;
  case kind::prefab:
    return scene::prefab_asset::type;
  case kind::geometry:
    return generation.registry.resolve<mesh>().stable_id();
  case kind::shader:
    return generation.registry.resolve<shader_archive>().stable_id();
  case kind::audio:
    return generation.registry.resolve<audio_clip>().stable_id();
  case kind::image:
    return generation.registry.resolve<texture>().stable_id();
  case kind::scene:
    return generation.registry.resolve<scene_record>().stable_id();
  case kind::material:
    return generation.registry.resolve<physics_material>().stable_id();
  }
  return {};
}
// 仅必需等待关系必须在发布前形成无环闭包。普通逻辑引用可互指。
outcome<std::vector<std::size_t>> validate(std::span<const source_input> inputs, variant profile,
                                           const reflection_generation& generation) {
  std::set<caors::guid> sources;
  std::map<key, std::size_t> ids;
  std::vector<std::vector<std::size_t>> children(inputs.size());
  std::vector<std::size_t> degree(inputs.size()), ready;
  std::size_t remaining = 128u << 20;
  for (std::size_t i = 0; i < inputs.size(); ++i) {
    const auto& in = inputs[i];
    if (!resolve(generation, in.domain) || !in.source_id || !in.asset_id ||
        in.asset_id == in.source_id || !valid_dependencies(in.dependencies))
      return caors::unexpected{problem::invalid_input};
    if (!sources.insert(in.source_id).second || !ids.emplace(key{in.asset_id, profile}, i).second)
      return caors::unexpected{problem::duplicate};
    if (in.json.size() > remaining || in.json.size() > (16u << 20))
      return caors::unexpected{problem::oversized};
    remaining -= in.json.size();
  }
  for (std::size_t i = 0; i < inputs.size(); ++i) {
    for (auto& dep : inputs[i].dependencies) {
      auto found = ids.find(dep.target);
      if (found != ids.end() && dep.type != resolve(generation, inputs[found->second].domain))
        return caors::unexpected{problem::wrong_type};
      if (dep.need != requirement::required)
        continue;
      if (found == ids.end())
        return caors::unexpected{problem::missing_port};
      ++degree[i];
      children[found->second].push_back(i);
    }
    if (!degree[i])
      ready.push_back(i);
  }
  for (std::size_t i = 0; i < ready.size(); ++i)
    for (auto child : children[ready[i]])
      if (!--degree[child])
        ready.push_back(child);
  if (ready.size() != inputs.size())
    return caors::unexpected{problem::cycle};
  return ready;
}
}
caors::result<source_input, scene::diagnostic> scene_source(caors::guid source, caors::guid id,
                                                            const scene::document& doc,
                                                            const scene::prefab_library& library) {
  return make_source(source, id, kind::scene_graph, scene::resolve_scene(doc, library));
}
caors::result<source_input, scene::diagnostic> prefab_source(caors::guid source,
                                                             asset::ref<scene::prefab_asset> ref,
                                                             const scene::prefab_library& library) {
  return make_source(source, ref.id(), kind::prefab, scene::resolve_prefab(ref, library));
}
outcome<bundle> cooker::cook(std::span<const source_input> inputs, recipe settings,
                             std::uint64_t revision, std::stop_token stop) {
  if (stop.stop_requested())
    return caors::unexpected{problem::cancelled};
  if (!generation_ || !revision || inputs.empty() || inputs.size() > 16384 ||
      (settings.compiler.format != encoding::json &&
       settings.compiler.format != encoding::messagepack))
    return caors::unexpected{problem::invalid_input};
  auto valid = validate(inputs, settings.target.id, *generation_);
  if (!valid)
    return caors::unexpected{valid.error()};
  auto graphs = build_plan(import_graph);
  auto scenes = build_plan(import_scene);
  auto materials = build_plan(import_material);
  auto meshes = build_plan(import_geometry);
  auto textures = build_plan(import_image);
  auto sounds = build_plan(import_audio);
  auto shaders = build_plan(import_shader);
  if (!shaders || !graphs || !scenes || !materials || !meshes || !textures || !sounds)
    return caors::unexpected{problem::invalid_input};
  std::map<key, product_ref> candidates;
  for (auto index : *valid) {
    const auto& in = inputs[index];
    if (stop.stop_requested())
      return caors::unexpected{problem::cancelled};
    auto deps = in.dependencies;
    std::sort(deps.begin(), deps.end(), [](auto& a, auto& b) { return a.target < b.target; });
    auto type = resolve(*generation_, in.domain);
    // 按拓扑序合成固定依赖的传递指纹。身份引用和实时引用不固定目标内容。
    std::vector<caors::sha256_digest> pinned;
    for (auto& dep : deps)
      if (dep.need == requirement::required && dep.ownership == binding::pinned)
        pinned.push_back(candidates.at(dep.target)->fingerprint);
    shader_plan shader{};
    if (in.domain == kind::shader) {
      if (!plan_shader_ || in.json.empty() || in.json.find('\0') != std::string::npos)
        return caors::unexpected{problem::invalid_input};
      auto planned = plan_shader_(in);
      if (!planned)
        return caors::unexpected{planned.error()};
      shader = std::move(*planned);
      if (!shader.compile)
        return caors::unexpected{problem::invalid_output};
      pinned.push_back(shader.fingerprint);
    }
    auto signature = fingerprint(in, settings, type, deps, pinned);
    auto found = cache_.find(signature);
    auto& value = candidates[{in.asset_id, settings.target.id}];
    if (found != cache_.end())
      value = found->second;
    else {
      auto& plan = (in.domain == kind::prefab || in.domain == kind::scene_graph) ? graphs
                   : in.domain == kind::scene                                    ? scenes
                   : in.domain == kind::material                                 ? materials
                   : in.domain == kind::geometry                                 ? meshes
                   : in.domain == kind::shader                                   ? shaders
                   : in.domain == kind::audio                                    ? sounds
                                                                                 : textures;
      auto result = plan->run({*generation_, in, settings, type, deps, signature, shader});
      if (!result)
        return caors::unexpected{result.error()};
      value = std::move(*result);
    }
  }
  // 命中和新产物都要经过同一份读取器校验。
  auto result = pack(std::move(candidates), settings.compiler.format, revision);
  if (!result)
    return caors::unexpected{result.error()};
  if (stop.stop_requested())
    return caors::unexpected{problem::cancelled};
  for (auto& [k, value] : result->products)
    cache_.emplace(value->fingerprint, value);
  return result;
}
std::size_t cooker::collect() {
  return std::erase_if(cache_, [](const auto& item) { return item.second.use_count() == 1; });
}
}
