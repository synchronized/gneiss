// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <filesystem>
#include <string>
#include <string_view>
namespace gneiss::asset::tools::detail {
using validator = bool (*)(std::string_view, std::string_view);
bool stage(const std::filesystem::path&, const std::string&, const std::string&, std::size_t,
           validator);
bool recover(const std::filesystem::path&, std::size_t, validator);
}
