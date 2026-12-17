shader_type post;

uniform float strength = 0.15;
uniform float speed = 0.5;
uniform vec2 center = vec2(0.5, 0.5);

void post_process(inout vec4 color, in Screen s) {
    float2 delta = s.uv - center;
    float dist = length(delta);
    float wave = sin(dist * 24.0 - TIME * speed) * strength * smoothstep(0.6, 0.1, dist);
    float2 uv = s.uv + normalize(delta + float2(1e-5, 0.0)) * wave * 0.02;
    color = screen_color(uv);
    color.rgb *= 1.0 + wave * 0.15;
}
