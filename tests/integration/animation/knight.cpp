// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

// 固定 Knight 样本的离线对照。所有骨架空间均相对单位变换的 Rig。
#include "sampling.h"
#define CGLTF_IMPLEMENTATION
#include <algorithm>
#include <array>
#include <cgltf.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <limits>
#include <memory>
#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/blending_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <ozz/base/maths/soa_transform.h>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {
namespace anim = ozz::animation;
using raw = anim::offline::RawAnimation;
using vec = glm::dvec3;
using quat = glm::dquat;
using mat = glm::dmat4;
constexpr int count = 41;
struct local {
  vec position;
  quat rotation;
  vec scale;
};
using pose = std::array<local, count>;
using packed = std::array<ozz::math::SoaTransform, (count + 3) / 4>;
using palette = std::array<mat, count>;

void check(bool valid, int line) {
  if (!valid) {
    std::fprintf(stderr, "Knight 验证失败，行号 %d\n", line);
    std::exit(1);
  }
}
#define CHECK(expr) check((expr), __LINE__)

int joint(const cgltf_skin& skin, const cgltf_node* node) {
  auto end = skin.joints + count;
  auto it = std::find(skin.joints, end, node);
  return it == end ? -1 : static_cast<int>(it - skin.joints);
}

raw tracks(const cgltf_data& data, std::string_view name) {
  raw result;
  result.tracks.resize(count);
  result.duration = 0;
  for (auto& clip : std::span(data.animations, data.animations_count)) {
    if (name != clip.name)
      continue;
    for (auto& channel : std::span(clip.channels, clip.channels_count)) {
      auto& s = *channel.sampler;
      auto index = joint(data.skins[0], channel.target_node);
      CHECK(index >= 0 && s.interpolation == cgltf_interpolation_type_linear &&
            s.input->count == s.output->count);
      auto& track = result.tracks[index];
      for (size_t i = 0; i < s.input->count; ++i) {
        float time, v[4]{};
        CHECK(cgltf_accessor_read_float(s.input, i, &time, 1) &&
              cgltf_accessor_read_float(s.output, i, v, 4));
        result.duration = std::max(result.duration, time);
        switch (channel.target_path) {
        case cgltf_animation_path_type_translation:
          track.translations.push_back({time, {v[0], v[1], v[2]}});
          break;
        case cgltf_animation_path_type_rotation:
          track.rotations.push_back({time, {v[0], v[1], v[2], v[3]}});
          break;
        case cgltf_animation_path_type_scale:
          track.scales.push_back({time, {v[0], v[1], v[2]}});
          break;
        default:
          CHECK(false);
        }
      }
    }
  }
  CHECK(result.Validate());
  for (auto& t : result.tracks)
    CHECK(!t.translations.empty() && !t.rotations.empty() && !t.scales.empty());
  return result;
}

anim::Animation bake(const raw& source) {
  auto built = anim::offline::AnimationBuilder{}(source);
  CHECK(built != nullptr);
  ozz::io::MemoryStream bytes;
  {
    ozz::io::OArchive archive(&bytes);
    archive << *built;
  }
  CHECK(bytes.Seek(0, ozz::io::Stream::kSet) == 0);
  anim::Animation clip;
  ozz::io::IArchive archive(&bytes);
  archive >> clip;
  CHECK(clip.num_tracks() == count && clip.duration() == source.duration);
  std::printf("clip_seconds=%f archive_bytes=%zu runtime_bytes=%zu\n", clip.duration(),
              bytes.Size(), clip.size());
  return clip;
}

// 直接在未压缩的关键帧上做双精度插值。旋转使用最短弧球面插值。
template <class Keys, class Convert>
auto interpolate(const Keys& keys, double time, Convert convert) {
  auto next = std::upper_bound(keys.begin(), keys.end(), time,
                               [](double t, const auto& k) { return t < k.time; });
  if (next == keys.begin())
    return convert(keys.front().value);
  auto& prev = *(next - 1);
  if (next == keys.end())
    return convert(prev.value);
  auto a = convert(prev.value), b = convert(next->value);
  double ratio = (time - prev.time) / (next->time - prev.time);
  if constexpr (std::is_same_v<decltype(a), quat>)
    return glm::slerp(a, b, ratio);
  else
    return glm::mix(a, b, ratio);
}
pose reference(const raw& source, double ratio) {
  auto vector = [](auto v) { return vec(v.x, v.y, v.z); };
  auto rotation = [](auto r) { return glm::normalize(quat(r.w, r.x, r.y, r.z)); };
  pose result;
  double t = ratio * source.duration;
  for (int i = 0; i < count; ++i) {
    auto& track = source.tracks[i];
    result[i] = {interpolate(track.translations, t, vector),
                 interpolate(track.rotations, t, rotation), interpolate(track.scales, t, vector)};
  }
  return result;
}

