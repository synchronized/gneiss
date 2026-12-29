// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "render_binding.h"
#include <cstdio>
#include <cstdlib>
#include <gneiss/application/application.h>
#include <thread>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace {
namespace gpu = granit::gpu;
using gneiss::rendering::service;
void check(bool ok, int line) {
  if (!ok) {
    std::fprintf(stderr, "GPU 检查失败 %d\n", line);
    std::abort();
  }
}
#define CHECK(x) check(bool(x), __LINE__)

}
#ifdef GNEISS_SHADER_CASES
#include "comparison.h"
#include "forward.h"
#endif
namespace {
struct probe {
#ifdef GNEISS_SHADER_CASES
  shader_test::comparison shaders;
  gneiss::world* scene{};
  std::optional<shader_test::forward_case> forward;
#endif
  gneiss::application app;
  gpu::instance root;
  gpu::device_request device_request;
  gpu::texture_request texture_request;
  gpu::texture_view_request view_request;
  std::optional<gpu::device> device;
  std::optional<gpu::texture> texture;
  std::optional<gpu::texture_view> view;
  std::optional<service> renderer;
  std::optional<gpu::submission> first, second;
  std::optional<gpu::capture_id> a, b;
  bool received_a{}, received_b{}, closing{}, disabled;
  explicit probe(gpu::instance instance, bool disable)
      : root(std::move(instance)), disabled(disable) {
    CHECK(app.start() == gneiss::start_result::ready);
    gpu::device_desc desc;
    desc.request_timestamps = !disabled;
    device_request = root.request_device(desc);
  }
  void submit() {
    auto& project = *app.project();
    auto* left = project.create_world();
    auto* right = project.create_world();
    CHECK(left && right && project.owns(*left) && project.owns(*right));
    renderer.emplace(*device);
    gneiss::render_bindings bindings(project, *renderer);
    auto first_binding = bindings.attach(*left);
    auto second_binding = bindings.attach(*right);
    CHECK(first_binding && second_binding && first_binding != second_binding);
    CHECK(!bindings.attach(*left));
    CHECK(app.tick(std::chrono::milliseconds{0}));
    a = renderer->start();
    CHECK(bool(a) == device->profiling_capabilities().render && (!disabled || !a));
    first = renderer->clear(first_binding, view->ref(), 1);
    CHECK(first && bindings.detach(*left));
    CHECK(!bindings.detach(*left));
    auto replacement = bindings.attach(*left);
    CHECK(replacement && replacement != first_binding && !renderer->applied(first_binding));
    CHECK(renderer->applied(replacement));
    left->request_stop();
    CHECK(!renderer->applied(replacement) && !renderer->clear(replacement, view->ref(), 2));
    CHECK(bindings.detach(*left));
    CHECK(!bindings.attach(*left) && !render_tasks(*left).open);
    CHECK(!renderer->clear(first_binding, view->ref(), 2));
    if (a) {
      CHECK(renderer->stop(*a));
      b = renderer->start();
      CHECK(b && a != b && !renderer->stop(*a) && device->capturing());
    }
    CHECK(app.tick(std::chrono::milliseconds{17}));
    second = renderer->clear(second_binding, view->ref(), 2);
    CHECK(second && (!b || renderer->stop(*b)));
    CHECK(bindings.detach(*right));
#ifdef GNEISS_SHADER_CASES
    scene = right;
    shaders.start(app, *right);
#endif
  }
  bool poll() {
    root.poll();
    if (closing) {
      app.poll();
      if (!root.close_status().drained() || app.phase() != gneiss::application_phase::stopped)
        return false;
      CHECK(root.close_status().error().ok());
      return true;
    }
    if (!device) {
      auto d = device_request.try_take();
      if (!d)
        return false;
      CHECK(d->ok());
      device.emplace(std::move(*d).value());
      texture_request = device->request_texture(
          {64, 64, 1, 1, gpu::texture_format::rgba8_unorm,
           gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src});
    }
    if (!texture) {
      auto t = texture_request.try_take();
      if (!t)
        return false;
      CHECK(t->ok());
      texture.emplace(std::move(*t).value());
      view_request = device->request_texture_view(texture->ref());
    }
    if (!view) {
      auto v = view_request.try_take();
      if (!v)
        return false;
      CHECK(v->ok());
      view.emplace(std::move(*v).value());
      submit();
    }
    std::array<service::timing, 1> batch;
    if (renderer->collect(batch)) {
      auto& sample = batch.front();
      if (sample.capture == a) {
        CHECK(!received_a && sample.frame == 1 && sample.scene_epoch == 1);
        received_a = true;
      } else {
        CHECK(sample.capture == b && !received_b && sample.frame == 2 && sample.scene_epoch == 2);
        received_b = true;
      }
      std::printf("frame=%llu ns=%lld\n", static_cast<unsigned long long>(sample.frame),
                  static_cast<long long>(sample.elapsed.count()));
    }
    auto stats = device->profiling_statistics();
    if (!first->status() || !second->status() || stats.pending_scopes || stats.ready_samples)
      return false;
    CHECK(first->status()->ok() && second->status()->ok());
    CHECK(!stats.saturated && !stats.capturing && !stats.invalid_samples && !stats.skipped_scopes &&
          !stats.discarded_samples && !renderer->unmatched());
    CHECK(received_a == bool(a) && received_b == bool(b) && stats.valid_samples == (a ? 2u : 0u));
#ifdef GNEISS_SHADER_CASES
    app.poll();
    if (!forward) {
      if (!shaders.poll(*scene, app.project()->assets(), *renderer, *device, view->ref()))
        return false;
      forward.emplace(*device, std::as_bytes(std::span{shader_test::standard_library}), app, *scene,
                      *renderer);
    }
    if (!forward->poll(*renderer, *scene, *device, app.project()->assets()))
      return false;
    forward.reset();
#endif
    std::puts(a ? "GPU_RESULT=timed" : "GPU_RESULT=untimed");
    first.reset();
    second.reset();
    renderer.reset();
    view.reset();
    texture.reset();
    device.reset();
    app.request_stop();
    root.request_close();
    closing = true;
    return false;
  }
};
}
int main(int argc, char** argv) {
#ifndef __EMSCRIPTEN__
  const bool capture = argc == 2 && std::string_view(argv[1]) == "--capture";
  if (capture)
    std::this_thread::sleep_for(std::chrono::seconds{4});
#endif
  auto root = gpu::create_instance();
  CHECK(root.ok());
  static probe test(std::move(root).value(), argc > 1 && std::string_view(argv[1]) == "--disabled");
#ifdef __EMSCRIPTEN__
  emscripten_set_main_loop(
      [] {
        if (test.poll()) {
          emscripten_cancel_main_loop();
          std::puts("GNEISS_GPU_DONE");
        }
      },
      0, 1);
#else
  while (!test.poll())
    std::this_thread::yield();
  if (capture)
    std::this_thread::sleep_for(std::chrono::seconds{1});
#endif
}
