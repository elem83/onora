shader_type material_layer;

feature pitted = false;

uniform vec3 rust_color : color = vec3(0.42, 0.16, 0.055);
uniform vec3 rust_dark : color = vec3(0.18, 0.065, 0.03);
uniform float coverage = 0.55;
uniform float scale = 3.2;
uniform float roughness = 0.86;

float rustNoise(float2 p) {
    float n = sin(p.x * 1.7 + sin(p.y * 2.3)) * 0.5 + 0.5;
    float m = sin(p.y * 4.1 + sin(p.x * 3.7) * 1.4) * 0.5 + 0.5;
    return saturate(n * 0.6 + m * 0.4);
}

void layer(inout Layer l, in Fragment f) {
    float2 p = f.uv * scale;
    float n = rustNoise(p);
    float mask = smoothstep(1.0 - coverage - 0.08, 1.0 - coverage + 0.08, n);
    float3 col = mix(rust_dark, rust_color, n);
    float rough = roughness;
    if (pitted) {
        float pits = smoothstep(0.72, 0.9, n);
        rough = mix(rough, 0.95, pits * mask);
        col = mix(col, rust_dark * 0.5, pits * mask * 0.5);
    }
    l.albedo = col;
    l.roughness = rough;
    l.metalness = 0.0;
    l.opacity = mask;
}
