// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/asset/loose_storage.hpp>
#include <gneiss/engine/core/meta/any.hpp>
#include <stop_token>

namespace gneiss::asset {
/** 一次成功解码的不可变 CPU 值。共享指针持有该版本，可以跨 Manager 关闭存活。 */
struct loaded_version {
  guid id;
  meta::any value;
};
using version_ref = std::shared_ptr<const loaded_version>;

/** Loader 按值接收 Reader 和同一索引中的必需依赖，可按需在结果中保留依赖版本。 */
struct load_context {
  meta::type type;
  loose_reader reader;
  std::vector<version_ref> required;
};
/** 通过类型的 Meta Extension 登记；成功结果须拥有该注册类型的原生值。 */
struct loader_ops {
  async::task<result<meta::any>> (*load_async)(load_context){};
};

/** 在文件服务所属线程使用。一个 Manager 对应一个不可变构建及冻结的 Meta 注册表。 */
class manager final {
public:
  GNEISS_ENGINE_API manager(loose_storage storage, meta::registry_ref registry);
  GNEISS_ENGINE_API ~manager();
  manager(const manager&) = delete;
  manager& operator=(const manager&) = delete;
  /** 相同 GUID 共享一次操作与结果。stop 仅取消当前等待，须在所属线程发出。 */
  [[nodiscard]] GNEISS_ENGINE_API async::task<result<version_ref>>
  load_async(guid id, std::stop_token stop = {}) const;
  /** 停止接收请求，等待已启动的 Loader 收尾并释放缓存。宿主继续分发文件完成通知。 */
  [[nodiscard]] GNEISS_ENGINE_API async::task<void> shutdown_async();

private:
  struct state;
  std::shared_ptr<state> state_;
};
}
