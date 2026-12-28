// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "cook.h"
#include "identity.h"
namespace gneiss::asset::tools {
using shader_importer = std::function<outcome<shader_plan>(
    const source_input&, const shader_requests&, const identities&)>;
using shader_factory = shader_importer (*)(const std::string&, const std::string&);
shader_importer make_slang_importer(const std::string& spirv, const std::string& tint);
int command(int argc, char** argv, register_project extend);
}
