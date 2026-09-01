struct ObjectData {
    float4x4 transform;
    float4 localMin;
    float4 localMax;
    uint materialIndex;
    uint indexCount;
    uint firstIndex;
    int vertexOffset;
};

struct CullParams {
    float4x4 viewProj;
    uint objectCount;
    uint _pad0;
    uint _pad1;
    uint _pad2;
};

[[vk::binding(0, 0)]] StructuredBuffer<ObjectData> objectBuffer;
[[vk::binding(1, 0)]] RWStructuredBuffer<uint> visibleCount;
[[vk::binding(2, 0)]] RWStructuredBuffer<uint> visibleIndices;

[[vk::push_constant]] cbuffer CullPush { CullParams params; };

bool isVisibleAABB(float3 bmin, float3 bmax, float4 planes[6]) {
    for (uint i = 0; i < 6; i++) {
        float3 n = planes[i].xyz;
        float d = planes[i].w;
        float3 pv = float3(n.x >= 0 ? bmax.x : bmin.x, n.y >= 0 ? bmax.y : bmin.y, n.z >= 0 ? bmax.z : bmin.z);
        if (dot(n, pv) + d < 0.0) return false;
    }
    return true;
}

void extractPlanes(float4x4 vp, out float4 planes[6]) {
    float4 row0 = float4(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
    float4 row1 = float4(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
    float4 row2 = float4(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
    float4 row3 = float4(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);
    float4 p0 = row3 + row0; float len0 = length(p0.xyz); p0 /= max(len0, 1e-6);
    float4 p1 = row3 - row0; float len1 = length(p1.xyz); p1 /= max(len1, 1e-6);
    float4 p2 = row3 + row1; float len2 = length(p2.xyz); p2 /= max(len2, 1e-6);
    float4 p3 = row3 - row1; float len3 = length(p3.xyz); p3 /= max(len3, 1e-6);
    float4 p4 = row2;        float len4 = length(p4.xyz); p4 /= max(len4, 1e-6);
    float4 p5 = row3 - row2; float len5 = length(p5.xyz); p5 /= max(len5, 1e-6);
    planes[0]=p0; planes[1]=p1; planes[2]=p2; planes[3]=p3; planes[4]=p4; planes[5]=p5;
}

[shader("compute")]
[numthreads(64,1,1)]
void cullObjects(uint3 id : SV_DispatchThreadID) {
    uint idx = id.x;
    if (idx >= params.objectCount) return;
    ObjectData obj = objectBuffer[idx];
    float4 planes[6];
    extractPlanes(params.viewProj, planes);
    float3 corners[8] = {
        float3(obj.localMin.x, obj.localMin.y, obj.localMin.z),
        float3(obj.localMax.x, obj.localMin.y, obj.localMin.z),
        float3(obj.localMin.x, obj.localMax.y, obj.localMin.z),
        float3(obj.localMax.x, obj.localMax.y, obj.localMin.z),
        float3(obj.localMin.x, obj.localMin.y, obj.localMax.z),
        float3(obj.localMax.x, obj.localMin.y, obj.localMax.z),
        float3(obj.localMin.x, obj.localMax.y, obj.localMax.z),
        float3(obj.localMax.x, obj.localMax.y, obj.localMax.z)
    };
    float3 wmin = float3(1e9,1e9,1e9);
    float3 wmax = float3(-1e9,-1e9,-1e9);
    for (uint c=0;c<8;c++) {
        float4 wc = mul(obj.transform, float4(corners[c],1.0));
        wmin = min(wmin, wc.xyz);
        wmax = max(wmax, wc.xyz);
    }
    if (isVisibleAABB(wmin, wmax, planes)) {
        uint outIdx;
        InterlockedAdd(visibleCount[0], 1, outIdx);
        visibleIndices[outIdx] = idx;
    }
}
