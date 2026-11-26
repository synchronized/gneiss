// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include <gneiss/engine/function/meta_registration.hpp>
#include <gneiss/engine/core/meta/registration.hpp>
#include <gneiss/engine/core/serialization/builtin_registration.hpp>
#include <gneiss/engine/resource/builtin_resource_registration.hpp>
#include <mutex>
#include <new>
namespace gneiss {
result<meta::registry_ref>
create_engine_registry(error (*register_project)(meta::registry_builder&)) {
  meta::registry_builder builder;
  auto status = serialization::register_builtin_types(builder);
  if (status.ok())
    status = register_builtin_resource_types(builder);
  if (status.ok() && register_project)
    status = register_project(builder);
  if (status.failed())
    return status;
  return builder.freeze();
}
result<meta::registry_ref> initialize_meta(meta_registration_callback callback) {
  static std::mutex mutex;
  static bool attempted = false;
  static result<meta::registry_ref> published = error::not_ready;
  const std::scoped_lock lock(mutex);
  if (attempted)
    return callback ? result<meta::registry_ref>{error::invalid_state} : published;
  attempted = true;
  // 预期失败保留终态；意外异常向执行边界传播，不允许后续调用误报成功。
  published = error::internal;

  auto registry = meta::default_registry();
  auto status = serialization::register_builtin_types(registry);
  if (status.ok())
    status = register_builtin_resource_types();
  if (status.ok() && callback)
    status = callback();
  if (status.ok())
    status = meta::freeze(registry);
  published = status.failed() ? result<meta::registry_ref>{status} : std::move(registry);
  return published;
}
}
