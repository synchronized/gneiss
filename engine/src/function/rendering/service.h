// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "lighting.h"
#include "material_binding.h"
#include "mesh_input.h"
#include <array>
#include <granit/rendering/geometry_upload.h>
#include <granit/standard/forward/forward.h>
#include <granit/standard/picking/picking.h>
#include <map>
#include <optional>
#include <span>
#include <stop_token>
#include <unordered_map>

namespace gneiss::rendering {
// 渲染宿主在设备协调线程独占服务。项目与设备必须晚于服务销毁。
class service final {
public:
  explicit service(granit::gpu::device& device) : device_(device) {}
  service(const service&) = delete;
  ~service();
  // 同设备上的请求共享准备中或已就绪的资源。设备需比请求和发布结果长寿。
  granit::rendering::material_result<material_request>
  prepare_material(const material_input& input) {
    return build_material(input, nullptr);
  }
  // 在设备线程执行。任务持有输入，服务和标准归档借用至任务结束。仅缺省的标准槽需要中性资源。
  caors::task<granit::rendering::material_result<material_request>>
  prepare_surface(material_input input, const granit::gpu::shader_library& forward);
  // 释放缓存持有的引用，已开始的请求和已发布的绑定继续有效。
  void clear_material_cache();
  // 在设备线程准备光照组。调用方保活三张输入纹理直到最后一次绘制提交。
  granit::rendering::material_result<lighting_request>
  prepare_lighting(const granit::gpu::shader_program& program, granit::gpu::texture_ref layers,
                   granit::gpu::texture_ref environment, granit::gpu::texture_ref shadow);
  struct resource_counts {
    std::uint64_t textures{}, samplers{}, surface_defaults{};
  };
  resource_counts material_allocations() const { return allocations_; }
  // 标识只保活一次绑定的身份。解绑立即撤销资格，旧包不保活场景或设备。
  struct binding_tag {
    std::stop_token stop;
  };
  using binding = std::shared_ptr<const binding_tag>;
  binding attach(std::stop_token stop);
  bool detach(const binding& channel);
  // 设备线程读取当前世界基线。变更失败不推进序号。
  std::optional<granit::rendering::sync_point> applied(const binding& channel) const;
  enum class mesh_priority { background, prefetch, visible };
  struct mesh_level {
    asset::snapshot<mesh> version;
    std::size_t index;
    mesh_priority priority{mesh_priority::visible};
    std::uint32_t importance{};
  };
  // 按角展开已驻留的一个 LOD，优先使用作者提供的法线与切线。
  struct flat_mesh {
    std::vector<float> vertices;
    float radius{};
    std::optional<mesh_level> source{};
    std::uint32_t vertex_width{6};
    std::vector<std::uint32_t> ends{};
    // 共用顶点流时，按图元隐藏无法生成的切线属性。
    std::vector<bool> missing_tangents{};
    std::vector<granit::rendering::skin_vertex> skin{};
  };
  static asset::result<flat_mesh> prepare_flat_mesh(const asset::mesh_residency& geometry,
                                                    std::size_t lod);
  static asset::result<flat_mesh> expand_mesh(const mesh& layout,
                                              std::span<const std::byte> positions,
                                              std::span<const std::byte> indices, std::size_t lod);
  class mesh_upload;
  struct mesh_resources {
    struct geometry {
      granit::rendering::mesh value;
      // 以模型原点为中心、覆盖所有顶点的局部包围球半径。
      float radius;
      std::optional<mesh_level> source;
    };
    std::map<caors::guid, granit::rendering::material> materials;
    // 只在同一资源表、场景和网格安装代内按图元序号定位。异步准备前取值。
    struct target {
      std::uint64_t epoch, installation;
      ecs::stamp renderer;
      caors::guid mesh_id, material_id;
      std::size_t index;
      bool operator==(const target&) const = default;
    };
    std::optional<target> slot(granit::rendering::sync_point point, const extract::mesh_pose& pose,
                               std::size_t index) const;
    // 单级网格的逐实例变形。持有不可变关节矩阵，提交时复核安装代与组件版本。
    struct deformation {
      target binding;
      granit::rendering::joint_palette palette;
      float radius;
    };
    std::map<ecs::entity_id, deformation> deformed;
    // 换版前检查该槽全部已驻留图元的顶点布局，包含仍在使用的粗级。
    granit::rendering::forward_layout_issue
    check_layout(caors::guid mesh, std::size_t index,
                 const granit::rendering::material& binding) const;
    bool accepts(caors::guid mesh, std::size_t index,
                 const granit::rendering::material& binding) const {
      return check_layout(mesh, index, binding) == granit::rendering::forward_layout_issue::none;
    }
    // 每个网格先安装最粗级。距离从零严格递增，缺级保留原下标。
    bool install(caors::guid id, geometry base, std::span<const float> distances);
    // 仅接纳当前固定版本的精细级。回收只撤销本表的持有，场景更新后旧快照仍可绘制。
    bool refine(geometry level);
    bool evict(const mesh_level& level);
    bool contains(caors::guid id) const { return meshes.contains(id); }
    std::size_t mesh_count() const { return meshes.size(); }
    bool remove(caors::guid id) { return meshes.erase(id) != 0; }

