// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once

#include <gneiss/engine/async/task.hpp>
#include <gneiss/engine/core/base/result.hpp>
#include <gneiss/engine/function/files/service.hpp>

namespace gneiss::io {
/** 在文件服务所属线程等待一次 loose 范围读取，按 URI 在请求时定位文件。
 * 任务拥有路径及服务引用。已接受请求由服务在所属线程分发结果；
 * 在该线程销毁等待者会撤销其等待。宿主须继续分发并按服务约定关闭。 */
[[nodiscard]] GNEISS_FILES_API async::task<result<files::bytes>>
read_range_async(std::shared_ptr<files::service> service, std::string uri, files::range range);
/** 一次完整读取，遵循相同的所属线程与取消约定，字节上限由文件服务控制。 */
[[nodiscard]] GNEISS_FILES_API async::task<result<files::bytes>>
read_all_async(std::shared_ptr<files::service> service, std::string uri);
} // namespace gneiss::io
