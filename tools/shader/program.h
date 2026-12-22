// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "cook.h"
#include "identity.h"
#include <granit/shader_tools/artifact.h>

namespace gneiss::asset::tools {
using shader_modules = std::map<std::string, std::string, std::less<>>;
// 保留宿主反射以便多个模板联合校验，归档生成不依赖具体材质。
struct compiled_shader {
  caors::guid id;
  granit::shader_tools::program_artifact program;
  outcome<io::bytes> archive() const;
};
outcome<compiled_shader> compile_slang_program(const source_input& input,
                                               const shader_modules& modules,
                                               granit::shader_tools::validation_tools validators);
// 共享模块只在分析期间借用。返回的编译闭包拥有会话，限创建线程同步执行。
outcome<shader_plan> plan_slang(const source_input& input, const shader_modules& modules,
                                granit::shader_tools::validation_tools validators,
                                const program_settings& settings = {});
}
