shader_type material_layer_blend;

uniform float blend_amount = 1.0;
uniform vec3 tint : color = vec3(1.0, 1.0, 1.0);

void blend(inout Surface s, in Surface layer, in Fragment f) {
    s.albedo = mix(s.albedo, layer.albedo * tint, blend_amount);
    s.roughness = mix(s.roughness, layer.roughness, blend_amount);
    s.metalness = mix(s.metalness, layer.metalness, blend_amount);
    s.normal = normalize(mix(s.normal, layer.normal, blend_amount));
    s.emission = mix(s.emission, layer.emission, blend_amount);
}
