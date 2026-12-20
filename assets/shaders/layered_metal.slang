shader_type material;

layer rust "layers/rust.slang" blend "layers/rust_blend.slang";
layer patina "layers/patina.slang";

uniform vec3 base_color : color = vec3(0.34, 0.36, 0.4);
uniform float base_roughness = 0.3;
uniform float base_metalness = 0.88;

void surface(inout Surface a, Fragment f) {
    a.albedo = base_color;
    a.roughness = base_roughness;
    a.metalness = base_metalness;
    a.emission = float3(0.0);
}
