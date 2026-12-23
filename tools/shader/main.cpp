// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <fstream>
#include <granit/shader_tools/compiler.h>
#include <iostream>
#include <iterator>

namespace st = granit::shader_tools;

int main(int argc, char** argv) {
  if (argc != 3 && argc != 6)
    return 2;
  std::ifstream input(argv[2], std::ios::binary);
  if (!input)
    return 1;
  std::string_view mode = argv[1];
  if (argc == 6 && mode == "compile") {
    std::string_view stage = argv[3];
    if (stage != "vertex" && stage != "fragment" && stage != "compute")
      return 2;
    auto target = stage == "vertex"     ? st::stage::vertex
                  : stage == "fragment" ? st::stage::fragment
                                        : st::stage::compute;
    std::string source{std::istreambuf_iterator<char>{input}, {}};
    auto result = st::compile_slang({"source.slang", source, target});
    if (result.failed()) {
      std::cerr << result.error().message << '\n';
      return 1;
    }
    const auto& code = result.value().spirv;
    std::ofstream output(argv[4], std::ios::binary);
    output.write(reinterpret_cast<const char*>(code.data()), code.size() * sizeof(std::uint32_t));
    output.close();
    std::ofstream web(argv[5], std::ios::binary);
    web << result.value().wgsl;
    web.close();
    return output && web ? 0 : 1;
  }
  if (argc != 3 || mode != "inspect")
    return 2;
  // 仅接收宿主已经用 spirv-val 验证的中间产物。
  input.seekg(0, std::ios::end);
  auto size = input.tellg();
  if (size <= 0 || size % 4 || size > 64 * 1024 * 1024)
    return 1;
  std::vector<std::uint32_t> words(static_cast<std::size_t>(size) / 4);
  if (!input.seekg(0).read(reinterpret_cast<char*>(words.data()), size))
    return 1;
  auto result = st::reflect_portable(words);
  if (result.failed()) {
    std::cerr << result.error().message << '\n';
    return 1;
  }
  auto& data = result.value();
  if (data.entry != "main")
    return 1;
  std::cout << R"({"entry":"main","stage":")"
            << (data.execution == st::stage::vertex     ? "vertex"
                : data.execution == st::stage::fragment ? "fragment"
                                                        : "compute")
            << R"(","workgroup":[)" << data.workgroup[0] << ',' << data.workgroup[1] << ','
            << data.workgroup[2] << R"(],"resources":[)";
  const char* sep = "";
  for (auto& r : data.resources) {
    std::cout << sep << R"({"group":)" << r.group << R"(,"binding":)" << r.binding << R"(,"kind":)"
              << static_cast<unsigned>(r.kind) << R"(,"fields":[)";
    const char* next = "";
    for (auto& f : r.fields) {
      std::cout << next << '[' << f.offset << ',' << f.size << ',' << f.count << ',' << f.stride
                << ']';
      next = ",";
    }
    std::cout << "]}";
    sep = ",";
  }
  // 反射结果通过管道交给 cook.py，在退出前显式检查写入结果。
  std::cout << "]}\n" << std::flush;
  return std::cout ? 0 : 1;
}
