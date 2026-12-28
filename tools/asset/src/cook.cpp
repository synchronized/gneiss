// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "media_import.h"
#include "publish.h"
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
  const material_template* compiled;
  const scene::manifest& project;
};
outcome<caors::value> import_graph(const request& ctx) {
  if (ctx.compiled || (ctx.input.group && ctx.input.domain == kind::render_material)) {
    auto value = ctx.compiled ? encode_material(*ctx.compiled)
                              : encode_material(ctx.input.group->materials.at(ctx.input.asset_id));
    if (!value)
      return caors::unexpected{problem::invalid_input};
    return std::move(*value);
  }
  const auto& json = ctx.input.group && ctx.input.domain == kind::prefab
                         ? ctx.input.group->prefabs.at(ctx.input.asset_id)
                         : ctx.input.json;
  auto* descriptor = ctx.generation.loaders.find(ctx.type);
  auto decoded = caors::serialization::json::decode(json);
  if (!descriptor || !decoded)
    return caors::unexpected{problem::invalid_input};
  if (!ctx.project.empty() &&
      (ctx.input.domain == kind::scene_graph || ctx.input.domain == kind::prefab)) {
    auto kind_id = ctx.input.domain == kind::prefab ? scene::document_kind::prefab
                                                    : scene::document_kind::scene;
    if (!scene::validate_cook_graph(*decoded, kind_id, ctx.generation, ctx.project))
      return caors::unexpected{problem::invalid_input};
  } else if (!descriptor->ops.build()(ctx.generation, std::as_bytes(std::span{json}),
                                      encoding::json))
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
outcome<imported<mesh>> import_geometry(const request& ctx) {
  if (ctx.input.group)
    return ctx.input.group->meshes.at(ctx.input.asset_id);
  return import_mesh(ctx.input.json);
}
auto import_audio(const request& ctx) { return import_wav(ctx.input.json); }
outcome<imported<texture>> import_image(const request& ctx) {
  if (ctx.input.group)
    return ctx.input.group->images.at(ctx.input.asset_id);
  return import_texture(ctx.input.json);
}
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
  case kind::render_template:
    return generation.registry.resolve<material_template>().stable_id();
  case kind::render_material:
    return generation.registry.resolve<material>().stable_id();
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
// 只扫描有明确引用语义的字段。参数身份和数值标签不产生资产依赖。
struct documents {
  std::map<caors::guid, material_template> definitions;
  std::map<caors::guid, material> instances;
  std::vector<std::vector<dependency>> edges;
};
bool scan(const source_input& in, variant profile, const reflection_generation& generation,
          documents& docs) {
  auto& deps = docs.edges.emplace_back(in.dependencies);
  if (in.domain != kind::render_template && in.domain != kind::render_material)
    return true;
  if (!deps.empty())
    return false;
  auto pin = [&](caors::guid id, kind domain) {
    deps.push_back({{id, profile},
                    resolve(generation, domain),
                    requirement::required,
                    binding::pinned,
                    stage::before_publish});
  };
  std::set<caors::guid> images;
  auto image = [&](const material_value& value) {
    if (auto id = std::get_if<ref<texture>>(&value); id && images.insert(id->id()).second)
      pin(id->id(), kind::image);
  };
  if (in.domain == kind::render_template) {
    auto root = caors::serialization::json::decode(in.json);
    if (!root)
      return false;
    auto value = decode_material_template(*root);
    if (!value)
      return false;
    std::set<caors::guid> shaders;
    for (auto& pass : value->passes) {
      if (!pass.bindings.empty() || !pass.selection.empty() || !pass.selections.empty())
        return false;
      auto shader = value->shader_for(pass).id();
      if (shaders.insert(shader).second)
        pin(shader, kind::shader);
    }
    for (auto& p : value->parameters)
      image(p.initial);
    docs.definitions.emplace(in.asset_id, std::move(*value));
  } else {
    std::optional<material> value;
    if (in.group)
      value = in.group->materials.at(in.asset_id);
    else if (auto root = caors::serialization::json::decode(in.json))
      value = decode_material(*root);
    if (!value)
      return false;
    pin(value->base.id(), kind::render_template);
    for (auto& [id, override_value] : value->overrides)
      image(override_value);
    docs.instances.emplace(in.asset_id, std::move(*value));
  }
  return true;
}
// 仅必需等待关系必须在发布前形成无环闭包。普通逻辑引用可互指。
outcome<std::vector<std::size_t>> validate(std::span<const source_input> inputs, variant profile,
                                           const reflection_generation& generation,
                                           documents& docs) {
  // 同一物理源只接纳一次。共享来源仅允许同一次导入的完整输出组。
  std::map<caors::guid, const media_outputs*> sources;
  std::map<const media_outputs*, std::size_t> counts;
  std::map<key, std::size_t> ids;
  std::vector<std::vector<std::size_t>> children(inputs.size());
  std::vector<std::size_t> degree(inputs.size()), ready;
  std::size_t remaining = 128u << 20;
  for (std::size_t i = 0; i < inputs.size(); ++i) {
    const auto& in = inputs[i];
    if (!resolve(generation, in.domain) || !in.source_id || !in.asset_id ||
        in.asset_id == in.source_id || !valid_dependencies(in.dependencies))
      return caors::unexpected{problem::invalid_input};
    auto [source, first] = sources.emplace(in.source_id, in.group.get());
    if ((!first && (!in.group || source->second != in.group.get())) ||
        !ids.emplace(key{in.asset_id, profile}, i).second)
      return caors::unexpected{problem::duplicate};
    if (in.group) {
      auto& group = *in.group;
      if (group.metadata.source != in.source_id || !in.json.empty() || !in.dependencies.empty() ||
          !((in.domain == kind::geometry && group.meshes.contains(in.asset_id)) ||
            (in.domain == kind::image && group.images.contains(in.asset_id)) ||
            (in.domain == kind::prefab && group.prefabs.contains(in.asset_id)) ||
            (in.domain == kind::render_material && group.materials.contains(in.asset_id))))
        return caors::unexpected{problem::invalid_input};
      if (first) {
        if (group.bytes > remaining)
          return caors::unexpected{problem::oversized};
        remaining -= group.bytes;
      }
      ++counts[&group];
    }
    if (in.json.size() > remaining || in.json.size() > (16u << 20))
      return caors::unexpected{problem::oversized};
    remaining -= in.json.size();
    if (!scan(in, profile, generation, docs))
      return caors::unexpected{problem::invalid_input};
  }
  for (auto& [group, count] : counts)
    if (count != group->images.size() + group->meshes.size() + group->materials.size() +
                     group->prefabs.size())
      return caors::unexpected{problem::missing_port};
  for (std::size_t i = 0; i < inputs.size(); ++i) {
    for (auto& dep : docs.edges[i]) {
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
                                                            const scene::object_graph& doc,
                                                            const scene::prefab_library& library) {
  return make_source(source, id, kind::scene_graph, scene::resolve_scene(doc, library));
}
caors::result<source_input, scene::diagnostic> scene_source(caors::guid source, caors::guid id,
                                                            scene::scene_asset expanded) {
  return make_source<scene::scene_asset>(source, id, kind::scene_graph, std::move(expanded));
}
caors::result<source_input, scene::diagnostic> prefab_source(caors::guid source,
                                                             asset::ref<scene::prefab_asset> ref,
                                                             const scene::prefab_library& library) {
  return make_source(source, ref.id(), kind::prefab, scene::resolve_prefab(ref, library));
}
caors::result<source_input, scene::diagnostic> prefab_source(caors::guid source, caors::guid id,
                                                             scene::prefab_asset expanded) {
  return make_source<scene::prefab_asset>(source, id, kind::prefab, std::move(expanded));
}
outcome<bundle> cooker::cook(std::span<const source_input> inputs, recipe settings,
                             std::uint64_t revision, std::stop_token stop) {
  if (stop.stop_requested())
    return caors::unexpected{problem::cancelled};
  if (!generation_ || !revision || inputs.empty() || inputs.size() > 16384 ||
      (settings.compiler.format != encoding::json &&
       settings.compiler.format != encoding::messagepack))
    return caors::unexpected{problem::invalid_input};
  documents docs;
  auto valid = validate(inputs, settings.target.id, *generation_, docs);
  if (!valid)
    return caors::unexpected{valid.error()};
  std::map<caors::guid, std::vector<const material*>> instances;
  for (auto& [id, instance] : docs.instances) {
    instances[instance.base.id()].push_back(&instance);
    auto base = docs.definitions.find(instance.base.id());
    if (base == docs.definitions.end() || !compatible_overrides(base->second, instance))
      return caors::unexpected{problem::invalid_input};
  }
  // 最后一个模板处理完即释放对应的编译会话与反射。
  struct program_use {
    std::size_t remaining{};
    decltype(shader_plan::compile_template) validate;
  };
  std::map<caors::guid, program_use> programs;
  std::map<caors::guid, shader_requests> requests;
  std::map<caors::guid, caors::sha256_digest> tuple_signatures;
  for (auto& [id, definition] : docs.definitions) {
    std::string signature;
    for (auto& pass : definition.passes) {
      auto shader = definition.shader_for(pass).id();
      ++programs[shader].remaining;
      auto& needed = requests[shader][pass.program];
      if (pass.feature_parameters.empty()) {
        needed.insert(pass.features);
        continue;
      }
      auto collect = [&](const material* instance) {
        auto tuple = feature_tuple(definition, pass, instance);
        if (!tuple)
          return false;
        pass.selections.try_emplace(std::move(*tuple));
        return pass.selections.size() <= 64;
      };
      if (!collect(nullptr))
        return caors::unexpected{problem::invalid_input};
      for (auto* instance : instances[id])
        if (!collect(instance))
          return caors::unexpected{problem::invalid_input};
      // 两个模板可能共享归档，即使归档的并集不变，各模板的选择表也要单独失效。
      for (auto& [tuple, key] : pass.selections) {
        auto values = pass.features;
        auto it = tuple.begin();
        for (auto& [feature, param] : pass.feature_parameters) {
          values.emplace(feature, *it);
          signature += std::to_string(*it++) + ",";
        }
        needed.insert(std::move(values));
      }
      signature += "|";
    }
    if (!signature.empty())
      tuple_signatures.emplace(id, digest(signature));
  }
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
    auto deps = std::move(docs.edges[index]);
    std::sort(deps.begin(), deps.end(), [](auto& a, auto& b) { return a.target < b.target; });
    auto type = resolve(*generation_, in.domain);
    // 按拓扑序合成固定依赖的传递指纹。身份引用和实时引用不固定目标内容。
    std::vector<caors::sha256_digest> pinned;
    for (auto& dep : deps)
      if (dep.need == requirement::required && dep.ownership == binding::pinned)
        pinned.push_back(candidates.at(dep.target)->fingerprint);
    if (auto it = tuple_signatures.find(in.asset_id); it != tuple_signatures.end())
      pinned.push_back(it->second);
    shader_plan shader{};
    if (in.domain == kind::shader) {
      if (!plan_shader_ || in.json.empty() || in.json.find('\0') != std::string::npos)
        return caors::unexpected{problem::invalid_input};
      auto planned = plan_shader_(in, requests[in.asset_id]);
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
      const material_template* compiled = nullptr;
      if (in.domain == kind::render_template) {
        auto& definition = docs.definitions.at(in.asset_id);
        compiled = &definition;
        for (auto& pass : definition.passes) {
          auto pass_shader = definition.shader_for(pass);
          auto& check = programs.at(pass_shader.id()).validate;
          material_template projected{pass_shader, {{pass.usage, pass.program}}, {}};
          projected.passes.front().state = pass.state;
          projected.passes.front().features = pass.features;
          for (auto& p : definition.parameters) {
            auto path = pass.path(p);
            if (!path.empty())
              projected.parameters.push_back({p.id, p.name, std::string(path), p.initial});
          }
          if (!pass.feature_parameters.empty()) {
            bool first = true;
            for (auto& [tuple, selection] : pass.selections) {
              auto& item = projected.passes.front();
              item.features = pass.features;
              auto it = tuple.begin();
              for (auto& [feature, param] : pass.feature_parameters)
                item.features.emplace(feature, *it++);
              item.selection.clear();
              item.bindings.clear();
              if (!check || !check(in.asset_id, projected) || item.selection.empty() ||
                  (!first && item.bindings != pass.bindings))
                return caors::unexpected{problem::invalid_input};
              first = false;
              selection = std::move(item.selection);
              pass.bindings = std::move(item.bindings);
            }
            continue;
          }
          if (!check || !check(in.asset_id, projected))
            return caors::unexpected{problem::invalid_input};
          pass.features = std::move(projected.passes.front().features);
          pass.selection = std::move(projected.passes.front().selection);
          pass.bindings = std::move(projected.passes.front().bindings);
        }
      }
      auto& plan = (in.domain == kind::prefab || in.domain == kind::scene_graph ||
                    in.domain == kind::render_template || in.domain == kind::render_material)
                       ? graphs
                   : in.domain == kind::scene    ? scenes
                   : in.domain == kind::material ? materials
                   : in.domain == kind::geometry ? meshes
                   : in.domain == kind::shader   ? shaders
                   : in.domain == kind::audio    ? sounds
                                                 : textures;
      auto result = plan->run(
          {*generation_, in, settings, type, deps, signature, shader, compiled, project_});
      if (!result)
        return caors::unexpected{result.error()};
      value = std::move(*result);
    }
    if (in.domain == kind::shader) {
      if (auto it = programs.find(in.asset_id); it != programs.end())
        it->second.validate = std::move(shader.compile_template);
    } else if (in.domain == kind::render_template) {
      auto& definition = docs.definitions.at(in.asset_id);
      for (auto& pass : definition.passes) {
        auto id = definition.shader_for(pass).id();
        if (--programs.at(id).remaining == 0)
          programs.erase(id);
      }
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
