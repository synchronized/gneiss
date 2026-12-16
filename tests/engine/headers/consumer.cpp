// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/application/status.hpp>
#include <gneiss/function/audio/voice.hpp>
#include <gneiss/function/ecs/entity.hpp>
#include <gneiss/function/world/simulation.hpp>
#include <gneiss/infrastructure/asset/format.hpp>
#include <gneiss/infrastructure/asset/policy.hpp>
#include <gneiss/infrastructure/io/file.hpp>
#include <gneiss/infrastructure/vfs/mount.hpp>
#include <gneiss/resource/audio/clip.hpp>
#include <gneiss/resource/media/layout.hpp>
#include <gneiss/resource/physics/material.hpp>

#if __has_include("application/application.hpp") || __has_include("function/ecs/storage.hpp")
#error "默认装配目标泄漏了私有源码目录"
#endif
#if defined(GNEISS_NATIVE_IO) || defined(GNEISS_AUDIO_DEVICE) || defined(GNEISS_OFFLINE_AUDIO)
#error "默认装配目标泄漏了内部构建选项"
#endif

int main() {
  gneiss::simulation_config config;
  gneiss::audio_clip clip{48000, 2, 48000};
  gneiss::physics_material material{};
  if (!config.valid() || clip.block_frames() != 16384 || material.density != 1000.f ||
      gneiss::ecs::entity_id{} || gneiss::voice_id{})
    return 1;
  config.max_fixed_steps = 0;
  return config.valid() ? 2 : 0;
}
