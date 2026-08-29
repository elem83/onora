static const uint TILE_SIZE = 16;
static const uint MAX_LIGHTS_PER_TILE = 32;

struct LightGpu {
    float4 positionAndType;
    float4 colorAndIntensity;
    float4 directionAndRange;
};

struct LightData {
    float4 ambientAndIntensity;
    uint lightCount;
    float _pad0;
    float _pad1;
    float _pad2;
    LightGpu lights[64];
};

[[vk::binding(4, 0)]]
StructuredBuffer<LightData> lightBuffer;

[[vk::binding(5, 0)]]
RWStructuredBuffer<uint> tileLightCount;

[[vk::binding(6, 0)]]
RWStructuredBuffer<uint> tileLightIndices;

struct CullPushConstants {
    float4x4 invViewProj;
    uint2 screenDims;
    uint2 tileCount;
};

[[vk::push_constant]]
CullPushConstants pc;

struct Frustum {
    float4 planes[6];
};

float4 extractPlane(float3 a, float3 b, float3 c) {
    float3 n = cross(b - a, c - a);
    n *= rsqrt(dot(n, n));
    return float4(n, -dot(n, a));
}

Frustum computeTileFrustum(float2 tileMin, float2 tileMax, float2 rcpScreenDims, float4x4 invViewProj) {
    float2 ndcMin = tileMin * rcpScreenDims * 2.0 - 1.0;
    float2 ndcMax = tileMax * rcpScreenDims * 2.0 - 1.0;
    float3 c0 = float3(ndcMin.x, ndcMin.y, 0.0);
    float3 c1 = float3(ndcMax.x, ndcMin.y, 0.0);
    float3 c2 = float3(ndcMax.x, ndcMax.y, 0.0);
    float3 c3 = float3(ndcMin.x, ndcMax.y, 0.0);
    float3 c4 = float3(ndcMin.x, ndcMin.y, 1.0);
    float3 c5 = float3(ndcMax.x, ndcMin.y, 1.0);
    float3 c6 = float3(ndcMax.x, ndcMax.y, 1.0);
    float3 c7 = float3(ndcMin.x, ndcMax.y, 1.0);
    float4 w0 = mul(invViewProj, float4(c0, 1.0));
    float4 w1 = mul(invViewProj, float4(c1, 1.0));
    float4 w2 = mul(invViewProj, float4(c2, 1.0));
    float4 w3 = mul(invViewProj, float4(c3, 1.0));
    float4 w4 = mul(invViewProj, float4(c4, 1.0));
    float4 w5 = mul(invViewProj, float4(c5, 1.0));
    float4 w6 = mul(invViewProj, float4(c6, 1.0));
    float4 w7 = mul(invViewProj, float4(c7, 1.0));
    float3 p0 = w0.xyz / w0.w;
    float3 p1 = w1.xyz / w1.w;
    float3 p2 = w2.xyz / w2.w;
    float3 p3 = w3.xyz / w3.w;
    float3 p4 = w4.xyz / w4.w;
    float3 p5 = w5.xyz / w5.w;
    float3 p6 = w6.xyz / w6.w;
    float3 p7 = w7.xyz / w7.w;
    Frustum f;
    f.planes[0] = extractPlane(p0, p4, p3);
    f.planes[1] = extractPlane(p1, p2, p5);
    f.planes[2] = extractPlane(p3, p7, p2);
    f.planes[3] = extractPlane(p0, p1, p4);
    f.planes[4] = extractPlane(p4, p5, p7);
    f.planes[5] = extractPlane(p0, p2, p1);
    return f;
}

bool sphereInsidePlane(float3 center, float radius, float4 plane) {
    return dot(plane.xyz, center) + plane.w > -radius;
}

[numthreads(1, 1, 1)]
void cullLights(
    uint3 dispatchThreadID : SV_DispatchThreadID,
    uint3 groupThreadID : SV_GroupThreadID,
    uint3 groupID : SV_GroupID
) {
    uint2 tileIdx = groupID.xy;
    if (tileIdx.x >= pc.tileCount.x || tileIdx.y >= pc.tileCount.y)
        return;
    LightData ld = lightBuffer.Load(0);
    uint lightCount = min(ld.lightCount, 64u);
    if (lightCount == 0) {
        tileLightCount[tileIdx.y * pc.tileCount.x + tileIdx.x] = 0;
        return;
    }
    uint tileIndex = tileIdx.y * pc.tileCount.x + tileIdx.x;
    float2 tileMin = float2(tileIdx) * TILE_SIZE;
    float2 tileMax = tileMin + TILE_SIZE;
    float2 rcpDims = 1.0 / float2(pc.screenDims);
    Frustum frustum = computeTileFrustum(tileMin, tileMax, rcpDims, pc.invViewProj);
    uint visibleCount = 0;
    uint visibleIndices[MAX_LIGHTS_PER_TILE];

    for (uint i = 0u; i < lightCount; i++) {
        LightGpu light = ld.lights[i];
        float3 lightPos = light.positionAndType.xyz;
        float lightType = light.positionAndType.w;
        float range = light.directionAndRange.w;

        bool visible = true;

        if (lightType != 0.0) {
            bool insideAllPlanes = true;
            for (uint p = 0; p < 6; p++) {
                if (!sphereInsidePlane(lightPos, range, frustum.planes[p])) {
                    insideAllPlanes = false;
                    break;
                }
            }
            visible = insideAllPlanes;
        }

        if (visible && visibleCount < MAX_LIGHTS_PER_TILE) {
            visibleIndices[visibleCount] = i;
            visibleCount++;
        }
    }

    uint baseIndex = tileIndex * MAX_LIGHTS_PER_TILE;
    tileLightCount[tileIndex] = visibleCount;
    for (uint j = 0; j < visibleCount; j++) {
        tileLightIndices[baseIndex + j] = visibleIndices[j];
    }
}
