#include <cstdio>
#include <string>

#include "runtime/materials/compiler.hpp"
#include "runtime/materials/expressions.hpp"
#include "runtime/materials/graph.hpp"
#include "runtime/materials/serialization.hpp"
#include "runtime/scene_file.hpp"

namespace {

int failures = 0;

void check(const bool ok, const char* name) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) {
        ++failures;
    }
}

using namespace onora::materials;

GraphNode node(const uint64_t guid, const char* type, std::vector<float> values = {}) {
    return GraphNode{.guid = guid, .typeId = type, .values = std::move(values)};
}

void testCatalog() {
    const ExprDesc* material = expressionDesc("Material");
    check(material != nullptr, "catalog has Material");
    bool hasClearCoat = false;
    bool hasWPO = false;
    if (material != nullptr) {
        for (const PinDesc& pin : material->inputs) {
            hasClearCoat = hasClearCoat || std::string(pin.name) == "ClearCoat";
            hasWPO = hasWPO || std::string(pin.name) == "WorldPositionOffset";
        }
    }
    check(hasClearCoat, "Material has ClearCoat pin");
    check(hasWPO, "Material has WorldPositionOffset pin");
    check(expressionDesc("TextureSampleParameterCube") != nullptr, "catalog has TextureSampleParameterCube");
    check(expressionDesc("StaticSwitch") != nullptr, "catalog has StaticSwitch");
    check(expressionDesc("VertexColor") != nullptr, "catalog has VertexColor");
}

void testValidGraph() {
    MaterialGraph graph;
    graph.nodes = {
        node(1, "Constant3Vector", {0.8F, 0.2F, 0.1F}),
        node(2, "ScalarParameter", {0.5F}),
    };
    graph.nodes[1].parameter = "RoughnessScale";
    graph.edges = {
        GraphEdge{.fromGuid = 1, .fromPin = "RGB", .toGuid = 0, .toPin = "BaseColor"},
        GraphEdge{.fromGuid = 2, .fromPin = "Value", .toGuid = 0, .toPin = "Roughness"},
    };
    auto compiled = compileMaterialGraph(graph);
    check(compiled.has_value(), "valid graph compiles");
    if (compiled) {
        check(compiled->source.find("s.albedo") != std::string::npos, "valid graph writes albedo");
        check(compiled->source.find("s.roughness") != std::string::npos, "valid graph writes roughness");
        check(compiled->params.size() == 1 && compiled->params[0].name == "RoughnessScale", "valid graph exposes param");
        check(compiled->stats.textureSamples == 0, "valid graph stats textureSamples 0");
        check(compiled->variantHash != 0, "valid graph hash nonzero");
        auto again = compileMaterialGraph(graph);
        check(again && again->variantHash == compiled->variantHash, "variant hash stable");
    }
}

void testMainConstantFallback() {
    MaterialGraph graph;
    graph.mainConstants = {MainPinConstant{.pin = "BaseColor", .values = {1.0F, 0.0F, 0.0F}}};
    auto compiled = compileMaterialGraph(graph);
    check(compiled.has_value(), "main-constant-only graph compiles");
    if (compiled) {
        check(compiled->source.find("s.albedo") != std::string::npos, "main constant writes albedo");
    }
}

void testCycleErrors() {
    MaterialGraph graph;
    graph.nodes = {node(1, "Multiply")};
    graph.edges = {
        GraphEdge{.fromGuid = 1, .fromPin = "Out", .toGuid = 1, .toPin = "A"},
        GraphEdge{.fromGuid = 1, .fromPin = "Out", .toGuid = 0, .toPin = "BaseColor"},
    };
    auto compiled = compileMaterialGraph(graph);
    check(!compiled.has_value(), "cycle rejected");
    if (!compiled) {
        bool namesNode = false;
        for (const CompileError& e : compiled.error()) {
            namesNode = namesNode || e.guid == 1;
        }
        check(namesNode, "cycle error names node");
    }
}

void testTexturePinMismatch() {
    MaterialGraph graph;
    auto tex = node(1, "TextureSampleParameter2D");
    tex.texture = "assets/checker.png";
    graph.nodes = {tex, node(2, "Multiply")};
    graph.edges = {
        GraphEdge{.fromGuid = 1, .fromPin = "Texture", .toGuid = 2, .toPin = "A"},
        GraphEdge{.fromGuid = 2, .fromPin = "Out", .toGuid = 0, .toPin = "BaseColor"},
    };
    check(!compileMaterialGraph(graph).has_value(), "texture pin into numeric rejected");
}

