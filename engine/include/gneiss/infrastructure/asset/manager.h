// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <atomic>
#include <caors/async/completion.h>
#include <caors/diagnostics/trace_buffer.h>
#include <caors/memory/memory_budget.h>
#include <gneiss/infrastructure/asset/artifact.h>
#include <gneiss/infrastructure/asset/chunks.h>
#include <gneiss/infrastructure/asset/ref.h>
#include <gneiss/infrastructure/reflection/asset_loaders.h>
#include <map>
#include <mutex>
#include <string_view>
#include <tuple>

namespace gneiss::asset {
struct failure {
  error reason;
  std::uint64_t revision;
  std::uint64_t attempt;
  std::optional<io::error> cause{};
};
enum class phase { idle, loading, failed, removed, closed };
struct status {
  phase state{phase::idle};
  std::size_t demand{};
  std::optional<failure> last_error;
  std::uint64_t current_revision{};
  std::uint64_t publication{};
  /// 当前请求的源版本。移除或关闭后为零，加载时可与 current_revision 不同。
  std::uint64_t target_revision{};
  /// 当前目标的最近一次尝试编号。尚未启动、移除或关闭时为零。
  std::uint64_t target_attempt{};
};
namespace detail {
struct lease;
struct version;
using pinned = std::shared_ptr<const version>;
struct retention {
  std::vector<std::shared_ptr<lease>> live;
  std::vector<pinned> fixed;
};
struct operation;
using operation_ptr = std::shared_ptr<operation>;
struct stream_storage {
  std::shared_ptr<const int> owner;
  io::file_handle file;
  source location;
  std::vector<stream_part> parts;
};
// 逆序析构，先释放数据，再归还预算和注册代。
struct version {
  std::shared_ptr<const reflection_generation> generation;
  caors::memory_budget::reservation charge, document_charge;
  caors::guid id;
  std::uint64_t revision;
  variant profile;
  std::uint64_t attempt;
  retention retained;
  loader_ops::payload value;
  std::shared_ptr<const stream_storage> storage{};
  caors::type_id type;
};
using completion = caors::shared_operation<result<pinned>>;
struct entry {
  std::atomic_size_t demand{};
  mutable std::mutex mutex;
  phase state{phase::idle};
  pinned current;
  std::uint64_t publication{};
  std::optional<failure> last_error;
  std::uint64_t target_revision{}, attempt{};
  // 以下字段只由控制域读写。
  std::optional<completion> pending;
  operation_ptr active;
  void retire(phase reason);
};
struct lease {
  explicit lease(std::shared_ptr<entry> item) : owner(std::move(item)) { ++owner->demand; }
  ~lease() { --owner->demand; }
  lease(const lease&) = delete;
  lease& operator=(const lease&) = delete;
  std::shared_ptr<entry> owner;
};
}
using package_open = caors::shared_operation<result<package_ref>>;
class manager;
template <class T> class handle;
// 固定一次成功发布。裸借用只能在快照有效期间使用。
template <class T> class snapshot {
  friend class manager;
  friend class handle<T>;
  template <class> friend class snapshot;
  explicit snapshot(detail::pinned version) : version_(std::move(version)) {}

public:
  explicit operator bool() const noexcept { return bool(version_); }
  [[nodiscard]] const T* get() const noexcept {
    return version_ ? static_cast<const T*>(version_->value.get()) : nullptr;
  }
  [[nodiscard]] std::uint32_t chunk_count() const noexcept {
    return version_ && version_->storage
               ? static_cast<std::uint32_t>(version_->storage->parts.size())
               : 0;
  }
  struct chunk_sizes {
    std::size_t stored, decoded;
  };
  /// 只读固定版本的块目录，返回存储和解码字节数。编号从 1 开始，越界或无目录时返回空。
  [[nodiscard]] std::optional<chunk_sizes> chunk_size(std::uint32_t id) const noexcept {
    if (!id || id > chunk_count()) {
      return {};
    }
    const auto& part = version_->storage->parts[id - 1];
    return chunk_sizes{part.stored, part.decoded};
  }
  const T* operator->() const noexcept { return get(); }
  const T& operator*() const noexcept { return *get(); }
  [[nodiscard]] ref<T> reference() const noexcept {
    return version_ ? ref<T>{version_->id} : ref<T>{};
  }
  /// 只查该版本发布时固定的直接依赖。类型、身份或目标不符返回空，不追随新版本。
  template <class U>
  [[nodiscard]] std::optional<snapshot<U>> pinned_dependency(ref<U> id, variant target) const {
    if (version_ && !id.empty())
      for (auto& child : version_->retained.fixed)
        if (child->id == id.id() && child->profile == target &&
            child->type == caors::type_id_of<U>())
          return snapshot<U>{child};
    return {};
  }
  [[nodiscard]] std::uint64_t attempt() const noexcept { return version_ ? version_->attempt : 0; }
  [[nodiscard]] variant profile() const noexcept { return version_ ? version_->profile : 0; }
  [[nodiscard]] std::uint64_t revision() const noexcept {
    return version_ ? version_->revision : 0;
  }

private:
  detail::pinned version_;
};
// 每次 acquire 仅计一次需求，句柄副本共享该需求。独立副本可跨线程释放。
template <class T> class handle {
  friend class manager;
  handle(ref<T> id, std::shared_ptr<detail::entry> item)
      : id_(id), lease_(std::make_shared<detail::lease>(std::move(item))) {}

public:
  handle() = default;
  [[nodiscard]] bool empty() const noexcept { return !lease_; }
  [[nodiscard]] ref<T> reference() const noexcept { return lease_ ? id_ : ref<T>{}; }
  void reset() noexcept { lease_.reset(); }
  [[nodiscard]] asset::status status() const {
    if (!lease_)
      return {};
    auto& item = *lease_->owner;
    std::lock_guard lock(item.mutex);
    return {item.state,       item.demand.load(),
            item.last_error,  item.current ? item.current->revision : 0,
            item.publication, item.target_revision,
            item.attempt};
  }
  [[nodiscard]] bool ready() const { return try_snapshot().has_value(); }
  [[nodiscard]] std::optional<snapshot<T>> try_snapshot() const {
    if (!lease_)
      return {};
    auto& item = *lease_->owner;
    std::lock_guard lock(item.mutex);
    if (!item.current)
      return {};
    return snapshot<T>{item.current};
  }

private:
  ref<T> id_;
  std::shared_ptr<detail::lease> lease_;
};

// 项目拥有，入口在控制域串行调用。生产者归项目任务域，关闭后须排空该域再销毁。
class manager {
  using entry_ptr = std::shared_ptr<detail::entry>;
  struct record {
    source location;
    bool removed{};
    entry_ptr item;
  };
  struct ticket {
    detail::pinned current;
    std::optional<detail::completion> pending;
    detail::operation_ptr active;
    caors::span_token waiter{};
    std::uint64_t span{};
    ticket(detail::pinned value, std::optional<detail::completion> pending,
           detail::operation_ptr active = {})
        : current(std::move(value)), pending(std::move(pending)), active(std::move(active)) {}
    ticket(ticket&&) noexcept = default;
    ~ticket();
    void join() noexcept;
    void finish(std::string_view event) noexcept;
  };

public:
  manager(std::shared_ptr<const reflection_generation> generation, vfs::mounts& files,
          caors::scope& tasks, caors::executor_ref game, caors::executor_ref data,
          std::size_t capacity = 64u << 20, std::size_t chunk_capacity = 64u << 20);
  manager(const manager&) = delete;
  manager& operator=(const manager&) = delete;
  ~manager() { close(); }
  /** @brief 控制域设置后续生产的逻辑追踪。传空关闭。在途操作共享原缓冲，捕获启停由调用方负责。 */
  void set_load_trace(std::shared_ptr<caors::trace_buffer> buffer = {},
                      caors::capture_id session = {}) noexcept {
    trace_ = std::move(buffer);
    session_ = session;
  }
  [[nodiscard]] result<void> set_source(caors::guid id, source location);
  [[nodiscard]] result<void> install_index(const io::bytes& data,
                                           const caors::sha256_digest& trusted);
  [[nodiscard]] result<package_open>
  open_package(std::string_view path, package_descriptor descriptor, io::bytes registry);
  [[nodiscard]] result<void> install_package(const package_ref& candidate);
  [[nodiscard]] result<void> remove(caors::guid id, variant profile = 0);
  [[nodiscard]] bool evict(caors::guid id, variant profile = 0);
  [[nodiscard]] std::size_t resident_bytes() const noexcept { return budget_.used(); }
  [[nodiscard]] chunk_task read_chunk_async(key target, std::uint32_t chunk_id);
  // 读取请求在控制域提交。换包后仍按快照持有的原始文件寻址。
  template <class T>
  [[nodiscard]] chunk_task read_chunk_async(const snapshot<T>& value, std::uint32_t id) {
    return read_fixed(value.version_, id);
  }
  [[nodiscard]] std::size_t chunk_bytes() const noexcept { return chunks_.used(); }
  // 控制域回收无需求且无在途任务的条目和已完成块，外部快照仍保活各自的数据。
  std::size_t collect();
  void trim_chunks() { chunks_.trim(); }
  void close();
  template <class T> [[nodiscard]] result<handle<T>> acquire(ref<T> id, variant profile = 0) {
    auto r = lookup({id.id(), profile}, caors::type_id_of<T>());
    if (!r)
      return caors::unexpected{r.error()};
    auto& row = **r;
    // 即使队列已满，已登记的资产也可建立驻留需求并观察失败。
    (void)ensure(id.id(), row);
    return handle<T>{id, row.item};
  }
  template <class T>
  [[nodiscard]] std::optional<snapshot<T>> find_resident(ref<T> id, variant profile = 0) const {
    auto r = lookup({id.id(), profile}, caors::type_id_of<T>());
    if (!r || !(*r)->item)
      return {};
    auto& item = *(*r)->item;
    std::lock_guard lock(item.mutex);
    if (!item.current)
      return {};
    return snapshot<T>{item.current};
  }
  // 调用时固定目标，等待协程不借用 Manager 或 World。
  template <class T>
  [[nodiscard]] caors::task<result<snapshot<T>>> load_async(ref<T> id, variant profile = 0) {
    auto r = lookup({id.id(), profile}, caors::type_id_of<T>());
    if (!r)
      return observe<T>(caors::unexpected{r.error()});
    auto load = ensure(id.id(), **r);
    if (load && load->active)
      load->join();
    return observe<T>(std::move(load));
  }

private:
  template <class T> static caors::task<result<snapshot<T>>> observe(result<ticket> t) {
    if (!t)
      co_return caors::unexpected{t.error()};
    if (t->current)
      co_return snapshot<T>{std::move(t->current)};
    auto value = co_await t->pending->observe();
    if (!value) {
      t->finish("asset.wait.cancelled");
      co_return caors::unexpected{error::cancelled};
    }
    auto& outcome = **value;
    t->finish(outcome ? "asset.wait.ready" : "asset.wait.failed");
    if (!outcome)
      co_return caors::unexpected{outcome.error()};
    co_return snapshot<T>{*outcome};
  }
  result<record*> lookup(key id, caors::type_id type);
  result<const record*> lookup(key id, caors::type_id type) const;
  result<ticket> ensure(caors::guid id, record& row);
  using pending_live = std::pair<requirement, std::shared_ptr<detail::lease>>;
  caors::task<result<void>> prepare(const dependency& dep, detail::operation& parent,
                                    std::vector<pending_live>& leases,
                                    std::vector<detail::pinned>& fixed,
                                    std::vector<detail::pinned>& temporary);
  caors::task<void> produce(entry_ptr item, detail::operation_ptr operation, std::uint64_t attempt,
                            caors::guid id, source target, vfs::open_task opening,
                            caors::completion_source<result<detail::pinned>> done);
  std::shared_ptr<const reflection_generation> generation_;
  vfs::mounts& files_;
  caors::scope& tasks_;
  caors::executor_ref game_, data_;
  caors::memory_budget budget_;
  chunk_service chunks_;
  std::shared_ptr<const int> owner_ = std::make_shared<const int>();
  chunk_task read_fixed(const detail::pinned& value, std::uint32_t id);
  bool closed_{};
  void refresh(caors::guid id, record& row);
  std::shared_ptr<caors::trace_buffer> trace_;
  caors::capture_id session_{};
  std::uint64_t index_generation_{};
  std::uint64_t next_attempt_{}, next_publication_{};
  result<void> replace(index parsed, package_ref files);
  vfs::open_task open(key k, const source& target) const;
  using open_key = std::tuple<std::string, std::uint64_t, std::uint64_t, std::size_t,
                              caors::sha256_digest, caors::sha256_digest>;
  std::map<open_key, package_open> opening_;
  caors::task<void> open_package_file(open_key request, vfs::open_task opening,
                                      package_descriptor descriptor, io::bytes registry,
                                      caors::completion_source<result<package_ref>> done);
  package_ref packed_;
  std::map<key, record> records_;
};
} // namespace gneiss::asset
