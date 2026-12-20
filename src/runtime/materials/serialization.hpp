#pragma once

#include <expected>
#include <string>
#include <string_view>

#include "runtime/materials/graph.hpp"

namespace onora::materials {

auto serializeMaterialGraph(const MaterialGraph& graph) -> std::string;
auto parseMaterialGraph(std::string_view json) -> std::expected<MaterialGraph, std::string>;

}
