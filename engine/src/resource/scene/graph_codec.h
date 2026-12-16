// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/resource/scene/document.h>

namespace gneiss::scene::detail {
std::optional<document_issue> validate_document(const author_document&);
// 作者记录的父边可能指向尚未展开的实例。完整层级检查留给合成阶段。
std::optional<caors::value> pack_local(const graph&);
std::optional<graph> unpack_local(const caors::value&);
std::optional<caors::value> write_address(const object_address&);
std::optional<object_address> read_address(const caors::value&);
}
