// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "cook.h"
#include "identity.h"
#include <granit/shader_tools/artifact.h>
#include <granit/shader_tools/cache.h>

namespace gneiss::asset::tools {
using shader_modules = std::map<std::string, std::string, std::less<>>;
// 保留宿主反射以便多个模板联合校验，归档生成不依赖具体材质。
struct compiled_shader {
  caors::guid id;
  granit::shader_tools::program_artifact program;
  outcome<io::bytes> archive() const;
};
inline bool matches_variant(const material_pass& pass,
                            const granit::shader_tools::variant_key& key) {
  if (key.program != std::string_view(pass.program) || key.features.size() != pass.features.size())
    return false;
  auto it = pass.features.begin();
  for (auto& feature : key.features) {
    if (feature.guid != it->first || feature.value != it->second)
      return false;
    ++it;
  }
  return true;
}
outcome<compiled_shader> compile_slang_program(const source_input& input,
                                               const shader_modules& modules,
                                               granit::shader_tools::validation_tools validators);
// 共享模块只在分析期间借用。返回的编译闭包拥有会话，限创建线程同步执行。
outcome<shader_plan> plan_slang(const source_input& input, const shader_modules& modules,
                                granit::shader_tools::validation_tools validators,
                                const identities& settings = {},
                                const shader_requests& requests = {},
                                std::shared_ptr<granit::shader_tools::program_cache> cache = {});
}
