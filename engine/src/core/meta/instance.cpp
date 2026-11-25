// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "instance_access.hpp"
#include "temporary_value.hpp"
#include <algorithm>
#include <gneiss/engine/core/base/assert.hpp>
#include <gneiss/engine/core/meta/capabilities/object.hpp>
#include <gneiss/engine/core/meta/capabilities/representation.hpp>
#include <gneiss/engine/core/meta/capabilities/sequence.hpp>
#include <gneiss/engine/core/meta/instance.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>
#include <gneiss/engine/core/meta/type_definition.hpp>
#include <gneiss/engine/core/meta/value_ref.hpp>

namespace gneiss::meta {
cap::representation::representation(meta::type target)
    : type_(target.access_ && target.access_->representation ? std::move(target) : meta::type{}) {}
error cap::representation::decode(const std::function<error(const instance&)>& read,
                                  const std::function<error(const instance&)>& consume) const {
  GNEISS_ASSERT(*this && read && consume, "表示转换要求有效能力与回调");
  return type_.access_->representation->decode(
      [&](void* p, const type_ops& ops) {
        auto view = instance::from_access(type_.registry_, ops, p);
        return read(view);
      },
      [&](void* p, const type_ops& ops) {
        auto view = instance::from_access(type_.registry_, ops, p);
        return consume(view);
      });
}
error cap::representation::encode(
    const const_instance& source,
    const std::function<error(const const_instance&)>& consume) const {
  GNEISS_ASSERT(*this && consume, "表示读取要求有效能力与回调");
  if (source.type() != type_)
    return error::invalid_argument;
  const auto* ops = type_.access_->representation;
  auto visit = [&](const void* p, const type_ops& representation) {
    auto view = const_instance::from_access(type_.registry_, representation, p);
    return consume(view);
  };
  return ops->encode(source.data_, visit);
}
bool cap::sequence::is_fixed_size() const noexcept {
  GNEISS_ASSERT(*this, "序列类型查询要求有效视图");
  return type_.access_->get<sequence_ops>()->fixed_size;
}
bool cap::sequence::has_identity() const noexcept {
  GNEISS_ASSERT(*this, "序列类型查询要求有效视图");
  return type_.access_->get<sequence_ops>()->identity != nullptr;
}
bool cap::sequence::is_resizable() const noexcept {
  GNEISS_ASSERT(*this, "序列类型查询要求有效能力");
  return type_.access_->get<sequence_ops>()->resize != nullptr;
}
bool cap::sequence::supports_replacement() const noexcept {
  GNEISS_ASSERT(*this, "序列类型查询要求有效能力");
  return type_.access_->get<sequence_ops>()->replace != nullptr;
}
std::size_t cap::variant::alternative_count() const noexcept {
  GNEISS_ASSERT(*this, "分支查询要求有效能力");
  return type_.access_->get<variant_ops>()->alternatives.size();
}
std::span<const std::string_view> cap::variant::names() const noexcept {
  GNEISS_ASSERT(*this, "分支查询要求有效能力");
  return type_.access_->get<variant_ops>()->names;
}
result<meta::type> cap::variant::alternative(std::size_t index) const {
  if (index >= alternative_count())
    return error::invalid_argument;
  return detail::resolve_type(type_.registry_,
                              *type_.access_->get<variant_ops>()->alternatives[index]);
}

template <type_kind Kind, template <access_mode> class View>
meta::type cap::container<Kind, View>::element_type_impl() const {
  GNEISS_ASSERT(*this, "元素类型查询要求有效能力");
  return detail::resolve_type(type_.registry_, type_.access_->element());
}
template GNEISS_META_API meta::type
cap::container<type_kind::sequence, basic_sequence_view>::element_type_impl() const;
template GNEISS_META_API meta::type
cap::container<type_kind::associative, basic_associative_view>::element_type_impl() const;
template GNEISS_META_API meta::type
cap::container<type_kind::optional, basic_optional_view>::element_type_impl() const;
template GNEISS_META_API meta::type
cap::container<type_kind::reference, basic_reference_view>::element_type_impl() const;

template <access_mode Access>
result<basic_instance<Access>> basic_instance<Access>::from_object(meta::type description,
                                                                   pointer object) {
  if (!object)
    return error::invalid_argument;
  if (!description || description.kind() != type_kind::object)
    return error::not_found;
  basic_instance output;
  output.type_ = std::move(description);
  output.data_ = object;
  return output;
}

template <access_mode Access>
basic_instance<Access> basic_instance<Access>::from_access(registry_ref registry,
                                                           const type_ops& native, pointer data) {
  GNEISS_ASSERT(data, "实例适配器必须提供有效存储");
  basic_instance output;
  output.type_ = detail::resolve_type(registry, native);
  GNEISS_ASSERT(output.type_, "静态类型能力必须提供有效类型");
  output.data_ = data;
  return output;
}
template <access_mode Access>
result<basic_instance<Access>> basic_object_view<Access>::cast(meta::type type) const {
  auto address = target_.type_.template capability<cap::object>().cast_address(type, target_.data_);
  if (!address)
    return address.error();
  if constexpr (is_mutable_v<Access>)
    return instance::from_object(std::move(type), const_cast<void*>(*address));
  else
    return const_instance::from_object(std::move(type), *address);
}
template <access_mode Access>
result<basic_value_ref<Access>> basic_object_view<Access>::member(std::string_view name) const {
  const auto field = target_.type().template capability<cap::object>().find_property(name);
  return field ? bind_field(field) : result<basic_value_ref<Access>>{error::not_found};
}

template <access_mode Access>
result<basic_value_ref<Access>> basic_object_view<Access>::member(property_id id) const {
  const auto field = target_.type().template capability<cap::object>().find_property(id);
  return field ? bind_field(field) : result<basic_value_ref<Access>>{error::not_found};
}

template <access_mode Access>
result<basic_value_ref<Access>> basic_object_view<Access>::bind_field(const property& field) const {
  using location = basic_value_ref<Access>;
  if (field.declaring_type() != target_.type()) {
    auto base = cast(target_.type().template capability<cap::object>().base_type());
    if (!base)
      return base.error();
    auto object = base->template capability<cap::object>();
    return object ? object->bind_field(field) : result<location>{object.error()};
  }
  const auto* binding = field.binding();
  if (!binding || (!binding->const_borrow && !binding->read_construct && !binding->write))
    return error::unsupported;
  return location{field.type(), target_.data_, binding};
}
template <access_mode Access>
result<typename basic_instance<Access>::pointer>
basic_instance<Access>::object_data() const noexcept {
  if (type().kind() == type_kind::invalid)
    return error::invalid_state;
  if (type().kind() != type_kind::object)
    return error::unsupported;
  if constexpr (is_mutable_v<Access>) {
    if (!mutable_data())
      return error::unsupported;
    return mutable_data();
  } else {
    if (!data_)
      return error::unsupported;
    return data_;
  }
}
error detail::instance_access::read(const const_value_ref& source,
                                    const std::function<error(const const_instance&)>& consume) {
  GNEISS_ASSERT(source && consume, "值访问要求有效位置与回调");
  auto current = source.get();
  return current ? consume(current->try_borrow_const()) : current.error();
}

template <access_mode Access> result<value> basic_instance<Access>::read_value() const {
  GNEISS_ASSERT(type().kind() != type_kind::invalid, "读取值要求有效的借用实例");
  if (type().kind() == type_kind::variant && type().id() == runtime_type_of<value>() && data_)
    return *static_cast<const value*>(data_);
  if (type().kind() == type_kind::reference && native_ops()) {
    const auto* ops = native_ops()->template get<reference_ops>();
    return ops && ops->read_object ? result<value>{value{ops->read_object(data_)}}
                                   : result<value>{error::unsupported};
  }
  if (data_ && native_ops()) {
    if (const auto* ops = native_ops()->template get<value_ops>()) {
      auto output = ops->read(data_);
      if (type().kind() == type_kind::scalar) {
        GNEISS_ASSERT(output.kind() == type().scalar_kind(), "标量读取必须遵守登记的值类型");
        if (!valid_scalar(output))
          return error::invalid_argument;
      }
      return output;
    }
  }
  return error::unsupported;
}
template <access_mode Access>
error basic_instance<Access>::assign(const value& input) const
  requires(mutable_access<Access>)
{
  GNEISS_ASSERT(type().kind() != type_kind::invalid, "写入要求有效的目标实例");
  if (type().kind() == type_kind::variant && type().id() == runtime_type_of<value>() &&
      mutable_data()) {
    *static_cast<value*>(mutable_data()) = input;
    return error::success;
  }
  if (type().kind() == type_kind::reference && native_ops()) {
    const auto* ops = native_ops()->template get<reference_ops>();
    if (!mutable_data() || !ops || !ops->write_object)
      return error::unsupported;
    const auto* object = std::get_if<ref<meta::object>>(&input.payload);
    return object ? ops->write_object(mutable_data(), *object) : error::invalid_argument;
  }
  if (native_ops()) {
    if (const auto* ops = native_ops()->template get<value_ops>()) {
      if (type().kind() == type_kind::scalar &&
          (input.kind() != type().scalar_kind() || !valid_scalar(input)))
        return error::invalid_argument;
      if (mutable_data())
        return ops->write(mutable_data(), input);
    }
  }
  return error::unsupported;
}
template <access_mode Access>
error basic_instance<Access>::assign(const const_instance& source) const
  requires(mutable_access<Access>)
{
  GNEISS_ASSERT(type().kind() != type_kind::invalid, "写入要求有效的目标实例");
  GNEISS_ASSERT(source.type().kind() != type_kind::invalid, "复制要求有效的来源实例");
  if (type().id() != source.type().id())
    return error::invalid_argument;
  if (!mutable_data() || !native_ops() || !native_ops()->copy_assign)
    return error::unsupported;
  if (mutable_data() != source.data_)
    native_ops()->copy_assign(mutable_data(), source.data_);
  return error::success;
}
template <access_mode Access>
error basic_instance<Access>::move_from(const instance& source_view) const
  requires(mutable_access<Access>)
{
  GNEISS_ASSERT(type().kind() != type_kind::invalid, "写入要求有效的目标实例");
  GNEISS_ASSERT(source_view.type(), "移动要求有效的来源实例");
  if (source_view.type().id() != type().id() || source_view.type().kind() != type().kind())
    return error::invalid_argument;
  auto* source = source_view.mutable_data();
  if (!source)
    return error::unsupported;
  if (type().kind() != type_kind::object)
    return error::unsupported;
  if (source == mutable_data())
    return error::success;
  if (native_ops() && native_ops()->move_assign) {
    native_ops()->move_assign(mutable_data(), source);
    return error::success;
  }
  return error::unsupported;
}

template <access_mode Access> result<any> basic_value_ref<Access>::materialize() const {
  return any::materialize(as_const(), {});
}

template <access_mode Access> result<value> basic_value_ref<Access>::read_value() const {
  if (!*this)
    return error::invalid_state;
  result<value> output = error::unsupported;
  const auto status = detail::instance_access::read(as_const(), [&](const const_instance& source) {
    output = source.read_value();
    return error::success;
  });
  return status.failed() ? result<value>{status} : output;
}

template <access_mode Access>
error basic_value_ref<Access>::set(const const_instance& input) const
  requires mutable_access<Access>
{
  if (!*this || !input.type())
    return error::invalid_state;
  if (type_.id() != input.type().id() ||
      (registry() && input.registry() && registry() != input.registry()))
    return error::invalid_argument;
  if (!in_range())
    return error::not_found;
  if (sequence_ && sequence_->write)
    return sequence_->write(const_cast<void*>(address_), index_, input.data_);
  if (binding_ && binding_->write)
    return binding_->write(binding_->state, const_cast<void*>(address_), input.data_);
  auto direct = try_borrow();
  return direct.type() ? direct.assign(input) : error::unsupported;
}

template <access_mode Access>
error basic_value_ref<Access>::set(const value& input) const
  requires mutable_access<Access>
{
  if (!*this)
    return error::invalid_state;
  if (!in_range())
    return error::not_found;
  if (!binding_ || !binding_->write) {
    if (auto direct = try_borrow(); direct.type())
      return direct.assign(input);
  }
  return detail::instance_access::replace(*this, [&](const instance& candidate) {
    return candidate.assign(input);
  });
}

error detail::instance_access::replace(const value_ref& target,
                                       const std::function<error(const instance&)>& initialize) {
  GNEISS_ASSERT(target && initialize, "替换要求有效位置与回调");
  const auto* ops = target.type_.access_;
  if (!target.writable() || !ops)
    return error::unsupported;
  temporary_value storage{*ops};
  const auto status = storage.construct_default();
  if (status.failed())
    return status;
  const instance candidate{target.type_, storage.data()};
  const auto initialized = initialize(candidate);
  return initialized.failed() ? initialized : target.set(candidate.as_const());
}

template <type_kind Kind, template <access_mode> class View>
template <access_mode Access>
result<View<Access>> cap::container<Kind, View>::bind(const basic_instance<Access>& source) const {
  if (source.type().kind() == type_kind::invalid)
    return error::invalid_state;
  if (!*this)
    return error::unsupported;
  if (source.type() != type_)
    return error::invalid_argument;
  if (!source.data_)
    return error::unsupported;
  return View<Access>{source};
}
template <access_mode Access>
result<basic_sequence_view<Access>> basic_instance<Access>::as_sequence() const noexcept {
  return capability<cap::sequence>();
}
template GNEISS_META_API result<basic_sequence_view<access_mode::read_only>>
cap::container<type_kind::sequence, basic_sequence_view>::bind(
    const basic_instance<access_mode::read_only>&) const;
template GNEISS_META_API result<basic_sequence_view<access_mode::read_write>>
cap::container<type_kind::sequence, basic_sequence_view>::bind(
    const basic_instance<access_mode::read_write>&) const;
template <access_mode Access>
result<basic_associative_view<Access>> basic_instance<Access>::as_associative() const noexcept {
  return capability<cap::associative>();
}
template GNEISS_META_API result<basic_associative_view<access_mode::read_only>>
cap::container<type_kind::associative, basic_associative_view>::bind(
    const basic_instance<access_mode::read_only>&) const;
template GNEISS_META_API result<basic_associative_view<access_mode::read_write>>
cap::container<type_kind::associative, basic_associative_view>::bind(
    const basic_instance<access_mode::read_write>&) const;
template <access_mode Access>
result<basic_optional_view<Access>> basic_instance<Access>::as_optional() const noexcept {
  return capability<cap::optional>();
}
template GNEISS_META_API result<basic_optional_view<access_mode::read_only>>
cap::container<type_kind::optional, basic_optional_view>::bind(
    const basic_instance<access_mode::read_only>&) const;
template GNEISS_META_API result<basic_optional_view<access_mode::read_write>>
cap::container<type_kind::optional, basic_optional_view>::bind(
    const basic_instance<access_mode::read_write>&) const;
template <access_mode Access>
result<basic_reference_view<Access>> basic_instance<Access>::as_reference() const noexcept {
  return capability<cap::reference>();
}
template GNEISS_META_API result<basic_reference_view<access_mode::read_only>>
cap::container<type_kind::reference, basic_reference_view>::bind(
    const basic_instance<access_mode::read_only>&) const;
template GNEISS_META_API result<basic_reference_view<access_mode::read_write>>
cap::container<type_kind::reference, basic_reference_view>::bind(
    const basic_instance<access_mode::read_write>&) const;
template <access_mode Access>
result<basic_variant_view<Access>> basic_instance<Access>::as_variant() const noexcept {
  return capability<cap::variant>();
}
template GNEISS_META_API result<basic_variant_view<access_mode::read_only>>
cap::container<type_kind::variant, basic_variant_view>::bind(
    const basic_instance<access_mode::read_only>&) const;
template GNEISS_META_API result<basic_variant_view<access_mode::read_write>>
cap::container<type_kind::variant, basic_variant_view>::bind(
    const basic_instance<access_mode::read_write>&) const;

template <access_mode Access>
property_range basic_object_view<Access>::properties() const noexcept {
  return target_.type().template capability<cap::object>().properties();
}
template <access_mode Access>
result<basic_object_view<Access>> cap::object::bind(const basic_instance<Access>& source) const {
  if (source.type().kind() == type_kind::invalid)
    return error::invalid_state;
  if (!*this)
    return error::unsupported;
  if (source.type() != type_)
    return error::invalid_argument;
  if (!source.data_)
    return error::unsupported;
  return basic_object_view<Access>{source};
}
template GNEISS_META_API result<basic_object_view<access_mode::read_only>>
cap::object::bind(const basic_instance<access_mode::read_only>&) const;
template GNEISS_META_API result<basic_object_view<access_mode::read_write>>
cap::object::bind(const basic_instance<access_mode::read_write>&) const;
template class basic_object_view<access_mode::read_only>;
template class basic_object_view<access_mode::read_write>;

template class basic_instance<access_mode::read_only>;
template class basic_instance<access_mode::read_write>;
template <access_mode Access>
result<basic_value_ref<Access>> property::bind_to(const basic_instance<Access>& object) const {
  if (!record_)
    return error::invalid_state;
  if (registry_ != object.registry())
    return error::invalid_argument;
  const auto info = object.type().template capability<cap::object>().find_property(id());
  if (!info)
    return error::not_found;
  if (info.declaring_type() != declaring_type())
    return error::invalid_argument;
  auto bound = object.template capability<cap::object>();
  return bound ? bound->bind_field(info) : result<basic_value_ref<Access>>{bound.error()};
}

result<const_value_ref> property::bind(const const_instance& object) const {
  return bind_to(object);
}

result<value_ref> property::bind(const instance& object) const {
  return bind_to(object);
}

template <access_mode Access>
result<basic_value_ref<Access>> basic_sequence_view<Access>::element(std::size_t index) const {
  if (index >= size())
    return error::not_found;
  const auto* table = ops();
  return basic_value_ref<Access>{detail::resolve_type(target_.registry(), table->element()),
                                 target_.data_, table, index};
}
template GNEISS_META_API result<const_value_ref> const_sequence_view::element(std::size_t) const;
template GNEISS_META_API result<value_ref> sequence_view::element(std::size_t) const;

bool property::supports_borrow(access_mode access) const noexcept {
  auto* ops = binding();
  return ops && (access == access_mode::read_write ? ops->borrow != nullptr
                                                   : ops->const_borrow != nullptr);
}
result<any> property::get(const const_instance& object) const {
  auto position = bind(object);
  return position ? position->get() : result<any>{position.error()};
}
result<any> property::copy(const const_instance& object) const {
  auto position = bind(object);
  return position ? position->copy() : result<any>{position.error()};
}
error property::set(const instance& object, const const_instance& input) const {
  auto position = bind(object);
  return position ? position->set(input) : position.error();
}
template <access_mode Access>
basic_instance<Access> property::try_borrow(const basic_instance<Access>& object) const {
  auto position = bind(object);
  return position ? position->try_borrow() : basic_instance<Access>{};
}
template GNEISS_META_API instance property::try_borrow(const instance&) const;
template GNEISS_META_API const_instance property::try_borrow(const const_instance&) const;
const_instance property::try_borrow_const(const const_instance& object) const {
  return try_borrow(object);
}

template class basic_value_ref<access_mode::read_only>;
template class basic_value_ref<access_mode::read_write>;
}
