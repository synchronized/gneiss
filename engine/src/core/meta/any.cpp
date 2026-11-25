// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/engine/core/meta/any.hpp>
#include <gneiss/engine/core/meta/value_ref.hpp>

#include <memory>
#include <new>
#include <utility>

namespace gneiss::meta {
void any::take(any& other) noexcept {
  type_ = std::exchange(other.type_, {});
  mode_ = std::exchange(other.mode_, mode::empty);
  if (mode_ == mode::inline_owned) {
    type_.access_->relocate_nothrow(buffer_, other.buffer_);
    address_ = buffer_;
    other.address_ = nullptr;
  } else {
    address_ = std::exchange(other.address_, nullptr);
  }
}
any::any(any&& other) noexcept { take(other); }
any& any::operator=(any&& other) noexcept {
  if (this != &other) {
    reset();
    take(other);
  }
  return *this;
}

any::~any() { reset(); }

any any::borrow(const const_instance& source) noexcept {
  return source.type_ ? any{source.type_, source.data_, mode::const_borrowed} : any{};
}

any any::borrow(const instance& source) noexcept {
  return source.type_ ? any{source.type_, source.data_, mode::borrowed} : any{};
}

result<any> any::materialize(const const_instance& source) {
  return materialize(const_value_ref::from_instance(source), source);
}

result<any> any::materialize(const const_value_ref& source, const const_instance& borrowed) {
  if (!source)
    return error::invalid_state;
  const auto* ops = source.type_.access_;
  if (!ops || !ops->size || !ops->alignment || !ops->destroy)
    return error::unsupported;
  if (borrowed.data_ ? !ops->copy_construct : !source.readable())
    return error::unsupported;

  return construct(source.type_, [&](void* dst) {
    if (!borrowed.data_)
      return source.read_construct(dst);
    ops->copy_construct(dst, borrowed.data_);
    return error::success;
  });
}

result<any> any::construct(meta::type type, void* context, error (*initialize)(void*, void*)) {
  const auto* ops = type.access_;
  if (!ops || !ops->size || !ops->alignment || !ops->destroy)
    return error::unsupported;
  any result;
  const auto alignment = std::align_val_t{ops->alignment};
  auto release = [alignment](void* data) noexcept { ::operator delete(data, alignment); };
  const bool local = ops->size <= sizeof(result.buffer_) &&
                     ops->alignment <= alignof(std::max_align_t) && ops->relocate_nothrow;
  std::unique_ptr<void, decltype(release)> storage{
      local ? nullptr : ::operator new(ops->size, alignment), release};
  void* dst = local ? result.buffer_ : storage.get();
  const auto status = initialize(context, dst);
  if (status.failed())
    return status;
  result.type_ = std::move(type);
  result.address_ = local ? dst : storage.release();
  result.mode_ = local ? mode::inline_owned : mode::heap_owned;
  return result;
}

result<any> any::clone() const { return materialize(try_borrow_const()); }

instance any::try_borrow() & noexcept {
  if (access() != access_mode::read_write)
    return {};
  return {type_, const_cast<void*>(address_)};
}

void any::reset() noexcept {
  if (owns_value()) {
    const auto* ops = type_.access_;
    auto* data = const_cast<void*>(address_);
    ops->destroy(data);
    if (mode_ == mode::heap_owned)
      ::operator delete(data, std::align_val_t{ops->alignment});
  }
  type_ = {};
  address_ = nullptr;
  mode_ = mode::empty;
}
}
