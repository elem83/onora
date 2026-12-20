#include "runtime/materials/serialization.hpp"

#include <cstdint>
#include <format>
#include <simdjson.h>

namespace onora::materials {

namespace {

auto escapeJson(const std::string_view text) -> std::string {
    std::string out;
    out.reserve(text.size() + 8);
    for (const unsigned char ch : text) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (ch < 0x20) {
                    out += std::format("\\u{:04x}", ch);
                } else {
                    out += static_cast<char>(ch);
                }
                break;
        }
    }
    return out;
}

auto jsonQuoted(const std::string_view text) -> std::string {
    return "\"" + escapeJson(text) + "\"";
}

auto floatList(const std::vector<float>& values) -> std::string {
    std::string out = "[";
    bool first = true;
    for (const float v : values) {
        if (!first) {
            out += ",";
        }
        first = false;
        out += std::format("{:.9g}", v);
    }
    out += "]";
    return out;
}

auto blendName(const BlendMode mode) -> const char* {
    switch (mode) {
        case BlendMode::Opaque: return "opaque";
        case BlendMode::Masked: return "masked";
        case BlendMode::Translucent: return "translucent";
        case BlendMode::Additive: return "additive";
    }
    return "opaque";
}

auto shadingName(const ShadingModel model) -> const char* {
    switch (model) {
        case ShadingModel::DefaultLit: return "default_lit";
        case ShadingModel::Unlit: return "unlit";
    }
    return "default_lit";
}

auto readFloat(simdjson::simdjson_result<simdjson::dom::element> res, const float fallback) -> float {
    double d = 0.0;
    if (res.get(d) == simdjson::SUCCESS) {
        return static_cast<float>(d);
    }
    int64_t i = 0;
    if (res.get(i) == simdjson::SUCCESS) {
        return static_cast<float>(i);
    }
    return fallback;
}

auto readUint(simdjson::simdjson_result<simdjson::dom::element> res, const uint64_t fallback) -> uint64_t {
    uint64_t u = 0;
    if (res.get(u) == simdjson::SUCCESS) {
        return u;
    }
    int64_t i = 0;
    if (res.get(i) == simdjson::SUCCESS && i >= 0) {
        return static_cast<uint64_t>(i);
    }
    double d = 0.0;
    if (res.get(d) == simdjson::SUCCESS) {
        return static_cast<uint64_t>(d);
    }
    return fallback;
}

auto readBool(simdjson::simdjson_result<simdjson::dom::element> res, const bool fallback) -> bool {
    bool b = false;
    if (res.get(b) == simdjson::SUCCESS) {
        return b;
    }
    return fallback;
}

auto readString(simdjson::simdjson_result<simdjson::dom::element> res, std::string fallback) -> std::string {
    std::string_view sv;
    if (res.get(sv) == simdjson::SUCCESS) {
        return std::string(sv);
    }
    return fallback;
}

auto readFloats(simdjson::simdjson_result<simdjson::dom::element> res) -> std::vector<float> {
    std::vector<float> out;
    simdjson::dom::array arr;
    if (res.get(arr) != simdjson::SUCCESS) {
        return out;
    }
    for (simdjson::dom::element v : arr) {
        double d = 0.0;
        if (v.get(d) == simdjson::SUCCESS) {
            out.push_back(static_cast<float>(d));
            continue;
        }
        int64_t i = 0;
        if (v.get(i) == simdjson::SUCCESS) {
            out.push_back(static_cast<float>(i));
            continue;
        }
        out.push_back(0.0F);
    }
    return out;
}

}  // namespace

auto serializeMaterialGraph(const MaterialGraph& graph) -> std::string {
    std::string out;
    out += "{\"version\":2,\"props\":{\"blendMode\":";
    out += jsonQuoted(blendName(graph.props.blendMode));
    out += ",\"shadingModel\":";
    out += jsonQuoted(shadingName(graph.props.shadingModel));
    out += std::format(",\"twoSided\":{}}},\"mainConstants\":[", graph.props.twoSided ? "true" : "false");
    bool first = true;
    for (const MainPinConstant& c : graph.mainConstants) {
        if (!first) {
            out += ",";
        }
        first = false;
        out += std::format("{{\"pin\":{},\"values\":{}}}", jsonQuoted(c.pin), floatList(c.values));
    }
    out += "],\"nodes\":[";
    first = true;
    for (const GraphNode& n : graph.nodes) {
        if (!first) {
            out += ",";
        }
        first = false;
        out += std::format("{{\"guid\":{},\"type\":{},\"x\":{:.9g},\"y\":{:.9g},\"name\":{},\"parameter\":{},\"group\":{},\"sortPriority\":{:.9g},\"hasRange\":{},\"minValue\":{:.9g},\"maxValue\":{:.9g},\"texture\":{},\"srgb\":{},\"values\":{},\"code\":{}}}",
                           n.guid, jsonQuoted(n.typeId), n.x, n.y, jsonQuoted(n.name), jsonQuoted(n.parameter), jsonQuoted(n.group),
                           n.sortPriority, n.hasRange ? "true" : "false", n.minValue, n.maxValue,
                           jsonQuoted(n.texture), n.srgb ? "true" : "false", floatList(n.values), jsonQuoted(n.code));
    }
    out += "],\"edges\":[";
    first = true;
    for (const GraphEdge& e : graph.edges) {
        if (!first) {
            out += ",";
        }
        first = false;
        out += std::format("{{\"fromGuid\":{},\"fromPin\":{},\"toGuid\":{},\"toPin\":{}}}", e.fromGuid, jsonQuoted(e.fromPin), e.toGuid, jsonQuoted(e.toPin));
    }
    out += "],\"comments\":[";
    first = true;
    for (const CommentBox& c : graph.comments) {
        if (!first) {
            out += ",";
        }
        first = false;
        out += std::format("{{\"guid\":{},\"x\":{:.9g},\"y\":{:.9g},\"w\":{:.9g},\"h\":{:.9g},\"text\":{}}}", c.guid, c.x, c.y, c.w, c.h, jsonQuoted(c.text));
    }
    out += "]}";
    return out;
}

