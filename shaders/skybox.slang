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

[shader("fragment")]
SkyboxFragmentOutput skyboxFragment(SkyboxVertexOutput input) {
    SkyboxFragmentOutput output;
    output.color = envMap.SampleLevel(normalize(input.localPos), 0);
    return output;
}
