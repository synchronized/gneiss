// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "command.h"
#include "components.h"
#include "program.h"
#include "surface_module.h"
#include <filesystem>
int main(int argc, char** argv) {
  namespace tools = gneiss::asset::tools;
  auto factory = [](const std::string& spirv, const std::string& tint) -> tools::shader_importer {
    granit::shader_tools::validation_tools validators{std::filesystem::absolute(spirv),
                                                      std::filesystem::absolute(tint)};
    return [validators](const auto& item, const auto& requests, const auto& settings) {
      return tools::plan_slang(item, {{"granit/standard/slang/surface.slangh", surface_module}},
                               validators, settings, requests);
    };
  };
  return tools::command(argc, argv, gneiss::client_scene::register_types, factory);
}
