#include "runtime/materials/compiler.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <unordered_map>
#include <unordered_set>

#include "runtime/materials/expressions.hpp"
#include "runtime/materials/serialization.hpp"

namespace onora::materials {

namespace {

auto sanitizeIdent(const std::string& text) -> std::string {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_') {
            out.push_back(ch);
        } else {
            out.push_back('_');
        }
    }
    if (out.empty()) {
        out = "p";
    }
    if (out[0] >= '0' && out[0] <= '9') {
        out.insert(out.begin(), '_');
    }
    return out;
}

auto upperIdent(const std::string& text) -> std::string {
    std::string out = sanitizeIdent(text);
    for (char& ch : out) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return out;
}

auto slangType(const PinType t) -> const char* {
    return pinTypeName(t);
}

auto typeFromComponents(const int n) -> PinType {
    switch (std::clamp(n, 1, 4)) {
        case 1: return PinType::Float;
        case 2: return PinType::Float2;
        case 3: return PinType::Float3;
        default: return PinType::Float4;
    }
}

auto promoteType(const PinType a, const PinType b) -> PinType {
    return typeFromComponents(std::max(pinTypeComponents(a), pinTypeComponents(b)));
}

auto castExpr(const std::string& expr, const PinType from, const PinType to) -> std::string {
    if (from == to) {
        return expr;
    }
    const int fc = pinTypeComponents(from);
    const int tc = pinTypeComponents(to);
    if (fc == 1) {
        return std::format("{}({})", slangType(to), expr);
    }
    if (tc == 1) {
        return std::format("({}).x", expr);
    }
    if (tc > fc) {
        std::string args;
        for (int i = 0; i < fc; ++i) {
            if (i > 0) {
                args += ", ";
            }
            args += std::format("({}).{}", expr, "xyzw"[i]);
        }
        for (int i = fc; i < tc; ++i) {
            args += std::format(", {}.0", i == 3 ? 1 : 0);
        }
        return std::format("{}({})", slangType(to), args);
    }
    std::string args;
    for (int i = 0; i < tc; ++i) {
        if (i > 0) {
            args += ", ";
        }
        args += std::format("({}).{}", expr, "xyzw"[i]);
    }
    return std::format("{}({})", slangType(to), args);
}

auto nodeValue(const GraphNode& node, const size_t i, const float fallback) -> float {
    return i < node.values.size() ? node.values[i] : fallback;
}

auto parameterName(const GraphNode& node) -> std::string {
    if (!node.parameter.empty()) {
        return sanitizeIdent(node.parameter);
    }
    if (!node.name.empty()) {
        return sanitizeIdent(node.name);
    }
    return std::format("{}_{}", sanitizeIdent(node.typeId), node.guid);
}

auto constantExpr(const PinType type, const std::vector<float>& values) -> std::string {
    const int n = pinTypeComponents(type);
    if (n == 1) {
        return std::format("{:.6f}", values.empty() ? 0.0F : values[0]);
    }
    std::string args;
    for (int i = 0; i < n; ++i) {
        if (i > 0) {
            args += ", ";
        }
        args += std::format("{:.6f}", static_cast<size_t>(i) < values.size() ? values[static_cast<size_t>(i)] : 0.0F);
    }
    return std::format("{}({})", slangType(type), args);
}

struct Value {
    std::string expr;
    PinType type = PinType::Float;
};

using CResult = std::expected<Value, CompileError>;
using VResult = std::expected<void, CompileError>;

auto fail(const uint64_t guid, std::string message) -> CompileError {
    return CompileError{.guid = guid, .message = std::move(message)};
}

struct Compiler {
    const MaterialGraph& graph;
    bool vertexStage = false;
    std::unordered_map<uint64_t, const GraphNode*> nodes;
    std::unordered_map<uint64_t, std::unordered_map<std::string, GraphEdge>> incoming;
    std::unordered_set<uint64_t> emitted;
    std::unordered_set<uint64_t> visiting;
    std::unordered_map<uint64_t, std::unordered_map<std::string, Value>> results;
    std::unordered_map<uint64_t, std::string> textureUvExpr;
    std::unordered_map<std::string, std::string> uniformDecls;
    std::string body;
    std::string uniforms;
    std::string featureDecls;
    std::string helperCode;
    std::string customSurface;
    std::string customVertex;
    std::string customAlpha;
    CompiledVariant out;

    explicit Compiler(const MaterialGraph& g) : graph(g) {}

    auto addUniform(const uint64_t guid, const std::string& name, const std::string& declaration) -> VResult {
        if (auto it = uniformDecls.find(name); it != uniformDecls.end()) {
            if (it->second != declaration) {
                return std::unexpected(fail(guid, std::format("material parameter '{}' is declared with conflicting types or defaults", name)));
            }
            return {};
        }
        uniformDecls[name] = declaration;
        uniforms += declaration + "\n";
        return {};
    }

    auto emitNode(const uint64_t guid) -> VResult;
    auto getOutput(const uint64_t guid, const std::string& pin) -> CResult;
    auto getInput(const uint64_t guid, const std::string& pin, const Value& fallback) -> CResult;
};

auto Compiler::getOutput(const uint64_t guid, const std::string& pin) -> CResult {
    auto it = results.find(guid);
    if (it == results.end()) {
        if (auto r = emitNode(guid); !r) {
            return std::unexpected(r.error());
        }
        it = results.find(guid);
    }
    if (it == results.end()) {
        return std::unexpected(fail(guid, std::format("node {} produced no outputs", guid)));
    }
    if (auto pinIt = it->second.find(pin); pinIt != it->second.end()) {
        return pinIt->second;
    }
    if (it->second.size() == 1) {
        return it->second.begin()->second;
    }
    return std::unexpected(fail(guid, std::format("node {} has no output pin '{}'", guid, pin)));
}

auto Compiler::getInput(const uint64_t guid, const std::string& pin, const Value& fallback) -> CResult {
    auto nodeIt = incoming.find(guid);
    if (nodeIt == incoming.end()) {
        return fallback;
    }
    auto edgeIt = nodeIt->second.find(pin);
    if (edgeIt == nodeIt->second.end()) {
        return fallback;
    }
    return getOutput(edgeIt->second.fromGuid, edgeIt->second.fromPin);
}

