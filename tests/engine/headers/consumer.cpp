// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/application/application.h>
#include <gneiss/application/status.h>
#include <gneiss/function/audio/voice.h>
#include <gneiss/function/ecs/entity.h>
#include <gneiss/function/ecs/entity_store.h>
#include <gneiss/function/ecs/scheduler.h>
#include <gneiss/function/scene/scene_instance.h>
#include <gneiss/function/transform/hierarchy.h>
#include <gneiss/function/world/simulation.h>
#include <gneiss/function/world/world.h>
#include <gneiss/infrastructure/asset/format.h>
#include <gneiss/infrastructure/asset/policy.h>
#include <gneiss/infrastructure/io/types.h>
#include <gneiss/infrastructure/vfs/mount.h>
#include <gneiss/resource/audio/clip.h>
#include <gneiss/resource/media/layout.h>
#include <gneiss/resource/media/material.h>
#include <gneiss/resource/media/material_io.h>
#include <gneiss/resource/physics/material.h>
#include <gneiss/resource/scene/document.h>

#if __has_include("resource/scene/graph_codec.h") || __has_include("application/application.hpp")
#error "默认装配目标泄漏了私有源码目录"
#endif
#if defined(GNEISS_NATIVE_IO) || defined(GNEISS_AUDIO_DEVICE) || defined(GNEISS_OFFLINE_AUDIO)
#error "默认装配目标泄漏了内部构建选项"
#endif

namespace {
struct move_parent {
  void update(gneiss::ecs::query<gneiss::local_transform> poses) {
    poses.each([](gneiss::ecs::entity_id, auto& pose) { pose.translation.x += 1; });
  }
};
}

int main() {
  gneiss::simulation_config config;
  gneiss::audio_clip clip{48000, 2, 48000};
  gneiss::material surface;
  if (gneiss::encode_material(surface) || !surface.base.empty() || !surface.overrides.empty())
    return 5;
  gneiss::physics_material material{};
  if (!config.valid() || clip.block_frames() != 16384 || material.density != 1000.f ||
      gneiss::ecs::entity_id{} || gneiss::voice_id{})
    return 1;
  config.max_fixed_steps = 0;
  if (config.valid())
    return 2;
  gneiss::application app;
  if (app.start() != gneiss::start_result::ready)
    return 3;
  auto* project = app.project();
  gneiss::world* world = project ? project->create_world() : nullptr;
  const bool ok = world && project->owns(*world) && project->reflection() && [&] {
    auto& data = world->entities();
    gneiss::scene::scene_asset scene;
    auto& address = scene.objects.emplace_back().address;
    address.object_id = caors::guid::literal("23748ace-a2a1-4861-8052-fafca9c8c7f1");
    gneiss::scene::author_documents docs;
    docs[address.object_id].contents.objects = scene.objects;
    auto resolution = gneiss::scene::resolve_overrides(docs, address.object_id);
    if (!resolution || resolution->has_conflicts() || !resolution->diagnostics().empty() ||
        resolution->objects() != scene.objects ||
        resolution->query({{address, address.object_id}, {}})) {
      return false;
    }
    auto pending = gneiss::scene::prepared::prepare(*project, *world, scene);
    if (!pending || !pending->commit(data)) {
      return false;
    }
    auto live = pending->view();
    const gneiss::scene::object_reference self{gneiss::scene::reference_origin::local, address};
    if (!live.resolve(data, address, {}, self) || !live.unload(data)) {
      return false;
    }
    auto parent = data.create(), child = data.create();
    gneiss::local_transform pose;
    pose.translation.x = 1;
    if (!data.install(parent, pose) || !data.reparent(child, parent) ||
        !world->systems().add<move_parent>() || !app.tick(std::chrono::milliseconds(16)))
      return false;
    auto snapshot = gneiss::hierarchy::read(data, child);
    return snapshot && snapshot->parent() == parent && snapshot->matrix()[3].x == 2;
  }();
  app.request_stop();
  while (app.phase() != gneiss::application_phase::stopped)
    app.poll();
  return ok ? 0 : 4;
}