  private:
    friend class service;
    struct pending {
      std::optional<caors::join_handle<asset::result<flat_mesh>>> read;
      std::unique_ptr<mesh_upload> upload;
      ~pending() {
        if (read) {
          (void)read->request_cancel();
        }
      }
    };
    struct resident_mesh {
      std::uint64_t installation{};
      std::map<std::size_t, pending> jobs;
      struct detail {
        std::uint64_t read_bytes{}, vertex_bytes{};
        std::uint64_t used{}, seen{}, since{};
      };
      std::vector<detail> details;
      std::optional<asset::snapshot<mesh>> version;
      float radius{};
      caors::vector<granit::rendering::lod_level> levels;
    };
    resident_mesh* find_detail(const mesh_level& level);
    std::map<caors::guid, resident_mesh> meshes;
    std::uint64_t tick{}, installation_{};
  };
  // 设备线程发起，服务须存活至请求完成或丢弃。提交完成后交付一次网格。
  class mesh_upload {
  public:
    std::optional<granit::rendering::scene_result<mesh_resources::geometry>> poll();

  private:
    friend class service;
    mesh_upload(granit::gpu::device& device, flat_mesh data);
    granit::gpu::device& device_;
    float radius_;
    std::optional<mesh_level> source_;
    std::vector<std::uint32_t> ends_;
    std::vector<bool> missing_tangents_;
    std::optional<granit::rendering::geometry_upload_request> request_;
    granit::rendering::scene_issue failure_{granit::rendering::scene_issue::invalid_object};
  };
  mesh_upload upload(flat_mesh data) { return mesh_upload(device_, std::move(data)); }
  struct mesh_budget {
    std::size_t reads, uploads, details;
    std::uint64_t read_bytes{UINT64_MAX}, upload_bytes{UINT64_MAX}, resident_bytes{UINT64_MAX};
    std::uint32_t stable_ticks{1};
  };
  struct mesh_progress {
    std::size_t reads{}, uploads{}, cancelled{}, failed{}, pending{}, resident{};
    std::uint64_t read_bytes{}, upload_bytes{}, resident_bytes{};
    std::vector<caors::guid> changed;
  };
  // 同一世界和设备独占资源表。每轮传入所有视图的完整精细级需求，按优先级、重要度和输入顺序选择。
  // 按级数和字节数限制读取、上传和精细级驻留。新读取需持续 stable_ticks 轮。
  // 上传字节在发起设备请求时计一次，驻留仅计表内顶点。调用方重交 changed 对应的代理。
  mesh_progress stream_meshes(const task_admission& tasks, asset::manager& assets,
                              mesh_resources& ready, std::span<const mesh_level> desired,
                              mesh_budget budget);
  struct slot_binding {
    mesh_resources::target target;
    granit::rendering::material binding;
  };
  // changed 中每个实体提供完整的局部绑定，省略的槽恢复共享材质。旧目标或重复目标整批拒绝。
  // 单网格通道，每实体一个代理。未列出的实体保留，资源换版时重交受影响的代理。
  granit::rendering::scene_result<void>
  apply_meshes(const binding& channel, granit::rendering::sync_point next,
               std::span<const extract::mesh_pose> changed, std::span<const ecs::entity_id> removed,
               const mesh_resources& ready, std::span<const slot_binding> local = {});

