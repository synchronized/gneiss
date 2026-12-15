// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include <gneiss/async/scheduler.hpp>
#if __has_include("gneiss/async/platform.hpp") || __has_include("platform.hpp")
#error "任务消费者获得了私有后端或上层模块头"
#endif
#if __has_include(<gneiss/engine/function/application/application.hpp>)
#error "任务消费者获得了私有后端或上层模块头"
#endif
#if __has_include("editor/documents/scene_edit_session.hpp")
#error "任务消费者获得了私有后端或上层模块头"
#endif
int main() { return 0; }
