// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "command.h"
#include "components.h"
int main(int argc, char** argv) {
  return gneiss::asset::tools::command(argc, argv, gneiss::client_scene::register_types);
}
