// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "cook.hpp"
int main() {
  using namespace gneiss::asset::tools;
  cooker compiler{gneiss::build_generation()};
  source_input input{caors::guid::literal("ef59ceae-51ef-438f-be0a-1089738c07fa"),
                     caors::guid::literal("cec7438d-d187-4713-b6d1-2f4d89e27a07"),
                     R"({"revision":2})"};
  auto output = compiler.cook(std::span{&input, 1}, recipe{{1}}, 1);
  return output && output->products.size() == 1 ? 0 : 1;
}