void testMissingTextureErrors() {
    MaterialGraph graph;
    graph.nodes = {node(7, "TextureSample")};
    graph.edges = {GraphEdge{.fromGuid = 7, .fromPin = "RGB", .toGuid = 0, .toPin = "BaseColor"}};
    auto compiled = compileMaterialGraph(graph);
    check(!compiled.has_value(), "missing texture rejected");
    if (!compiled) {
        bool namesNode = false;
        for (const CompileError& e : compiled.error()) {
            namesNode = namesNode || e.guid == 7;
        }
        check(namesNode, "missing texture error names node");
    }
}

void testDuplicateParamsError() {
    MaterialGraph graph;
    auto a = node(1, "ScalarParameter", {0.1F});
    auto b = node(2, "ScalarParameter", {0.2F});
    a.parameter = "Same";
    b.parameter = "Same";
    graph.nodes = {a, b};
    graph.edges = {
        GraphEdge{.fromGuid = 1, .fromPin = "Value", .toGuid = 0, .toPin = "Roughness"},
        GraphEdge{.fromGuid = 2, .fromPin = "Value", .toGuid = 0, .toPin = "Metallic"},
    };
    check(!compileMaterialGraph(graph).has_value(), "duplicate param names rejected");
}

void testEmptyGraphErrors() {
    check(!compileMaterialGraph(MaterialGraph{}).has_value(), "empty graph rejected");
}

void testSerializationRoundTrip() {
    MaterialGraph graph;
    auto custom = node(3, "Custom");
    custom.code = "float3(1.0) /* \"quoted\" \n backslash \\ tab\t */";
    custom.parameter = "MyParam";
    graph.nodes = {custom, node(4, "Constant3Vector", {0.1F, 0.2F, 0.3F})};
    graph.edges = {GraphEdge{.fromGuid = 3, .fromPin = "RGB", .toGuid = 0, .toPin = "BaseColor"}};
    graph.props.blendMode = BlendMode::Masked;
    graph.props.twoSided = true;
    const std::string json = serializeMaterialGraph(graph);
    auto parsed = parseMaterialGraph(json);
    check(parsed.has_value(), "round-trip parses");
    if (parsed) {
        check(parsed->nodes.size() == 2, "round-trip node count");
        check(parsed->nodes[0].code == custom.code, "round-trip custom code exact");
        check(parsed->props.blendMode == BlendMode::Masked && parsed->props.twoSided, "round-trip props");
        check(parsed->edges.size() == 1 && parsed->edges[0].fromGuid == 3, "round-trip edges");
    }
    check(!parseMaterialGraph("{not json").has_value(), "garbage json rejected");
}

void testLegacyV1JsonRead() {
    constexpr std::string_view json =
        R"({"version":1,"props":{"blend_mode":"masked","shading_model":"unlit","two_sided":true},"nodes":[{"id":2,"type":"Constant3Vector","values":[1,0.5,0.25]},{"id":3,"type":"VectorParameter","parameter":"Tint","sort_priority":2,"has_range":true,"min_value":0.1,"max_value":0.9,"values":[1,1,1]}],"edges":[{"from_guid":2,"from_pin":"RGB","to_guid":0,"to_pin":"BaseColor"}]})";
    auto parsed = parseMaterialGraph(json);
    check(parsed.has_value(), "legacy v1 json parses");
    if (parsed) {
        check(parsed->nodes.size() == 2, "legacy v1 node count");
        check(parsed->props.blendMode == BlendMode::Masked, "legacy v1 blend mode");
        check(parsed->props.shadingModel == ShadingModel::Unlit, "legacy v1 shading model");
        check(parsed->props.twoSided, "legacy v1 two sided");
        check(parsed->nodes[1].hasRange && parsed->nodes[1].minValue > 0.05F && parsed->nodes[1].maxValue < 0.95F, "legacy v1 range preserved");
        check(parsed->edges.size() == 1 && parsed->edges[0].fromGuid == 2 && parsed->edges[0].toGuid == 0, "legacy v1 edge preserved");
    }
}

