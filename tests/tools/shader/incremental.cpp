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
  cooker session{build_generation(), [&](const source_input& in, const shader_requests& requests) {
                   return plan_slang(in, modules, tools, {}, requests);
                 }};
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
  identities settings{shader.source_id, 1, {{"shader", {id}}}, {{"lit", {"vs", "fs"}}}};
  auto mode = caors::guid::v5(id, "mode");
  settings.features[mode] = {"Mode", "MODE", 0, {{0, 0}, {1, 9}}, {"lit"}};
  auto plan = [&] { return plan_slang(shader, modules, tools, settings); };
  auto original = plan();
  check(bool(original));
  auto stale = settings;
  stale.source = caors::guid::v5(id, "other");
  auto foreign = plan_slang(shader, modules, tools, stale);
  stale = settings;
  stale.entries.at("shader").removed = true;
  auto removed = plan_slang(shader, modules, tools, stale);
  shader_requests requests{{"lit", {{{mode, 1}}}}};
  auto requested = [&] { return plan_slang(shader, modules, tools, settings, requests); };
  auto valid = requested();
  check(valid && valid->fingerprint == original->fingerprint);
  requests["missing"] = requests.at("lit");
  auto missing = requested();
  requests.erase("missing");
  requests["lit"].insert({{mode, 2}});
  auto invalid = requested();
  check(!foreign && !removed && !missing && !invalid);
  auto conditional = shader;
  conditional.json =
      "#ifdef MODE\n#if MODE == 9\n#include \"extra.slangh\"\n#endif\n#endif\n" + shader.json;
  auto cache = std::make_shared<granit::shader_tools::program_cache>(4);
  auto variants = [&] { return plan_slang(conditional, modules, tools, settings, {}, cache); };
  check(!variants());
  modules["extra.slangh"] = "static const int extra = 1;";
  auto variant = variants();
  check(variant && variant->compile());
  auto warm = variants();
  check(warm && warm->compile());
  modules.erase("extra.slangh");
  check(!variants());
  settings.features.at(mode).fallback = 1;
  auto modified = plan();
  check(modified && original->fingerprint != modified->fingerprint);
  settings.features.at(mode).fallback = 2;
  check(!plan());
  settings.features.at(mode).fallback = 0;
  auto second = caors::guid::v5(id, "second");
  settings.features[second] = {"Other", "OTHER", 0, {{0, 0}, {1, 1}}, {"lit"}};
  auto both = plan();
  check(both && both->fingerprint != original->fingerprint);
  for (std::uint32_t i = 2; i <= 32; ++i)
    settings.features.at(second).domain.emplace(i, i);
  check(!plan());
  auto upgraded = build(5);
  check(upgraded &&
        upgraded->products.at({id, 0})->fingerprint != first->products.at({id, 0})->fingerprint);
}
