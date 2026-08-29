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
    float3 n = normalize(cross(b - a, c - a));
    float d = -dot(n, a);
    return float4(n, d);
}

Frustum computeTileFrustum(float2 tileMin, float2 tileMax, float2 screenDims, float4x4 invViewProj) {
    float2 ndcMin = tileMin / screenDims * 2.0 - 1.0;
    float2 ndcMax = tileMax / screenDims * 2.0 - 1.0;

    float3 corners[8];
    corners[0] = float3(ndcMin.x, ndcMin.y, 0.0);
    corners[1] = float3(ndcMax.x, ndcMin.y, 0.0);
    corners[2] = float3(ndcMax.x, ndcMax.y, 0.0);
    corners[3] = float3(ndcMin.x, ndcMax.y, 0.0);
    corners[4] = float3(ndcMin.x, ndcMin.y, 1.0);
    corners[5] = float3(ndcMax.x, ndcMin.y, 1.0);
    corners[6] = float3(ndcMax.x, ndcMax.y, 1.0);
    corners[7] = float3(ndcMin.x, ndcMax.y, 1.0);

    float3 worldCorners[8];
    for (uint i = 0; i < 8; i++) {
        float4 w = mul(invViewProj, float4(corners[i], 1.0));
        worldCorners[i] = w.xyz / w.w;
    }

    Frustum f;
    f.planes[0] = extractPlane(worldCorners[0], worldCorners[4], worldCorners[3]);
    f.planes[1] = extractPlane(worldCorners[1], worldCorners[2], worldCorners[5]);
    f.planes[2] = extractPlane(worldCorners[3], worldCorners[7], worldCorners[2]);
    f.planes[3] = extractPlane(worldCorners[0], worldCorners[1], worldCorners[4]);
    f.planes[4] = extractPlane(worldCorners[4], worldCorners[5], worldCorners[7]);
    f.planes[5] = extractPlane(worldCorners[0], worldCorners[2], worldCorners[1]);
    return f;
}

bool sphereInsidePlane(float3 center, float radius, float4 plane) {
    return dot(plane.xyz, center) + plane.w > -radius;
}

[numthreads(TILE_SIZE, TILE_SIZE, 1)]
void cullLights(
    uint3 dispatchThreadID : SV_DispatchThreadID,
    uint3 groupThreadID : SV_GroupThreadID,
    uint3 groupID : SV_GroupID
) {
    uint2 tileIdx = groupID.xy;
    uint tileIndex = tileIdx.y * pc.tileCount.x + tileIdx.x;
    uint lightCount = min(lightBuffer.Load(0).lightCount, 64u);

    float2 tileMin = float2(tileIdx) * TILE_SIZE;
    float2 tileMax = tileMin + TILE_SIZE;

    Frustum frustum = computeTileFrustum(tileMin, tileMax, float2(pc.screenDims), pc.invViewProj);

    uint visibleCount = 0;
    uint visibleIndices[MAX_LIGHTS_PER_TILE];

    LightData ld = lightBuffer.Load(0);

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
