// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/asset/loose_registry.hpp>
#include <gneiss/engine/io/read_range.hpp>

namespace gneiss::asset {
/** 绑定一个构建中的不可变记录。可复制，独立于原索引和后续发布。 */
class loose_reader {
public:
  [[nodiscard]] const loose_entry& descriptor() const noexcept { return entry_; }
  /** 发起等待前即保活请求数据。缺少该版本返回 not_found，大小或摘要不符返回 io。 */
  [[nodiscard]] GNEISS_ENGINE_API async::task<result<files::bytes>> read_async() const;

private:
  friend class loose_storage;
  loose_reader(std::shared_ptr<files::service> files, std::string uri, loose_entry entry)
      : files_(std::move(files)), uri_(std::move(uri)), entry_(entry) {}
  std::shared_ptr<files::service> files_;
  std::string uri_;
  loose_entry entry_;
};

/** 一次构建发布的只读索引。读取、等待和关闭遵循注入的文件服务的所属线程约定。 */
class loose_storage {
public:
  /** 从以 / 结尾的已挂载目录读取 manifest.json，并在校验索引摘要后返回快照。 */
  [[nodiscard]] static GNEISS_ENGINE_API async::task<result<loose_storage>>
  open_async(std::shared_ptr<files::service> files, std::string root_uri);
  [[nodiscard]] GNEISS_ENGINE_API result<loose_reader> open(guid id) const;
  [[nodiscard]] const sha256_digest& revision() const noexcept { return revision_; }

private:
  std::shared_ptr<files::service> files_;
  std::string root_;
  std::vector<loose_entry> entries_;
  sha256_digest revision_;
  loose_storage(std::shared_ptr<files::service> files, std::string root,
                std::vector<loose_entry> entries, sha256_digest revision)
      : files_(std::move(files)), root_(std::move(root)), entries_(std::move(entries)),
        revision_(revision) {}
};
}