void testLayeredNodes() {
    MaterialGraph graph;
    graph.nodes = {
        node(1, "Constant3Vector", {0.4F, 0.38F, 0.35F}),
        node(2, "Constant3Vector", {0.16F, 0.28F, 0.12F}),
        node(3, "Constant4Vector", {0.9F, 0.72F, 0.0F, 0.65F}),
        node(4, "BreakOutORM"),
        node(5, "WorldAlignedBlend", {4.0F, 0.0F}),
        node(6, "WorldHeightMask", {0.0F, 1.5F, 1.0F}),
        node(7, "HeightLerp", {0.15F}),
        node(8, "WetnessLayer"),
    };
    graph.edges = {
        {.fromGuid = 3, .fromPin = "RGBA", .toGuid = 4, .toPin = "ORM"},
        {.fromGuid = 1, .fromPin = "RGB", .toGuid = 7, .toPin = "A"},
        {.fromGuid = 2, .fromPin = "RGB", .toGuid = 7, .toPin = "B"},
        {.fromGuid = 4, .fromPin = "Height", .toGuid = 7, .toPin = "Height"},
        {.fromGuid = 5, .fromPin = "Alpha", .toGuid = 7, .toPin = "Blend"},
        {.fromGuid = 7, .fromPin = "Out", .toGuid = 8, .toPin = "BaseColor"},
        {.fromGuid = 4, .fromPin = "Roughness", .toGuid = 8, .toPin = "Roughness"},
        {.fromGuid = 6, .fromPin = "Alpha", .toGuid = 8, .toPin = "Wetness"},
        {.fromGuid = 8, .fromPin = "BaseColor", .toGuid = 0, .toPin = "BaseColor"},
        {.fromGuid = 8, .fromPin = "Roughness", .toGuid = 0, .toPin = "Roughness"},
        {.fromGuid = 4, .fromPin = "Metallic", .toGuid = 0, .toPin = "Metallic"},
    };
    auto compiled = compileMaterialGraph(graph);
    check(compiled.has_value(), "layered AAA graph compiles");
    if (compiled) {
        check(compiled->source.find("albedo") != std::string::npos, "layered graph writes albedo");
        check(compiled->source.find("roughness") != std::string::npos, "layered graph writes roughness");
        check(compiled->source.find("metalness") != std::string::npos, "layered graph writes metalness");
    }
}

void testMaterialFunctionCall() {
    MaterialGraph graph;
    graph.nodes = {
        node(1, "BaseSurface"),
        GraphNode{.guid = 2, .typeId = "MaterialFunctionCall", .parameter = "ML_Moss"},
    };
    graph.edges = {
        {.fromGuid = 1, .fromPin = "BaseColor", .toGuid = 2, .toPin = "BaseColor"},
        {.fromGuid = 1, .fromPin = "Roughness", .toGuid = 2, .toPin = "Roughness"},
        {.fromGuid = 2, .fromPin = "BaseColor", .toGuid = kMainNodeGuid, .toPin = "BaseColor"},
        {.fromGuid = 2, .fromPin = "Roughness", .toGuid = kMainNodeGuid, .toPin = "Roughness"},
    };
    auto compiled = compileMaterialGraph(graph);
    check(compiled.has_value(), "ML_Moss function call compiles");
    if (compiled) {
        check(compiled->source.find("base_albedo") != std::string::npos, "BaseSurface reads mesh albedo");
        check(compiled->textures.size() == 5, "ML_Moss exposes 5 moss textures");
        check(compiled->source.find("moss_coverage") != std::string::npos, "ML_Moss exposes moss_coverage");
    }

    MaterialGraph missing;
    missing.nodes = {GraphNode{.guid = 1, .typeId = "MaterialFunctionCall", .parameter = "ML_DoesNotExist"}};
    missing.edges = {{.fromGuid = 1, .fromPin = "BaseColor", .toGuid = kMainNodeGuid, .toPin = "BaseColor"}};
    check(!compileMaterialGraph(missing).has_value(), "missing material function rejected");
}

void testWorldPositionOffset() {
    MaterialGraph graph;
    graph.nodes = {
        node(1, "VertexNormalWS"),
        node(2, "Time"),
        node(3, "Sine"),
        GraphNode{.guid = 4, .typeId = "ScalarParameter", .parameter = "amplitude", .values = {0.05F}},
        node(5, "Multiply"),
        node(6, "Multiply"),
        node(7, "Constant3Vector", {0.2F, 0.5F, 0.8F}),
    };
    graph.edges = {
        {.fromGuid = 2, .fromPin = "Out", .toGuid = 3, .toPin = "Value"},
        {.fromGuid = 3, .fromPin = "Out", .toGuid = 5, .toPin = "A"},
        {.fromGuid = 4, .fromPin = "Value", .toGuid = 5, .toPin = "B"},
        {.fromGuid = 1, .fromPin = "Normal", .toGuid = 6, .toPin = "A"},
        {.fromGuid = 5, .fromPin = "Out", .toGuid = 6, .toPin = "B"},
        {.fromGuid = 6, .fromPin = "Out", .toGuid = kMainNodeGuid, .toPin = "WorldPositionOffset"},
        {.fromGuid = 7, .fromPin = "RGB", .toGuid = kMainNodeGuid, .toPin = "BaseColor"},
    };
    auto compiled = compileMaterialGraph(graph);
    check(compiled.has_value(), "WorldPositionOffset graph compiles");
    if (compiled) {
        check(compiled->source.find("void vertex(inout Vertex v)") != std::string::npos, "WPO emits vertex hook");
        check(compiled->source.find("v.world_pos +=") != std::string::npos, "WPO offsets world_pos");
        check(compiled->source.find("amplitude") != std::string::npos, "WPO exposes amplitude param");
    }
}

