// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "identity.h"
#include <fstream>
#include <granit/shader_tools/library.h>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
namespace st = granit::shader_tools;
using granit::gpu::shader_format;

std::string read(const fs::path& file, std::size_t limit) {
  auto size = fs::file_size(file);
  if (!size || size > limit)
    throw std::runtime_error("文件长度超出范围");
  std::ifstream input(file, std::ios::binary);
  std::string text(static_cast<std::size_t>(size), '\0');
  if (!input.read(text.data(), static_cast<std::streamsize>(size)) || input.peek() != EOF ||
      text.find('\0') != text.npos)
    throw std::runtime_error("读取源码或身份文件失败");
  return text;
}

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
  if (argc != 5 || fs::path(argv[1]).extension() != ".slang" ||
      fs::path(argv[2]).extension() != ".grshlib") {
    std::cerr << "gneiss_shader_cook input.slang output.grshlib spirv-val tint\n";
    return 2;
  }
  auto ids = gneiss::asset::tools::parse_identities(read(std::string(argv[1]) + ".meta", 1u << 20));
  if (!ids || !ids->entries.contains("shader") || ids->entries.at("shader").removed)
    throw std::runtime_error("缺少有效的 shader 身份");
  auto bytes = cook(read(argv[1], 16u << 20), ids->entries.at("shader").asset.string(),
                    {fs::absolute(argv[3]), fs::absolute(argv[4])});
  publish(argv[2], bytes);
  return 0;
} catch (const std::exception& e) {
  std::cerr << argv[1] << ": " << e.what() << '\n';
  return 1;
}
