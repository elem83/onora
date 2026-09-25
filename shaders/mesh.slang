static const float PI = 3.14159265359;
static const float MAX_REFLECTION_LOD = 4.0;
static const float c_MinRoughness = 0.04;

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

[[vk::binding(1, 0)]]
SamplerCube irradianceMap;

[[vk::binding(2, 0)]]
SamplerCube prefilteredMap;

[[vk::binding(3, 0)]]
Sampler2D brdfLUT;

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

static const uint TILE_SIZE = 16;
static const uint MAX_LIGHTS_PER_TILE = 32;

[[vk::binding(5, 0)]]
StructuredBuffer<uint> tileLightCount;

[[vk::binding(6, 0)]]
StructuredBuffer<uint> tileLightIndices;

[[vk::binding(7, 0)]]
Sampler2D shadowMap;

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

[[vk::binding(0, 1)]]
Sampler2D albedoTex;

[[vk::binding(1, 1)]]
Sampler2D metallicRoughnessTex;

[[vk::binding(2, 1)]]
Sampler2D normalTex;

[[vk::binding(3, 1)]]
Sampler2D occlusionTex;

[[vk::binding(4, 1)]]
Sampler2D emissiveTex;

[[vk::binding(5, 1)]]
Sampler2D transmissionTex;

struct MaterialGpuData {
    float4 albedoFactor;
    float4 emissiveAndStrength;
    float4 pbrFactors;
    uint4 textureIndices;
    uint emissiveTexture;
    float alphaMode;
    float alphaCutoff;
    float transmissionFactor;
    uint transmissionTexture;
    float _pad0;
    float _pad1;
    float _pad2;
};

[[vk::binding(0, 2)]]
StructuredBuffer<MaterialGpuData> materialBuffer;

struct IndirectInstanceData {
    float4x4 model;
    uint materialIndex;
    uint _p0;
    uint _p1;
    uint _p2;
};

[[vk::binding(0, 3)]]
StructuredBuffer<IndirectInstanceData> instanceBuffer;

float3 octDecode(float2 e) {
    float3 v = float3(e.x, e.y, 1.0 - abs(e.x) - abs(e.y));
    if (v.z < 0.0) {
        v.xy = float2((1.0 - abs(v.y)) * (v.x >= 0.0 ? 1.0 : -1.0),
                      (1.0 - abs(v.x)) * (v.y >= 0.0 ? 1.0 : -1.0));
    }
    return normalize(v);
}

struct MeshVertexInput {
    [[vk::location(0)]]
    float3 position : POSITION;
    [[vk::location(1)]]
    float2 normalOct : NORMAL;
    [[vk::location(2)]]
    float2 uv : TEXCOORD0;
    [[vk::location(3)]]
    float2 tangentOct : TANGENT;
};

struct MeshVertexOutput {
    [[vk::location(0)]]
    float3 worldPosition : TEXCOORD0;
    [[vk::location(1)]]
    float3 worldNormal : TEXCOORD1;
    [[vk::location(2)]]
    float2 uv : TEXCOORD2;
    [[vk::location(3)]]
    float4 worldTangent : TEXCOORD3;
    [[vk::location(4)]]
    float4 shadowCoord : TEXCOORD4;
    [[vk::location(5)]]
    nointerpolation uint matIndex : TEXCOORD5;
    float4 position : SV_Position;
};

[shader("vertex")]
MeshVertexOutput meshVertex(MeshVertexInput input, uint instanceID : SV_InstanceID) {
    MeshVertexOutput output;

    float4x4 modelM = pushConstants.model;
    uint matIdx = pushConstants.materialIndex;
#ifdef USE_INDIRECT
    modelM = instanceBuffer[instanceID].model;
    matIdx = instanceBuffer[instanceID].materialIndex;
#endif
    output.matIndex = matIdx;

    float4 worldPosition = mul(modelM, float4(input.position, 1.0));
    output.worldPosition = worldPosition.xyz;

    float3x3 normalMatrix = float3x3(
        modelM[0].xyz,
        modelM[1].xyz,
        modelM[2].xyz
    );

    float3 decodedNormal = octDecode(input.normalOct);
    float3 decodedTangent = octDecode(input.tangentOct);
    output.worldNormal = normalize(mul(normalMatrix, decodedNormal));
    output.worldTangent = float4(normalize(mul(normalMatrix, decodedTangent)), 1.0);
    output.uv = input.uv;

    float4 clipPos = mul(camera.projection, mul(camera.view, worldPosition));
    output.position = clipPos;
    output.shadowCoord = mul(camera.lightViewProj, worldPosition);

    return output;
}

struct MeshFragmentInput {
    [[vk::location(0)]]
    float3 worldPosition : TEXCOORD0;
    [[vk::location(1)]]
    float3 normal : TEXCOORD1;
    [[vk::location(2)]]
    float2 uv : TEXCOORD2;
    [[vk::location(3)]]
    float4 worldTangent : TEXCOORD3;
    [[vk::location(4)]]
    float4 shadowCoord : TEXCOORD4;
    [[vk::location(5)]]
    nointerpolation uint matIndex : TEXCOORD5;
    float4 position : SV_Position;
};