  // 完整网格集合，缺席即移除。返回实际提交的操作数，无变化时保持同步点。
  granit::rendering::scene_result<std::size_t>
  sync_meshes(const binding& owner, std::span<const extract::mesh_pose> all,
              const mesh_resources& ready, std::span<const slot_binding> local = {});

  // 断序无法补齐时用完整集合重建基线。局部绑定按当前代验证，成功后须重新取目标。
  granit::rendering::scene_result<std::size_t>
  restore_meshes(const binding& owner, std::span<const extract::mesh_pose> all,
                 const mesh_resources& ready, std::span<const slot_binding> local = {});

  // 同一应用进度下的视图共享只读快照。槽满只重试发布，不能重新提交变更。
  granit::rendering::scene_result<granit::rendering::snapshot> publish(const binding& channel);
  struct observation {
    std::uint64_t id;
    granit::gpu::pixel_extent extent;
    granit::rendering::camera camera;
    granit::rendering::directional_light sun;
    granit::rendering::shadow_settings shadows;
    granit::rendering::manual_exposure exposure;
    std::uint32_t importance{};
  };
  // 同一世界的非零视图编号独占阴影缓存。换配置前释放视图。只在开始时读取当前快照。
  // 成功时返回本视图所需的精细级（包含已驻留级），同一快照的同级需求合并。反馈不持有设备对象。
  granit::rendering::material_result<std::vector<mesh_level>>
  begin_forward(const binding& channel, const observation& input,
                const granit::rendering::forward_renderer& renderer);
  // 空表示等待。配方由调用方追加输出并提交。释放视图或解绑世界会撤销未取出的结果。
  std::optional<granit::rendering::material_result<granit::rendering::forward_recipe>>
  take_forward(const binding& channel, std::uint64_t id);
  bool release_view(const binding& channel, std::uint64_t id);

  // 请求只持有提交时的身份表与 Granit 回读。销毁请求放弃结果，设备仍须推进。
  class pick {
    friend class service;
    binding channel_;
    std::weak_ptr<const granit::gpu::pixel_extent> viewport_;
    struct readback {
      granit::rendering::pick_request request;
      std::unordered_map<granit::rendering::object_id, ecs::stamp> sources;
    };
    std::optional<readback> data_;
    pick() = default;