struct player {
  anim::SamplingJob::Context context{count};
  packed output;
  void sample(const anim::Animation& clip, float ratio) {
    anim::SamplingJob job;
    job.animation = &clip;
    job.context = &context;
    job.ratio = ratio;
    job.output = {output.data(), output.size()};
    CHECK(job.Run());
  }
};

pose unpack(const packed& data) {
  pose out;
  for (int i = 0; i < count; ++i) {
    auto lane = [i](auto v) {
      float f[4];
      ozz::math::StorePtrU(v, f);
      return double(f[i % 4]);
    };
    auto v3 = [&](auto v) { return vec(lane(v.x), lane(v.y), lane(v.z)); };
    auto& t = data[i / 4];
    auto q = t.rotation;
    out[i] = {v3(t.translation), quat(lane(q.w), lane(q.x), lane(q.y), lane(q.z)), v3(t.scale)};
  }
  return out;
}

struct vertex {
  glm::vec3 position;
  glm::uvec4 joints;
  glm::vec4 weights;
};
struct model {
  std::array<int, count> parents;
  palette inverse;
  std::vector<vertex> vertices;
  explicit model(const cgltf_data& data) {
    auto& skin = data.skins[0];
    CHECK(skin.joints_count == count && skin.inverse_bind_matrices);
    for (int i = 0; i < count; ++i) {
      auto* parent = skin.joints[i]->parent;
      parents[i] = joint(skin, parent);
      CHECK(parents[i] < i &&
            (parents[i] >= 0 || (parent && std::string_view(parent->name) == "Rig")));
      glm::mat4 matrix;
      CHECK(cgltf_accessor_read_float(skin.inverse_bind_matrices, i, glm::value_ptr(matrix), 16));
      inverse[i] = matrix;
    }
    int parts = 0;
    for (auto& node : std::span(data.nodes, data.nodes_count)) {
      if (node.skin != &skin)
        continue;
      ++parts;
      for (auto& p : std::span(node.mesh->primitives, node.mesh->primitives_count)) {
        auto* positions = cgltf_find_accessor(&p, cgltf_attribute_type_position, 0);
        auto* indices = cgltf_find_accessor(&p, cgltf_attribute_type_joints, 0);
        auto* weights = cgltf_find_accessor(&p, cgltf_attribute_type_weights, 0);
        CHECK(positions && indices && weights);
        for (size_t i = 0; i < positions->count; ++i) {
          vertex v;
          CHECK(cgltf_accessor_read_float(positions, i, glm::value_ptr(v.position), 3));
          CHECK(cgltf_accessor_read_uint(indices, i, glm::value_ptr(v.joints), 4));
          CHECK(cgltf_accessor_read_float(weights, i, glm::value_ptr(v.weights), 4));
          double sum = 0;
          for (int lane = 0; lane < 4; ++lane) {
            CHECK(v.joints[lane] < count && v.weights[lane] >= 0);
            sum += v.weights[lane];
          }
          CHECK(std::abs(sum - 1) < 1e-4);
          vertices.push_back(v);
        }
      }
    }
    CHECK(parts == 6 && !vertices.empty());
  }
  palette matrices(const pose& input) const {
    palette result;
    for (int i = 0; i < count; ++i) {
      auto& t = input[i];
      auto m = glm::mat4_cast(t.rotation);
      m[3] = glm::dvec4(t.position, 1);
      for (int axis = 0; axis < 3; ++axis)
        m[axis] *= t.scale[axis];
      result[i] = parents[i] < 0 ? m : result[parents[i]] * m;
    }
    for (int i = 0; i < count; ++i)
      result[i] *= inverse[i];
    return result;
  }
};

vec skin_vertex(const palette& matrices, const vertex& v) {
  vec result(0);
  for (int i = 0; i < 4; ++i)
    result += vec(matrices[v.joints[i]] * glm::dvec4(v.position, 1)) * double(v.weights[i]);
  return result;
}