auto Compiler::emitNode(const uint64_t guid) -> VResult {
    if (emitted.contains(guid)) {
        return {};
    }
    if (visiting.contains(guid)) {
        return std::unexpected(fail(guid, std::format("material graph contains a cycle at node {}", guid)));
    }
    const auto it = nodes.find(guid);
    if (it == nodes.end()) {
        return std::unexpected(fail(guid, std::format("missing graph node {}", guid)));
    }
    const GraphNode& node = *it->second;
    const ExprDesc* desc = expressionDesc(node.typeId);
    if (desc == nullptr) {
        return std::unexpected(fail(guid, std::format("unknown material expression type '{}'", node.typeId)));
    }
    if (node.typeId == kMainNodeType) {
        return std::unexpected(fail(guid, "Material main node must not be stored as a graph node"));
    }
    visiting.insert(guid);
    const std::string v = std::format("n{}", guid);
    auto emit = [&](const std::string& pin, const PinType type, const std::string& expr) {
        const std::string name = v + "_" + sanitizeIdent(pin);
        body += std::format("    {} {} = {};\n", slangType(type), name, expr);
        results[guid][pin] = Value{.expr = name, .type = type};
    };
    auto input = [&](const std::string& pin, const Value& fallback) -> CResult {
        auto r = getInput(guid, pin, fallback);
        if (!r) {
            return r;
        }
        if (isTexturePin(r->type)) {
            return std::unexpected(fail(guid, std::format("texture output connected to numeric input '{}' of node {}", pin, guid)));
        }
        return r;
    };
    const std::string& t = node.typeId;
    VResult step = [&]() -> VResult {
        if (t == "Comment") {
            return {};
        }
        if (t == "ScalarParameter") {
            const std::string name = parameterName(node);
            const float def = nodeValue(node, 0, 0.0F);
            if (auto r = addUniform(guid, name, std::format("uniform float {} = {:.6f};", name, def)); !r) {
                return r;
            }
            emit("Value", PinType::Float, name);
            bool known = false;
            for (const SceneShaderParam& p : out.params) {
                known = known || p.name == name;
            }
            if (!known) {
                out.params.push_back(SceneShaderParam{.name = name, .values = {def}});
            }
            return {};
        }
        if (t == "Vector3Parameter") {
            const std::string name = parameterName(node);
            const float r = nodeValue(node, 0, 1.0F);
            const float g = nodeValue(node, 1, 1.0F);
            const float b = nodeValue(node, 2, 1.0F);
            if (auto u = addUniform(guid, name, std::format("uniform vec3 {} : color = vec3({:.6f}, {:.6f}, {:.6f});", name, r, g, b)); !u) {
                return u;
            }
            emit("RGB", PinType::Float3, name);
            bool known = false;
            for (const SceneShaderParam& p : out.params) {
                known = known || p.name == name;
            }
            if (!known) {
                out.params.push_back(SceneShaderParam{.name = name, .values = {r, g, b}});
            }
            return {};
        }
        if (t == "HelperCode") {
            if (!node.code.empty()) {
                helperCode += node.code + "\n";
            }
            return {};
        }
        if (t == "CustomSurface") {
            if (!node.code.empty()) {
                customSurface += node.code + "\n";
            }
            return {};
        }
        if (t == "CustomVertex") {
            if (!node.code.empty()) {
                customVertex += node.code + "\n";
            }
            return {};
        }
        if (t == "CustomAlpha") {
            if (!node.code.empty()) {
                customAlpha += node.code + "\n";
            }
            return {};
        }
        if (t == "VectorParameter") {
            const std::string name = parameterName(node);
            const float r = nodeValue(node, 0, 1.0F);
            const float g = nodeValue(node, 1, 1.0F);
            const float b = nodeValue(node, 2, 1.0F);
            const float a = nodeValue(node, 3, 1.0F);
            if (auto u = addUniform(guid, name, std::format("uniform vec4 {} : color = vec4({:.6f}, {:.6f}, {:.6f}, {:.6f});", name, r, g, b, a)); !u) {
                return u;
            }
            emit("RGB", PinType::Float3, name + ".rgb");
            emit("A", PinType::Float, name + ".a");
            bool known = false;
            for (const SceneShaderParam& p : out.params) {
                known = known || p.name == name;
            }
            if (!known) {
                out.params.push_back(SceneShaderParam{.name = name, .values = {r, g, b, a}});
            }
            return {};
        }
        if (t == "TextureSampleParameter2D" || t == "TextureSample" || t == "TextureObject") {
            const bool isParam = t == "TextureSampleParameter2D";
            const std::string name = t == "TextureObject" || isParam ? parameterName(node) : std::format("graph_tex_{}", guid);
            if (node.texture.empty()) {
                return std::unexpected(fail(guid, std::format("texture node {} has no texture path", guid)));
            }
            if (auto u = addUniform(guid, name, std::format("uniform sampler2D {};", name)); !u) {
                return u;
            }
            bool known = false;
            for (const SceneShaderTexture& tex : out.textures) {
                known = known || tex.uniform == name;
            }
            if (!known) {
                out.textures.push_back(SceneShaderTexture{.uniform = name, .path = node.texture, .srgb = node.srgb});
            }
            results[guid]["Texture"] = Value{.expr = name, .type = PinType::Texture2D};
            if (t == "TextureObject") {
                return {};
            }
            auto uv = input("UVs", Value{.expr = "f.uv", .type = PinType::Float2});
            if (!uv) {
                return std::unexpected(uv.error());
            }
            const std::string rgba = v + "_RGBA";
            const std::string uvExpr = castExpr(uv->expr, uv->type, PinType::Float2);
            textureUvExpr[guid] = uvExpr;
            body += std::format("    float4 {} = texture_lod({}, {}, graphLod);\n", rgba, name, uvExpr);
            ++out.stats.textureSamples;
            results[guid]["RGB"] = Value{.expr = rgba + ".rgb", .type = PinType::Float3};
            results[guid]["R"] = Value{.expr = rgba + ".r", .type = PinType::Float};
            results[guid]["G"] = Value{.expr = rgba + ".g", .type = PinType::Float};
            results[guid]["B"] = Value{.expr = rgba + ".b", .type = PinType::Float};
            results[guid]["A"] = Value{.expr = rgba + ".a", .type = PinType::Float};
            return {};
        }
        if (t == "TextureSampleParameterCube") {
            const std::string name = parameterName(node);
            if (node.texture.empty()) {
                return std::unexpected(fail(guid, std::format("texture node {} has no texture path", guid)));
            }
            if (auto u = addUniform(guid, name, std::format("uniform samplerCube {};", name)); !u) {
                return u;
            }
            bool known = false;
            for (const SceneShaderTexture& tex : out.textures) {
                known = known || tex.uniform == name;
            }
            if (!known) {
                out.textures.push_back(SceneShaderTexture{.uniform = name, .path = node.texture, .srgb = node.srgb});
            }
            results[guid]["Texture"] = Value{.expr = name, .type = PinType::TextureCube};
            auto dir = input("Dir", Value{.expr = "normalize(f.world_pos)", .type = PinType::Float3});
            if (!dir) {
                return std::unexpected(dir.error());
            }
            const std::string rgba = v + "_RGBA";
            body += std::format("    float4 {} = texture_cube_lod({}, {}, graphLod);\n", rgba, name, castExpr(dir->expr, dir->type, PinType::Float3));
            ++out.stats.textureSamples;
            results[guid]["RGB"] = Value{.expr = rgba + ".rgb", .type = PinType::Float3};
            results[guid]["A"] = Value{.expr = rgba + ".a", .type = PinType::Float};
            return {};
        }
        if (t == "StaticSwitch") {
            const std::string name = sanitizeIdent(parameterName(node));
            const bool def = nodeValue(node, 0, 1.0F) != 0.0F;
            featureDecls += std::format("feature {} = {};\n", name, def ? "true" : "false");
            bool known = false;
            for (const SceneShaderFeature& f : out.features) {
                known = known || f.name == name;
            }
            if (!known) {
                out.features.push_back(SceneShaderFeature{.name = name, .value = def});
            }
            auto a = input("A", Value{.expr = "float3(0.0)", .type = PinType::Float3});
            auto b = input("B", Value{.expr = "float3(1.0)", .type = PinType::Float3});
            if (!a || !b) {
                return std::unexpected(!a ? a.error() : b.error());
            }
            const PinType ty = promoteType(a->type, b->type);
            emit("Out", ty, std::format("(BM_FEATURE_{} ? {} : {})", upperIdent(name), castExpr(a->expr, a->type, ty), castExpr(b->expr, b->type, ty)));
            return {};
        }
        if (t == "TextureCoordinate") {
            const float u = nodeValue(node, 0, 1.0F);
            const float vv = nodeValue(node, 1, 1.0F);
            emit("UV", PinType::Float2, std::format("{} * float2({:.6f}, {:.6f})", vertexStage ? "v.uv" : "f.uv", u, vv));
            return {};
        }
        if (t == "Panner") {
            auto coord = input("Coordinate", Value{.expr = "f.uv", .type = PinType::Float2});
            if (!coord) {
                return std::unexpected(coord.error());
            }
            const float sx = nodeValue(node, 0, 0.1F);
            const float sy = nodeValue(node, 1, 0.0F);
            emit("UV", PinType::Float2, std::format("{} + TIME * float2({:.6f}, {:.6f})", castExpr(coord->expr, coord->type, PinType::Float2), sx, sy));
            return {};
        }
        if (t == "Constant") {
            emit("Value", PinType::Float, std::format("{:.6f}", nodeValue(node, 0, 0.0F)));
            return {};
        }
        if (t == "Constant2Vector") {
            emit("XY", PinType::Float2, constantExpr(PinType::Float2, node.values));
            return {};
        }
        if (t == "Constant3Vector") {
            emit("RGB", PinType::Float3, constantExpr(PinType::Float3, node.values));
            return {};
        }
        if (t == "Constant4Vector") {
            emit("RGBA", PinType::Float4, constantExpr(PinType::Float4, node.values));
            return {};
        }
        if (t == "Multiply" || t == "Add" || t == "Subtract" || t == "Divide" || t == "Power" || t == "Min" || t == "Max") {
            const std::string pinA = t == "Power" ? "Base" : "A";
            const std::string pinB = t == "Power" ? "Exponent" : "B";
            auto a = input(pinA, Value{.expr = (t == "Multiply" || t == "Divide") ? "1.0" : "0.0", .type = PinType::Float});
            auto b = input(pinB, Value{.expr = t == "Power" ? "2.0" : ((t == "Multiply" || t == "Divide") ? "1.0" : "0.0"), .type = PinType::Float});
            if (!a || !b) {
                return std::unexpected(!a ? a.error() : b.error());
            }
            const PinType ty = promoteType(a->type, b->type);
            const std::string ea = castExpr(a->expr, a->type, ty);
            const std::string eb = castExpr(b->expr, b->type, ty);
            if (t == "Multiply") {
                emit("Out", ty, std::format("({}) * ({})", ea, eb));
            } else if (t == "Add") {
                emit("Out", ty, std::format("({}) + ({})", ea, eb));
            } else if (t == "Subtract") {
                emit("Out", ty, std::format("({}) - ({})", ea, eb));
            } else if (t == "Divide") {
                emit("Out", ty, std::format("({}) / max(({}), {})", ea, eb, castExpr("1.0e-5", PinType::Float, ty)));
            } else if (t == "Power") {
                emit("Out", ty, std::format("pow(max(({}), {}), ({}))", ea, castExpr("1.0e-5", PinType::Float, ty), eb));
            } else if (t == "Min") {
                emit("Out", ty, std::format("min(({}), ({}))", ea, eb));
            } else {
                emit("Out", ty, std::format("max(({}), ({}))", ea, eb));
            }
            return {};
        }
        if (t == "Lerp" || t == "LinearInterpolate") {
            auto a = input("A", Value{.expr = "0.0", .type = PinType::Float});
            auto b = input("B", Value{.expr = "1.0", .type = PinType::Float});
            auto alpha = input("Alpha", Value{.expr = "0.5", .type = PinType::Float});
            if (!a || !b || !alpha) {
                return std::unexpected(!a ? a.error() : (!b ? b.error() : alpha.error()));
            }
            const PinType ty = promoteType(a->type, b->type);
            emit("Out", ty, std::format("lerp({}, {}, {})", castExpr(a->expr, a->type, ty), castExpr(b->expr, b->type, ty), castExpr(alpha->expr, alpha->type, ty)));
            return {};
        }
        if (t == "Clamp") {
            auto vIn = input("Value", Value{.expr = "0.0", .type = PinType::Float});
            auto mn = input("Min", Value{.expr = "0.0", .type = PinType::Float});
            auto mx = input("Max", Value{.expr = "1.0", .type = PinType::Float});
            if (!vIn || !mn || !mx) {
                return std::unexpected(fail(guid, "clamp input failed"));
            }
            const PinType ty = promoteType(vIn->type, promoteType(mn->type, mx->type));
            emit("Out", ty, std::format("clamp({}, {}, {})", castExpr(vIn->expr, vIn->type, ty), castExpr(mn->expr, mn->type, ty), castExpr(mx->expr, mx->type, ty)));
            return {};
        }
        if (t == "SmoothStep") {
            auto mn = input("Min", Value{.expr = "0.0", .type = PinType::Float});
            auto mx = input("Max", Value{.expr = "1.0", .type = PinType::Float});
            auto vIn = input("Value", Value{.expr = "0.0", .type = PinType::Float});
            if (!mn || !mx || !vIn) {
                return std::unexpected(fail(guid, "smoothstep input failed"));
            }
            const PinType ty = promoteType(vIn->type, promoteType(mn->type, mx->type));
            emit("Out", ty, std::format("smoothstep({}, {}, {})", castExpr(mn->expr, mn->type, ty), castExpr(mx->expr, mx->type, ty), castExpr(vIn->expr, vIn->type, ty)));
            return {};
        }
        if (t == "Saturate" || t == "OneMinus" || t == "Abs" || t == "Floor" || t == "Ceil" || t == "Frac" || t == "Sine" || t == "Cosine" || t == "Exp" || t == "Log2" || t == "Sqrt") {
            auto vIn = input("Value", Value{.expr = "0.0", .type = PinType::Float});
            if (!vIn) {
                return std::unexpected(vIn.error());
            }
            const PinType ty = vIn->type;
            const std::string e = castExpr(vIn->expr, vIn->type, ty);
            if (t == "Saturate") {
                emit("Out", ty, std::format("saturate({})", e));
            } else if (t == "OneMinus") {
                emit("Out", ty, std::format("{} - ({})", castExpr("1.0", PinType::Float, ty), e));
            } else if (t == "Abs") {
                emit("Out", ty, std::format("abs({})", e));
            } else if (t == "Floor") {
                emit("Out", ty, std::format("floor({})", e));
            } else if (t == "Ceil") {
                emit("Out", ty, std::format("ceil({})", e));
            } else if (t == "Frac") {
                emit("Out", ty, std::format("frac({})", e));
            } else if (t == "Sine") {
                emit("Out", ty, std::format("sin({})", e));
            } else if (t == "Cosine") {
                emit("Out", ty, std::format("cos({})", e));
            } else if (t == "Exp") {
                emit("Out", ty, std::format("exp({})", e));
            } else if (t == "Log2") {
                emit("Out", ty, std::format("log2(max(({}), 1.0e-5))", e));
            } else {
                emit("Out", ty, std::format("sqrt(max(({}), 0.0))", e));
            }
            return {};
        }
        if (t == "Normalize") {
            auto vIn = input("Value", Value{.expr = "float3(0.0, 0.0, 1.0)", .type = PinType::Float3});
            if (!vIn) {
                return std::unexpected(vIn.error());
            }
            emit("Out", PinType::Float3, std::format("normalize({})", castExpr(vIn->expr, vIn->type, PinType::Float3)));
            return {};
        }
        if (t == "DotProduct" || t == "CrossProduct" || t == "Length") {
            if (t == "Length") {
                auto vIn = input("Value", Value{.expr = "float3(0.0)", .type = PinType::Float3});
                if (!vIn) {
                    return std::unexpected(vIn.error());
                }
                emit("Out", PinType::Float, std::format("length({})", castExpr(vIn->expr, vIn->type, PinType::Float3)));
                return {};
            }
            auto a = input("A", Value{.expr = "float3(0.0)", .type = PinType::Float3});
            auto b = input("B", Value{.expr = "float3(0.0)", .type = PinType::Float3});
            if (!a || !b) {
                return std::unexpected(!a ? a.error() : b.error());
            }
            const std::string ea = castExpr(a->expr, a->type, PinType::Float3);
            const std::string eb = castExpr(b->expr, b->type, PinType::Float3);
            if (t == "DotProduct") {
                emit("Out", PinType::Float, std::format("dot({}, {})", ea, eb));
            } else {
                emit("Out", PinType::Float3, std::format("cross({}, {})", ea, eb));
            }
            return {};
        }
        if (t == "AppendVector") {
            auto a = input("A", Value{.expr = "0.0", .type = PinType::Float});
            auto b = input("B", Value{.expr = "0.0", .type = PinType::Float});
            if (!a || !b) {
                return std::unexpected(!a ? a.error() : b.error());
            }
            const int total = std::min(4, pinTypeComponents(a->type) + pinTypeComponents(b->type));
            const PinType ty = typeFromComponents(total);
            std::string args;
            int idx = 0;
            for (int i = 0; i < pinTypeComponents(a->type) && idx < 4; ++i, ++idx) {
                if (!args.empty()) {
                    args += ", ";
                }
                args += std::format("({}).{}", a->expr, "xyzw"[i]);
            }
            for (int i = 0; i < pinTypeComponents(b->type) && idx < 4; ++i, ++idx) {
                if (!args.empty()) {
                    args += ", ";
                }
                args += std::format("({}).{}", b->expr, "xyzw"[i]);
            }
            emit("Out", ty, std::format("{}({})", slangType(ty), args));
            return {};
        }
        if (t == "ComponentMask") {
            auto vIn = input("Value", Value{.expr = "float4(0.0)", .type = PinType::Float4});
            if (!vIn) {
                return std::unexpected(vIn.error());
            }
            const std::string e = castExpr(vIn->expr, vIn->type, PinType::Float4);
            std::string args;
            for (int i = 0; i < 4; ++i) {
                if (i > 0) {
                    args += ", ";
                }
                const int sel = std::clamp(static_cast<int>(nodeValue(node, static_cast<size_t>(i), static_cast<float>(i))), 0, 3);
                args += std::format("({}).{}", e, "xyzw"[sel]);
            }
            emit("Out", PinType::Float4, std::format("float4({})", args));
            return {};
        }
        if (t == "BreakOutFloat4Components" || t == "BreakOutFloat3Components" || t == "BreakOutFloat2Components") {
            const int comps = t == "BreakOutFloat4Components" ? 4 : (t == "BreakOutFloat3Components" ? 3 : 2);
            const PinType inType = typeFromComponents(comps);
            auto vIn = input("Value", Value{.expr = constantExpr(inType, {}), .type = inType});
            if (!vIn) {
                return std::unexpected(vIn.error());
            }
            const std::string e = castExpr(vIn->expr, vIn->type, inType);
            const char* names3 = "RGBx";
            const char* names2 = "XY";
            const char* names4 = "RGBA";
            const char* names = comps == 4 ? names4 : (comps == 3 ? names3 : names2);
            for (int i = 0; i < comps; ++i) {
                emit(std::string(1, names[i]), PinType::Float, std::format("({}).{}", e, "xyzw"[i]));
            }
            return {};
        }
        if (t == "Fresnel") {
            auto nrm = input("Normal", Value{.expr = "f.normal", .type = PinType::Float3});
            auto expo = input("Exponent", Value{.expr = std::format("{:.6f}", nodeValue(node, 0, 5.0F)), .type = PinType::Float});
            if (!nrm || !expo) {
                return std::unexpected(!nrm ? nrm.error() : expo.error());
            }
            const std::string en = castExpr(nrm->expr, nrm->type, PinType::Float3);
            const std::string ee = castExpr(expo->expr, expo->type, PinType::Float);
            emit("Out", PinType::Float, std::format("pow(1.0 - saturate(dot(normalize({}), normalize(f.view_dir))), {})", en, ee));
            return {};
        }
        if (t == "Time") {
            emit("Out", PinType::Float, "TIME");
            return {};
        }
        if (t == "DeltaTime") {
            emit("Out", PinType::Float, "DELTA_TIME");
            return {};
        }
        if (t == "WorldPosition") {
            emit("XYZ", PinType::Float3, vertexStage ? "v.world_pos" : "f.world_pos");
            return {};
        }
        if (t == "LocalPosition") {
            emit("XYZ", PinType::Float3, vertexStage ? "v.local_pos" : "f.world_pos");
            return {};
        }
        if (t == "PixelNormalWS") {
            emit("Normal", PinType::Float3, vertexStage ? "normalize(v.normal)" : "normalize(f.normal)");
            return {};
        }
        if (t == "VertexNormalWS") {
            emit("Normal", PinType::Float3, vertexStage ? "normalize(v.normal)" : "normalize(f.geometric_normal)");
            return {};
        }
        if (t == "CameraVectorWS") {
            emit("Vector", PinType::Float3, "normalize(f.view_dir)");
            return {};
        }
        if (t == "BreakOutORM") {
            auto orm = input("ORM", Value{.expr = "float4(1.0, 0.5, 0.0, 0.5)", .type = PinType::Float4});
            if (!orm) {
                return std::unexpected(orm.error());
            }
            const std::string e = castExpr(orm->expr, orm->type, PinType::Float4);
            emit("AO", PinType::Float, std::format("({}).r", e));
            emit("Roughness", PinType::Float, std::format("({}).g", e));
            emit("Metallic", PinType::Float, std::format("({}).b", e));
            emit("Height", PinType::Float, std::format("({}).a", e));
            return {};
        }
        if (t == "HeightLerp") {
            auto a = input("A", Value{.expr = "float3(0.0)", .type = PinType::Float3});
            auto b = input("B", Value{.expr = "float3(1.0)", .type = PinType::Float3});
            auto h = input("Height", Value{.expr = "0.5", .type = PinType::Float});
            auto bl = input("Blend", Value{.expr = "0.5", .type = PinType::Float});
            auto ct = input("Contrast", Value{.expr = std::format("{:.6f}", nodeValue(node, 0, 0.15F)), .type = PinType::Float});
            if (!a || !b || !h || !bl || !ct) {
                return std::unexpected(!a ? a.error() : (!b ? b.error() : (!h ? h.error() : (!bl ? bl.error() : ct.error()))));
            }
            const std::string ea = castExpr(a->expr, a->type, PinType::Float3);
            const std::string eb = castExpr(b->expr, b->type, PinType::Float3);
            const std::string eh = castExpr(h->expr, h->type, PinType::Float);
            const std::string ebl = castExpr(bl->expr, bl->type, PinType::Float);
            const std::string ect = castExpr(ct->expr, ct->type, PinType::Float);
            const std::string maskVar = std::format("n{}_mask", guid);
            body += std::format("    float {} = saturate((({}) + ({}) * 2.0 - 1.0) / max({}, 0.001));\n",
                                maskVar, eh, ebl, ect);
            emit("Mask", PinType::Float, maskVar);
            emit("Out", PinType::Float3, std::format("lerp({}, {}, {})", ea, eb, maskVar));
            return {};
        }
        if (t == "WorldAlignedBlend") {
            auto sh = input("Sharpness", Value{.expr = std::format("{:.6f}", nodeValue(node, 0, 4.0F)), .type = PinType::Float});
            auto bi = input("Bias", Value{.expr = std::format("{:.6f}", nodeValue(node, 1, 0.0F)), .type = PinType::Float});
            if (!sh || !bi) {
                return std::unexpected(!sh ? sh.error() : bi.error());
            }
            const std::string esh = castExpr(sh->expr, sh->type, PinType::Float);
            const std::string ebi = castExpr(bi->expr, bi->type, PinType::Float);
            emit("Alpha", PinType::Float,
                 std::format("saturate(pow(saturate(dot(normalize(f.geometric_normal), float3(0.0, 1.0, 0.0)) + ({})), max({}, 0.01)))",
                             ebi, esh));
            return {};
        }
        if (t == "WorldHeightMask") {
            auto st = input("StartHeight", Value{.expr = std::format("{:.6f}", nodeValue(node, 0, 0.0F)), .type = PinType::Float});
            auto en = input("EndHeight", Value{.expr = std::format("{:.6f}", nodeValue(node, 1, 1.0F)), .type = PinType::Float});
            auto ct = input("Contrast", Value{.expr = std::format("{:.6f}", nodeValue(node, 2, 1.0F)), .type = PinType::Float});
            if (!st || !en || !ct) {
                return std::unexpected(!st ? st.error() : (!en ? en.error() : ct.error()));
            }
            const std::string est = castExpr(st->expr, st->type, PinType::Float);
            const std::string een = castExpr(en->expr, en->type, PinType::Float);
            const std::string ect = castExpr(ct->expr, ct->type, PinType::Float);
            emit("Alpha", PinType::Float,
                 std::format("saturate(pow(saturate((f.world_pos.y - ({})) / max(({}) - ({}), 0.001)), max({}, 0.01)))",
                             est, een, est, ect));
            return {};
        }
        if (t == "WetnessLayer") {
            auto bc = input("BaseColor", Value{.expr = "float3(0.5)", .type = PinType::Float3});
            auto rg = input("Roughness", Value{.expr = "0.6", .type = PinType::Float});
            auto wt = input("Wetness", Value{.expr = "0.0", .type = PinType::Float});
            if (!bc || !rg || !wt) {
                return std::unexpected(!bc ? bc.error() : (!rg ? rg.error() : wt.error()));
            }
            const std::string ebc = castExpr(bc->expr, bc->type, PinType::Float3);
            const std::string erg = castExpr(rg->expr, rg->type, PinType::Float);
            const std::string ewt = castExpr(wt->expr, wt->type, PinType::Float);
            const std::string wVar = std::format("n{}_wet", guid);
            body += std::format("    float {} = saturate({});\n", wVar, ewt);
            emit("BaseColor", PinType::Float3, std::format("lerp({}, ({}) * 0.45, {})", ebc, ebc, wVar));
            emit("Roughness", PinType::Float, std::format("lerp({}, 0.06, {})", erg, wVar));
            return {};
        }
        if (t == "BaseSurface") {
            emit("BaseColor", PinType::Float3, "base_albedo");
            emit("Normal", PinType::Float3, "base_normal");
            emit("Roughness", PinType::Float, "base_roughness");
            emit("Metallic", PinType::Float, "base_metalness");
            emit("AO", PinType::Float, "base_ao");
            return {};
        }
        if (t == "VertexColor") {
            emit("RGB", PinType::Float3, vertexStage ? "float3(1.0, 1.0, 1.0)" : "f.color.rgb");
            emit("A", PinType::Float, vertexStage ? "1.0" : "f.color.a");
            return {};
        }
        if (t == "Reroute") {
            auto vIn = input("In", Value{.expr = "0.0", .type = PinType::Float});
            if (!vIn) {
                return std::unexpected(vIn.error());
            }
            emit("Out", vIn->type, vIn->expr);
            return {};
        }
        if (t == "TriplanarUV") {
            auto scl = input("Scale", Value{.expr = std::format("{:.6f}", nodeValue(node, 0, 1.0F)), .type = PinType::Float});
            if (!scl) {
                return std::unexpected(scl.error());
            }
            const std::string es = castExpr(scl->expr, scl->type, PinType::Float);
            const std::string an = std::format("n{}_an", guid);
            const std::string uv = std::format("n{}_tuv", guid);
            body += std::format("    float3 {} = abs(normalize(f.geometric_normal));\n", an);
            body += std::format("    float2 {} = (({}.x >= {}.y && {}.x >= {}.z) ? f.world_pos.zy : ({}.y >= {}.z ? f.world_pos.xz : f.world_pos.xy)) * ({});\n",
                                uv, an, an, an, an, an, an, es);
            emit("UV", PinType::Float2, uv);
            return {};
        }
        if (t == "ParallaxOffset") {
            auto uv = input("UV", Value{.expr = "f.uv", .type = PinType::Float2});
            auto h = input("Height", Value{.expr = "0.5", .type = PinType::Float});
            auto d = input("Depth", Value{.expr = std::format("{:.6f}", nodeValue(node, 0, 0.035F)), .type = PinType::Float});
            if (!uv || !h || !d) {
                return std::unexpected(!uv ? uv.error() : (!h ? h.error() : d.error()));
            }
            const std::string euv = castExpr(uv->expr, uv->type, PinType::Float2);
            const std::string eh = castExpr(h->expr, h->type, PinType::Float);
            const std::string ed = castExpr(d->expr, d->type, PinType::Float);
            const std::string vn = std::format("n{}_vn", guid);
            const std::string vt = std::format("n{}_vt", guid);
            const std::string vo = std::format("n{}_puv", guid);
            body += std::format("    float3 {} = normalize(f.view_dir);\n", vn);
            body += std::format("    float3 {} = abs(normalize(f.geometric_normal));\n", vt);
            body += std::format("    float2 {} = ({}.x >= {}.y && {}.x >= {}.z) ? {}.zy : ({}.y >= {}.z ? {}.xz : {}.xy);\n",
                                vo, vt, vt, vt, vt, vn, vt, vt, vn, vn);
            emit("UV", PinType::Float2, std::format("({}) - {} * ((({}) - 0.5) * ({}) / max(abs(dot({}, normalize(f.geometric_normal))), 0.25))", euv, vo, eh, ed, vn));
            return {};
        }
        if (t == "Noise") {
            auto pos = input("Position", Value{.expr = vertexStage ? "v.world_pos" : "f.world_pos", .type = PinType::Float3});
            auto scl = input("Scale", Value{.expr = "1.0", .type = PinType::Float});
            if (!pos || !scl) {
                return std::unexpected(!pos ? pos.error() : scl.error());
            }
            const std::string ep = castExpr(pos->expr, pos->type, PinType::Float3);
            const std::string es = castExpr(scl->expr, scl->type, PinType::Float);
            emit("Out", PinType::Float, std::format("onora_fbm3(({}) * ({}))", ep, es));
            return {};
        }
        if (t == "FBM") {
            auto pos = input("Position", Value{.expr = vertexStage ? "v.world_pos" : "f.world_pos", .type = PinType::Float3});
            auto scl = input("Scale", Value{.expr = std::format("{:.6f}", nodeValue(node, 0, 1.0F)), .type = PinType::Float});
            if (!pos || !scl) {
                return std::unexpected(!pos ? pos.error() : scl.error());
            }
            const std::string ep = castExpr(pos->expr, pos->type, PinType::Float3);
            const std::string es = castExpr(scl->expr, scl->type, PinType::Float);
            emit("Out", PinType::Float, std::format("onora_fbm4(({}) * ({}))", ep, es));
            return {};
        }
        if (t == "GridSeam") {
            auto uv = input("UV", Value{.expr = vertexStage ? "v.world_pos.xz" : "f.world_pos.xz", .type = PinType::Float2});
            auto scl = input("Scale", Value{.expr = std::format("{:.6f}", nodeValue(node, 0, 0.72F)), .type = PinType::Float});
            auto wid = input("Width", Value{.expr = std::format("{:.6f}", nodeValue(node, 1, 0.03F)), .type = PinType::Float});
            if (!uv || !scl || !wid) {
                return std::unexpected(!uv ? uv.error() : (!scl ? scl.error() : wid.error()));
            }
            const std::string euv = castExpr(uv->expr, uv->type, PinType::Float2);
            const std::string es = castExpr(scl->expr, scl->type, PinType::Float);
            const std::string ew = castExpr(wid->expr, wid->type, PinType::Float);
            body += std::format("    float2 {}_g = ({}) * ({});\n", v, euv, es);
            body += std::format("    float2 {}_cell = floor({}_g);\n", v, v);
            body += std::format("    float2 {}_fr = frac({}_g);\n", v, v);
            body += std::format("    float2 {}_edge = min({}_fr, 1.0 - {}_fr);\n", v, v, v);
            body += std::format("    float {}_d = min({}_edge.x, {}_edge.y);\n", v, v, v);
            body += std::format("    float {}_seam = 1.0 - smoothstep(0.0, max({}, 0.0005), {}_d);\n", v, ew, v);
            body += std::format("    float {}_bevel = smoothstep(0.08, 0.0, {}_d) * (1.0 - {}_seam);\n", v, v, v);
            body += std::format("    float {}_hash = onora_hash31(float3({}_cell, 4.3));\n", v, v);
            emit("Seam", PinType::Float, v + "_seam");
            emit("Bevel", PinType::Float, v + "_bevel");
            emit("CellHash", PinType::Float, v + "_hash");
            return {};
        }
        if (t == "VeinPattern") {
            auto pos = input("Position", Value{.expr = vertexStage ? "v.world_pos" : "f.world_pos", .type = PinType::Float3});
            auto scl = input("Scale", Value{.expr = std::format("{:.6f}", nodeValue(node, 0, 3.2F)), .type = PinType::Float});
            auto wid = input("Width", Value{.expr = std::format("{:.6f}", nodeValue(node, 1, 0.055F)), .type = PinType::Float});
            auto spd = input("Speed", Value{.expr = std::format("{:.6f}", nodeValue(node, 2, 1.2F)), .type = PinType::Float});
            if (!pos || !scl || !wid || !spd) {
                return std::unexpected(!pos ? pos.error() : (!scl ? scl.error() : (!wid ? wid.error() : spd.error())));
            }
            const std::string ep = castExpr(pos->expr, pos->type, PinType::Float3);
            const std::string es = castExpr(scl->expr, scl->type, PinType::Float);
            const std::string ew = castExpr(wid->expr, wid->type, PinType::Float);
            const std::string esp = castExpr(spd->expr, spd->type, PinType::Float);
            body += std::format("    float3 {}_p = ({}) * ({});\n", v, ep, es);
            body += std::format("    float {}_t = TIME * ({});\n", v, esp);
            body += std::format("    float {}_w = onora_fbm4({}_p * 0.9 + float3(0.0, -{}_t * 0.22, {}_t * 0.16));\n", v, v, v, v);
            body += std::format("    float {}_n1 = onora_fbm4({}_p + float3({}_w * 1.6, -{}_t * 0.35, {}_w * 0.7));\n", v, v, v, v, v);
            body += std::format("    float {}_n2 = onora_fbm4({}_p * 2.2 - float3({}_t * 0.22, {}_w * 1.1, -{}_t * 0.18));\n", v, v, v, v, v);
            body += std::format("    float {}_ridge = abs({}_n1 * 1.18 - {}_n2 * 0.92 - 0.13);\n", v, v, v);
            body += std::format("    float {}_vein = pow(1.0 - smoothstep(0.0, max({}, 0.001), {}_ridge), 2.6);\n", v, ew, v);
            body += std::format("    float {}_flow = 0.5 + 0.5 * sin({}_n1 * 7.0 + {}_n2 * 3.6 + {}_t * 1.35);\n", v, v, v, v);
            emit("Vein", PinType::Float, v + "_vein");
            emit("Flow", PinType::Float, v + "_flow");
            emit("N1", PinType::Float, v + "_n1");
            emit("N2", PinType::Float, v + "_n2");
            return {};
        }
        if (t == "ScanBand") {
            auto pos = input("Position", Value{.expr = vertexStage ? "v.world_pos" : "f.world_pos", .type = PinType::Float3});
            auto den = input("Density", Value{.expr = std::format("{:.6f}", nodeValue(node, 0, 22.0F)), .type = PinType::Float});
            auto spd = input("Speed", Value{.expr = std::format("{:.6f}", nodeValue(node, 1, 1.1F)), .type = PinType::Float});
            if (!pos || !den || !spd) {
                return std::unexpected(!pos ? pos.error() : (!den ? den.error() : spd.error()));
            }
            const std::string ep = castExpr(pos->expr, pos->type, PinType::Float3);
            const std::string ed = castExpr(den->expr, den->type, PinType::Float);
            const std::string es = castExpr(spd->expr, spd->type, PinType::Float);
            body += std::format("    float {}_b = frac(({}).y * ({}) - TIME * ({}));\n", v, ep, ed, es);
            body += std::format("    float {}_l = smoothstep(0.78, 0.94, {}_b) * (1.0 - smoothstep(0.94, 1.0, {}_b));\n", v, v, v);
            emit("Band", PinType::Float, v + "_b");
            emit("Line", PinType::Float, v + "_l");
            return {};
        }
        if (t == "NormalFromHeight") {
            auto height = input("Height", Value{.expr = "0.0", .type = PinType::Float});
            auto strength = input("Strength", Value{.expr = "1.0", .type = PinType::Float});
            if (!height || !strength) {
                return std::unexpected(!height ? height.error() : strength.error());
            }
            const auto nodeIn = incoming.find(guid);
            const GraphEdge* heightEdge = nullptr;
            if (nodeIn != incoming.end()) {
                if (const auto eIt = nodeIn->second.find("Height"); eIt != nodeIn->second.end()) {
                    heightEdge = &eIt->second;
                }
            }
            uint64_t srcGuid = heightEdge != nullptr ? heightEdge->fromGuid : 0;
            while (srcGuid != 0) {
                const auto sIt = nodes.find(srcGuid);
                if (sIt == nodes.end() || sIt->second->typeId != "Reroute") {
                    break;
                }
                const auto rIn = incoming.find(srcGuid);
                if (rIn == incoming.end()) {
                    break;
                }
                const auto eIt = rIn->second.find("In");
                if (eIt == rIn->second.end()) {
                    break;
                }
                srcGuid = eIt->second.fromGuid;
            }
            const auto uvIt = textureUvExpr.find(srcGuid);
            const auto resIt = results.find(srcGuid);
            if (uvIt == textureUvExpr.end() || resIt == results.end() || !resIt->second.contains("Texture")) {
                return std::unexpected(fail(guid, "NormalFromHeight requires a TextureSample or TextureSampleParameter2D Height input on compute shading paths"));
            }
            const std::string& texName = resIt->second.at("Texture").expr;
            const std::string eh = castExpr(height->expr, height->type, PinType::Float);
            const std::string es = castExpr(strength->expr, strength->type, PinType::Float);
            body += std::format("    float2 {}_uv = {};\n", v, uvIt->second);
            body += std::format("    float {}_du = max(length(f.uv_ddx), 1.0 / 1024.0);\n", v);
            body += std::format("    float {}_dv = max(length(f.uv_ddy), 1.0 / 1024.0);\n", v);
            body += std::format("    float {}_hx = texture_lod({}, {}_uv + float2({}_du, 0.0), graphLod).r;\n", v, texName, v, v);
            body += std::format("    float {}_hy = texture_lod({}, {}_uv + float2(0.0, {}_dv), graphLod).r;\n", v, texName, v, v);
            out.stats.textureSamples += 2;
            emit("Normal", PinType::Float3,
                 std::format("normalize(float3((({}) - {}_hx) * ({}) * 32.0, (({}) - {}_hy) * ({}) * 32.0, 1.0))", eh, v, es, eh, v, es));
            return {};
        }
        if (t == "Custom") {
            auto a = input("A", Value{.expr = "float3(1.0)", .type = PinType::Float3});
            auto b = input("B", Value{.expr = "float3(1.0)", .type = PinType::Float3});
            auto c = input("C", Value{.expr = "1.0", .type = PinType::Float});
            if (!a || !b || !c) {
                return std::unexpected(!a ? a.error() : (!b ? b.error() : c.error()));
            }
            if (node.code.empty()) {
                return std::unexpected(fail(guid, std::format("Custom node {} has no code", guid)));
            }
            body += std::format("    float3 {}_a = {};\n", v, castExpr(a->expr, a->type, PinType::Float3));
            body += std::format("    float3 {}_b = {};\n", v, castExpr(b->expr, b->type, PinType::Float3));
            body += std::format("    float {}_c = {};\n", v, castExpr(c->expr, c->type, PinType::Float));
            body += std::format("    float3 {}_rgb = float3({});\n", v, node.code);
            results[guid]["RGB"] = Value{.expr = v + "_rgb", .type = PinType::Float3};
            return {};
        }
        return std::unexpected(fail(guid, std::format("unknown material graph node type '{}'", node.typeId)));
    }();

    visiting.erase(guid);
    if (!step) {
        return step;
    }
    emitted.insert(guid);
    return {};
}

