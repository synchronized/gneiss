// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "material.h"
#include "tinted.h"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <source_location>

namespace {
using namespace gneiss;
using namespace asset::tools;
void check(bool ok, std::source_location at = std::source_location::current()) {
  if (!ok) {
    std::cerr << "材质校验失败 " << at.line() << std::endl;
    std::exit(EXIT_FAILURE);
  }
}
}
int main(int argc, char** argv) {
  check(argc == 3 || argc == 4);
  source_input input{caors::guid::v5(tinted::shader, "source"),
                     tinted::shader,
                     R"(
[shader("vertex")]
float4 vs(uint id : SV_VertexID) : SV_Position {
  float2 p = float2(id == 1 ? 0.75 : (id == 0 ? -0.75 : 0), id == 2 ? 0.75 : -0.75);
  return float4(p, 0, 1);
}
[[vk::binding(0,0)]] cbuffer Surface {
  float4 baseColor;
  float4 maskColor;
  float4 gainColor;
};
[shader("fragment")]
float4 fs() : SV_Target0 { return baseColor * maskColor * gainColor; }
)",
                     {},
                     kind::shader};
  auto shader = compile_slang_program(input, {}, {argv[1], argv[2]});
  check(bool(shader));
  auto definition = tinted::definition();
  auto instance = tinted::instance();
  auto resolve = [&] { return resolve_material(tinted::base, definition, instance, *shader); };
  auto values = resolve();
  if (!values)
    std::cerr << static_cast<int>(values.error().reason) << " " << values.error().field
              << std::endl;
  check(values && values->size() == 3 && std::get<caors::vec4>(values->at(tinted::tint)).r == 1);
  auto reject = [&](material_error reason,
                    std::source_location where = std::source_location::current()) {
    auto result = resolve();
    check(!result && result.error().reason == reason && result.error().template_id == tinted::base,
          where);
    definition = tinted::definition();
    instance = tinted::instance();
  };
  definition.parameters.back().name = "Renamed";
  std::swap(definition.parameters.front(), definition.parameters.back());
  check(*resolve() == *values);
  instance.overrides[tinted::mask] = definition.parameters.back().initial;
  definition.parameters.back().initial = caors::vec4{0};
  check(*resolve() == *values);
  instance.overrides.erase(tinted::mask);
  check(*resolve() != *values);
  instance.base = asset::ref<material_template>{tinted::shader};
  reject(material_error::wrong_template);
  definition.program = "missing";
  reject(material_error::wrong_program);
  definition.shader = {};
  reject(material_error::wrong_program);
  definition.parameters[0].id = {};
  reject(material_error::invalid_parameter);
  definition.parameters[0].id = tinted::gain;
  reject(material_error::invalid_parameter);
  definition.parameters[0].name = "Gain";
  reject(material_error::invalid_parameter);
  definition.parameters[0].field = "baseColor";
  reject(material_error::invalid_parameter);
  instance.overrides[tinted::shader] = 1.f;
  reject(material_error::invalid_override);
  instance.overrides[tinted::tint] = 1.f;
  reject(material_error::invalid_override);
  instance.overrides[tinted::tint] = caors::vec4{std::numeric_limits<float>::infinity()};
  reject(material_error::invalid_override);
  definition.parameters[0].field = "missing";
  reject(material_error::incompatible_layout);
  definition.parameters[0].initial = 1.f;
  reject(material_error::incompatible_layout);
  definition.parameters.erase(definition.parameters.begin());
  reject(material_error::incompatible_layout);
  auto ambiguous = *shader;
  for (auto& target : ambiguous.program.targets)
    for (auto& entry : target.entries) {
      auto& resources = entry.layout.resources;
      if (!resources.empty()) {
        auto duplicate = resources.front();
        ++duplicate.binding;
        resources.push_back(std::move(duplicate));
      }
    }
  check(!resolve_material(tinted::base, definition, instance, ambiguous));
  auto corrupt = *shader;
  for (auto& target : corrupt.program.targets)
    if (target.profile.format == granit::gpu::shader_format::wgsl)
      for (auto& entry : target.entries)
        if (entry.paired_layout && !entry.paired_layout->resources.empty())
          entry.paired_layout->resources[0].fields[0].scalar =
              granit::shader_tools::scalar_kind::uint32;
  auto bad = resolve_material(tinted::base, definition, instance, corrupt);
  check(!bad && bad.error().target == granit::gpu::shader_format::wgsl &&
        bad.error().parameter == tinted::tint);
  // 标量与向量分别从逻辑类型匹配，不能只比较字节长度。
  auto scalar_source = input;
  auto at = scalar_source.json.find("float4 gainColor");
  check(at != std::string::npos);
  scalar_source.json.replace(at, 6, "float");
  auto scalar = compile_slang_program(scalar_source, {}, {argv[1], argv[2]});
  check(bool(scalar));
  check(!resolve_material(tinted::base, definition, instance, *scalar));
  definition.parameters[1].initial = 1.f;
  instance.overrides[tinted::gain] = 0.5f;
  auto adjusted = resolve_material(tinted::base, definition, instance, *scalar);
  check(adjusted && std::get<float>(adjusted->at(tinted::gain)) == 0.5f);
  if (argc == 4) {
    auto archive = shader->archive();
    check(bool(archive));
    auto bytes = archive->view();
    std::ofstream file(argv[3], std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    file.close();
    check(bool(file));
  }
}
