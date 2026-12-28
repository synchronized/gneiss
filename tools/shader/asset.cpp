// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "identity.h"
#include "program.h"
#include "publish.h"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
namespace st = granit::shader_tools;
void publish(const fs::path& output, std::span<const std::byte> bytes) {
  auto id = caors::guid::v4();
  if (!id)
    throw std::runtime_error("无法分配暂存文件名");
  auto temp = output;
  temp += "." + id->string() + ".tmp";
  try {
    std::ofstream stream(temp, std::ios::binary);
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    stream.close();
    fs::rename(temp, output);
  } catch (...) {
    std::error_code ignored;
    fs::remove(temp, ignored);
    throw;
  }
}
}

int main(int argc, char** argv) try {
  namespace tools = gneiss::asset::tools;
  const bool package = argc >= 7 && std::string_view(argv[5]) == "--package";
  if ((argc < 5 || argc % 2 == 0) || fs::path(argv[1]).extension() != ".slang" ||
      (!package && fs::path(argv[2]).extension() != ".grshlib")) {
    std::cerr << "gneiss_shader_cook input.slang output.grshlib|directory spirv-val tint "
                 "[--package revision [--shader file]... [--template file]... [--material file]... "
                 "[--mesh file]... [--texture "
                 "file]...] [--module "
                 "relative-path]...\n";
    return 2;
  }
  std::uint64_t revision{};
  if (package) {
    std::string_view value = argv[6];
    auto end = value.data() + value.size();
    auto parsed = std::from_chars(value.data(), end, revision);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !revision)
      return 2;
  }
  std::vector<tools::captured> inputs;
  std::vector<tools::source_input> sources;
  std::size_t remaining = 128u << 20;
  std::map<caors::guid, tools::identities> settings;
  auto capture = [&](const fs::path& file, const std::string& role, tools::kind kind) {
    auto path = file;
    path += ".meta";
    auto meta = tools::read_input(path, 1u << 20);
    path += ".pending";
    auto source = tools::read_input(file, std::min<std::size_t>(16u << 20, remaining));
    if (!source || source->empty() ||
        (kind != tools::kind::image && source->find('\0') != source->npos) || !meta ||
        fs::exists(path))
      throw std::runtime_error("无法读取有效源码或身份文件 " + file.string());
    auto ids = tools::parse_identities(*meta);
    if (!ids || !ids->entries.contains(role) || ids->entries.at(role).removed)
      throw std::runtime_error("缺少有效身份 " + role);
    remaining -= source->size();
    inputs.push_back({file, tools::digest(*source), tools::digest(*meta)});
    auto asset = ids->entries.at(role).asset;
    sources.push_back({ids->source, asset, std::move(*source), {}, kind});
    if (kind == tools::kind::shader)
      settings.emplace(asset, std::move(*ids));
  };
  capture(argv[1], "shader", tools::kind::shader);
  st::validation_tools validators{fs::absolute(argv[3]), fs::absolute(argv[4])};
  tools::shader_modules modules;
  auto root = fs::canonical(argv[1]).parent_path();
  for (int i = package ? 7 : 5; i < argc; i += 2) {
    fs::path relative(argv[i + 1]);
    if (package && std::string_view(argv[i]) == "--shader") {
      if (relative.extension() != ".slang" || fs::canonical(relative).parent_path() != root)
        throw std::runtime_error("其他 Shader 必须位于根源码目录");
      capture(relative, "shader", tools::kind::shader);
      continue;
    }
    if (package && std::string_view(argv[i]) == "--mesh") {
      capture(relative, "mesh", tools::kind::geometry);
      continue;
    }
    if (package && std::string_view(argv[i]) == "--texture") {
      capture(relative, "texture", tools::kind::image);
      continue;
    }
    if (package && std::string_view(argv[i]) == "--template") {
      capture(relative, "material_template", tools::kind::render_template);
      continue;
    }
    if (package && std::string_view(argv[i]) == "--material") {
      capture(relative, "material", tools::kind::render_material);
      continue;
    }
    if (std::string_view(argv[i]) != "--module" || relative.empty() || relative.has_root_path() ||
        relative.generic_string().find_first_of(":\\") != std::string::npos ||
        relative.generic_string() != argv[i + 1] || relative.lexically_normal() != relative ||
        *relative.begin() == ".." ||
        (relative.extension() != ".slang" && relative.extension() != ".slangh"))
      throw std::runtime_error("模块必须是根源码目录内的规范相对路径");
    auto file = root / relative;
    if (fs::canonical(file).lexically_relative(root) != relative || !fs::is_regular_file(file))
      throw std::runtime_error("无效的模块文件");
    auto text = tools::read_input(file, std::min<std::size_t>(16u << 20, remaining));
    if (!text || text->empty() || text->find('\0') != text->npos)
      throw std::runtime_error("无法读取模块 " + relative.string());
    remaining -= text->size();
    inputs.push_back({file, tools::digest(*text), std::nullopt});
    if (!modules.emplace(relative.generic_string(), std::move(*text)).second)
      throw std::runtime_error("重复模块 " + relative.string());
  }
  auto cache = std::make_shared<st::program_cache>(64);
  auto prepare = [&](const tools::source_input& item, const tools::shader_requests& requests) {
    return tools::plan_slang(item, modules, validators, settings.at(item.asset_id), requests,
                             cache);
  };
  if (!package) {
    auto plan = prepare(sources.front(), {});
    if (!plan)
      return 1;
    auto archive = plan->compile();
    if (!archive || !tools::unchanged(inputs))
      throw std::runtime_error("编译失败或输入已变化");
    publish(argv[2], archive->view());
    return 0;
  }
  tools::cooker cooker{gneiss::build_generation(), prepare};
  auto built = cooker.cook(sources, {}, revision);
  if (!built || !tools::publish(argv[2], *built, inputs, 1))
    throw std::runtime_error("Shader 构建或分包发布失败，请检查输入与输出目录");
  return 0;
} catch (const std::exception& e) {
  std::cerr << argv[1] << ": " << e.what() << '\n';
  return 1;
}
