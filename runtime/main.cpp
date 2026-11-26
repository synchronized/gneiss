// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/engine/function/meta_registration.hpp>
#include <gneiss/protocol/registration.hpp>

#include <gneiss/engine/core/base/error.hpp>

#include "application.hpp"

int main(int argc, char** argv) {
  gneiss::install_fatal_handler();
  try {
    auto registry = gneiss::create_engine_registry(gneiss::protocol::register_types);
    if (!registry)
      return 1;
    return gneiss::host::run_runtime_application(argc, argv, *registry);
  } catch (...) {
    gneiss::fatal_current_exception();
  }
}
