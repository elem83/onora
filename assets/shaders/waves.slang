shader_type spatial;
render_mode standard;

uniform float wave_height = 0.2;
uniform float wave_speed = 1.0;
uniform float wave_frequency = 2.0;

feature emission_boost = false;

void vertex(inout Vertex v) {
    float wave = sin(v.world_pos.x * wave_frequency + TIME * wave_speed) * wave_height;
    v.world_pos.y += wave;
}

void surface(inout Surface s, in Fragment f) {
    s.albedo *= 0.85 + 0.15 * sin(f.uv.y * 6.0 + TIME);
    if (emission_boost) {
        s.emission += s.albedo * 0.25;
    }
}
