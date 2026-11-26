// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/engine/core/meta/registry_fwd.hpp>

namespace gneiss::host {

/** 解析宿主启动参数、装配服务并运行 Editor；异常转换为进程退出码。 */
[[nodiscard]] int run_editor_application(int argc, char** argv,
                                         const gneiss::meta::registry_ref& registry) noexcept;

} // namespace gneiss::host
