#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace onora::materials {

enum class PinType : uint8_t {
    Float,
    Float2,
    Float3,
    Float4,
    Texture2D,
    TextureCube,
};

struct PinDesc {
    const char* name = "";
    PinType type = PinType::Float;
    bool optional = false;
};

struct ExprDesc {
    const char* typeId = "";
    const char* title = "";
    const char* category = "";
    const char* keywords = "";
    uint32_t color = 0xFFFFFFFFU;
    std::vector<PinDesc> inputs;
    std::vector<PinDesc> outputs;
};

auto expressionCatalog() -> const std::vector<ExprDesc>&;
auto expressionDesc(std::string_view typeId) -> const ExprDesc*;
auto pinTypeName(PinType type) -> const char*;
auto pinTypeComponents(PinType type) -> int;
auto isTexturePin(PinType type) -> bool;

}
