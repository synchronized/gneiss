<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Gneiss 项目适配

从对应模块的 CMake 目标追到实现、实际消费者和测试。区分 `engine/include/` 的公共接口与模块内部接口，结合 `tests/integration/` 核实跨模块行为。不要根据目录名推断依赖方向。
