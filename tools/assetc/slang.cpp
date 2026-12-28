// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "command.h"
#include "program.h"
#include <filesystem>
namespace gneiss::asset::tools {
shader_importer make_slang_importer(const std::string& spirv, const std::string& tint) {
  granit::shader_tools::validation_tools validators{std::filesystem::absolute(spirv),
                                                    std::filesystem::absolute(tint)};
  return [validators](const auto& item, const auto& requests, const auto& settings) {
    return plan_slang(item, {}, validators, settings, requests);
  };
}
}
