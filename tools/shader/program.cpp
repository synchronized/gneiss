// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "program.h"
#include "builtin.h"
#include "material.h"
#include <algorithm>
#include <granit/shader_tools/library.h>
#include <iostream>
#include <stdexcept>

namespace gneiss::asset::tools {
namespace {
namespace st = granit::shader_tools;
using granit::gpu::shader_format;
constexpr shader_format formats[]{shader_format::spirv, shader_format::wgsl};
constexpr std::string_view roots[]{"source.slang"};

template <class T> T require(st::build_result<T> result) {
  if (result.failed())
    throw std::runtime_error(std::string(result.error().detail.location) + " " +
                             std::string(result.error().detail.message));
  return std::move(result).value();
}

st::build_session open(shader_modules sources, st::validation_tools validators) {
  caors::sha256_hasher hash;
  for (const auto& [path, text] : sources) {
    for (auto* value : {&path, &text}) {
      if (value->find('\0') != std::string::npos ||
          !hash.update(std::as_bytes(std::span(value->c_str(), value->size() + 1))).ok())
        throw std::runtime_error("非法源码或摘要失败");
    }
  }
  return require(st::build_session::open({hash.digest(),
                                          [files = std::move(sources)](std::string_view path)
                                              -> st::build_result<std::optional<caors::string>> {
                                            auto found = files.find(path);
                                            if (found == files.end())
                                              return std::optional<caors::string>{};
                                            return std::optional<caors::string>{found->second};
                                          }},
                                         validators));
}

struct prepared {
  st::build_session session;
  std::vector<st::program_plan> plans;
  caors::guid id;
  st::shader_definition definition;
  std::vector<compiled_shader> compile(st::program_cache& cache) {
    const st::target_profile targets[]{{formats[0], "portable"}, {formats[1], "portable"}};
    std::vector<std::vector<st::feature_input>> choices;
    std::vector<st::batch_request> requests;
    for (auto& plan : plans) {
      auto& inputs = choices.emplace_back();
      for (auto& f : plan.key().features)
        inputs.push_back({f.guid, st::feature_source::material, f.value, plan.key().program});
      requests.push_back({{plan.key().program, inputs, targets}});
    }
    auto batch = require(cache.compile_batch(session, definition, requests, {.limit = 64}));
    if (batch.size() != plans.size())
      throw std::runtime_error("Shader 批量结果数量错误");
    std::vector<compiled_shader> result;
    for (auto& item : batch) {
      if (item.error)
        throw std::runtime_error(item.error->detail.message.c_str());
      if (!item.artifact || item.request != result.size() ||
          item.artifact->key != plans[item.request].key())
        throw std::runtime_error("Shader 批量结果与请求不符");
      result.push_back({id, *item.artifact});
    }
    return result;
  }
};
}

static outcome<io::bytes> archive_programs(std::span<const compiled_shader> programs) try {
  auto shader = programs.front().id.string();
  std::vector<st::library_input> records;
  for (auto& compiled : programs) {
    auto& program = compiled.program;
    for (auto& target : program.targets) {
      bool vertex = false, fragment = false;
      for (auto& entry : target.entries) {
        vertex |= entry.source.execution == st::stage::vertex;
        fragment |= entry.source.execution == st::stage::fragment;
      }
      if (!vertex || !fragment || target.entries.size() != 2)
        throw std::runtime_error("需要唯一的顶点和片元入口");
    }
    records.push_back({shader, program});
  }
  auto archive = st::build_library(records, formats);
  if (archive.failed())
    throw std::runtime_error(archive.error().message.c_str());
  auto encoded = st::encode_library(archive.value());
  if (encoded.failed())
    throw std::runtime_error(encoded.error().message.c_str());
  return io::bytes::copy(encoded.value());
} catch (const std::runtime_error& e) {
  std::cerr << e.what() << '\n';
  return caors::unexpected{problem::invalid_output};
}

outcome<io::bytes> compiled_shader::archive() const { return archive_programs({this, 1}); }

static prepared prepare(const source_input& input, const shader_modules& modules,
                        st::validation_tools validators, const identities& settings = {},
                        const shader_requests& requests = {}) {
  auto files = modules;
  if (!input.asset_id || input.domain != kind::shader ||
      !files.emplace(roots[0], input.json).second)
    throw std::runtime_error("无效 Shader 身份或根模块冲突");
  if (!files.emplace("granit/standard/slang/effects.slangh", standard_effects).second ||
      !files.emplace("gneiss/lighting.slangh", lighting_module).second)
    throw std::runtime_error("内建光照模块路径冲突");
  // 显式提供的表面模块属于调用方快照，缺省使用锁定版本。
  files.try_emplace("granit/standard/slang/surface.slangh", standard_surface);
  auto count = files.size();
  auto session = open(std::move(files), validators);
  auto catalog = require(session.analyze(roots));
  // Granit 的计划包含快照修订。剔除未读取的候选模块，避免无关文件变化使计划失效。
  // 含条件宏时，其他变体还可能读取新路径，保留完整快照交给 Granit 复核。
  if (settings.features.empty() && catalog.dependencies().size() != count) {
    shader_modules used;
    for (auto& dep : catalog.dependencies())
      used.emplace(dep.path, dep.text);
    session = open(std::move(used), validators);
    catalog = require(session.analyze(roots));
  }
  std::vector<st::program_selection> selections;
  for (auto& [key, pair] : settings.programs) {
    st::program_selection item{caors::string(key), {}};
    auto add = [&](const std::string& name, st::stage stage) {
      auto count = item.entries.size();
      for (auto& entry : catalog.entries())
        if (entry.function == std::string_view(name) && entry.execution == stage)
          item.entries.push_back(entry);
      if (item.entries.size() != count + 1)
        throw std::runtime_error("阶段入口缺失或不唯一 " + name);
    };
    add(pair.vertex, st::stage::vertex);
    add(pair.fragment, st::stage::fragment);
    selections.push_back(std::move(item));
  }
  std::vector<st::program_definition> rules;
  std::vector<st::feature_definition> features;
  std::vector<std::vector<st::feature_encoding>> domains;
  for (auto& [id, f] : settings.features) {
    auto& domain = domains.emplace_back();
    for (auto [logical, encoded] : f.domain)
      domain.push_back({logical, encoded});
    features.push_back(
        {{f.name, f.name}, id, st::feature_source::material, f.macro, domain, f.fallback});
  }
  std::vector<std::vector<st::symbol>> uses;
  for (auto& choice : selections) {
    auto& consumed = uses.emplace_back();
    for (auto& [id, f] : settings.features)
      if (f.programs.contains(std::string(choice.key)))
        consumed.push_back({f.name, f.name});
    rules.push_back({{choice.key, {}}, consumed, st::feature_scope::exact});
  }
  st::import_request request{};
  request.rules.programs = rules;
  request.rules.features = features;
  if (!selections.empty()) {
    request.authority = st::pairing_source::settings;
    request.settings = selections;
  }
  auto definition = require(session.resolve(catalog, request));
  st::target_profile targets[]{{formats[0], "portable"}, {formats[1], "portable"}};
  std::vector<st::program_plan> plans;
  // 只展开当前 Program 显式消费的维度。先检查上限，避免无界笛卡尔积。
  constexpr std::size_t limit = 64;
  for (const auto& [name, values] : requests) {
    if (values.empty() || std::ranges::none_of(definition.programs(), [&](const auto& program) {
          return program.key == std::string_view(name);
        }))
      throw std::runtime_error("材质请求为空或程序不存在 " + name);
  }
  for (auto& program : definition.programs()) {
    auto name = std::string(program.key);
    // 全量交付也必须验证材质请求，只有按需交付才用请求裁剪变体。
    std::set<feature_values> normalized;
    if (auto uses = requests.find(name); uses != requests.end()) {
      for (auto values : uses->second) {
        for (auto [id, value] : values) {
          auto feature = settings.features.find(id);
          if (feature == settings.features.end() || !feature->second.programs.contains(name) ||
              !feature->second.domain.contains(value))
            throw std::runtime_error("程序未消费该 Feature 或值越界 " + name);
        }
        for (auto& [id, feature] : settings.features) {
          if (!feature.programs.contains(name) || values.contains(id))
            continue;
          if (!feature.fallback)
            throw std::runtime_error("缺少必填 Feature " + feature.name);
          values.emplace(id, *feature.fallback);
        }
        normalized.insert(std::move(values));
        if (normalized.size() > limit - plans.size())
          throw std::runtime_error("Shader 变体数量超限");
      }
    }
    if (auto pair = settings.programs.find(name);
        pair != settings.programs.end() && pair->second.material_only) {
      if (normalized.empty())
        throw std::runtime_error("缺少按需程序的材质请求 " + name);
      for (auto& values : normalized) {
        std::vector<st::feature_input> inputs;
        for (auto [id, value] : values)
          inputs.push_back({id, st::feature_source::material, value, name});
        plans.push_back(require(session.plan(definition, {program.key, inputs, targets})));
      }
      continue;
    }
    std::vector<std::vector<st::feature_input>> combinations(1);
    for (auto& [id, f] : settings.features) {
      if (!f.programs.contains(name))
        continue;
      if (f.domain.empty() || combinations.size() > (limit - plans.size()) / f.domain.size())
        throw std::runtime_error("Shader 变体数量超限");
      std::vector<std::vector<st::feature_input>> next;
      for (auto& prefix : combinations)
        for (auto& item : f.domain) {
          auto& inputs = next.emplace_back(prefix);
          inputs.push_back({id, st::feature_source::material, item.first, f.name});
        }
      combinations = std::move(next);
    }
    if (combinations.size() > limit - plans.size())
      throw std::runtime_error("Shader 变体数量超限");
    for (auto& inputs : combinations)
      plans.push_back(require(session.plan(definition, {program.key, inputs, targets})));
  }
  if (plans.empty())
    throw std::runtime_error("没有图形程序");
  return {std::move(session), std::move(plans), input.asset_id, std::move(definition)};
}

outcome<compiled_shader> compile_slang_program(const source_input& input,
                                               const shader_modules& modules,
                                               st::validation_tools validators) try {
  auto owner = prepare(input, modules, validators);
  if (owner.plans.size() != 1)
    return caors::unexpected{problem::invalid_input};
  return compiled_shader{input.asset_id, require(owner.session.compile(owner.plans.front()))};
} catch (const std::runtime_error& e) {
  std::cerr << e.what() << '\n';
  return caors::unexpected{problem::invalid_input};
}

outcome<shader_plan> plan_slang(const source_input& input, const shader_modules& modules,
                                st::validation_tools validators, const identities& settings,
                                const shader_requests& requests,
                                std::shared_ptr<st::program_cache> cache) try {
  auto metadata = encode_identities(settings);
  auto mapping = settings.entries.find("shader");
  if (settings != identities{} &&
      (settings.source != input.source_id || mapping == settings.entries.end() ||
       mapping->second.removed || mapping->second.asset != input.asset_id || metadata.empty()))
    return caors::unexpected{problem::invalid_input};
  auto owner = std::make_shared<prepared>(prepare(input, modules, validators, settings, requests));
  caors::sha256_hasher hash;
  // 默认值也影响引用该程序的材质，即使编译出的所有阶段均未变化。
  if (!settings.features.empty() && !hash.update(std::as_bytes(std::span(metadata))).ok())
    return caors::unexpected{problem::invalid_input};
  for (auto& plan : owner->plans) {
    auto digest = plan.fingerprint();
    if (!hash.update(digest).ok())
      return caors::unexpected{problem::invalid_input};
  }
  auto cached = std::make_shared<std::optional<std::vector<compiled_shader>>>();
  if (!cache)
    cache = std::make_shared<st::program_cache>(0);
  auto get = [owner, cached, cache]() -> const std::vector<compiled_shader>* {
    try {
      if (!*cached)
        cached->emplace(owner->compile(*cache));
      return &cached->value();
    } catch (const std::runtime_error& e) {
      std::cerr << e.what() << '\n';
      return nullptr;
    }
  };
  return shader_plan{
      hash.digest(),
      [get]() -> outcome<io::bytes> {
        if (auto* shader = get())
          return archive_programs(*shader);
        return caors::unexpected{problem::invalid_output};
      },
      [get, features = settings.features](caors::guid id, material_template& definition) {
        auto* shader = get();
        if (!shader)
          return false;
        material defaults{ref<material_template>{id}, {}};
        if (definition.passes.size() != 1)
          return false;
        auto& pass = definition.passes.front();
        for (auto& [guid, feature] : features)
          if (feature.programs.contains(pass.program) && feature.fallback)
            pass.features.try_emplace(guid, *feature.fallback);
        auto it = std::ranges::find_if(
            *shader, [&](auto& entry) { return matches_variant(pass, entry.program.key); });
        if (it == shader->end() || !resolve_material(id, definition, defaults, *it, &pass.bindings))
          return false;
        if (!pass.features.empty()) {
          auto key = st::selection_key(it->program);
          if (key.failed())
            return false;
          pass.selection.assign(key.value().begin(), key.value().end());
        }
        return true;
      }};
} catch (const std::runtime_error& e) {
  std::cerr << e.what() << '\n';
  return caors::unexpected{problem::invalid_input};
}
}
