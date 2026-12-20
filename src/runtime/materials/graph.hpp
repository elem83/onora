#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace onora::materials {

enum class BlendMode : uint8_t {
    Opaque,
    Masked,
    Translucent,
    Additive,
};

enum class ShadingModel : uint8_t {
    DefaultLit,
    Unlit,
};

struct MaterialProps {
    BlendMode blendMode = BlendMode::Opaque;
    ShadingModel shadingModel = ShadingModel::DefaultLit;
    bool twoSided = false;
};

struct MainPinConstant {
    std::string pin;
    std::vector<float> values;
};

struct GraphNode {
    uint64_t guid = 0;
    std::string typeId;
    float x = 0.0F;
    float y = 0.0F;
    std::string name;
    std::string parameter;
    std::string group;
    float sortPriority = 0.0F;
    float minValue = 0.0F;
    float maxValue = 0.0F;
    bool hasRange = false;
    std::string texture;
    bool srgb = true;
    std::vector<float> values;
    std::string code;
};

struct GraphEdge {
    uint64_t fromGuid = 0;
    std::string fromPin;
    uint64_t toGuid = 0;
    std::string toPin;
};

struct CommentBox {
    uint64_t guid = 0;
    float x = 0.0F;
    float y = 0.0F;
    float w = 200.0F;
    float h = 80.0F;
    std::string text;
};

struct MaterialGraph {
    MaterialProps props;
    std::vector<MainPinConstant> mainConstants;
    std::vector<GraphNode> nodes;
    std::vector<GraphEdge> edges;
    std::vector<CommentBox> comments;
};

constexpr uint64_t kMainNodeGuid = 0;
constexpr const char* kMainNodeType = "Material";
constexpr uint64_t kTemplateRevision = 1;

}
