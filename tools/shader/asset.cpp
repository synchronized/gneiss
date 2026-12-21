// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "identity.h"
#include "publish.h"
#include <charconv>
#include <fstream>
#include <granit/shader_tools/library.h>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
namespace st = granit::shader_tools;
using granit::gpu::shader_format;

std::vector<std::byte> cook(const std::string& source, std::string_view shader,
                            st::validation_tools tools) {
  caors::sha256_hasher hash;
  if (!hash.update(std::as_bytes(std::span{source})).ok())
    throw std::runtime_error("源码摘要失败");
  // 固定虚拟路径，禁止编译器读取未声明的磁盘依赖。
  constexpr std::string_view roots[]{"source.slang"};
  auto opened = st::build_session::open(
      {hash.digest(),
       [&](std::string_view path) -> st::build_result<std::optional<std::string>> {
         if (path != roots[0])
           return std::optional<std::string>{};
         return std::optional{source};
       }},
      tools);
  if (opened.failed())
    throw std::runtime_error(opened.error().detail.message);
  constexpr shader_format formats[]{shader_format::spirv, shader_format::wgsl};
  st::target_profile targets[]{{formats[0], "portable"}, {formats[1], "portable"}};
  auto program = opened.value().compile_program(roots, targets);
  if (program.failed())
    throw std::runtime_error(program.error().detail.location + " " +
                             program.error().detail.message);
  for (auto& target : program.value().targets) {
    bool vertex = false, fragment = false;
    for (auto& entry : target.entries) {
      vertex |= entry.source.execution == st::stage::vertex;
      fragment |= entry.source.execution == st::stage::fragment;
    }
    if (!vertex || !fragment || target.entries.size() != 2)
      throw std::runtime_error("需要唯一的顶点和片元入口");
  }
  st::library_input record{shader, program.value()};
  auto archive = st::build_library({&record, 1}, formats);
  if (archive.failed())
    throw std::runtime_error(archive.error().message);
  auto encoded = st::encode_library(archive.value());
  if (encoded.failed())
    throw std::runtime_error(encoded.error().message);
  return std::move(encoded).value();
}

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
  const bool package = argc == 7 && std::string_view(argv[5]) == "--package";
  if ((!package && argc != 5) || fs::path(argv[1]).extension() != ".slang" ||
      (!package && fs::path(argv[2]).extension() != ".grshlib")) {
    std::cerr << "gneiss_shader_cook input.slang output.grshlib|directory spirv-val tint "
                 "[--package revision]\n";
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
  auto path = std::string(argv[1]) + ".meta";
  auto meta = tools::read_input(path, 1u << 20);
  auto source = tools::read_input(argv[1], 16u << 20);
  if (!source || source->empty() || source->find('\0') != source->npos || !meta ||
      fs::exists(path + ".pending"))
    throw std::runtime_error("无法读取有效源码或身份文件");
  auto ids = tools::parse_identities(*meta);
  if (!ids || !ids->entries.contains("shader") || ids->entries.at("shader").removed)
    throw std::runtime_error("缺少有效的 shader 身份");
  auto id = ids->entries.at("shader").asset;
  st::validation_tools validators{fs::absolute(argv[3]), fs::absolute(argv[4])};
  if (!package) {
    publish(argv[2], cook(*source, id.string(), validators));
    return 0;
  }
  tools::captured input{argv[1], tools::digest(*source), tools::digest(*meta)};
  tools::source_input shader{ids->source, id, std::move(*source), {}, tools::kind::shader};
  tools::cooker cooker{gneiss::build_generation(),
                       [&](const tools::source_input& item) -> tools::outcome<gneiss::io::bytes> {
                         try {
                           return gneiss::io::bytes::copy(
                               cook(item.json, item.asset_id.string(), validators));
                         } catch (const std::runtime_error& e) {
                           std::cerr << e.what() << '\n';
                           return caors::unexpected{tools::problem::invalid_input};
                         }
                       }};
  auto built = cooker.cook({&shader, 1}, {}, revision);
  if (!built || !tools::publish(argv[2], *built, {&input, 1}, 1))
    throw std::runtime_error("Shader 构建或分包发布失败，请检查输入与输出目录");
  return 0;
} catch (const std::exception& e) {
  std::cerr << argv[1] << ": " << e.what() << '\n';
  return 1;
}
