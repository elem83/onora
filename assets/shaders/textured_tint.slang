shader_type spatial;
render_mode standard;

uniform sampler2D tint_tex;
uniform float strength = 0.5;
uniform vec3 tint : color = vec3(1.0, 1.0, 1.0);

void surface(inout Surface s, in Fragment f) {
    float4 t = texture(tint_tex, f.uv);
    s.albedo = mix(s.albedo, s.albedo * t.rgb * tint, strength);
    s.emission += t.rgb * 0.05 * strength;
}