// 用两个可手算片段检查采样上下文相互独立，切换输入后不沿用旧缓存。
void small_case() {
  raw source;
  source.duration = 1;
  source.tracks.resize(2);
  source.tracks[0].translations = {{0, {0, 0, 0}}, {1, {4, 0, 0}}};
  source.tracks[1].translations = {{0, {0, 1, 0}}, {1, {0, 3, 0}}};
  auto a = anim::offline::AnimationBuilder{}(source);
  source.tracks[0].translations.back().value.x = -4;
  auto b = anim::offline::AnimationBuilder{}(source);
  CHECK(a && b);
  player first, second;
  first.sample(*a, .25f);
  second.sample(*a, .75f);
  // SamplingJob 使用 RcpEst 估算关键帧间隔的倒数，SSE 和标量路径的舍入不同。
  const float reciprocal = ozz::math::GetX(ozz::math::RcpEst(ozz::math::simd_float4::one()));
  std::printf("two_joint_x=%.9g reciprocal=%.9g\n", ozz::math::GetX(second.output[0].translation.x),
              reciprocal);
  CHECK(std::abs(reciprocal - 1) < 0.0005f);
  CHECK(std::abs(ozz::math::GetX(second.output[0].translation.x) - 3 * reciprocal) < 1e-5);
  second.sample(*b, .75f);
  CHECK(std::abs(ozz::math::GetX(first.output[0].translation.x) - reciprocal) < 1e-5);
  CHECK(std::abs(ozz::math::GetY(first.output[0].translation.y) - 1 - .5f * reciprocal) < 1e-5);
  CHECK(std::abs(ozz::math::GetX(second.output[0].translation.x) + 3 * reciprocal) < 1e-5);
  CHECK(std::abs(ozz::math::GetY(second.output[0].translation.y) - 1 - 1.5f * reciprocal) < 1e-5);
  // 固定版本只接受第 7 版，模拟第 6 版加载入口，确认旧片段已清空。
  ozz::io::MemoryStream stream;
  {
    ozz::io::OArchive header(&stream);
  }
  CHECK(stream.Seek(0, ozz::io::Stream::kSet) == 0);
  ozz::io::IArchive archive(&stream);
  b->Load(archive, 6);
  CHECK(b->num_tracks() == 0 && b->duration() == 0);
}

void bind_pose(const model& mesh, const cgltf_skin& skin) {
  pose rest;
  for (int i = 0; i < count; ++i) {
    auto& n = *skin.joints[i];
    CHECK(!n.has_matrix);
    rest[i] = {glm::make_vec3(n.translation), glm::make_quat(n.rotation), glm::make_vec3(n.scale)};
  }
  auto matrices = mesh.matrices(rest);
  for (int i = 0; i < count; ++i) {
    glm::mat4 world;
    cgltf_node_transform_world(skin.joints[i], glm::value_ptr(world));
    auto expected = mat(world) * mesh.inverse[i];
    for (int col = 0; col < 4; ++col)
      CHECK(glm::length(matrices[i][col] - expected[col]) < 1e-4);
  }
  double peak = 0;
  for (auto& v : mesh.vertices) {
    auto distance = glm::distance(skin_vertex(matrices, v), vec(v.position));
    CHECK(std::isfinite(distance));
    peak = std::max(peak, distance);
  }
  std::printf("bind_max=%.9g\n", peak);
  CHECK(peak < 1e-4);
}

struct errors {
  double local_max{}, matrix_max{}, vertex_max{};
  void measure(const model& mesh, const pose& expected, const pose& actual) {
    auto record = [](double& peak, double value) {
      CHECK(std::isfinite(value));
      peak = std::max(peak, value);
    };
    auto a = mesh.matrices(expected), b = mesh.matrices(actual);
    for (int i = 0; i < count; ++i) {
      auto& x = expected[i];
      auto& y = actual[i];
      record(local_max, glm::length(x.position - y.position));
      record(local_max, glm::length(x.scale - y.scale));
      record(local_max,
             std::min(glm::length(x.rotation - y.rotation), glm::length(x.rotation + y.rotation)));
      for (int j = 0; j < 4; ++j)
        record(matrix_max, glm::length(a[i][j] - b[i][j]));
    }
    for (auto& v : mesh.vertices)
      record(vertex_max, glm::distance(skin_vertex(a, v), skin_vertex(b, v)));
  }
};