void testNormalFromHeight() {
    MaterialGraph g;
    GraphNode tex{};
    tex.guid = 1;
    tex.typeId = "TextureSampleParameter2D";
    tex.parameter = "height_map";
    tex.texture = "assets/textures/moss/moss_displacement.jpg";
    tex.srgb = false;
    GraphNode nfh{};
    nfh.guid = 2;
    nfh.typeId = "NormalFromHeight";
    nfh.values = {1.5F};
    g.nodes.push_back(tex);
    g.nodes.push_back(nfh);
    g.edges.push_back(GraphEdge{.fromGuid = 1, .fromPin = "R", .toGuid = 2, .toPin = "Height"});
    g.edges.push_back(GraphEdge{.fromGuid = 2, .fromPin = "Normal", .toGuid = kMainNodeGuid, .toPin = "Normal"});
    auto compiled = compileMaterialGraph(g);
    check(compiled.has_value(), "NormalFromHeight compiles with TextureSampleParameter2D");
    if (compiled) {
        check(compiled->source.find("ddx(") == std::string::npos && compiled->source.find("ddy(") == std::string::npos,
              "NormalFromHeight emits no ddx/ddy");
        check(compiled->source.find("f.uv_ddx") != std::string::npos && compiled->source.find("f.uv_ddy") != std::string::npos,
              "NormalFromHeight uses Fragment uv_ddx/uv_ddy finite differences");
    }

    MaterialGraph bad;
    GraphNode noise{};
    noise.guid = 1;
    noise.typeId = "Noise";
    GraphNode badNfh{};
    badNfh.guid = 2;
    badNfh.typeId = "NormalFromHeight";
    bad.nodes.push_back(noise);
    bad.nodes.push_back(badNfh);
    bad.edges.push_back(GraphEdge{.fromGuid = 1, .fromPin = "Out", .toGuid = 2, .toPin = "Height"});
    bad.edges.push_back(GraphEdge{.fromGuid = 2, .fromPin = "Normal", .toGuid = kMainNodeGuid, .toPin = "Normal"});
    auto badCompiled = compileMaterialGraph(bad);
    check(!badCompiled.has_value(), "NormalFromHeight rejects non-texture Height input");
}

void testMaterialLayerLibrary() {
    const char* layers[] = {"ML_Moss", "ML_Wetness", "ML_Grime", "ML_Blood", "ML_Rust"};
    for (const char* name : layers) {
        MaterialGraph g;
        GraphNode base{};
        base.guid = 1;
        base.typeId = "BaseSurface";
        GraphNode call{};
        call.guid = 2;
        call.typeId = "MaterialFunctionCall";
        call.parameter = name;
        g.nodes.push_back(base);
        g.nodes.push_back(call);
        g.edges.push_back(GraphEdge{.fromGuid = 1, .fromPin = "BaseColor", .toGuid = 2, .toPin = "BaseColor"});
        g.edges.push_back(GraphEdge{.fromGuid = 1, .fromPin = "Roughness", .toGuid = 2, .toPin = "Roughness"});
        g.edges.push_back(GraphEdge{.fromGuid = 1, .fromPin = "Metallic", .toGuid = 2, .toPin = "Metallic"});
        g.edges.push_back(GraphEdge{.fromGuid = 1, .fromPin = "AO", .toGuid = 2, .toPin = "AO"});
        g.edges.push_back(GraphEdge{.fromGuid = 1, .fromPin = "Normal", .toGuid = 2, .toPin = "Normal"});
        g.edges.push_back(GraphEdge{.fromGuid = 2, .fromPin = "BaseColor", .toGuid = kMainNodeGuid, .toPin = "BaseColor"});
        g.edges.push_back(GraphEdge{.fromGuid = 2, .fromPin = "Roughness", .toGuid = kMainNodeGuid, .toPin = "Roughness"});
        auto compiled = compileMaterialGraph(g);
        const std::string label = std::string(name) + " compiles cleanly with BaseSurface";
        check(compiled.has_value(), label.c_str());
    }
}

