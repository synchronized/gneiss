// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "program.h"
#include <cstdlib>
#include <iostream>
#include <source_location>

namespace {
using namespace gneiss;
using namespace asset::tools;
void check(bool ok, std::source_location at = std::source_location::current()) {
  if (!ok) {
    std::cerr << "Shader 增量构建检查失败 " << at.line() << std::endl;
    std::abort();
  }
}
}
int main(int argc, char** argv) {
  check(argc == 3);
  constexpr auto id = caors::guid::literal("768b90ac-246a-47ea-bae2-633c00fcf492");
  source_input shader{caors::guid::v5(id, "source"),
                      id,
                      R"(
import palette;
[shader("vertex")]
float4 vs(uint i : SV_VertexID) : SV_Position { return float4(float(i),0,0,1); }
[shader("fragment")]
float4 fs() : SV_Target0 { return shade(); }
)",
                      {},
                      kind::shader};
  shader_modules modules{{"palette.slang", R"(
#include "color.slangh"
public float4 shade() { return color(); }
)"},
                         {"color.slangh", "float4 color() { return float4(1,0,0,1); }"}};
  granit::shader_tools::validation_tools tools{argv[1], argv[2]};
  cooker session{build_generation(),
                 [&](const source_input& in) { return plan_slang(in, modules, tools); }};
  auto build = [&](std::uint64_t revision) { return session.cook({&shader, 1}, {}, revision); };
  auto first = build(1);
  check(bool(first));
  modules["unused.slang"] = "invalid {";
  auto again = build(2);
  check(again && first->products == again->products);
  auto red = modules.at("color.slangh");
  auto frozen = plan_slang(shader, modules, tools);
  check(bool(frozen));
  modules.erase("color.slangh");
  check(!build(3));
  auto old = frozen->compile();
  check(old && !old->view().empty());
  modules["color.slangh"] = "float4 color() { return float4(0,1,0,1); }";
  auto changed = build(3);
  check(changed && changed->products != first->products);
  auto product = changed->products.at({id, 0});
  check(product->digests != first->products.at({id, 0})->digests);
  modules["color.slangh"] = red;
  auto restored = build(4);
  check(restored && restored->products == first->products);
  tools.revision = *caors::sha256(std::as_bytes(std::span{red}));
  auto upgraded = build(5);
  check(upgraded &&
        upgraded->products.at({id, 0})->fingerprint != first->products.at({id, 0})->fingerprint);
}
