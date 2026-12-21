// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "program.h"
#include "material.h"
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
  st::program_plan plan;
  caors::guid id;
  compiled_shader compile() { return {id, require(session.compile(plan))}; }
};
}

outcome<io::bytes> compiled_shader::archive() const try {
  auto shader = id.string();
  for (auto& target : program.targets) {
    bool vertex = false, fragment = false;
    for (auto& entry : target.entries) {
      vertex |= entry.source.execution == st::stage::vertex;
      fragment |= entry.source.execution == st::stage::fragment;
    }
    if (!vertex || !fragment || target.entries.size() != 2)
      throw std::runtime_error("需要唯一的顶点和片元入口");
  }
  st::library_input record{shader, program};
  auto archive = st::build_library({&record, 1}, formats);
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

static prepared prepare(const source_input& input, const shader_modules& modules,
                        st::validation_tools validators) {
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
  auto definition = require(session.resolve(catalog, {}));
  st::target_profile targets[]{{formats[0], "portable"}, {formats[1], "portable"}};
  auto plan = require(session.plan(definition, {"default", {}, targets}));
  return {std::move(session), std::move(plan), input.asset_id};
}

outcome<compiled_shader> compile_slang_program(const source_input& input,
                                               const shader_modules& modules,
                                               st::validation_tools validators) try {
  return prepare(input, modules, validators).compile();
} catch (const std::runtime_error& e) {
  std::cerr << e.what() << '\n';
  return caors::unexpected{problem::invalid_input};
}

outcome<shader_plan> plan_slang(const source_input& input, const shader_modules& modules,
                                st::validation_tools validators) try {
  auto owner = std::make_shared<prepared>(prepare(input, modules, validators));
  auto cached = std::make_shared<std::optional<compiled_shader>>();
  auto get = [owner, cached]() -> const compiled_shader* {
    try {
      if (!*cached)
        cached->emplace(owner->compile());
      return &cached->value();
    } catch (const std::runtime_error& e) {
      std::cerr << e.what() << '\n';
      return nullptr;
    }
  };
  return shader_plan{owner->plan.fingerprint(),
                     [get]() -> outcome<io::bytes> {
                       if (auto* shader = get())
                         return shader->archive();
                       return caors::unexpected{problem::invalid_output};
                     },
                     [get](caors::guid id, const material_template& definition) {
                       auto* shader = get();
                       if (!shader)
                         return false;
                       material defaults{ref<material_template>{id}, {}};
                       return bool(resolve_material(id, definition, defaults, *shader));
                     }};
} catch (const std::runtime_error& e) {
  std::cerr << e.what() << '\n';
  return caors::unexpected{problem::invalid_input};
}
}