  public:
    pick(pick&&) = default;
    pick& operator=(pick&&) = default;
  };
  // 从刚开始的视图取得投影和物理尺寸。若场景已前进，须等待下一次有效视图。
  granit::rendering::pick_result<pick> begin_pick(const binding& channel, std::uint64_t view_id,
                                                  granit::rendering::pick_point pixel,
                                                  const granit::gpu::shader_library& library);
  // 外层空表示等待，内层空表示背景。命中返回发起时的组件身份，Game 域须再核对。
  std::optional<granit::rendering::pick_result<std::optional<ecs::stamp>>> take_pick(pick& pending);
  std::optional<granit::gpu::capture_id> start();
  bool stop(granit::gpu::capture_id capture);
  std::optional<granit::gpu::submission>
  clear(const binding& channel, granit::gpu::texture_view_ref target, std::uint64_t frame);
  struct timing {
    granit::gpu::capture_id capture;
    std::uint64_t scene_epoch, frame;
    std::chrono::nanoseconds elapsed;
  };
  // 单轮最多消费一批，未匹配或无效的结果不补零。
  std::size_t collect(std::span<timing> output);
  std::size_t unmatched() const { return unmatched_; }

private:
  granit::rendering::material_result<material_request>
  build_material(const material_input& input, const granit::gpu::shader_library* forward);
  std::shared_ptr<const granit::rendering::surface_default_resources> defaults_;
  void advance_mesh(const task_admission& tasks, asset::manager& assets, mesh_resources& ready,
                    const mesh_level& target, mesh_budget budget, mesh_progress& out);
  static std::vector<const mesh_level*>
  select_meshes(mesh_resources& ready, std::span<const mesh_level> desired, mesh_budget budget);
  static void trim_meshes(mesh_resources& ready, mesh_budget budget, mesh_progress& out);
  struct association {
    granit::gpu::capture_id capture;
    granit::gpu::completion_point point;
    std::uint64_t epoch, frame;
  };
  granit::gpu::device& device_;
  std::vector<std::shared_ptr<material_request::image_entry>> images_;
  std::map<sampler_desc, std::shared_ptr<material_request::sampler_entry>> samplers_;
  resource_counts allocations_;
  enum class submission { delta, reconcile, restore };
  granit::rendering::scene_result<std::size_t>
  submit_meshes(const binding& owner, granit::rendering::sync_point next,
                std::span<const extract::mesh_pose> changed,
                std::span<const ecs::entity_id> removed, const mesh_resources& ready,
                std::span<const slot_binding> local, submission mode);
  struct mesh_state {
    caors::mat4 world;
    granit::rendering::joint_palette palette;
    ecs::stamp renderer;
    caors::guid geometry;
    std::uint64_t installation;
    float radius;
    // 已应用场景持有不可变网格，替换或移除时同步丢弃借用的图元地址。
    std::vector<std::pair<float, const granit::rendering::primitive*>> levels{};
    struct surface {
      granit::gpu::bind_group_ref group;
      std::uint64_t revision;
      granit::rendering::alpha_mode alpha;
      granit::rendering::surface_sidedness sidedness;
      bool discarded;
      bool operator==(const surface&) const = default;
    };
    std::vector<surface> materials{};
    bool operator==(const mesh_state&) const = default;
  };
  struct view_state {
    granit::rendering::forward_view_state forward;
    std::shared_ptr<const granit::gpu::pixel_extent> viewport;
    granit::rendering::camera camera;
    granit::rendering::sync_point point;
  };
  struct world_scene {
    granit::rendering::scene scene;
    std::optional<granit::rendering::snapshot> published{};
    std::map<std::uint64_t, view_state> views{};
    std::map<ecs::entity_id, granit::rendering::object_id> meshes{};
    std::unordered_map<granit::rendering::object_id, std::optional<asset::snapshot<mesh>>>
        versions{};
    std::map<ecs::entity_id, mesh_state> baseline{};
  };
  std::map<binding, world_scene> scenes_;
  std::uint64_t epoch_{};
  std::optional<granit::gpu::capture_id> active_;
  std::array<std::optional<association>, 64> pending_{};
  std::size_t cursor_{}, unmatched_{};
};

// 仅在同步调用期间借用上层的接纳能力。请求只保存返回的任务句柄。
struct task_admission {
  template <class T>
  using submit =
      std::function<caors::result<caors::join_handle<T>, caors::submit_error>(caors::task<T>&&)>;
  bool open;
  submit<asset::result<material_input>> read_material;
  submit<asset::result<asset::texture_residency>> read_texture;
  submit<asset::result<service::flat_mesh>> read_mesh;
  submit<granit::rendering::material_result<material_request>> prepare;
};
}