auto pinDescOf(const ExprDesc& desc, const std::string& name, const bool inputPin) -> const PinDesc* {
    const std::vector<PinDesc>& pins = inputPin ? desc.inputs : desc.outputs;
    for (const PinDesc& pin : pins) {
        if (name == pin.name) {
            return &pin;
        }
    }
    return nullptr;
}

auto hashMaterial(const MaterialGraph& graph) -> uint64_t {
    uint64_t hash = 1469598103934665603ULL;
    auto mix = [&](const std::string_view text) {
        for (const char ch : text) {
            hash ^= static_cast<unsigned char>(ch);
            hash *= 1099511628211ULL;
        }
    };
    mix(std::format("rev{};", kTemplateRevision));
    mix(std::format("blend{};shade{};two{};", static_cast<int>(graph.props.blendMode), static_cast<int>(graph.props.shadingModel), graph.props.twoSided ? 1 : 0));
    std::vector<const GraphNode*> sorted;
    sorted.reserve(graph.nodes.size());
    for (const GraphNode& n : graph.nodes) {
        sorted.push_back(&n);
    }
    std::sort(sorted.begin(), sorted.end(), [](const GraphNode* a, const GraphNode* b) { return a->guid < b->guid; });
    for (const GraphNode* n : sorted) {
        mix(std::format("n{}:{}:{}:{}:{}:", n->guid, n->typeId, n->parameter, n->texture, n->srgb ? 1 : 0));
        for (const float val : n->values) {
            mix(std::format("{:x};", std::bit_cast<uint32_t>(val)));
        }
        mix(n->code);
        mix(";");
    }
    std::vector<GraphEdge> edges = graph.edges;
    std::sort(edges.begin(), edges.end(), [](const GraphEdge& a, const GraphEdge& b) {
        if (a.toGuid != b.toGuid) return a.toGuid < b.toGuid;
        if (a.toPin != b.toPin) return a.toPin < b.toPin;
        return a.fromGuid < b.fromGuid;
    });
    for (const GraphEdge& e : edges) {
        mix(std::format("e{}:{}->{}:{};", e.fromGuid, e.fromPin, e.toGuid, e.toPin));
    }
    std::vector<MainPinConstant> constants = graph.mainConstants;
    std::sort(constants.begin(), constants.end(), [](const MainPinConstant& a, const MainPinConstant& b) { return a.pin < b.pin; });
    for (const MainPinConstant& c : constants) {
        mix(std::format("m{}:", c.pin));
        for (const float val : c.values) {
            mix(std::format("{:x};", std::bit_cast<uint32_t>(val)));
        }
    }
    return hash;
}

