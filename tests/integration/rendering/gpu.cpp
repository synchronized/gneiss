// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "render_binding.h"
#include <cstdio>
#include <cstdlib>
#include <gneiss/application/application.h>
#include <granit/gpu/texture_upload.h>
#include <thread>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <granit/gpu/surface_source.h>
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
// 隔离上传预算，窗口、绘制目标和材质缓存均在本用例完成后才创建。
struct upload_probe {
  std::array<std::byte, 64 * 64 * 4> pixels{};
  std::optional<gpu::texture_upload_request> texture;
  std::optional<service::mesh_upload> mesh;
  struct representation {
    std::optional<gpu::texture> color;
    std::optional<service::mesh_resources::geometry> shape;
    bool complete() const { return color && shape; }
  } old, candidate;
  std::optional<std::uint64_t> baseline;
  std::uint64_t single{}, peak{}, staging{};
  unsigned step{};
  static constexpr std::size_t vertices = 3 * 1024;
  static constexpr std::size_t payload = vertices * 6 * sizeof(float) + 64 * 64 * 4;

  void start(gpu::device& device, service& host) {
    pixels.front() = std::byte(step);
    gpu::borrowed_texture_upload_source source{.bytes = pixels};
    auto request = gpu::texture_upload_request::begin_borrowed(
        device,
        {.width = 64,
         .height = 64,
         .mip_levels = 1,
         .format = gpu::texture_format::rgba8_unorm,
         .usage = gpu::texture_usage::sampled | gpu::texture_usage::copy_dst},
        {&source, 1});
    CHECK(request);
    texture.emplace(std::move(*request));
    mesh.emplace(host.upload({std::vector<float>(vertices * 6, static_cast<float>(step)), 1.f}));
  }

  bool poll(gpu::device& device, service& host) {
    auto usage = [&] {
      auto stats = device.memory_usage();
      CHECK(stats);
      staging = std::max(staging, stats->staging.in_flight);
      peak = std::max(peak, stats->resources.logical);
      return *stats;
    };
    auto now = usage();
    if (!baseline) {
      baseline = now.resources.logical;
      start(device, host);
      texture->cancel();
      texture.reset();
      mesh.reset();
      return false;
    }
    if (!mesh && !texture && !candidate.complete()) {
      if (step == 3) {
        if (now.resources.logical != *baseline || now.staging.in_flight || now.resources.in_flight)
          return false;
        std::printf("upload single=%llu overlap=%llu staging=%llu\n",
                    static_cast<unsigned long long>(single),
                    static_cast<unsigned long long>(peak - *baseline),
                    static_cast<unsigned long long>(staging));
        return true;
      }
      if (now.resources.logical != *baseline + (step == 2 ? single : 0) || now.staging.in_flight)
        return false;
      start(device, host);
    }
    if (texture) {
      if (auto result = texture->try_take(device)) {
        CHECK(*result);
        candidate.color.emplace(std::move(**result));
        texture.reset();
      }
    }
    if (mesh) {
      if (auto result = mesh->poll()) {
        CHECK(*result);
        candidate.shape.emplace(std::move(**result));
        mesh.reset();
      }
    }
    now = usage();
    if (step == 0 && (now.staging.in_flight || candidate.complete())) {
      // 放弃提交后的结果，仍在执行的复制须保留目标分配。
      texture.reset();
      mesh.reset();
      candidate = {};
      auto cancelled = usage();
      CHECK(cancelled.resources.backing >= cancelled.resources.in_flight &&
            cancelled.staging.backing >= cancelled.staging.in_flight);
      if (cancelled.staging.in_flight)
        CHECK(cancelled.resources.logical > *baseline);
      ++step;
      return false;
    }
    if (!candidate.complete())
      return false;
    if (step == 1) {
      single = now.resources.logical - *baseline;
      CHECK(single >= payload);
      old = std::move(candidate);
      candidate = {};
    } else {
      CHECK(old.complete() && now.resources.logical >= *baseline + 2 * single);
      old = {};
      candidate = {};
    }
    ++step;
    return false;
  }
};

