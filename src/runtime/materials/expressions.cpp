#include "runtime/materials/expressions.hpp"

namespace onora::materials {

namespace {

using P = PinType;

constexpr uint32_t kMath = 0xFF8A5A2B;
constexpr uint32_t kConst = 0xFF3B6E8F;
constexpr uint32_t kParam = 0xFF7A3F8F;
constexpr uint32_t kTexture = 0xFF3F7A55;
constexpr uint32_t kInput = 0xFF51606E;
constexpr uint32_t kOutput = 0xFF7C3030;
constexpr uint32_t kCustom = 0xFF5E5E5E;
constexpr uint32_t kSpecial = 0xFF8F7A2B;

const std::vector<ExprDesc>& catalogStorage() {
    static const std::vector<ExprDesc> catalog = {
        {"Material", "Material", "Output", "main basecolor metallic roughness normal emissive opacity", kOutput,
         {{"BaseColor", P::Float3, true},
          {"Metallic", P::Float, true},
          {"Specular", P::Float, true},
          {"Roughness", P::Float, true},
          {"SpecularColor", P::Float3, true},
          {"EmissiveColor", P::Float3, true},
          {"Normal", P::Float3, true},
          {"Tangent", P::Float3, true},
          {"Opacity", P::Float, true},
          {"OpacityMask", P::Float, true},
          {"AmbientOcclusion", P::Float, true},
          {"Refraction", P::Float, true},
          {"ClearCoat", P::Float, true},
          {"ClearCoatRoughness", P::Float, true},
          {"WorldPositionOffset", P::Float3, true}},
         {}},
        {"ScalarParameter", "Scalar Parameter", "Parameters", "float param uniform", kParam, {}, {{"Value", P::Float, false}}},
        {"VectorParameter", "Vector Parameter", "Parameters", "color vec4 param uniform", kParam, {},
         {{"RGB", P::Float3, false}, {"A", P::Float, false}}},
        {"Vector3Parameter", "Vector3 Parameter", "Parameters", "color vec3 param uniform", kParam, {},
         {{"RGB", P::Float3, false}}},
        {"TextureSampleParameter2D", "Texture Sample Parameter 2D", "Parameters", "texture map param", kTexture,
         {{"UVs", P::Float2, true}},
         {{"Texture", P::Texture2D, false}, {"RGB", P::Float3, false}, {"R", P::Float, false}, {"G", P::Float, false}, {"B", P::Float, false}, {"A", P::Float, false}}},
        {"TextureSampleParameterCube", "Texture Sample Parameter Cube", "Parameters", "cubemap texture param", kTexture,
         {{"Dir", P::Float3, true}},
         {{"Texture", P::TextureCube, false}, {"RGB", P::Float3, false}, {"A", P::Float, false}}},
        {"StaticSwitch", "Static Switch Parameter", "Parameters", "switch branch bool static", kParam,
         {{"A", P::Float3, false}, {"B", P::Float3, false}},
         {{"Out", P::Float3, false}}},
        {"TextureSample", "Texture Sample", "Textures", "texture map sample", kTexture,
         {{"UVs", P::Float2, true}},
         {{"RGB", P::Float3, false}, {"R", P::Float, false}, {"G", P::Float, false}, {"B", P::Float, false}, {"A", P::Float, false}}},
        {"TextureObject", "Texture Object", "Textures", "texture asset", kTexture, {}, {{"Texture", P::Texture2D, false}}},
        {"TextureCoordinate", "Texture Coordinate", "Coordinates", "uv texcoord", kInput, {}, {{"UV", P::Float2, false}}},
        {"TriplanarUV", "Triplanar UV", "Coordinates", "world space seamless uv no seams", kInput,
         {{"Scale", P::Float, true}}, {{"UV", P::Float2, false}}},
        {"ParallaxOffset", "Parallax Offset", "Coordinates", "pom depth height relief uv offset", kInput,
         {{"UV", P::Float2, false}, {"Height", P::Float, false}, {"Depth", P::Float, true}}, {{"UV", P::Float2, false}}},
        {"Panner", "Panner", "Coordinates", "uv scroll time", kInput, {{"Coordinate", P::Float2, true}}, {{"UV", P::Float2, false}}},
        {"Constant", "Constant", "Constants", "scalar float", kConst, {}, {{"Value", P::Float, false}}},
        {"Constant2Vector", "Constant 2Vector", "Constants", "vec2", kConst, {}, {{"XY", P::Float2, false}}},
        {"Constant3Vector", "Constant 3Vector", "Constants", "vec3 color", kConst, {}, {{"RGB", P::Float3, false}}},
        {"Constant4Vector", "Constant 4Vector", "Constants", "vec4 color", kConst, {}, {{"RGBA", P::Float4, false}}},
        {"Multiply", "Multiply", "Math", "mul times", kMath, {{"A", P::Float, false}, {"B", P::Float, true}}, {{"Out", P::Float, false}}},
        {"Add", "Add", "Math", "plus sum", kMath, {{"A", P::Float, false}, {"B", P::Float, true}}, {{"Out", P::Float, false}}},
        {"Subtract", "Subtract", "Math", "minus diff", kMath, {{"A", P::Float, false}, {"B", P::Float, true}}, {{"Out", P::Float, false}}},
        {"Divide", "Divide", "Math", "div", kMath, {{"A", P::Float, false}, {"B", P::Float, true}}, {{"Out", P::Float, false}}},
        {"Power", "Power", "Math", "pow exp", kMath, {{"Base", P::Float, false}, {"Exponent", P::Float, true}}, {{"Out", P::Float, false}}},
        {"Min", "Min", "Math", "minimum", kMath, {{"A", P::Float, false}, {"B", P::Float, true}}, {{"Out", P::Float, false}}},
        {"Max", "Max", "Math", "maximum", kMath, {{"A", P::Float, false}, {"B", P::Float, true}}, {{"Out", P::Float, false}}},
        {"Lerp", "Linear Interpolate", "Math", "mix blend alpha", kMath,
         {{"A", P::Float, false}, {"B", P::Float, true}, {"Alpha", P::Float, true}}, {{"Out", P::Float, false}}},
        {"Clamp", "Clamp", "Math", "min max range", kMath,
         {{"Value", P::Float, false}, {"Min", P::Float, true}, {"Max", P::Float, true}}, {{"Out", P::Float, false}}},
        {"Saturate", "Saturate", "Math", "clamp01", kMath, {{"Value", P::Float, false}}, {{"Out", P::Float, false}}},
        {"OneMinus", "One Minus", "Math", "invert 1-x", kMath, {{"Value", P::Float, false}}, {{"Out", P::Float, false}}},
        {"Abs", "Abs", "Math", "absolute", kMath, {{"Value", P::Float, false}}, {{"Out", P::Float, false}}},
        {"Floor", "Floor", "Math", "round down", kMath, {{"Value", P::Float, false}}, {{"Out", P::Float, false}}},
        {"Ceil", "Ceil", "Math", "round up", kMath, {{"Value", P::Float, false}}, {{"Out", P::Float, false}}},
        {"Frac", "Frac", "Math", "fractional", kMath, {{"Value", P::Float, false}}, {{"Out", P::Float, false}}},
        {"Sine", "Sine", "Math", "sin", kMath, {{"Value", P::Float, false}}, {{"Out", P::Float, false}}},
        {"Cosine", "Cosine", "Math", "cos", kMath, {{"Value", P::Float, false}}, {{"Out", P::Float, false}}},
        {"Exp", "Exp", "Math", "exponential e^x", kMath, {{"Value", P::Float, false}}, {{"Out", P::Float, false}}},
        {"Log2", "Log2", "Math", "logarithm", kMath, {{"Value", P::Float, false}}, {{"Out", P::Float, false}}},
        {"Sqrt", "Sqrt", "Math", "square root", kMath, {{"Value", P::Float, false}}, {{"Out", P::Float, false}}},
        {"Normalize", "Normalize", "Vector", "unit vector", kMath, {{"Value", P::Float3, false}}, {{"Out", P::Float3, false}}},
        {"DotProduct", "Dot Product", "Vector", "dot", kMath, {{"A", P::Float3, false}, {"B", P::Float3, false}}, {{"Out", P::Float, false}}},
        {"CrossProduct", "Cross Product", "Vector", "cross", kMath, {{"A", P::Float3, false}, {"B", P::Float3, false}}, {{"Out", P::Float3, false}}},
        {"Length", "Length", "Vector", "magnitude", kMath, {{"Value", P::Float3, false}}, {{"Out", P::Float, false}}},
        {"AppendVector", "Append Vector", "Vector", "join combine", kMath, {{"A", P::Float, false}, {"B", P::Float, false}}, {{"Out", P::Float2, false}}},
        {"ComponentMask", "Component Mask", "Vector", "swizzle select", kMath, {{"Value", P::Float4, false}}, {{"Out", P::Float4, false}}},
        {"BreakOutFloat4Components", "Break Out Float4", "Vector", "split components rgba", kMath,
         {{"Value", P::Float4, false}},
         {{"R", P::Float, false}, {"G", P::Float, false}, {"B", P::Float, false}, {"A", P::Float, false}}},
        {"BreakOutFloat3Components", "Break Out Float3", "Vector", "split components rgb", kMath,
         {{"Value", P::Float3, false}},
         {{"R", P::Float, false}, {"G", P::Float, false}, {"B", P::Float, false}}},
        {"BreakOutFloat2Components", "Break Out Float2", "Vector", "split components xy", kMath,
         {{"Value", P::Float2, false}},
         {{"X", P::Float, false}, {"Y", P::Float, false}}},
        {"LinearInterpolate", "Linear Interpolate", "Math", "lerp mix", kMath,
         {{"A", P::Float, false}, {"B", P::Float, true}, {"Alpha", P::Float, true}}, {{"Out", P::Float, false}}},
        {"SmoothStep", "Smooth Step", "Math", "smooth interpolation", kMath,
         {{"Min", P::Float, false}, {"Max", P::Float, true}, {"Value", P::Float, true}}, {{"Out", P::Float, false}}},
        {"Fresnel", "Fresnel", "Special", "view angle reflection", kSpecial,
         {{"Normal", P::Float3, true}, {"Exponent", P::Float, true}}, {{"Out", P::Float, false}}},
        {"Time", "Time", "Special", "seconds clock", kSpecial, {}, {{"Out", P::Float, false}}},
        {"DeltaTime", "Delta Time", "Special", "frame time", kSpecial, {}, {{"Out", P::Float, false}}},
        {"WorldPosition", "World Position", "Inputs", "absolute world pos", kInput, {}, {{"XYZ", P::Float3, false}}},
        {"LocalPosition", "Local Position", "Inputs", "object space pos", kInput, {}, {{"XYZ", P::Float3, false}}},
        {"PixelNormalWS", "Pixel Normal WS", "Inputs", "pixel normal world", kInput, {}, {{"Normal", P::Float3, false}}},
        {"VertexNormalWS", "Vertex Normal WS", "Inputs", "vertex normal world", kInput, {}, {{"Normal", P::Float3, false}}},
        {"CameraVectorWS", "Camera Vector WS", "Inputs", "view direction", kInput, {}, {{"Vector", P::Float3, false}}},
        {"VertexColor", "Vertex Color", "Inputs", "mesh vertex color", kInput, {}, {{"RGB", P::Float3, false}, {"A", P::Float, false}}},
        {"Noise", "Noise", "Textures", "procedural noise value", kSpecial,
         {{"Position", P::Float3, true}, {"Scale", P::Float, true}}, {{"Out", P::Float, false}}},
        {"FBM", "FBM Noise", "Textures", "fractal brownian motion 4 octave smooth noise", kSpecial,
         {{"Position", P::Float3, true}, {"Scale", P::Float, true}}, {{"Out", P::Float, false}}},
        {"GridSeam", "Grid Seam", "Textures", "tile panel grid seam bevel cell hash", kSpecial,
         {{"UV", P::Float2, true}, {"Scale", P::Float, true}, {"Width", P::Float, true}},
         {{"Seam", P::Float, false}, {"Bevel", P::Float, false}, {"CellHash", P::Float, false}}},
        {"VeinPattern", "Vein Pattern", "Textures", "organic energy ridge vein warp flow", kSpecial,
         {{"Position", P::Float3, true}, {"Scale", P::Float, true}, {"Width", P::Float, true}, {"Speed", P::Float, true}},
         {{"Vein", P::Float, false}, {"Flow", P::Float, false}, {"N1", P::Float, false}, {"N2", P::Float, false}}},
        {"ScanBand", "Scan Band", "Textures", "hologram scanline moving band", kSpecial,
         {{"Position", P::Float3, true}, {"Density", P::Float, true}, {"Speed", P::Float, true}},
         {{"Band", P::Float, false}, {"Line", P::Float, false}}},
        {"NormalFromHeight", "Normal From Height", "Textures", "bump height normal tangent", kTexture,
         {{"Height", P::Float, false}, {"Strength", P::Float, true}}, {{"Normal", P::Float3, false}}},
        {"BreakOutORM", "Break Out ORM", "Textures", "ao roughness metallic height packed", kTexture,
         {{"ORM", P::Float4, false}},
         {{"AO", P::Float, false}, {"Roughness", P::Float, false}, {"Metallic", P::Float, false}, {"Height", P::Float, false}}},
        {"HeightLerp", "Height Lerp", "Layers", "crevice moss dirt rust height blend", kSpecial,
         {{"A", P::Float3, false}, {"B", P::Float3, false}, {"Height", P::Float, false}, {"Blend", P::Float, false}, {"Contrast", P::Float, true}},
         {{"Out", P::Float3, false}, {"Mask", P::Float, false}}},
        {"WorldAlignedBlend", "World Aligned Blend", "Layers", "top moss snow dust slope normal up", kSpecial,
         {{"Sharpness", P::Float, true}, {"Bias", P::Float, true}},
         {{"Alpha", P::Float, false}}},
        {"WorldHeightMask", "World Height Mask", "Layers", "rising damp basement mold puddle height gradient", kSpecial,
         {{"StartHeight", P::Float, true}, {"EndHeight", P::Float, true}, {"Contrast", P::Float, true}},
         {{"Alpha", P::Float, false}}},
        {"WetnessLayer", "Wetness Layer", "Layers", "wet puddle rain damp darken roughness", kSpecial,
         {{"BaseColor", P::Float3, false}, {"Roughness", P::Float, false}, {"Wetness", P::Float, false}},
         {{"BaseColor", P::Float3, false}, {"Roughness", P::Float, false}}},
        {"BaseSurface", "Base Surface", "Layers", "mesh base albedo normal roughness metallic ao", kInput,
         {},
         {{"BaseColor", P::Float3, false}, {"Normal", P::Float3, false}, {"Roughness", P::Float, false}, {"Metallic", P::Float, false}, {"AO", P::Float, false}}},
        {"FunctionInput", "Function Input", "Layers", "material layer function input pin", kInput,
         {{"Default", P::Float3, true}},
         {{"Value", P::Float3, false}}},
        {"FunctionOutput", "Function Output", "Layers", "material layer function output pin", kOutput,
         {{"Value", P::Float3, false}},
         {}},
        {"MaterialFunctionCall", "Material Layer Call", "Layers", "ml function subgraph stack layer", kSpecial,
         {{"BaseColor", P::Float3, true}, {"Roughness", P::Float, true}, {"Metallic", P::Float, true}, {"Normal", P::Float3, true}, {"AO", P::Float, true}, {"Mask", P::Float, true}},
         {{"BaseColor", P::Float3, false}, {"Roughness", P::Float, false}, {"Metallic", P::Float, false}, {"Normal", P::Float3, false}, {"AO", P::Float, false}, {"Mask", P::Float, false}}},
        {"Comment", "Comment", "Utility", "note text box", kCustom, {}, {}},
        {"Reroute", "Reroute", "Utility", "pass through wire", kCustom, {{"In", P::Float, true}}, {{"Out", P::Float, false}}},
        {"Custom", "Custom", "Custom", "hlsl slang code snippet", kCustom,
         {{"A", P::Float3, true}, {"B", P::Float3, true}, {"C", P::Float, true}},
         {{"RGB", P::Float3, false}}},
        {"HelperCode", "Helper Code", "Custom", "slang helper functions shared across stages", kCustom,
         {}, {}},
        {"CustomSurface", "Custom Surface", "Custom", "slang surface hook body exact parity", kCustom,
         {}, {}},
        {"CustomVertex", "Custom Vertex", "Custom", "slang vertex hook body exact parity", kCustom,
         {}, {}},
        {"CustomAlpha", "Custom Alpha", "Custom", "slang alpha hook body exact parity", kCustom,
         {}, {}},
    };
    return catalog;
}

}  // namespace

auto expressionCatalog() -> const std::vector<ExprDesc>& {
    return catalogStorage();
}

auto expressionDesc(const std::string_view typeId) -> const ExprDesc* {
    for (const ExprDesc& desc : catalogStorage()) {
        if (typeId == desc.typeId) {
            return &desc;
        }
    }
    return nullptr;
}

auto pinTypeName(const PinType type) -> const char* {
    switch (type) {
        case PinType::Float: return "float";
        case PinType::Float2: return "float2";
        case PinType::Float3: return "float3";
        case PinType::Float4: return "float4";
        case PinType::Texture2D: return "Texture2D";
        case PinType::TextureCube: return "TextureCube";
    }
    return "float";
}

auto pinTypeComponents(const PinType type) -> int {
    switch (type) {
        case PinType::Float: return 1;
        case PinType::Float2: return 2;
        case PinType::Float3: return 3;
        case PinType::Float4: return 4;
        case PinType::Texture2D: return 0;
        case PinType::TextureCube: return 0;
    }
    return 1;
}

auto isTexturePin(const PinType type) -> bool {
    return type == PinType::Texture2D || type == PinType::TextureCube;
}

}  // namespace onora::materials
