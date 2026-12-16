// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once

namespace gneiss {
/// 宿主生命周期阶段与启动结果。
enum class application_phase { idle, starting, ready, stopping, stopped };
enum class start_result { ready, invalid_state, invalid_config, registration_failed, cancelled };
}
