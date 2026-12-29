// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/async/completion.h>
#include <functional>
#include <gneiss/resource/media/residency.h>
#include <granit/rendering/material.h>
#include <granit/standard/material/surface.h>
#include <utility>

namespace gneiss::rendering {
class service;
struct task_admission;
// 控制域按固定版本读取。程序、快照和像素整体交付，调用方不能单独替换其中一项。
class material_input {
public:
  [[nodiscard]] std::size_t texture_count() const { return pixels.size(); }

private:
  friend class service;
  friend class material_watch;
  std::map<caors::guid, material_value> local_;
  friend caors::task<asset::result<material_input>>
  read_material(asset::manager&, asset::material_residency, std::size_t, std::uint32_t);
  material_input(asset::material_residency source, std::size_t index,
                 granit::gpu::shader_program selected,
                 std::map<caors::guid, asset::texture_residency> data)
      : surface(std::move(source)), pass(index), program(std::move(selected)),
        pixels(std::move(data)) {}
  asset::material_residency surface;
  std::size_t pass;
  granit::gpu::shader_program program;
  std::map<caors::guid, asset::texture_residency> pixels;
};
caors::task<asset::result<material_input>> read_material(asset::manager& assets,
                                                         asset::material_residency surface,
                                                         std::size_t pass,
                                                         std::uint32_t first_mip = 0);

// 同一驻留句柄、唯一用途和绘制槽之间的更新。发布序号仅在该关联内用于排序。
struct material_update {
  std::uint64_t publication; // 来源资产发布序号
  std::uint64_t sequence;    // 同一观察者的交付顺序，包含局部变化
  asset::result<material_input> input;
};

// 项目控制域独占。每次只读取一个固定版本，完成后丢弃已过期结果。
// World 和资产管理器须存活到任务排空，异步任务不借用观察者。
class material_watch {
public:
  material_watch(asset::manager& assets, asset::handle<material> source, std::string usage)
      : assets_(assets), source_(std::move(source)), usage_(std::move(usage)) {}
  // 设置可采样的最高精度。变化时撤回旧读取，已发布绑定保持到候选就绪。
  void request_mip(std::uint32_t first);
  using change = asset::material_overrides::change;
  // 从场景组件取得一份独立的已提交意图，后续换版仍由观察者重新验证。
  void sync(const asset::material_overrides& values);
  // 控制域同步修改当前槽，不写回资产。仅接受直接绑定的参数，不改变程序选择。
  // 整批失败保持原状。成功返回局部修订，无变化时不推进。
  asset::result<std::uint64_t> apply(std::span<const change> changes);
  // 空表示未换版或尚未就绪。读取结果可整体移交设备线程。
  asset::result<std::optional<material_update>> poll(const task_admission& tasks);
  // 已观察到新输入但还没交付，此时上一批设备候选已过期。
  [[nodiscard]] bool refreshing() const { return dirty_ || reading_.has_value(); }

private:
  struct image {
    asset::handle<texture> handle;
    std::uint64_t publication{};
    std::optional<caors::join_handle<asset::result<asset::texture_residency>>> reading{};
    std::optional<asset::texture_residency> pixels{};
    std::optional<asset::error> failure{};
  };
  asset::manager& assets_;
  std::map<caors::guid, image> images_;
  asset::handle<material> source_;
  std::string usage_;
  asset::material_overrides local_;
  // 仅保留当前发布的未覆盖输入。像素块共享已有预算与底层存储。
  std::optional<material_input> base_;
  std::uint64_t observed_{}, revision_{}, sequence_{};
  bool dirty_{};
  std::uint32_t first_mip_{};
  std::optional<caors::join_handle<asset::result<material_input>>> reading_;
};

// 同一绘制项的固定状态与绑定共同发布。附件的清除和保留策略由绘制顺序决定。
struct published_material {
  // 独立绘制使用此程序。Forward 贴图绑定由标准管线选程序，此处为空。
  granit::gpu::shader_program program;
  granit::rendering::material binding;
  granit::gpu::depth_state depth;
  granit::gpu::blend_mode blend;
  granit::gpu::raster_state raster;
  // 当前绑定中纹理的总逻辑字节，按材质参数计。
  std::size_t texture_bytes{};
  void configure(granit::gpu::graphics_pipeline_desc& pipeline) const {
    pipeline.depth = depth;
    pipeline.blend = blend;
    pipeline.raster = raster;
  }
};
// 设备线程独占。设备必须比请求长寿，丢弃请求取消观察。只发布完整的绑定。
class material_request {
public:
  // 空表示等待设备推进。成功或失败均为终态，重复取回返回 stale。
  std::optional<granit::rendering::material_result<published_material>> poll();

private:
  friend class service;
  struct image_entry;
  struct sampler_entry;
  explicit material_request(granit::gpu::device& device,
                            granit::rendering::material_template definition)
      : device_(device), instance_(std::move(definition)) {}
  granit::gpu::device& device_;
  granit::gpu::shader_program program_;
  granit::rendering::material_instance instance_;
  std::optional<granit::rendering::prepared_material> pending_;
  std::map<caors::guid, std::shared_ptr<image_entry>> images_;
  std::map<caors::guid, std::shared_ptr<sampler_entry>> samplers_;
  std::shared_ptr<const granit::rendering::surface_default_resources> defaults_;
  material_state state_;
  bool finished_{};
};

// 单个绘制槽在设备线程独占，寿命不得超过所属服务。修订按目标发出顺序递增，
// 包含基材质、程序和资源变化，不能使用某一项资产的版本代替。
class material_slot {
public:
  explicit material_slot(service& owner) : owner_(owner) {}
  material_slot(const material_slot&) = delete;
  // 接收读取结果。即使读取失败也淘汰旧候选，重试须使用新修订。
  granit::rendering::material_result<void> update(std::uint64_t revision,
                                                  const asset::result<material_input>& input);
  using preparation = caors::join_handle<granit::rendering::material_result<material_request>>;
  // Forward 任务借用服务和归档。换版或销毁前用 discard 取走未结束任务，由宿主排空。
  granit::rendering::material_result<void>
  update_surface(const task_admission& tasks, material_update update,
                 const granit::gpu::shader_library& library);
  std::optional<preparation> discard() {
    candidate_.reset();
    return std::exchange(preparing_, std::nullopt);
  }
  [[nodiscard]] bool pending() const { return preparing_ || candidate_; }
  [[nodiscard]] bool preparing() const { return preparing_ && !preparing_->ready(); }
  using accepts = std::function<bool(const granit::rendering::material&)>;
  // 设备线程与控制域同线程时，每帧先核对最新输入，再尝试发布。空表示无变化或仍在等待。
  // 宿主持有退役任务至结束，退出时先排空再释放归档和设备。兼容性判断只在发布前调用。
  std::optional<granit::rendering::material_result<void>>
  refresh_surface(const task_admission& tasks, material_watch& watch,
                  const granit::gpu::shader_library& library, std::vector<preparation>& retired,
                  const accepts& compatible = {});
  void retire(std::vector<preparation>& retired);
  // 空表示等待设备。只有成功才整体替换，重复取回返回 stale。
  std::optional<granit::rendering::material_result<void>> poll(const accepts& compatible = {});
  // 借用至下次成功发布或槽销毁。调用方仍须核对几何、队列和附件兼容性。
  [[nodiscard]] const published_material* current() const {
    return current_ ? &*current_ : nullptr;
  }

private:
  service& owner_;
  std::uint64_t latest_{};
  std::optional<preparation> preparing_;
  std::optional<material_request> candidate_;
  std::optional<published_material> current_;
};
}
