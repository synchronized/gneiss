// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "service.h"
#include <algorithm>
#include <caors/profiling/profiling.h>
#include <cmath>
#include <granit/standard/material/surface.h>
#include <set>

namespace gneiss::rendering {
namespace gpu = granit::gpu;
service::~service() {
  if (active_)
    stop(*active_);
}
service::binding service::attach(std::stop_token stop) {
  if (stop.stop_requested() || epoch_ == UINT64_MAX)
    return {};
  granit::rendering::scene scene{2};
  if (scene.replace({epoch_ + 1, 0}, {}).failed())
    return {};
  auto key = std::make_shared<const binding_tag>(binding_tag{std::move(stop)});
  scenes_.emplace(key, world_scene{std::move(scene)});
  ++epoch_;
  return key;
}
bool service::detach(const binding& key) { return scenes_.erase(key) != 0; }
namespace render = granit::rendering;
std::optional<render::sync_point> service::applied(const binding& channel) const {
  auto it = scenes_.find(channel);
  if (it == scenes_.end() || channel->stop.stop_requested())
    return {};
  return it->second.scene.applied();
}

std::optional<service::mesh_resources::target>
service::mesh_resources::slot(render::sync_point point, const extract::mesh_pose& pose,
                              std::size_t index) const {
  const auto& refs = pose.resources;
  auto shape = meshes.find(refs.geometry.id());
  if (!point.epoch || !pose.source || pose.renderer.entity != pose.source ||
      !pose.renderer.instance || shape == meshes.end() || index > refs.additional_surfaces.size() ||
      index >= shape->second.levels.back().resident->material_slots())
    return {};
  auto ref = index ? refs.additional_surfaces[index - 1] : refs.surface;
  if (ref.empty())
    return {};
  return target{
      point.epoch, shape->second.installation, pose.renderer, refs.geometry.id(), ref.id(), index};
}

namespace {
render::forward_layout_issue layout_issue(const auto& source, const render::material& binding) {
  auto count = binding.definition().resource_parameters().size();
  auto inputs = count == 0   ? render::forward_inputs::basic
                : count == 2 ? render::forward_inputs::textured
                : count == 8 ? render::forward_inputs::mapped_no_normal
                             : render::forward_inputs::mapped;
  return render::check_forward_layout(source, inputs);
}
}

render::forward_layout_issue
service::mesh_resources::check_layout(caors::guid mesh, std::size_t index,
                                      const render::material& binding) const {
  auto shape = meshes.find(mesh);
  if (shape == meshes.end() || !render::standard_surface::matches(binding.definition()))
    return render::forward_layout_issue::invalid_layout;
  for (const auto& level : shape->second.levels) {
    if (!level.resident)
      continue;
    if (index >= level.resident->material_slots())
      return render::forward_layout_issue::invalid_layout;
    for (const auto& part : level.resident->primitives())
      if (part.material_slot == index) {
        auto issue = layout_issue(part.source, binding);
        if (issue != render::forward_layout_issue::none)
          return issue;
      }
  }
  return render::forward_layout_issue::none;
}

render::scene_result<void> service::apply_meshes(const binding& channel, render::sync_point next,
                                                 std::span<const extract::mesh_pose> changed,
                                                 std::span<const ecs::entity_id> removed,
                                                 const mesh_resources& ready,
                                                 std::span<const slot_binding> local) {
  auto result = submit_meshes(channel, next, changed, removed, ready, local, submission::delta);
  if (!result)
    return caors::unexpected{result.error()};
  return {};
}

render::scene_result<std::size_t> service::sync_meshes(const binding& owner,
                                                       std::span<const extract::mesh_pose> all,
                                                       const mesh_resources& ready,
                                                       std::span<const slot_binding> local) {
  auto next = applied(owner);
  if (!next)
    return caors::unexpected{render::scene_issue::invalid_epoch};
  if (next->sequence == UINT64_MAX)
    return restore_meshes(owner, all, ready, local);
  ++next->sequence;
  return submit_meshes(owner, *next, all, {}, ready, local, submission::reconcile);
}

render::scene_result<std::size_t> service::restore_meshes(const binding& owner,
                                                          std::span<const extract::mesh_pose> all,
                                                          const mesh_resources& ready,
                                                          std::span<const slot_binding> local) {
  auto current = applied(owner);
  if (!current)
    return caors::unexpected{render::scene_issue::invalid_epoch};
  if (epoch_ == UINT64_MAX)
    return caors::unexpected{render::scene_issue::exhausted};
  return submit_meshes(owner, *current, all, {}, ready, local, submission::restore);
}

render::scene_result<std::size_t>
service::submit_meshes(const binding& channel, render::sync_point next,
                       std::span<const extract::mesh_pose> changed,
                       std::span<const ecs::entity_id> removed, const mesh_resources& ready,
                       std::span<const slot_binding> local, submission mode) {
  const bool restore = mode == submission::restore;
  using issue = render::scene_issue;
  auto scene = scenes_.find(channel);
  if (scene == scenes_.end() || channel->stop.stop_requested() ||
      scene->second.scene.applied().epoch != next.epoch) {
    return caors::unexpected{issue::invalid_epoch};
  }
  std::map<std::pair<ecs::entity_id, std::size_t>, const slot_binding*> overrides;
  for (const auto& entry : local)
    if (!overrides.emplace(std::pair{entry.target.renderer.entity, entry.target.index}, &entry)
             .second)
      return caors::unexpected{issue::invalid_object};
  auto& ids = scene->second.meshes;
  std::set<ecs::entity_id> seen;
  std::vector<render::change> changes;
  std::vector<ecs::entity_id> retired(removed.begin(), removed.end());
  std::vector<render::object> snapshot;
  if (restore)
    snapshot.reserve(changed.size());
  if (mode == submission::delta)
    changes.reserve(changed.size() + removed.size());
  for (auto id : removed) {
    auto found = ids.find(id);
    if (found == ids.end() || !seen.insert(id).second) {
      return caors::unexpected{issue::invalid_id};
    }
    changes.push_back({render::operation::remove, found->second, {}});
  }
  auto& baseline = scene->second.baseline;
  decltype(world_scene::baseline) pending;
  decltype(world_scene::meshes) additions;
  std::vector<render::object_id*> created;
  // 连续未变化的实体复用临时存储，只有实际提交的对象才转移所有权。
  caors::vector<render::material> materials;
  mesh_state state{};
  for (const auto& item : changed) {
    if (!item.source || !seen.insert(item.source).second) {
      return caors::unexpected{issue::invalid_id};
    }
    auto shape = ready.meshes.find(item.resources.geometry.id());
    if (item.resources.geometry.empty() || shape == ready.meshes.end())
      return caors::unexpected{issue::invalid_object};
    materials.clear();
    auto bind = [&](asset::ref<material> ref) {
      if (!overrides.empty()) {
        const auto index = materials.size();
        auto it = overrides.find({item.source, index});
        if (it != overrides.end()) {
          const auto& entry = *it->second;
          if (ready.slot(next, item, index) != entry.target ||
              !render::standard_surface::matches(entry.binding.definition()))
            return false;
          materials.push_back(entry.binding);
          overrides.erase(it);
          return true;
        }
      }
      auto found = ready.materials.find(ref.id());
      if (ref.empty() || found == ready.materials.end() ||
          !render::standard_surface::matches(found->second.definition()))
        return false;
      materials.push_back(found->second);
      return true;
    };
    if (!bind(item.resources.surface))
      return caors::unexpected{issue::invalid_object};
    for (auto ref : item.resources.additional_surfaces)
      if (!bind(ref))
        return caors::unexpected{issue::invalid_object};
    const auto& geometry = shape->second;
    auto radius = geometry.radius;
    state.palette = {};
    if (auto it = ready.deformed.find(item.source); it != ready.deformed.end()) {
      const auto& [binding, palette, bounds] = it->second;
      if (geometry.levels.size() != 1 || ready.slot(next, item, 0) != binding || !palette.size() ||
          !(bounds > 0) || !std::isfinite(bounds))
        return caors::unexpected{issue::invalid_object};
      state.palette = palette;
      radius = bounds;
    }
    state.world = item.world;
    state.renderer = item.renderer;
    state.geometry = item.resources.geometry.id();
    state.installation = geometry.installation;
    state.radius = radius;
    state.levels.clear();
    state.materials.clear();
    for (const auto& level : geometry.levels)
      state.levels.emplace_back(level.distance,
                                level.resident ? level.resident->primitives().data() : nullptr);
    for (const auto& m : materials)
      state.materials.push_back({m.group(), m.revision(), m.alpha(), m.sidedness(), m.discarded()});
    if (mode == submission::reconcile) {
      auto old = baseline.find(item.source);
      if (old != baseline.end() && old->second == state)
        continue;
    }
    pending.emplace(item.source, std::move(state));
    for (const auto& level : geometry.levels) {
      if (!level.resident)
        continue;
      if (level.resident->material_slots() != materials.size())
        return caors::unexpected{issue::invalid_object};
      for (const auto& part : level.resident->primitives()) {
        if (bool(part.source.required_joints()) != bool(pending.at(item.source).palette.size()) ||
            !part.source.valid_for(device_) ||
            layout_issue(part.source, materials[part.material_slot]) !=
                render::forward_layout_issue::none)
          return caors::unexpected{issue::invalid_object};
      }
    }
    // 同一实体卸下再装的组件是新代理，不能沿用旧对象身份。
    auto found = ids.find(item.source);
    if (!restore && found != ids.end() &&
        baseline.at(item.source).renderer.instance != item.renderer.instance) {
      retired.push_back(item.source);
      changes.push_back({render::operation::remove, found->second, {}});
      found = ids.end();
    }
    auto& object = restore ? snapshot.emplace_back() : changes.emplace_back().value;
    object.materials = std::move(materials);
    if (!restore && found != ids.end()) {
      changes.back().op = render::operation::update;
      changes.back().id = found->second;
    } else {
      created.push_back(&additions[item.source]);
    }
    for (int c = 0; c < 4; ++c) {
      for (int r = 0; r < 4; ++r) {
        object.world[c][r] = item.world[c][r];
      }
    }
    // 用 AᵀA 的绝对行和上界覆盖层级非均匀缩放产生的剪切。
    float bound = 0;
    for (int i = 0; i < 3; ++i) {
      float row = 0;
      for (int j = 0; j < 3; ++j) {
        row += std::abs(glm::dot(caors::vec3(item.world[i]), caors::vec3(item.world[j])));
      }
      bound = std::max(bound, row);
    }
    const auto& center = item.world[3];
    object.bounds = caors::math::sphere{{center.x, center.y, center.z}, radius * std::sqrt(bound)};
    object.levels = geometry.levels;
    object.pose = pending.at(item.source).palette;
  }
  if (!overrides.empty())
    return caors::unexpected{issue::invalid_object};
  if (mode == submission::reconcile) {
    for (const auto& [source, id] : ids) {
      if (!seen.contains(source)) {
        retired.push_back(source);
        changes.push_back({render::operation::remove, id, {}});
      }
    }
    if (changes.empty())
      return std::size_t{0};
  }
  // 对象身份由 apply 返回。先用无效身份预分配节点，避免提交后分配失败使两个索引分离。
  auto& versions = scene->second.versions;
  using node = decltype(world_scene::versions)::node_type;
  std::vector<node> nodes;
  if (!created.empty()) {
    versions.reserve(versions.size() + created.size());
    nodes.reserve(created.size());
    for (std::size_t i = 0; i < created.size(); ++i) {
      auto slot = versions.try_emplace(render::object_id{}).first;
      nodes.push_back(versions.extract(slot));
    }
  }
  auto result = restore ? scene->second.scene.replace({epoch_ + 1, 0}, snapshot)
                        : scene->second.scene.apply(next, changes);
  if (!result) {
    return caors::unexpected{result.error()};
  }
  // 已提交的旧版本只由仍在使用它的读者保活，服务不占用下一次发布所需的槽。
  scene->second.published.reset();
  if (restore) {
    ++epoch_;
    versions.clear();
    ids.clear();
    baseline.clear();
    scene->second.views.clear();
  }
  // 所有节点在提交前分配。Granit 成功后按创建顺序填回身份。
  for (std::size_t i = 0; i < created.size(); ++i) {
    *created[i] = (*result)[i];
    nodes[i].key() = *created[i];
    versions.insert(std::move(nodes[i]));
  }
  for (auto id : retired) {
    versions.erase(ids.at(id));
    baseline.erase(id);
    ids.erase(id);
  }
  ids.merge(additions);
  for (const auto& [source, submitted] : pending) {
    versions.at(ids.at(source)) = ready.meshes.at(submitted.geometry).version;
    baseline.erase(source);
  }
  baseline.merge(pending);
  return restore ? snapshot.size() : changes.size();
}

render::scene_result<render::snapshot> service::publish(const binding& channel) {
  auto it = scenes_.find(channel);
  if (it == scenes_.end() || channel->stop.stop_requested())
    return caors::unexpected{render::scene_issue::invalid_epoch};
  auto& entry = it->second;
  if (entry.published)
    return *entry.published;
  auto snapshot = entry.scene.publish();
  if (snapshot)
    entry.published = *snapshot;
  return snapshot;
}

render::material_result<std::vector<service::mesh_level>>
service::begin_forward(const binding& channel, const observation& input,
                       const render::forward_renderer& renderer) {
  auto it = scenes_.find(channel);
  if (it == scenes_.end() || channel->stop.stop_requested())
    return caors::unexpected{render::material_issue::stale};
  if (!input.id)
    return caors::unexpected{render::material_issue::invalid_parameter};
  auto& entry = it->second;
  auto snapshot = publish(channel);
  if (!snapshot)
    return caors::unexpected{snapshot.error() == render::scene_issue::capacity
                                 ? render::material_issue::not_ready
                                 : render::material_issue::allocation_failed};
  render::view view;
  if (!view.consume(std::move(*snapshot), input.camera, input.extent))
    return caors::unexpected{render::material_issue::invalid_parameter};
  std::vector<mesh_level> desired;
  std::map<const mesh*, std::bitset<15>> requested;
  const auto objects = view.objects().source()->objects();
  for (const auto& demand : view.objects().visible()) {
    const auto& object = objects[demand.index];
    if (demand.desired + 1 >= object.value.levels.size()) {
      continue;
    }
    auto found = entry.versions.find(object.id);
    if (found == entry.versions.end() || demand.desired >= 15) {
      return caors::unexpected{render::material_issue::stale};
    }
    const auto& version = found->second;
    if (!version) {
      return caors::unexpected{render::material_issue::stale};
    }
    const auto& source = *version;
    auto& levels = requested[source.get()];
    if (!levels.test(demand.desired)) {
      levels.set(demand.desired);
      desired.emplace_back(source, demand.desired, mesh_priority::visible, input.importance);
    }
  }
  auto [slot, created] = entry.views.try_emplace(input.id);
  auto& state = slot->second;
  auto area = state.viewport;
  if (!area || area->width != input.extent.width || area->height != input.extent.height)
    area = std::make_shared<const gpu::pixel_extent>(input.extent);
  auto result =
      renderer.begin(device_, state.forward, {view, input.sun, input.shadows, input.exposure});
  if (!result) {
    if (created) {
      entry.views.erase(slot);
    }
    return caors::unexpected{result.error()};
  }
  state.viewport = std::move(area);
  state.camera = input.camera;
  state.point = entry.scene.applied();
  return desired;
}
std::optional<render::material_result<render::forward_recipe>>
service::take_forward(const binding& channel, std::uint64_t id) {
  auto it = scenes_.find(channel);
  if (it != scenes_.end() && !channel->stop.stop_requested()) {
    auto& views = it->second.views;
    if (auto slot = views.find(id); slot != views.end())
      return slot->second.forward.try_take(device_);
  }
  return caors::unexpected{render::material_issue::stale};
}
bool service::release_view(const binding& channel, std::uint64_t id) {
  auto it = scenes_.find(channel);
  return it != scenes_.end() && it->second.views.erase(id) != 0;
}

render::pick_result<service::pick> service::begin_pick(const binding& channel,
                                                       std::uint64_t view_id,
                                                       render::pick_point pixel,
                                                       const gpu::shader_library& library) {
  using issue = render::pick_issue;
  auto found = scenes_.find(channel);
  if (found == scenes_.end() || channel->stop.stop_requested())
    return caors::unexpected{issue::stale_object};
  auto& entry = found->second;
  auto it = entry.views.find(view_id);
  if (it == entry.views.end() || !entry.published || it->second.point != entry.published->applied())
    return caors::unexpected{issue::stale_object};
  const auto& state = it->second;
  auto extent = *state.viewport;
  if (pixel.x >= extent.width || pixel.y >= extent.height)
    return caors::unexpected{issue::invalid_parameter};
  render::view frame;
  if (!frame.consume(*entry.published, state.camera, extent))
    return caors::unexpected{issue::invalid_parameter};
  auto draws = render::draw_list::collect(device_, frame.objects());
  if (!draws)
    return caors::unexpected{issue::incompatible};
  auto request =
      render::pick_request::begin(device_, library, *draws, frame.view_projection(), extent, pixel);
  if (!request)
    return caors::unexpected{request.error()};
  pick result;
  result.channel_ = channel;
  result.viewport_ = state.viewport;
  result.data_.emplace(pick::readback{std::move(*request), {}});
  for (const auto& [entity, id] : entry.meshes)
    result.data_->sources.emplace(id, entry.baseline.at(entity).renderer);
  return result;
}

std::optional<render::pick_result<std::optional<ecs::stamp>>> service::take_pick(pick& pending) {
  using issue = render::pick_issue;
  using result = render::pick_result<std::optional<ecs::stamp>>;
  if (!pending.data_)
    return result{caors::unexpected{issue::consumed}};
  auto it = scenes_.find(pending.channel_);
  if (it == scenes_.end() || pending.viewport_.expired() ||
      pending.channel_->stop.stop_requested()) {
    pending.data_.reset();
    return result{caors::unexpected{issue::stale_object}};
  }
  auto& entry = it->second;
  auto ready = pending.data_->request.try_take(device_, entry.scene);
  if (!ready)
    return {};
  auto data = std::move(*pending.data_);
  pending.data_.reset();
  if (!*ready)
    return result{caors::unexpected{ready->error()}};
  if (!**ready)
    return result{std::optional<ecs::stamp>{}};
  auto hit = data.sources.find(***ready);
  if (hit == data.sources.end())
    return result{caors::unexpected{issue::invalid_id}};
  auto current = entry.meshes.find(hit->second.entity);
  if (current == entry.meshes.end() || current->second != hit->first)
    return result{caors::unexpected{issue::stale_object}};
  return result{std::optional{hit->second}};
}

std::optional<gpu::capture_id> service::start() {
  if (active_ || !device_.profiling_capabilities().render)
    return {};
  auto result = device_.start_profiling({true, false, false});
  if (result.failed())
    return {};
  return active_ = result.value();
}
bool service::stop(gpu::capture_id capture) {
  if (active_ != capture || !device_.stop_profiling(capture))
    return false;
  active_.reset();
  return true;
}

std::optional<gpu::submission> service::clear(const binding& channel, gpu::texture_view_ref target,
                                              std::uint64_t frame) {
  auto it = scenes_.find(channel);
  if (it == scenes_.end() || channel->stop.stop_requested())
    return {};
  auto snapshot = it->second.scene.publish();
  if (snapshot.failed())
    return {};
  CAORS_PROFILE_SCOPE("render.prepare");
  auto encoder = device_.create_command_encoder();
  if (encoder.failed() ||
      encoder.value()
          .begin_render_pass(target, gpu::attachment_load::clear, {}, {}, "Gneiss.Clear")
          .failed() ||
      encoder.value().end_pass().failed())
    return {};
  auto commands = std::move(encoder.value()).finish();
  if (commands.failed())
    return {};
  auto result = device_.default_queue().submit(commands.value());
  if (active_ && result.observer) {
    auto& slot = pending_[cursor_++ % pending_.size()];
    if (slot)
      ++unmatched_;
    slot = association{*active_, result.observer->point(), snapshot.value().applied().epoch, frame};
  }
  return std::move(result.observer);
}

std::size_t service::collect(std::span<timing> output) {
  std::array<gpu::profile_sample, 8> samples;
  auto batch =
      device_.collect_profiles(std::span{samples}.first(std::min(samples.size(), output.size())));
  std::size_t count = 0;
  for (auto& s : std::span{samples}.first(batch.count)) {
    auto it = std::find_if(pending_.begin(), pending_.end(), [&](const auto& slot) {
      return slot && slot->capture == s.capture && slot->point == s.submission;
    });
    if (it == pending_.end() || s.kind != gpu::profile_kind::render ||
        std::string_view(s.name.data()) != "Gneiss.Clear") {
      ++unmatched_;
      continue;
    }
    auto source = **it;
    it->reset();
    if (!s.duration)
      continue;
    output[count++] = {s.capture, source.epoch, source.frame, *s.duration};
    CAORS_PROFILE_PLOT("gpu.clear_duration_ns", s.duration->count());
  }
  return count;
}
}