void testVertexColor() {
    MaterialGraph g;
    GraphNode vc{};
    vc.guid = 1;
    vc.typeId = "VertexColor";
    g.nodes.push_back(vc);
    g.edges.push_back(GraphEdge{.fromGuid = 1, .fromPin = "RGB", .toGuid = kMainNodeGuid, .toPin = "BaseColor"});
    g.edges.push_back(GraphEdge{.fromGuid = 1, .fromPin = "A", .toGuid = kMainNodeGuid, .toPin = "Roughness"});
    auto compiled = compileMaterialGraph(g);
    check(compiled.has_value(), "VertexColor compiles");
    if (compiled) {
        check(compiled->source.find("f.color.rgb") != std::string::npos, "VertexColor emits f.color.rgb");
        check(compiled->source.find("f.color.a") != std::string::npos, "VertexColor emits f.color.a");
    }
}

}  // namespace

void testGeneratedPackMaterialCompiles() {
    const std::string_view json = R"({
    "version": 2,
    "props": {
      "blendMode": "opaque",
      "shadingModel": "default_lit",
      "twoSided": false
    },
    "nodes": [
      { "guid": 1, "type": "TextureSampleParameter2D", "name": "Base Color Map", "parameter": "base_color_map", "group": "Surface", "texture": "assets/textures/moss/moss_basecolor.jpg", "srgb": true, "x": 40, "y": 40 },
      { "guid": 2, "type": "TextureSampleParameter2D", "name": "Roughness Map", "parameter": "roughness_map", "group": "Surface", "texture": "assets/textures/moss/moss_roughness.jpg", "srgb": false, "x": 40, "y": 220 },
      { "guid": 3, "type": "TextureSampleParameter2D", "name": "AO Map", "parameter": "ao_map", "group": "Surface", "texture": "assets/textures/moss/moss_ao.jpg", "srgb": false, "x": 40, "y": 400 },
      { "guid": 4, "type": "TextureSampleParameter2D", "name": "Normal Map", "parameter": "normal_map", "group": "Surface", "texture": "assets/textures/moss/moss_normal.jpg", "srgb": false, "x": 40, "y": 580 },
      { "guid": 5, "type": "Constant", "name": "Two", "x": 260, "y": 540, "values": [2.0] },
      { "guid": 6, "type": "Multiply", "name": "NormScale", "x": 380, "y": 580 },
      { "guid": 7, "type": "Constant", "name": "One", "x": 460, "y": 540, "values": [1.0] },
      { "guid": 8, "type": "Subtract", "name": "NormUnpack", "x": 580, "y": 580 }
    ],
    "edges": [
      { "fromGuid": 1, "fromPin": "RGB", "toGuid": 0, "toPin": "BaseColor" },
      { "fromGuid": 2, "fromPin": "R", "toGuid": 0, "toPin": "Roughness" },
      { "fromGuid": 3, "fromPin": "R", "toGuid": 0, "toPin": "AmbientOcclusion" },
      { "fromGuid": 4, "fromPin": "RGB", "toGuid": 6, "toPin": "A" },
      { "fromGuid": 5, "fromPin": "Value", "toGuid": 6, "toPin": "B" },
      { "fromGuid": 6, "fromPin": "Out", "toGuid": 8, "toPin": "A" },
      { "fromGuid": 7, "fromPin": "Value", "toGuid": 8, "toPin": "B" },
      { "fromGuid": 8, "fromPin": "Out", "toGuid": 0, "toPin": "Normal" }
    ]
  })";
    auto parsed = parseMaterialGraph(json);
    check(parsed.has_value(), "generated material parses");
    if (!parsed) {
        return;
    }
    auto compiled = compileMaterialGraph(*parsed);
    check(compiled.has_value(), "generated material compiles");
    if (!compiled) {
        return;
    }
    check(compiled->textures.size() == 4, "generated material exposes 4 texture params");
    check(compiled->source.find("albedo") != std::string::npos, "generated material writes albedo");
}

int main() {
    testCatalog();
    testValidGraph();
    testMainConstantFallback();
    testCycleErrors();
    testTexturePinMismatch();
    testMissingTextureErrors();
    testDuplicateParamsError();
    testEmptyGraphErrors();
    testSerializationRoundTrip();
    testLegacyV1JsonRead();
    testLayeredNodes();
    testMaterialFunctionCall();
    testWorldPositionOffset();
    testNormalFromHeight();
    testMaterialLayerLibrary();
    testVertexColor();
    testGeneratedPackMaterialCompiles();
    std::printf("%s (%d failures)\n", failures == 0 ? "ALL PASS" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