auto resolveFunctionPath(const GraphNode& node) -> std::filesystem::path {
    if (!node.texture.empty()) {
        return std::filesystem::path(node.texture);
    }
    return std::filesystem::path("assets/material_functions") / (node.parameter + ".material_function.json");
}

auto expandMaterialFunctions(const MaterialGraph& input, std::vector<std::string>& stack, uint64_t& nextGuid)
    -> std::expected<MaterialGraph, CompileError> {
    MaterialGraph out;
    out.props = input.props;
    out.mainConstants = input.mainConstants;
    out.comments = input.comments;

    bool hasCall = false;
    for (const GraphNode& n : input.nodes) {
        if (n.typeId == "MaterialFunctionCall") {
            hasCall = true;
            break;
        }
    }
    if (!hasCall) {
        out.nodes = input.nodes;
        out.edges = input.edges;
        return out;
    }

    for (const GraphNode& n : input.nodes) {
        nextGuid = std::max(nextGuid, n.guid + uint64_t{1});
    }

    struct Endpoint {
        uint64_t guid = 0;
        std::string pin;
    };
    std::unordered_map<uint64_t, std::unordered_map<std::string, Endpoint>> callInputs;
    std::unordered_map<uint64_t, std::unordered_map<std::string, Endpoint>> callOutputs;
    std::unordered_set<uint64_t> callGuids;

    for (const GraphNode& n : input.nodes) {
        if (n.typeId == "MaterialFunctionCall") {
            callGuids.insert(n.guid);
        } else {
            out.nodes.push_back(n);
        }
    }

    for (const GraphEdge& e : input.edges) {
        if (callGuids.contains(e.toGuid)) {
            callInputs[e.toGuid][e.toPin] = Endpoint{.guid = e.fromGuid, .pin = e.fromPin};
        }
    }

    for (const GraphNode& callNode : input.nodes) {
        if (callNode.typeId != "MaterialFunctionCall") {
            continue;
        }
        const std::string fnName = callNode.parameter.empty() ? callNode.texture : callNode.parameter;
        if (fnName.empty()) {
            return std::unexpected(fail(callNode.guid, "MaterialFunctionCall has no function name or path"));
        }
        const std::filesystem::path fnPath = resolveFunctionPath(callNode);
        const std::string key = fnPath.generic_string();
        if (std::find(stack.begin(), stack.end(), key) != stack.end()) {
            return std::unexpected(fail(callNode.guid, std::format("recursive material function call cycle involving '{}'", fnName)));
        }
        std::ifstream in(fnPath, std::ios::binary);
        if (!in) {
            return std::unexpected(fail(callNode.guid, std::format("cannot open material function '{}'", key)));
        }
        const std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        auto parsed = parseMaterialGraph(json);
        if (!parsed) {
            return std::unexpected(fail(callNode.guid, std::format("invalid material function '{}': {}", key, parsed.error())));
        }
        stack.push_back(key);
        auto expanded = expandMaterialFunctions(*parsed, stack, nextGuid);
        stack.pop_back();
        if (!expanded) {
            return std::unexpected(expanded.error());
        }

        std::unordered_map<uint64_t, uint64_t> remap;
        std::unordered_set<uint64_t> fnInputGuids;
        std::unordered_set<uint64_t> fnOutputGuids;
        std::unordered_map<uint64_t, std::string> fnInputNames;
        std::unordered_map<uint64_t, std::string> fnOutputNames;
        for (const GraphNode& fnNode : expanded->nodes) {
            const uint64_t mapped = nextGuid++;
            remap[fnNode.guid] = mapped;
            if (fnNode.typeId == "FunctionInput") {
                fnInputGuids.insert(fnNode.guid);
                fnInputNames[fnNode.guid] = fnNode.parameter;
            } else if (fnNode.typeId == "FunctionOutput") {
                fnOutputGuids.insert(fnNode.guid);
                fnOutputNames[fnNode.guid] = fnNode.parameter;
            } else {
                GraphNode copy = fnNode;
                copy.guid = mapped;
                out.nodes.push_back(std::move(copy));
            }
        }

        std::unordered_map<uint64_t, Endpoint> inputDefaults;
        for (const GraphEdge& e : expanded->edges) {
            if (fnInputGuids.contains(e.toGuid) && e.toPin == "Default") {
                inputDefaults[e.toGuid] = Endpoint{.guid = remap[e.fromGuid], .pin = e.fromPin};
            }
        }

        auto resolveInputEndpoint = [&](const uint64_t fnInGuid) -> std::optional<Endpoint> {
            const std::string& pinName = fnInputNames[fnInGuid];
            if (auto cit = callInputs.find(callNode.guid); cit != callInputs.end()) {
                if (auto pit = cit->second.find(pinName); pit != cit->second.end()) {
                    return pit->second;
                }
            }
            if (auto dit = inputDefaults.find(fnInGuid); dit != inputDefaults.end()) {
                return dit->second;
            }
            return std::nullopt;
        };

        for (const GraphEdge& e : expanded->edges) {
            if (fnInputGuids.contains(e.toGuid)) {
                continue;
            }
            Endpoint src;
            if (fnInputGuids.contains(e.fromGuid)) {
                auto resolved = resolveInputEndpoint(e.fromGuid);
                if (!resolved) {
                    continue;
                }
                src = *resolved;
            } else {
                auto rit = remap.find(e.fromGuid);
                if (rit == remap.end()) {
                    continue;
                }
                src = Endpoint{.guid = rit->second, .pin = e.fromPin};
            }

            if (fnOutputGuids.contains(e.toGuid)) {
                callOutputs[callNode.guid][fnOutputNames[e.toGuid]] = src;
            } else {
                auto rit = remap.find(e.toGuid);
                if (rit == remap.end()) {
                    continue;
                }
                out.edges.push_back(GraphEdge{.fromGuid = src.guid, .fromPin = src.pin, .toGuid = rit->second, .toPin = e.toPin});
            }
        }
    }

    for (const GraphEdge& e : input.edges) {
        if (callGuids.contains(e.toGuid)) {
            continue;
        }
        GraphEdge copy = e;
        if (callGuids.contains(copy.fromGuid)) {
            auto cit = callOutputs.find(copy.fromGuid);
            if (cit == callOutputs.end()) {
                continue;
            }
            auto pit = cit->second.find(copy.fromPin);
            if (pit == cit->second.end()) {
                continue;
            }
            copy.fromGuid = pit->second.guid;
            copy.fromPin = pit->second.pin;
        }
        out.edges.push_back(std::move(copy));
    }

    return out;
}

}

