struct CameraUBO
{
    float4x4 view;
    float4x4 projection;
    float4 position;
};

[[vk::binding(1, 0)]]
cbuffer camera : register(b1) {
    CameraUBO camera;
};

struct PushConstants
{
    float4x4 model;
};

[[vk::push_constant]]
cbuffer push : register(b0) {
    PushConstants pushConstants;
};


struct MeshVertexInput
{
    [[vk::location(0)]]
    float3 position : POSITION;

    [[vk::location(1)]]
    float3 normal : NORMAL;

    [[vk::location(2)]]
    float2 uv : TEXCOORD0;

    [[vk::location(3)]]
    float4 tangent : TANGENT;
};


struct MeshVertexOutput
{
    [[vk::location(0)]]
    float3 worldPosition : TEXCOORD0;

    [[vk::location(1)]]
    float3 worldNormal : TEXCOORD1;

    [[vk::location(2)]]
    float2 uv : TEXCOORD2;

    float4 position : SV_Position;
};


[shader("vertex")]
MeshVertexOutput meshVertex(MeshVertexInput input)
{
    MeshVertexOutput output;

    float4 worldPosition =
        mul(pushConstants.model, float4(input.position, 1.0));

    output.worldPosition = worldPosition.xyz;

    float3x3 normalMatrix = float3x3(
        pushConstants.model[0].xyz,
        pushConstants.model[1].xyz,
        pushConstants.model[2].xyz
    );

    output.worldNormal =
        mul(normalMatrix, input.normal);

    output.uv = input.uv;

    output.position =
        mul(camera.projection,
            mul(camera.view, worldPosition));

    return output;
}


struct MeshFragmentInput
{
    [[vk::location(0)]]
    float3 worldPosition : TEXCOORD0;

    [[vk::location(1)]]
    float3 normal : TEXCOORD1;

    [[vk::location(2)]]
    float2 uv : TEXCOORD2;
};

struct MeshFragmentOutput
{
    float4 color : SV_Target0;
};


[shader("fragment")]
MeshFragmentOutput meshFragment(MeshFragmentInput input)
{
    MeshFragmentOutput output;

    float3 N = normalize(input.normal);

    float3 lightDir = normalize(
        float3(0.577342, 0.577342, 0.577342)
    );

    float diffuse = max(dot(N, lightDir), 0.15);

    float3 albedo = float3(0.8, 0.2, 0.1);

    output.color = float4(albedo * diffuse, 1.0);

    return output;
}
