// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <atomic>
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

/** 固定一次发布的只读值。可跨线程复制，也可在驱逐或 Manager 关闭后读取。 */
template <class T> class snapshot {
public:
  snapshot() = default;
  /** 取出 Loader 交付的依赖；空版本或原生类型不符时返回空快照。 */
  [[nodiscard]] static snapshot from(version_ref version) noexcept {
    snapshot result;
    if (version) {
      if (const T* value = version->value.try_cast<T>())
        result.value_ = std::shared_ptr<const T>(std::move(version), value);
    }
    return result;
  }
  explicit operator bool() const noexcept { return bool(value_); }
  const T* operator->() const noexcept { return value_.get(); }
  friend bool operator==(const snapshot&, const snapshot&) noexcept = default;

private:
  std::shared_ptr<const T> value_;
};

namespace detail {
// Handle 可以晚于 Manager 析构。所属线程创建首个驻留，其他线程只复制已有驻留。
struct publication {
  std::atomic<version_ref> current;
  std::atomic_size_t handles{};
};
}

/** 可复制的强驻留。每次 acquire 固定当时最新的成功版本。 */
template <class T> class handle {
public:
  handle() = default;
  handle(const handle& other) noexcept : handle(other.slot_) {}
  handle(handle&&) noexcept = default;
  handle& operator=(handle other) noexcept {
    slot_.swap(other.slot_);
    return *this;
  }
  ~handle() {
    if (slot_)
      --slot_->handles;
  }
  [[nodiscard]] snapshot<T> acquire() const noexcept {
    return slot_ ? snapshot<T>::from(slot_->current.load()) : snapshot<T>{};
  }

private:
  friend class manager;
  explicit handle(std::shared_ptr<detail::publication> slot) noexcept : slot_(std::move(slot)) {
    if (slot_)
      ++slot_->handles;
  }
  std::shared_ptr<detail::publication> slot_;
};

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

/** 在文件服务所属线程使用。Manager 持有当前构建索引和冻结的 Meta 注册表。 */
class manager final {
public:
  GNEISS_ENGINE_API manager(loose_storage storage, meta::registry_ref registry);
  GNEISS_ENGINE_API ~manager();
  manager(const manager&) = delete;
  manager& operator=(const manager&) = delete;
  /** 相同 GUID 共享一次操作与结果。stop 仅取消当前等待，须在所属线程发出。 */
  [[nodiscard]] GNEISS_ENGINE_API async::task<result<version_ref>>
  load_async(guid id, std::stop_token stop = {}) const;
  /** 首次加载或复用当前版本，成功后保持驻留。类型错误返回 invalid_argument。 */
  template <class T>
  [[nodiscard]] async::task<result<handle<T>>> load_async(guid id,
                                                          std::stop_token stop = {}) const {
    return load_handle<T>(state_, id, std::move(stop));
  }
  /** 仅在所属线程回收无驻留且加载已结束的缓存。已交付的快照继续有效。 */
  GNEISS_ENGINE_API void collect_garbage();
  /** 切换已验证的构建，刷新驻留和在途的资产。成功发布前 Handle 继续读旧值。
   * 同一索引可重复提交。已缓存 GUID 变更类型会拒绝整个构建。 */
  [[nodiscard]] GNEISS_ENGINE_API error apply_build(loose_storage storage);
  /** 查询当前构建的加载结果。正在加载返回 not_ready，尚未请求或已移除返回 not_found。 */
  [[nodiscard]] GNEISS_ENGINE_API error load_status(guid id) const;
  /** 停止接收请求，等待已启动的 Loader 收尾并释放缓存。宿主继续分发文件完成通知。 */
  [[nodiscard]] GNEISS_ENGINE_API async::task<void> shutdown_async();

private:
  struct state;
  [[nodiscard]] static GNEISS_ENGINE_API result<std::shared_ptr<detail::publication>>
  reserve(const std::shared_ptr<state>&, guid, type_id);
  [[nodiscard]] static GNEISS_ENGINE_API async::task<result<version_ref>>
      load_version(std::shared_ptr<state>, guid, std::stop_token);
  template <class T>
  static async::task<result<handle<T>>> load_handle(std::shared_ptr<state> owner, guid id,
                                                    std::stop_token stop) {
    if (stop.stop_requested())
      co_return error::cancelled;
    auto slot = reserve(owner, id, runtime_type_of<T>());
    if (!slot)
      co_return slot.error();
    handle<T> resident{std::move(*slot)};
    auto result = co_await load_version(std::move(owner), id, std::move(stop));
    if (!result)
      co_return result.error();
    co_return resident;
  }
  std::shared_ptr<state> state_;
};
}
