[[vk::binding(0, 0)]]
RWTexture2DArray<float4> outCube : register(u0);

[[vk::binding(1, 0)]]
Texture2D<float4> equirectTex : register(t0);

[[vk::binding(2, 0)]]
SamplerState equirectSampler : register(s0);

struct PushConstants {
    uint face;
    uint cubeSize;
};

[[vk::push_constant]]
PushConstants pc;

float3 uvToDirection(float2 uv, uint face) {
    float2 tc = uv * 2.0 - 1.0;

    float3 dir = float3(0, 0, 0);
    switch (face) {
        case 0: dir = float3( 1,  tc.y, -tc.x); break;
        case 1: dir = float3(-1,  tc.y,  tc.x); break;
        case 2: dir = float3( tc.x,  1, -tc.y); break;
        case 3: dir = float3( tc.x, -1,  tc.y); break;
        case 4: dir = float3( tc.x,  tc.y,  1); break;
        case 5: dir = float3(-tc.x, tc.y, -1); break;
    }
    return normalize(dir);
}

float2 directionToUV(float3 dir) {
    float2 uv;
    float absX = abs(dir.x);
    float absY = abs(dir.y);
    float absZ = abs(dir.z);

    if (absX >= absY && absX >= absZ) {
        uv.x = dir.x > 0 ? -dir.z : dir.z;
        uv.y = dir.y;
        uv.x = (uv.x / absX + 1.0) * 0.5;
        uv.y = (uv.y / absX + 1.0) * 0.5;
    } else if (absY >= absX && absY >= absZ) {
        uv.x = dir.x;
        uv.y = dir.y > 0 ? -dir.z : dir.z;
        uv.x = (uv.x / absY + 1.0) * 0.5;
        uv.y = (uv.y / absY + 1.0) * 0.5;
    } else {
        uv.x = dir.x;
        uv.y = dir.y;
        uv.x = (uv.x / absZ + 1.0) * 0.5;
        uv.y = (uv.y / absZ + 1.0) * 0.5;
    }
    return uv;
}

[numthreads(16, 16, 1)]
void equiretToCubemap(uint3 id : SV_DispatchThreadID) {
    if (id.x >= pc.cubeSize || id.y >= pc.cubeSize) return;

    float2 uv = (float2(id.xy) + 0.5) / float2(pc.cubeSize);
    float3 dir = uvToDirection(uv, pc.face);

    float theta = atan2(dir.z, dir.x);
    float phi = asin(clamp(dir.y, -1.0, 1.0));

    float2 equirectUV;
    equirectUV.x = (theta / 3.14159265 + 1.0) * 0.5;
    equirectUV.y = -(phi / 3.14159265 + 0.5) + 1.0;

    float4 color = equirectTex.SampleLevel(equirectSampler, equirectUV, 0);
    outCube[uint3(id.xy, pc.face)] = color;
}