struct MeshFragmentOutput {
    float4 color : SV_Target0;
};

float3 sRGBtoLinear(float3 sRGB) {
    return pow(sRGB, float3(2.2, 2.2, 2.2));
}

float distributionGGX(float3 N, float3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;

    float denom = NdotH2 * (a2 - 1.0) + 1.0;
    return a2 / (PI * denom * denom);
}

float geometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / (NdotV * (1.0 - k) + k);
}

float geometrySmith(float3 N, float3 V, float3 L, float roughness) {
    float NdotV = max(dot(N, V), 0.0);
    float NdotL = max(dot(N, L), 0.0);
    float ggx1 = geometrySchlickGGX(NdotV, roughness);
    float ggx2 = geometrySchlickGGX(NdotL, roughness);
    return ggx1 * ggx2;
}

float3 fresnelSchlick(float cosTheta, float3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

float3 fresnelSchlickRoughness(float cosTheta, float3 F0, float roughness) {
    return F0 + (max(float3(1.0 - roughness, 1.0 - roughness, 1.0 - roughness), F0) - F0) *
                pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

float sampleShadowFast(float2 uv, float ndcZ, float NdotL, float bias) {
    bias = max(bias * (1.0 - NdotL), bias * 0.1);
    float ref = ndcZ - bias;
    float texel = 1.0 / 2048.0;
    float sum = 0.0;
    sum += shadowMap.SampleCmpLevelZero(uv + float2(-texel, -texel), ref);
    sum += shadowMap.SampleCmpLevelZero(uv + float2( texel, -texel), ref);
    sum += shadowMap.SampleCmpLevelZero(uv + float2(-texel,  texel), ref);
    sum += shadowMap.SampleCmpLevelZero(uv + float2( texel,  texel), ref);
    return sum / 4.0;
}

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
MeshFragmentOutput meshFragment(MeshFragmentInput input) {
    MeshFragmentOutput output;

    MaterialGpuData material = materialBuffer[input.matIndex];

    float4 baseColor = albedoTex.Sample(input.uv) * material.albedoFactor;

    float4 mr = metallicRoughnessTex.Sample(input.uv);
    float metallic = mr.b * material.pbrFactors.x;
    float roughness = mr.g * material.pbrFactors.y;
    roughness = clamp(roughness, c_MinRoughness, 1.0);
    metallic = clamp(metallic, 0.0, 1.0);

    float transmission = 0.0;
    if (material.transmissionFactor > 0.01) {
        float transmissionTexSample = transmissionTex.Sample(input.uv).r;
        transmission = material.transmissionFactor * transmissionTexSample;
        transmission *= lerp(1.0, 1.0 - roughness, 1.0);
        baseColor.a *= (1.0 - transmission);
    }

    float ao = occlusionTex.Sample(input.uv).r;
    ao = lerp(1.0, ao, material.pbrFactors.w);

    float3 N = normalize(input.normal);

    float3 T = normalize(input.worldTangent.xyz - dot(input.worldTangent.xyz, N) * N);
    float3 B = cross(N, T) * input.worldTangent.w;

    float3 V = normalize(camera.position.xyz - input.worldPosition);

    float3 normalSample = normalTex.Sample(input.uv).xyz;
    float3 mappedNormal = normalSample * 2.0 - 1.0;
    mappedNormal.xy *= material.pbrFactors.z;
    N = normalize(T * mappedNormal.x + B * mappedNormal.y + N * mappedNormal.z);
    N = dot(N, V) < 0.0 ? -N : N;

    float3 emissive = emissiveTex.Sample(input.uv).rgb *
                      material.emissiveAndStrength.xyz * material.emissiveAndStrength.w;

    float3 F0 = float3(0.04, 0.04, 0.04);
    F0 = lerp(F0, baseColor.rgb, metallic);

    float3 diffuseColor = baseColor.rgb * (1.0 - metallic);
    float3 specularColor = F0;
    float NdotV = clamp(dot(N, V), 0.0, 1.0);

    float3 Lo = float3(0.0, 0.0, 0.0);

    uint2 tileCoords = uint2(input.position.xy) / TILE_SIZE;
    uint tilesX = (uint(pushConstants.screenWidth) + TILE_SIZE - 1) / TILE_SIZE;
    uint tileIndex = tileCoords.y * tilesX + tileCoords.x;
    uint tileCount = tileLightCount.Load(tileIndex);

    LightData ld = lightBuffer.Load(0);
    bool useTiled = ld.lightCount > 8;
    if (!useTiled) tileCount = min(ld.lightCount, 64u);

    float cachedDirShadow = 1.0;
    bool cachedDirShadowComputed = false;
    float3 cachedLdir = float3(0,0,0);
    float cachedNdotLdir = 0.0;
    if (camera.shadowParams.x > 0.5) {
        for (uint si = 0u; si < min(ld.lightCount, 64u); ++si) {
            if (ld.lights[si].positionAndType.w == 0.0) { cachedLdir = normalize(-ld.lights[si].directionAndRange.xyz); break; }
        }
        if (length(cachedLdir) > 0.0) {
            cachedNdotLdir = max(dot(N, cachedLdir), 0.0);
            float4 sc = input.shadowCoord;
            float3 ndc = sc.xyz / sc.w;
            if (ndc.z >= 0.0 && ndc.z <= 1.0) {
                float2 uv = ndc.xy * 0.5 + 0.5;
                if (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) {
                    cachedDirShadow = sampleShadowFast(uv, ndc.z, cachedNdotLdir, camera.shadowParams.y);
                    cachedDirShadowComputed = true;
                }
            }
        }
    }

    for (uint i = 0u; i < tileCount; i++) {
        uint lightIdx = useTiled ? tileLightIndices.Load(tileIndex * MAX_LIGHTS_PER_TILE + i) : i;
        LightGpu light = ld.lights[lightIdx];
        float3 L;
        float attenuation;
        float3 radiance;

        if (light.positionAndType.w == 0.0) {
            L = normalize(-light.directionAndRange.xyz);
            radiance = light.colorAndIntensity.rgb * light.colorAndIntensity.a;
            attenuation = 1.0;
        } else {
            float3 lightVec = light.positionAndType.xyz - input.worldPosition;
            float distance = length(lightVec);
            L = normalize(lightVec);
            float range = light.directionAndRange.w;
            float window = clamp(1.0 - pow(distance / range, 4.0), 0.0, 1.0);
            window = window * window;
            float att = 1.0 / max(distance * distance, 1.0);
            radiance = light.colorAndIntensity.rgb * light.colorAndIntensity.a * att * window * 16.0;
        }

        float NdotL = max(dot(N, L), 0.0);
        float shadow = 1.0;
        if (camera.shadowParams.x > 0.5 && light.positionAndType.w == 0.0 && NdotL > 0.0) {
            if (cachedDirShadowComputed) {
                shadow = cachedDirShadow;
            } else {
                float4 sc = input.shadowCoord;
                float3 ndc = sc.xyz / sc.w;
                if (ndc.z >= 0.0 && ndc.z <= 1.0) {
                    float2 uv = ndc.xy * 0.5 + 0.5;
                    if (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) {
                        shadow = sampleShadowFast(uv, ndc.z, NdotL, camera.shadowParams.y);
                    }
                }
            }
        }

        float3 H = normalize(V + L);

        float NDF = distributionGGX(N, H, roughness);
        float G = geometrySmith(N, V, L, roughness);
        float3 F = fresnelSchlick(max(dot(H, V), 0.0), F0);

        float3 kS = F;
        float3 kD = (float3(1.0, 1.0, 1.0) - kS) * (1.0 - metallic);

        float3 numerator = NDF * G * F;
        float denominator = 4.0 * max(NdotV, 0.001) * max(NdotL, 0.001) + 0.0001;
        float3 specular = numerator / denominator;

        Lo += (kD * diffuseColor / PI + specular) * radiance * NdotL * shadow;
    }

    float3 F_ambient = fresnelSchlickRoughness(NdotV, F0, roughness);
    float3 kD_ambient = float3(1.0, 1.0, 1.0) - F_ambient;

    float3 irradianceRaw = irradianceMap.SampleLevel(N, 0).rgb;
    float3 irradiance = irradianceRaw * float3(0.94, 1.0, 1.08);
    float lI = dot(irradiance, float3(0.2126, 0.7152, 0.0722));
    irradiance = lerp(float3(lI, lI, lI), irradiance, 0.82);
    float3 diffuseIBL = kD_ambient * irradiance * diffuseColor;

    float3 R = reflect(-V, N);
    float3 prefilteredRaw = prefilteredMap.SampleLevel(R, roughness * MAX_REFLECTION_LOD).rgb;
    float3 prefilteredColor = prefilteredRaw * float3(0.94, 1.0, 1.08);
    float lS = dot(prefilteredColor, float3(0.2126, 0.7152, 0.0722));
    prefilteredColor = lerp(float3(lS, lS, lS), prefilteredColor, 0.82);
    float2 brdf = brdfLUT.SampleLevel(float2(NdotV, roughness), 0).rg;
    float3 specularIBL = prefilteredColor * (specularColor * brdf.x + brdf.y);

    float3 ambientScale = ld.ambientAndIntensity.rgb;
    float3 ambient = (diffuseIBL * ao + specularIBL) * ambientScale * 4.2;

    float3 color = Lo + ambient + emissive;
    color *= 0.88;
    color = ACESFilm(color);

    output.color = float4(color, baseColor.a);
    return output;
}
