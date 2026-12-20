shader_type material_layer;

uniform vec3 patina_color : color = vec3(0.16, 0.36, 0.3);
uniform float patina_emission = 0.0;
uniform float patina_amount = 0.35;

void layer(inout Layer l, in Fragment f) {
    float veins = sin(f.world_pos.x * 7.0 + sin(f.world_pos.y * 5.0)) * 0.5 + 0.5;
    veins = smoothstep(0.6, 0.85, veins);
    l.albedo = mix(l.albedo, patina_color, veins * patina_amount);
    l.roughness = mix(l.roughness, 0.7, veins * patina_amount);
    l.metalness = mix(l.metalness, 0.15, veins * patina_amount);
    l.emission += patina_color * patina_emission * veins;
}
