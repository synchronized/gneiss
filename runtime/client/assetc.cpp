// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "command.h"
#include "components.h"
#include "program.h"
#include "surface_module.h"
#include <filesystem>
int main(int argc, char** argv) {
  namespace tools = gneiss::asset::tools;
  tools::shader_importer importer;
  if (argc > 1 && std::string_view{argv[1]} == "--slang") {
    if (argc < 5)
      return 2;
    granit::shader_tools::validation_tools validators{std::filesystem::absolute(argv[2]),
                                                      std::filesystem::absolute(argv[3])};
    importer = [validators](const auto& item, const auto& requests, const auto& settings) {
      return tools::plan_slang(item, {{"granit/standard/slang/surface.slangh", surface_module}},
                               validators, settings, requests);
    };
    argc -= 3;
    argv += 3;
  }
  return tools::command(argc, argv, gneiss::client_scene::register_types, std::move(importer));
}
