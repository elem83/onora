shader_type post;

uniform float aberration = 0.0022;
uniform float vignette = 0.42;
uniform float saturation = 1.14;
uniform float contrast = 1.06;
uniform vec3 shadow_tint : color = vec3(0.88, 0.95, 1.08);
uniform vec3 highlight_tint : color = vec3(1.06, 0.98, 0.9);

void post_process(inout vec4 color, in Screen s) {
    float2 centered = s.uv - 0.5;
    float2 dir = centered * aberration * (0.45 + dot(centered, centered) * 3.2);
    float3 base = screen_color(s.uv).rgb;
    float3 chroma = float3(screen_color(s.uv + dir).r, base.g, screen_color(s.uv - dir).b);
    float luma = dot(chroma, float3(0.2126, 0.7152, 0.0722));
    float3 graded = mix(float3(luma, luma, luma), chroma, saturation);
    graded = (graded - 0.5) * contrast + 0.5;
    float vig = smoothstep(0.82, 0.24, length(centered * float2(1.0, 0.9)));
    graded *= mix(1.0, vig, vignette);
    graded *= mix(shadow_tint, highlight_tint, smoothstep(0.05, 0.8, luma));
    color = float4(graded, color.a);
}
