struct SkyboxPushConstants {
    float4x4 invProjection;
    float4x4 invView;
};

[[vk::push_constant]]
SkyboxPushConstants pc;

[[vk::binding(0, 0)]]
SamplerCube envMap;

struct SkyboxVertexOutput {
    float4 position : SV_Position;
    float3 localPos : TEXCOORD0;
};

[shader("vertex")]
SkyboxVertexOutput skyboxVertex(uint vertexID : SV_VertexID) {
    SkyboxVertexOutput output;

    float2 positions[3] = {
        float2(-1.0, -1.0),
        float2( 3.0, -1.0),
        float2(-1.0,  3.0)
    };

    float2 pos = positions[vertexID];
    output.position = float4(pos, 1.0, 1.0);

    float4 viewPos = mul(pc.invProjection, float4(pos, 1.0, 1.0));
    float3 viewDir = viewPos.xyz / viewPos.w;
    float4 worldDir = mul(pc.invView, float4(viewDir, 0.0));
    output.localPos = normalize(worldDir.xyz);

    return output;
}

struct SkyboxFragmentOutput {
    float4 color : SV_Target0;
};

float3 ACESFilm(float3 x) {
    float a = 2.51;
    float b = 0.03;
    float c = 2.43;
    float d = 0.59;
    float e = 0.14;
    float3 c1 = clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
    float luma = dot(c1, float3(0.2126, 0.7152, 0.0722));
    c1 = lerp(float3(luma, luma, luma), c1, 0.78);
    c1 *= float3(0.98, 1.0, 1.06);
    return c1;
}

[shader("fragment")]
SkyboxFragmentOutput skyboxFragment(SkyboxVertexOutput input) {
    SkyboxFragmentOutput output;
    float3 c = envMap.SampleLevel(normalize(input.localPos), 0).rgb;
    output.color = float4(ACESFilm(c), 1.0);
    return output;
}
