// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "cook.h"
#include <granit/shader_tools/source.h>

namespace gneiss::asset::tools {
using shader_modules = std::map<std::string, std::string, std::less<>>;
// 共享模块只在分析期间借用。返回的编译闭包拥有会话，限创建线程同步执行。
outcome<shader_plan> plan_slang(const source_input& input, const shader_modules& modules,
                                granit::shader_tools::validation_tools validators);
}
