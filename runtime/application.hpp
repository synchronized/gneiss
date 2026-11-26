// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/engine/core/meta/registry_fwd.hpp>

namespace gneiss::host {
int run_runtime_application(int argc, char** argv, const gneiss::meta::registry_ref& registry);
}
