static const float PI = 3.14159265359;

[[vk::binding(0, 0)]]
RWTexture2DArray<float4> outIrradiance : register(u0);

[[vk::binding(1, 0)]]
TextureCube<float4> inputCube : register(t0);

[[vk::binding(2, 0)]]
SamplerState inputSampler : register(s0);

struct PushConstants {
    uint face;
    uint cubeSize;
    uint sampleCount;
};

[[vk::push_constant]]
PushConstants pc;

float3 uvToDirection(float2 uv, uint face) {
    float2 tc = uv * 2.0 - 1.0;
    float3 dir = float3(0, 0, 0);
    switch (face) {
        case 0: dir = float3( 1.0, tc.y, -tc.x); break;
        case 1: dir = float3(-1.0, tc.y,  tc.x); break;
        case 2: dir = float3(tc.x,  1.0, -tc.y); break;
        case 3: dir = float3(tc.x, -1.0,  tc.y); break;
        case 4: dir = float3(tc.x, tc.y,  1.0); break;
        case 5: dir = float3(-tc.x, tc.y, -1.0); break;
    }
    return normalize(dir);
}

float radicalInverseVdC(uint bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10;
}

float2 hammersley(uint i, uint N) {
    return float2(float(i) / float(N), radicalInverseVdC(i));
}

float3 importanceSampleCosine(float2 Xi, float3 N) {
    float phi = 2.0 * PI * Xi.x;
    float cosTheta = sqrt(1.0 - Xi.y);
    float sinTheta = sqrt(1.0 - cosTheta * cosTheta);

    float3 H = float3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);

    float3 up = abs(N.z) < 0.999 ? float3(0, 0, 1) : float3(1, 0, 0);
    float3 tangent = normalize(cross(up, N));
    float3 bitangent = cross(N, tangent);

    return normalize(tangent * H.x + bitangent * H.y + N * H.z);
}

[numthreads(16, 16, 1)]
void irradianceConv(uint3 id : SV_DispatchThreadID) {
    if (id.x >= pc.cubeSize || id.y >= pc.cubeSize) return;

    float2 uv = (float2(id.xy) + 0.5) / float2(pc.cubeSize);

    float3 N = uvToDirection(uv, pc.face);

    float3 right = normalize(cross(float3(0, 1, 0), N));
    float3 up = cross(N, right);

    float3 irradiance = float3(0, 0, 0);
    float totalWeight = 0.0;

    uint sampleCount = pc.sampleCount == 0 ? 256u : pc.sampleCount;
    for (uint i = 0u; i < sampleCount; i++) {
        float2 Xi = hammersley(i, sampleCount);
        float3 sampleDir = importanceSampleCosine(Xi, N);

        float NdotL = max(dot(N, sampleDir), 0.0);

        if (NdotL > 0.0) {
            irradiance += inputCube.SampleLevel(inputSampler, sampleDir, 0).rgb * NdotL;
            totalWeight += NdotL;
        }
    }

    irradiance = irradiance / max(totalWeight, 0.001);
    irradiance = irradiance / PI;

    outIrradiance[uint3(id.xy, pc.face)] = float4(irradiance, 1.0);
}