void verify(const model& mesh, const raw& idle, const raw& walk, const anim::Animation& a,
            const anim::Animation& b) {
  player first, second;
  errors error;
  packed rest, mixed;
  rest.fill(ozz::math::SoaTransform::identity());
  anim::BlendingJob::Layer layers[2];
  layers[0].transform = {first.output.data(), first.output.size()};
  layers[1].transform = {second.output.data(), second.output.size()};
  anim::BlendingJob blend;
  blend.layers = ozz::make_span(layers);
  blend.rest_pose = {rest.data(), rest.size()};
  blend.output = {mixed.data(), mixed.size()};
  gneiss::animation::sampler left(count), right(count);
  std::array<glm::mat4, count> lhs, rhs;
  auto invalid = mesh.parents;
  invalid[1] = 1;
  CHECK(!left.sample(a, 0, invalid, lhs));
  CHECK(!left.sample(a, 0, mesh.parents, std::span(lhs).first(count - 1)));
  CHECK(!left.sample(a, std::numeric_limits<double>::infinity(), mesh.parents, lhs));
  double engine_error = 0;
  double separation = 0;
  for (int i = 0; i <= 120; ++i) {
    float t = i / 120.f;
    first.sample(a, t);
    second.sample(b, 1 - t);
    auto x = reference(idle, t), y = reference(walk, 1 - t);
    error.measure(mesh, x, unpack(first.output));
    error.measure(mesh, y, unpack(second.output));
    layers[0].weight = 1 - t;
    layers[1].weight = t;
    CHECK(blend.Run());
    for (int j = 0; j < count; ++j) {
      auto& p = x[j];
      auto& q = y[j];
      p.position = glm::mix(p.position, q.position, double(t));
      p.scale = glm::mix(p.scale, q.scale, double(t));
      if (glm::dot(p.rotation, q.rotation) < 0)
        q.rotation = -q.rotation;
      p.rotation = glm::normalize(p.rotation * double(1 - t) + q.rotation * double(t));
    }
    error.measure(mesh, x, unpack(mixed));
    // 两个实例改为共享同一片段，各自循环，第二个实例倒放。
    float u = t - std::floor(t), v = 0.25f - t;
    v -= std::floor(v);
    first.sample(b, u);
    second.sample(b, v);
    auto p = unpack(first.output), q = unpack(second.output);
    error.measure(mesh, reference(walk, u), p);
    error.measure(mesh, reference(walk, v), q);
    auto m = mesh.matrices(p), n = mesh.matrices(q);
    // 同窗口消费链检查实例隔离、倒放与跨循环端点的父子矩阵。
    CHECK(left.sample(b, double(t) * b.duration(), mesh.parents, lhs));
    CHECK(right.sample(b, (0.25 - double(t)) * b.duration(), mesh.parents, rhs));
    for (int joint_index = 0; joint_index < count; ++joint_index) {
      auto compare = [&](auto actual, auto expected) {
        mat transform = mat(actual) * mesh.inverse[joint_index];
        for (int col = 0; col < 4; ++col) {
          double value = glm::length(transform[col] - expected[col]);
          CHECK(std::isfinite(value));
          engine_error = std::max(engine_error, value);
        }
      };
      compare(lhs[joint_index], m[joint_index]);
      compare(rhs[joint_index], n[joint_index]);
    }
    for (auto& vertex : mesh.vertices)
      separation =
          std::max(separation, glm::distance(skin_vertex(m, vertex), skin_vertex(n, vertex)));
  }
  std::printf("vertices=%zu local_max=%.9g palette_max=%.9g vertex_max=%.9g separation=%.9g\n",
              mesh.vertices.size(), error.local_max, error.matrix_max, error.vertex_max,
              separation);
  std::printf("engine_palette_max=%.9g\n", engine_error);
  CHECK(engine_error < 1e-4);
  CHECK(separation > 0.01 && error.local_max < 0.004 && error.matrix_max < 0.008 &&
        error.vertex_max < 0.002);
}

void benchmark(const anim::Animation& clip, const raw& source) {
  player p;
  auto run = [](auto operation) {
    double sum = 0;
    constexpr int iterations = 20000;
    for (int i = 0; i < 1200; ++i)
      sum += operation((i % 120) / 120.f);
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < iterations; ++i)
      sum += operation((i % 120) / 120.f);
    auto elapsed = std::chrono::steady_clock::now() - start;
    CHECK(std::isfinite(sum) && std::abs(sum) > 1);
    std::printf("ns_per_pose=%.1f checksum=%f\n",
                std::chrono::duration<double, std::nano>(elapsed).count() / iterations, sum);
  };
  std::printf("ozz ");
  run([&](float t) {
    p.sample(clip, t);
    double sum = 0;
    for (int i = 0; i < count; ++i) {
      float lanes[4];
      ozz::math::StorePtrU(p.output[i / 4].rotation.w, lanes);
      sum += std::abs(lanes[i % 4]);
    }
    return sum;
  });
  std::printf("reference ");
  run([&](float t) {
    double sum = 0;
    for (auto& joint : reference(source, t))
      sum += std::abs(joint.rotation.w);
    return sum;
  });
}
}
int main(int argc, char** argv) {
  cgltf_options options{};
  cgltf_data* data{};
  CHECK(cgltf_parse_file(&options, "Knight.glb", &data) == cgltf_result_success);
  std::unique_ptr<cgltf_data, decltype(&cgltf_free)> owner(data, cgltf_free);
  CHECK(cgltf_load_buffers(&options, data, "Knight.glb") == cgltf_result_success);
  CHECK(cgltf_validate(data) == cgltf_result_success && data->skins_count == 1);
  model mesh(*data);
  auto idle = tracks(*data, "Idle"), walk = tracks(*data, "Walking_A");
  auto a = bake(idle), b = bake(walk);
  if (argc == 2 && std::string_view(argv[1]) == "--bench")
    benchmark(b, walk);
  else {
    small_case();
    bind_pose(mesh, data->skins[0]);
    verify(mesh, idle, walk, a, b);
  }
}