struct probe {
  upload_probe uploads;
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
  bool upload_done{};
  bool received_a{}, received_b{}, closing{}, disabled;
  bool loss{};
#ifdef __EMSCRIPTEN__
  std::optional<gpu::surface> canvas;
  bool injected{}, notified{};
  bool poll_loss() {
    if (!injected) {
      CHECK(device->query_surface(canvas->ref()));
      canvas->notify_lost();
      CHECK(!device->query_surface(canvas->ref()));
      canvas->request_close();
      // 失去目标不影响同设备独立上传。提交后再从浏览器注入设备丢失通知。
      uploads.start(*device, *renderer);
      injected = true;
    }
    if (!device->close_status().device_lost()) {
      if (!notified) {
        auto geometry = uploads.mesh->poll();
        auto color = uploads.texture->try_take(*device);
        auto memory = device->memory_usage();
        CHECK(memory);
        if (memory->staging.in_flight || geometry || color) {
          std::puts("INJECT_DEVICE_LOSS");
          notified = true;
        }
      }
      return false;
    }
    CHECK(device->error().failed());
    uploads.mesh.reset();
    uploads.texture.reset();
    if (!canvas->close_status().drained())
      return false;
    canvas.reset();
    std::puts("TARGET_DRAINED");
    shutdown();
    return false;
  }
#endif
  explicit probe(gpu::instance instance, bool disable, bool simulate)
      : root(std::move(instance)), disabled(disable), loss(simulate) {
    CHECK(app.start() == gneiss::start_result::ready);
    gpu::device_desc desc;
    desc.request_timestamps = !disabled;
#ifdef __EMSCRIPTEN__
    if (loss) {
      auto target = root.create_surface(gpu::surface_source::canvas("#target"));
      CHECK(target);
      canvas.emplace(std::move(*target));
      const std::array surfaces{canvas->ref()};
      desc.required_surfaces = surfaces;
      device_request = root.request_device(desc);
      return;
    }
#endif
    device_request = root.request_device(desc);
  }
  void submit() {
    auto& project = *app.project();
    auto* left = project.create_world();
    auto* right = project.create_world();
    CHECK(left && right && project.owns(*left) && project.owns(*right));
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
      CHECK(root.close_status().device_lost() == loss);
      CHECK(root.close_status().error().failed() == loss);
      if (loss)
        std::puts("DEVICE_LOSS_DRAINED");
      return true;
    }
    if (!device) {
      auto d = device_request.try_take();
      if (!d)
        return false;
      CHECK(d->ok());
      device.emplace(std::move(*d).value());
      renderer.emplace(*device);
    }
#ifdef __EMSCRIPTEN__
    if (loss)
      return poll_loss();
#endif
    if (!texture && !upload_done) {
      if (!uploads.poll(*device, *renderer))
        return false;
      upload_done = true;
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
    shutdown();
    return false;
  }
  void shutdown() {
    first.reset();
    second.reset();
    renderer.reset();
    view.reset();
    texture.reset();
    device.reset();
    app.request_stop();
    app.request_stop();
    root.request_close();
    root.request_close();
    closing = true;
  }
};
}
int main(int argc, char** argv) {
#ifndef __EMSCRIPTEN__
  const bool capture = argc == 2 && std::string_view(argv[1]) == "--capture";
  if (capture)
    std::this_thread::sleep_for(std::chrono::seconds{4});
#endif
  gpu::instance_desc config{};
#ifdef __EMSCRIPTEN__
  const std::array kinds{gpu::surface_kind::canvas};
  if (argc > 1 && std::string_view(argv[1]) == "--loss")
    config.presentation_sources = kinds;
#endif
  auto root = gpu::create_instance(config);
  CHECK(root.ok());
  static probe test(std::move(root).value(), argc > 1 && std::string_view(argv[1]) == "--disabled",
                    argc > 1 && std::string_view(argv[1]) == "--loss");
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