auto compileMaterialGraph(const MaterialGraph& graph) -> std::expected<CompiledVariant, std::vector<CompileError>> {
    const auto started = std::chrono::steady_clock::now();
    std::vector<CompileError> errors;
    auto failAll = [&](uint64_t guid, std::string message) {
        errors.push_back(fail(guid, std::move(message)));
        return std::unexpected(errors);
    };
    if (graph.nodes.empty() && graph.mainConstants.empty()) {
        return failAll(0, "material graph has no nodes");
    }

    std::vector<std::string> fnStack;
    uint64_t nextGuid = 1;
    auto expanded = expandMaterialFunctions(graph, fnStack, nextGuid);
    if (!expanded) {
        return failAll(expanded.error().guid, expanded.error().message);
    }
    const MaterialGraph& resolvedGraph = *expanded;

    Compiler compiler(resolvedGraph);
    for (const GraphNode& node : resolvedGraph.nodes) {
        if (compiler.nodes.contains(node.guid)) {
            return failAll(node.guid, std::format("duplicate graph node guid {}", node.guid));
        }
        if (node.guid == kMainNodeGuid) {
            return failAll(node.guid, "node guid 0 is reserved for the Material main node");
        }
        compiler.nodes[node.guid] = &node;
        const ExprDesc* desc = expressionDesc(node.typeId);
        if (desc == nullptr) {
            return failAll(node.guid, std::format("unknown material expression type '{}'", node.typeId));
        }
    }

    const ExprDesc* mainDesc = expressionDesc(kMainNodeType);
    for (const GraphEdge& edge : resolvedGraph.edges) {
        const bool toMain = edge.toGuid == kMainNodeGuid;
        const GraphNode* fromNode = nullptr;
        if (auto it = compiler.nodes.find(edge.fromGuid); it != compiler.nodes.end()) {
            fromNode = it->second;
        }
        if (fromNode == nullptr) {
            return failAll(edge.fromGuid, std::format("graph edge connects from missing node {}", edge.fromGuid));
        }
        const ExprDesc* fromDesc = expressionDesc(fromNode->typeId);
        const PinDesc* fromPin = fromDesc != nullptr ? pinDescOf(*fromDesc, edge.fromPin, false) : nullptr;
        if (fromPin == nullptr) {
            return failAll(edge.fromGuid, std::format("node {} has no output pin '{}'", edge.fromGuid, edge.fromPin));
        }
        const ExprDesc* toDesc = toMain ? mainDesc : expressionDesc(compiler.nodes.contains(edge.toGuid) ? compiler.nodes[edge.toGuid]->typeId : "");
        if (!toMain && !compiler.nodes.contains(edge.toGuid)) {
            return failAll(edge.toGuid, std::format("graph edge connects to missing node {}", edge.toGuid));
        }
        const PinDesc* toPin = toDesc != nullptr ? pinDescOf(*toDesc, edge.toPin, true) : nullptr;
        if (toPin == nullptr) {
            return failAll(edge.toGuid, std::format("node {} has no input pin '{}'", edge.toGuid, edge.toPin));
        }
        if (isTexturePin(fromPin->type) && !isTexturePin(toPin->type)) {
            return failAll(edge.fromGuid, std::format("texture output '{}' of node {} connected to numeric input '{}'", edge.fromPin, edge.fromGuid, edge.toPin));
        }
        compiler.incoming[edge.toGuid][edge.toPin] = edge;
    }

    std::unordered_map<std::string, const MainPinConstant*> constantByPin;
    for (const MainPinConstant& c : graph.mainConstants) {
        if (mainDesc == nullptr || pinDescOf(*mainDesc, c.pin, true) == nullptr) {
            return failAll(0, std::format("unknown Material main pin '{}'", c.pin));
        }
        constantByPin[c.pin] = &c;
    }

    struct OutputTarget {
        const char* pin;
        const char* field;
        PinType type;
    };
    const OutputTarget targets[] = {
        {"BaseColor", "albedo", PinType::Float3},
        {"Metallic", "metalness", PinType::Float},
        {"Specular", "specular_factor", PinType::Float},
        {"Roughness", "roughness", PinType::Float},
        {"SpecularColor", "specular_color", PinType::Float3},
        {"EmissiveColor", "emission", PinType::Float3},
        {"Normal", "normal", PinType::Float3},
        {"Opacity", "alpha", PinType::Float},
        {"OpacityMask", "alpha", PinType::Float},
        {"AmbientOcclusion", "ambient_occlusion", PinType::Float},
        {"Refraction", "ior", PinType::Float},
        {"ClearCoat", "clearcoat", PinType::Float},
        {"ClearCoatRoughness", "clearcoat_roughness", PinType::Float},
    };
    std::string outputCode;
    for (const OutputTarget& target : targets) {
        auto mainIt = compiler.incoming.find(kMainNodeGuid);
        const bool connected = mainIt != compiler.incoming.end() && mainIt->second.contains(target.pin);
        if (!connected && !constantByPin.contains(target.pin)) {
            continue;
        }
        std::string expr;
        if (connected) {
            const GraphEdge& edge = mainIt->second[target.pin];
            auto value = compiler.getOutput(edge.fromGuid, edge.fromPin);
            if (!value) {
                errors.push_back(value.error());
                return std::unexpected(errors);
            }
            if (isTexturePin(value->type)) {
                return failAll(edge.fromGuid, std::format("texture output connected to Material pin '{}'", target.pin));
            }
            expr = castExpr(value->expr, value->type, target.type);
        } else {
            expr = constantExpr(target.type, constantByPin[target.pin]->values);
        }
        if (std::string(target.pin) == "Normal") {
            expr = std::format("normalize({})", expr);
        }
        if (std::string(target.pin) == "Refraction") {
            expr = std::format("max({}, 1.0)", expr);
        }
        outputCode += std::format("    s.{} = {};\n", target.field, expr);
    }

    std::string vertexCode;
    std::string alphaCode;
    if (compiler.incoming.contains(kMainNodeGuid)) {
        const auto& mainIns = compiler.incoming.at(kMainNodeGuid);
        if (mainIns.contains("Tangent")) {
            return failAll(0, "Tangent main pin requires engine tangent support");
        }
        if (mainIns.contains("OpacityMask")) {
            Compiler alphaCompiler(resolvedGraph);
            alphaCompiler.nodes = compiler.nodes;
            alphaCompiler.incoming = compiler.incoming;
            alphaCompiler.uniformDecls = compiler.uniformDecls;
            alphaCompiler.featureDecls = compiler.featureDecls;
            alphaCompiler.out.params = compiler.out.params;
            alphaCompiler.out.textures = compiler.out.textures;
            alphaCompiler.out.features = compiler.out.features;
            const GraphEdge& edge = mainIns.at("OpacityMask");
            auto mask = alphaCompiler.getOutput(edge.fromGuid, edge.fromPin);
            if (!mask) {
                errors.push_back(mask.error());
                return std::unexpected(errors);
            }
            const std::string maskExpr = castExpr(mask->expr, mask->type, PinType::Float);
            compiler.uniformDecls = alphaCompiler.uniformDecls;
            compiler.uniforms += alphaCompiler.uniforms;
            compiler.featureDecls = alphaCompiler.featureDecls;
            compiler.out.params = alphaCompiler.out.params;
            compiler.out.textures = alphaCompiler.out.textures;
            compiler.out.features = alphaCompiler.out.features;
            alphaCode = "\nvoid alpha(inout Alpha a, Fragment f) {\n";
            alphaCode += "    const float graphLod = clamp(log2(max(max(length(f.uv_ddx), length(f.uv_ddy)), f.pixel_world_size) * 2048.0 + 1.0), 0.0, 8.0);\n";
            alphaCode += alphaCompiler.body;
            alphaCode += std::format("    a.alpha = {};\n", maskExpr);
            alphaCode += "}\n";
        }
        if (mainIns.contains("WorldPositionOffset")) {
            Compiler vertexCompiler(resolvedGraph);
            vertexCompiler.vertexStage = true;
            vertexCompiler.nodes = compiler.nodes;
            vertexCompiler.incoming = compiler.incoming;
            vertexCompiler.uniformDecls = compiler.uniformDecls;
            vertexCompiler.featureDecls = compiler.featureDecls;
            vertexCompiler.out.params = compiler.out.params;
            vertexCompiler.out.textures = compiler.out.textures;
            vertexCompiler.out.features = compiler.out.features;
            const GraphEdge& edge = mainIns.at("WorldPositionOffset");
            auto wpo = vertexCompiler.getOutput(edge.fromGuid, edge.fromPin);
            if (!wpo) {
                errors.push_back(wpo.error());
                return std::unexpected(errors);
            }
            if (isTexturePin(wpo->type)) {
                return failAll(edge.fromGuid, "texture output connected to Material pin 'WorldPositionOffset'");
            }
            const std::string wpoExpr = castExpr(wpo->expr, wpo->type, PinType::Float3);
            compiler.uniformDecls = vertexCompiler.uniformDecls;
            compiler.uniforms += vertexCompiler.uniforms;
            compiler.featureDecls = vertexCompiler.featureDecls;
            compiler.out.params = vertexCompiler.out.params;
            compiler.out.textures = vertexCompiler.out.textures;
            compiler.out.features = vertexCompiler.out.features;
            vertexCode = "\nvoid vertex(inout Vertex v) {\n";
            vertexCode += vertexCompiler.body;
            vertexCode += std::format("    v.world_pos += {};\n", wpoExpr);
            vertexCode += "}\n";
        }
    }

    for (const GraphNode& node : resolvedGraph.nodes) {
        if (auto r = compiler.emitNode(node.guid); !r) {
            errors.push_back(r.error());
            return std::unexpected(errors);
        }
    }

    if (!compiler.customVertex.empty()) {
        vertexCode = "\nvoid vertex(inout Vertex v) {\n" + compiler.customVertex + "}\n";
    }
    if (!compiler.customAlpha.empty()) {
        alphaCode = "\nvoid alpha(inout Alpha a, Fragment f) {\n" + compiler.customAlpha + "}\n";
    }

    CompiledVariant& out = compiler.out;
    out.source = "shader_type spatial;\nrender_mode standard;\n\n";
    out.source += "float onora_hash3(float3 p) {\n";
    out.source += "    p = frac(p * 0.1031);\n";
    out.source += "    p += dot(p, p.zyx + 31.32);\n";
    out.source += "    return frac((p.x + p.y) * p.z);\n";
    out.source += "}\n";
    out.source += "float onora_noise3(float3 p) {\n";
    out.source += "    float3 i = floor(p);\n";
    out.source += "    float3 f = frac(p);\n";
    out.source += "    f = f * f * (3.0 - 2.0 * f);\n";
    out.source += "    float n000 = onora_hash3(i + float3(0.0, 0.0, 0.0));\n";
    out.source += "    float n100 = onora_hash3(i + float3(1.0, 0.0, 0.0));\n";
    out.source += "    float n010 = onora_hash3(i + float3(0.0, 1.0, 0.0));\n";
    out.source += "    float n110 = onora_hash3(i + float3(1.0, 1.0, 0.0));\n";
    out.source += "    float n001 = onora_hash3(i + float3(0.0, 0.0, 1.0));\n";
    out.source += "    float n101 = onora_hash3(i + float3(1.0, 0.0, 1.0));\n";
    out.source += "    float n011 = onora_hash3(i + float3(0.0, 1.0, 1.0));\n";
    out.source += "    float n111 = onora_hash3(i + float3(1.0, 1.0, 1.0));\n";
    out.source += "    return lerp(lerp(lerp(n000, n100, f.x), lerp(n010, n110, f.x), f.y),\n";
    out.source += "                lerp(lerp(n001, n101, f.x), lerp(n011, n111, f.x), f.y), f.z);\n";
    out.source += "}\n";
    out.source += "float onora_fbm3(float3 p) {\n";
    out.source += "    float v = 0.0;\n";
    out.source += "    float a = 0.5;\n";
    out.source += "    v += a * onora_noise3(p); p = p * 2.03 + 17.1; a *= 0.5;\n";
    out.source += "    v += a * onora_noise3(p); p = p * 2.01 + 11.7; a *= 0.5;\n";
    out.source += "    v += a * onora_noise3(p);\n";
    out.source += "    return v;\n";
    out.source += "}\n";
    out.source += "float onora_hash31(float3 p) {\n";
    out.source += "    return frac(sin(dot(p, float3(127.1, 311.7, 74.7))) * 43758.5453);\n";
    out.source += "}\n";
    out.source += "float onora_vnoise(float3 p) {\n";
    out.source += "    float3 i = floor(p);\n";
    out.source += "    float3 f = frac(p);\n";
    out.source += "    f = f * f * (3.0 - 2.0 * f);\n";
    out.source += "    return lerp(\n";
    out.source += "        lerp(lerp(onora_hash31(i + float3(0.0, 0.0, 0.0)), onora_hash31(i + float3(1.0, 0.0, 0.0)), f.x),\n";
    out.source += "             lerp(onora_hash31(i + float3(0.0, 1.0, 0.0)), onora_hash31(i + float3(1.0, 1.0, 0.0)), f.x), f.y),\n";
    out.source += "        lerp(lerp(onora_hash31(i + float3(0.0, 0.0, 1.0)), onora_hash31(i + float3(1.0, 0.0, 1.0)), f.x),\n";
    out.source += "             lerp(onora_hash31(i + float3(0.0, 1.0, 1.0)), onora_hash31(i + float3(1.0, 1.0, 1.0)), f.x), f.y),\n";
    out.source += "        f.z);\n";
    out.source += "}\n";
    out.source += "float onora_fbm4(float3 p) {\n";
    out.source += "    float n = 0.0;\n";
    out.source += "    float a = 0.5;\n";
    out.source += "    for (int i = 0; i < 4; i++) { n += onora_vnoise(p) * a; p *= 2.03; a *= 0.5; }\n";
    out.source += "    return n;\n";
    out.source += "}\n\n";
    out.source += compiler.featureDecls;
    out.source += compiler.uniforms;
    out.source += compiler.helperCode;
    out.source += vertexCode;
    out.source += alphaCode;
    out.source += "\nvoid surface(inout Surface s, in Fragment f) {\n";
    out.source += "    const float3 base_albedo = s.albedo;\n";
    out.source += "    const float3 base_normal = s.normal;\n";
    out.source += "    const float base_roughness = s.roughness;\n";
    out.source += "    const float base_metalness = s.metalness;\n";
    out.source += "    const float base_ao = s.ambient_occlusion;\n";
    out.source += "    const float graphLod = clamp(log2(max(max(length(f.uv_ddx), length(f.uv_ddy)), f.pixel_world_size) * 2048.0 + 1.0), 0.0, 8.0);\n";
    out.source += compiler.body;
    out.source += outputCode;
    out.source += compiler.customSurface;
    out.source += "}\n";
    out.variantHash = hashMaterial(resolvedGraph);
    out.variantHash ^= [&] {
        uint64_t h = 1469598103934665603ULL;
        for (const char ch : out.source) {
            h ^= static_cast<unsigned char>(ch);
            h *= 1099511628211ULL;
        }
        return h;
    }();
    out.stats.nodeCount = static_cast<uint32_t>(graph.nodes.size());
    out.stats.emittedNodeCount = static_cast<uint32_t>(compiler.emitted.size());
    uint32_t bytes = 0;
    for (const SceneShaderParam& p : out.params) {
        bytes += static_cast<uint32_t>(p.values.size()) * 4U;
    }
    bytes += static_cast<uint32_t>(out.textures.size()) * 4U;
    out.stats.uniformBytes = bytes;
    const auto finished = std::chrono::steady_clock::now();
    out.stats.compileMs = std::chrono::duration<float, std::milli>(finished - started).count();
    return out;
}

}  // namespace onora::materials
