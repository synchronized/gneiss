// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "program.h"
#include "material.h"
#include <algorithm>
#include <granit/shader_tools/library.h>
#include <iostream>
#include <set>
#include <stdexcept>

namespace gneiss::asset::tools {
namespace {
namespace st = granit::shader_tools;
using granit::gpu::shader_format;
constexpr shader_format formats[]{shader_format::spirv, shader_format::wgsl};
constexpr std::string_view roots[]{"source.slang"};

template <class T> T require(st::build_result<T> result) {
  if (result.failed())
    throw std::runtime_error(result.error().detail.location + " " + result.error().detail.message);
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
                                              -> st::build_result<std::optional<std::string>> {
                                            auto found = files.find(path);
                                            if (found == files.end())
                                              return std::optional<std::string>{};
                                            return std::optional{found->second};
                                          }},
                                         validators));
}

struct prepared {
  st::build_session session;
  std::vector<st::program_plan> plans;
  caors::guid id;
  std::vector<compiled_shader> compile() {
    std::vector<compiled_shader> result;
    for (auto& plan : plans)
      result.push_back({id, require(session.compile(plan))});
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
    throw std::runtime_error(archive.error().message);
  auto encoded = st::encode_library(archive.value());
  if (encoded.failed())
    throw std::runtime_error(encoded.error().message);
  return io::bytes::copy(encoded.value());
} catch (const std::runtime_error& e) {
  std::cerr << e.what() << '\n';
  return caors::unexpected{problem::invalid_output};
}

outcome<io::bytes> compiled_shader::archive() const { return archive_programs({this, 1}); }

static prepared prepare(const source_input& input, const shader_modules& modules,
                        st::validation_tools validators, const program_settings& settings = {}) {
  auto files = modules;
  if (!input.asset_id || input.domain != kind::shader ||
      !files.emplace(roots[0], input.json).second)
    throw std::runtime_error("无效 Shader 身份或根模块冲突");
  auto session = open(std::move(files), validators);
  auto catalog = require(session.analyze(roots));
  // Granit 的计划包含快照修订。剔除未读取的候选模块，避免无关文件变化使计划失效。
  if (catalog.dependencies().size() != modules.size() + 1) {
    shader_modules used;
    for (auto& dep : catalog.dependencies())
      used.emplace(dep.path, dep.text);
    session = open(std::move(used), validators);
    catalog = require(session.analyze(roots));
  }
  std::vector<st::program_selection> selections;
  for (auto& [key, pair] : settings) {
    st::program_selection item{key, {}};
    auto add = [&](const std::string& name, st::stage stage) {
      auto count = item.entries.size();
      for (auto& entry : catalog.entries())
        if (entry.function == name && entry.execution == stage)
          item.entries.push_back(entry);
      if (item.entries.size() != count + 1)
        throw std::runtime_error("阶段入口缺失或不唯一 " + name);
    };
    add(pair.vertex, st::stage::vertex);
    add(pair.fragment, st::stage::fragment);
    selections.push_back(std::move(item));
  }
  std::vector<st::program_definition> rules;
  for (auto& choice : selections)
    rules.push_back({{choice.key, {}}, {}, st::feature_scope::exact});
  st::import_request request{};
  request.rules.programs = rules;
  if (!selections.empty()) {
    request.authority = st::pairing_source::settings;
    request.settings = selections;
  }
  auto definition = require(session.resolve(catalog, request));
  st::target_profile targets[]{{formats[0], "portable"}, {formats[1], "portable"}};
  std::vector<st::program_plan> plans;
  for (auto& program : definition.programs())
    plans.push_back(require(session.plan(definition, {program.key, {}, targets})));
  if (plans.empty())
    throw std::runtime_error("没有图形程序");
  return {std::move(session), std::move(plans), input.asset_id};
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
                                st::validation_tools validators,
                                const program_settings& settings) try {
  auto owner = std::make_shared<prepared>(prepare(input, modules, validators, settings));
  caors::sha256_hasher hash;
  for (auto& plan : owner->plans) {
    auto digest = plan.fingerprint();
    if (!hash.update(digest).ok())
      return caors::unexpected{problem::invalid_input};
  }
  auto cached = std::make_shared<std::optional<std::vector<compiled_shader>>>();
  auto get = [owner, cached]() -> const std::vector<compiled_shader>* {
    try {
      if (!*cached)
        cached->emplace(owner->compile());
      return &cached->value();
    } catch (const std::runtime_error& e) {
      std::cerr << e.what() << '\n';
      return nullptr;
    }
  };
  return shader_plan{hash.digest(),
                     [get]() -> outcome<io::bytes> {
                       if (auto* shader = get())
                         return archive_programs(*shader);
                       return caors::unexpected{problem::invalid_output};
                     },
                     [get](caors::guid id, material_template& definition) {
                       auto* shader = get();
                       if (!shader)
                         return false;
                       material defaults{ref<material_template>{id}, {}};
                       std::set<std::string> checked;
                       for (auto& pass : definition.passes) {
                         if (!checked.insert(pass.program).second)
                           continue;
                         auto it = std::ranges::find_if(*shader, [&](auto& entry) {
                           return entry.program.key.program == pass.program;
                         });
                         std::map<caors::guid, material_binding> mapping;
                         if (it == shader->end() ||
                             !resolve_material(id, definition, defaults, *it, &mapping))
                           return false;
                         if (checked.size() == 1)
                           definition.bindings = std::move(mapping);
                         else if (mapping != definition.bindings)
                           return false;
                       }
                       return !checked.empty();
                     }};
} catch (const std::runtime_error& e) {
  std::cerr << e.what() << '\n';
  return caors::unexpected{problem::invalid_input};
}
}
