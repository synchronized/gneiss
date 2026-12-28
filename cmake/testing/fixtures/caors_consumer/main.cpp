// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/meta/registry_builder.h>
#include <caors/serialization/cap/codec/stable_type_id.h>
#include <caors/serialization/plan_set.h>
#include <caors/version.h>

int main() {
  using identity = caors::stable_type_id;
  if (caors::get_version() != caors::k_version ||
      caors::get_version_string() != caors::k_version_string) {
    return 1;
  }
  caors::meta::registry_builder first, second;
  for (auto* builder : {&first, &second}) {
    if (builder->extend<identity>()
            .capability(caors::serialization::cap::codec::of<identity>())
            .commit()
            .failed()) {
      return 2;
    }
  }
  auto a = first.build();
  auto b = second.build();
  if (!a || !b || !a->resolve<identity>() || !b->resolve<identity>()) {
    return 3;
  }
  namespace ser = caors::serialization;
  ser::plan_set_builder builder{*a};
  if (builder.add_root<identity>(ser::plan_operation::capture).failed()) {
    return 4;
  }
  // 两代都注册了相同类型，第一代的计划只能识别本代句柄。
  auto plans = builder.build();
  if (!plans || !plans->find(a->resolve<identity>()) || plans->find(b->resolve<identity>())) {
    return 5;
  }
  return 0;
}
