// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "../../support/logging.hpp"
#include <gneiss/engine/function/application/application.hpp>
#include <gneiss/engine/function/meta_registration.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
int main() try {
  const auto published = gneiss::create_engine_registry();
  if (!published)
    return 1;
  const auto& registry = *published;
  namespace e = gneiss;
  unsigned count{};
  bool system_reported = false;
  bool valid = true;
  gneiss::test_support::log_capture logs{[&](const e::logging::record_view& event) {
    if (event.message.source == "failing.present") {
      system_reported = event.message.category == "application" &&
                        event.message.result == e::error::io &&
                        event.message.message.find("present") != std::string_view::npos;
      return;
    }
    ++count;
    valid = valid && event.message.context == 123 && event.message.result == e::error::not_found &&
            event.message.source == "loader" && event.message.category == "asset" &&
            event.message.message == "missing";
  }};
  static const e::logging::logger log{"application"};
  // Application 创建前和销毁后，日志仍属于宿主服务。
  const auto emit = [&] {
    log.write({.context = 123,
               .severity = e::logging::level::warning,
               .source = "loader",
               .category = "asset",
               .message = "missing",
               .result = e::error::not_found});
  };
  emit();
  auto created = gneiss::app::application::create({}, registry);
  if (!created)
    return 1;
  auto application = std::move(*created);
  emit();
  application->request_exit();
  if (application->run().failed())
    return 2;
  application.reset();
  emit();
  auto failing = gneiss::app::application::create({}, registry);
  if (!failing)
    return 5;
  (*failing)->add_system(gneiss::app::stage::present, "failing.present",
                         [] { return e::error::io; });
  if ((*failing)->run().error() != e::error::io)
    return 6;
  logs.service.flush();
  return count == 3 && valid && system_reported ? 0 : 3;
} catch (const std::exception& error) {
  std::cerr << error.what();
  return 4;
}
