struct CameraUBO {
    float4x4 view;
    float4x4 projection;
    float4 position;
    float4x4 lightViewProj;
    float4 lightDir;
    float4 shadowParams;
};

[[vk::binding(0, 0)]]
cbuffer camera : register(b0) {
    CameraUBO camera;
};

struct PushConstants {
    float4x4 model;
    uint materialIndex;
    float screenWidth;
    float screenHeight;
    float _pad0;
};

[[vk::push_constant]]
cbuffer push {
    PushConstants pushConstants;
};

struct IndirectInstanceData {
    float4x4 model;
    uint materialIndex;
    uint _p0;
    uint _p1;
    uint _p2;
};

[[vk::binding(0, 3)]]
StructuredBuffer<IndirectInstanceData> instanceBuffer;

struct ShadowVertexInput {
    [[vk::location(0)]]
    float3 position : POSITION;
    [[vk::location(1)]]
    float2 normalOct : NORMAL;
    [[vk::location(2)]]
    float2 uv : TEXCOORD0;
    [[vk::location(3)]]
    float2 tangentOct : TANGENT;
};

struct ShadowVertexOutput {
    precise float4 position : SV_Position;
};

[shader("vertex")]
ShadowVertexOutput shadowVertex(ShadowVertexInput input, uint instanceID : SV_InstanceID) {
    ShadowVertexOutput output;
    float4x4 modelM = pushConstants.model;
#ifdef USE_INDIRECT
    modelM = instanceBuffer[instanceID].model;
#endif
    precise float4 worldPos = mul(modelM, float4(input.position, 1.0));
    output.position = mul(camera.lightViewProj, worldPos);
    return output;
}