auto parseMaterialGraph(const std::string_view json) -> std::expected<MaterialGraph, std::string> {
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (parser.parse(json).get(root) != simdjson::SUCCESS) {
        return std::unexpected("invalid material graph JSON");
    }
    if (!root.is<simdjson::dom::object>()) {
        return std::unexpected("material graph JSON is not an object");
    }
    MaterialGraph graph;
    simdjson::dom::object propsObj;
    auto propsRes = root["props"];
    if (propsRes.get(propsObj) == simdjson::SUCCESS) {
        const std::string blend = readString(propsRes["blendMode"], readString(propsRes["blend_mode"], "opaque"));
        if (blend == "masked") {
            graph.props.blendMode = BlendMode::Masked;
        } else if (blend == "translucent") {
            graph.props.blendMode = BlendMode::Translucent;
        } else if (blend == "additive") {
            graph.props.blendMode = BlendMode::Additive;
        } else {
            graph.props.blendMode = BlendMode::Opaque;
        }
        const std::string shading = readString(propsRes["shadingModel"], readString(propsRes["shading_model"], "default_lit"));
        graph.props.shadingModel = shading == "unlit" ? ShadingModel::Unlit : ShadingModel::DefaultLit;
        graph.props.twoSided = readBool(propsRes["twoSided"], readBool(propsRes["two_sided"], false));
    }
    simdjson::dom::array constants;
    if (root["mainConstants"].get(constants) == simdjson::SUCCESS) {
        for (simdjson::dom::element item : constants) {
            MainPinConstant c;
            c.pin = readString(item["pin"], "");
            c.values = readFloats(item["values"]);
            graph.mainConstants.push_back(std::move(c));
        }
    }
    simdjson::dom::array nodes;
    if (root["nodes"].get(nodes) != simdjson::SUCCESS) {
        return std::unexpected("material graph JSON has no nodes array");
    }
    for (simdjson::dom::element item : nodes) {
        GraphNode n;
        n.guid = readUint(item["guid"], readUint(item["id"], 0));
        n.typeId = readString(item["type"], "");
        n.x = readFloat(item["x"], 0.0F);
        n.y = readFloat(item["y"], 0.0F);
        n.name = readString(item["name"], "");
        n.parameter = readString(item["parameter"], "");
        n.group = readString(item["group"], "");
        n.sortPriority = readFloat(item["sortPriority"], readFloat(item["sort_priority"], 0.0F));
        n.hasRange = readBool(item["hasRange"], readBool(item["has_range"], false));
        n.minValue = readFloat(item["minValue"], readFloat(item["min_value"], 0.0F));
        n.maxValue = readFloat(item["maxValue"], readFloat(item["max_value"], 1.0F));
        n.texture = readString(item["texture"], "");
        n.srgb = readBool(item["srgb"], true);
        n.values = readFloats(item["values"]);
        n.code = readString(item["code"], "");
        graph.nodes.push_back(std::move(n));
    }
    simdjson::dom::array edges;
    if (root["edges"].get(edges) == simdjson::SUCCESS) {
        for (simdjson::dom::element item : edges) {
            GraphEdge e;
            e.fromGuid = readUint(item["fromGuid"], readUint(item["from_guid"], readUint(item["from"], 0)));
            e.fromPin = readString(item["fromPin"], readString(item["from_pin"], ""));
            e.toGuid = readUint(item["toGuid"], readUint(item["to_guid"], readUint(item["to"], 0)));
            e.toPin = readString(item["toPin"], readString(item["to_pin"], ""));
            graph.edges.push_back(std::move(e));
        }
    }
    simdjson::dom::array comments;
    if (root["comments"].get(comments) == simdjson::SUCCESS) {
        for (simdjson::dom::element item : comments) {
            CommentBox c;
            c.guid = readUint(item["guid"], 0);
            c.x = readFloat(item["x"], 0.0F);
            c.y = readFloat(item["y"], 0.0F);
            c.w = readFloat(item["w"], 200.0F);
            c.h = readFloat(item["h"], 80.0F);
            c.text = readString(item["text"], "");
            graph.comments.push_back(std::move(c));
        }
    }
    return graph;
}

}
