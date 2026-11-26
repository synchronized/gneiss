// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/base/error.hpp>

namespace gneiss::meta {
struct type_ops;
/** 属性访问表；注册时复制回调，调用时传入宿主地址。
 * read_construct 成功时在未初始化目标中构造一个 access 对应的值；失败或抛异常时不得留下活对象。
 * write 只借用输入，失败必须保持宿主不变。borrow 返回稳定成员地址，不得返回临时值地址。 */
struct property_ops {
  const type_ops* access{};
  const void* (*const_borrow)(const void* host){};
  void* (*borrow)(void* host){};
  error (*read_construct)(const void* host, void* destination){};
  error (*write)(void* host, const void* input){};
  bool allow_mutable_borrow{};
};
}
