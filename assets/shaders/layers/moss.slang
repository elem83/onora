shader_type material_layer;

feature use_normal_map = true;
feature breakup = true;
feature parallax = true;

uniform sampler2D moss_basecolor;
uniform sampler2D moss_normal;
uniform sampler2D moss_roughness;
uniform sampler2D moss_ao;
uniform sampler2D moss_height;
uniform vec3 tint : color = vec3(0.82, 1.0, 0.72);
uniform vec3 dirt_tint : color = vec3(0.09, 0.07, 0.04);
uniform float coverage = 0.44;
uniform float tiling = 2.4;
uniform float normal_strength = 3.4;
uniform float roughness_scale = 1.0;
uniform float patch_scale = 1.5;
uniform float height_blend = 0.7;
uniform float horizontal_growth = 1.0;
uniform float bottom_fade_center = -1000.0;
uniform float bottom_fade_range = 0.01;
uniform float texture_lod_bias = 0.0;
uniform float texture_size = 2048.0;
uniform float parallax_height = 0.012;
uniform float parallax_min_steps = 6.0;
uniform float parallax_max_steps = 14.0;
uniform float parallax_contrast = 1.0;
uniform float ground_bias = 0.0;
uniform float ground_height = 1.0;

float mossHash(float3 p) {
    p = frac(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return frac((p.x + p.y) * p.z);
}

float mossNoise(float3 p) {
    float3 i = floor(p);
    float3 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float n000 = mossHash(i + float3(0.0, 0.0, 0.0));
    float n100 = mossHash(i + float3(1.0, 0.0, 0.0));
    float n010 = mossHash(i + float3(0.0, 1.0, 0.0));
    float n110 = mossHash(i + float3(1.0, 1.0, 0.0));
    float n001 = mossHash(i + float3(0.0, 0.0, 1.0));
    float n101 = mossHash(i + float3(1.0, 0.0, 1.0));
    float n011 = mossHash(i + float3(0.0, 1.0, 1.0));
    float n111 = mossHash(i + float3(1.0, 1.0, 1.0));
    float nx00 = lerp(n000, n100, f.x);
    float nx10 = lerp(n010, n110, f.x);
    float nx01 = lerp(n001, n101, f.x);
    float nx11 = lerp(n011, n111, f.x);
    return lerp(lerp(nx00, nx10, f.y), lerp(nx01, nx11, f.y), f.z);
}

float mossFbm(float3 p) {
    float value = 0.0;
    float amplitude = 0.5;
    for (int i = 0; i < 4; ++i) {
        value += amplitude * mossNoise(p);
        p = p * 2.03 + float3(17.1, 3.7, 9.3);
        amplitude *= 0.5;
    }
    return value / 0.9375;
}

float mossTriScalar(uint s, float3 p, float3 bw, float scale, float lod) {
    float x = texture_lod(s, p.zy * scale, lod).r;
    float y = texture_lod(s, p.xz * scale, lod).r;
    float z = texture_lod(s, p.xy * scale, lod).r;
    return x * bw.x + y * bw.y + z * bw.z;
}

float3 mossTriColor(uint s, float3 p, float3 bw, float scale, float lod) {
    float3 x = texture_lod(s, p.zy * scale, lod).rgb;
    float3 y = texture_lod(s, p.xz * scale, lod).rgb;
    float3 z = texture_lod(s, p.xy * scale, lod).rgb;
    return x * bw.x + y * bw.y + z * bw.z;
}

float3 mossTriNormal(uint s, float3 p, float3 gn, float3 bw, float scale, float strength, float lod) {
    float3 tx = texture_lod(s, p.zy * scale, lod).xyz * 2.0 - 1.0;
    float3 ty = texture_lod(s, p.xz * scale, lod).xyz * 2.0 - 1.0;
    float3 tz = texture_lod(s, p.xy * scale, lod).xyz * 2.0 - 1.0;
    tx.xy *= strength;
    ty.xy *= strength;
    tz.xy *= strength;
    tx.z = max(tx.z, 0.001);
    ty.z = max(ty.z, 0.001);
    tz.z = max(tz.z, 0.001);
    float3 nx = float3(tx.z * sign(gn.x), tx.y, tx.x);
    float3 ny = float3(ty.x, ty.z * sign(gn.y), ty.y);
    float3 nz = float3(tz.x, tz.y, tz.z * sign(gn.z));
    return normalize(nx * bw.x + ny * bw.y + nz * bw.z);
}

void layer(inout Layer l, in Fragment f) {
    const float3 wp = f.world_pos;
    const float3 gn = normalize(f.geometric_normal);
    float3 bw = pow(abs(gn), float3(8.0));
    bw /= max(dot(bw, float3(1.0)), 1e-4);

    float threshold = mix(0.62, 0.24, saturate(coverage));
    float field = 0.55;
    float detail = 0.5;
    float clump = 0.5;
    float fine = 0.5;
    if (breakup) {
        float warpX = mossFbm(wp * 0.85 + float3(11.2, 4.1, 7.7));
        float warpY = mossFbm(wp * 0.85 + float3(3.3, 19.4, 1.8));
        float3 warped = wp + float3(warpX - 0.5, warpY - 0.5, (warpX - warpY) * 0.7) * 0.85;
        field = mossFbm(warped * patch_scale + float3(2.1, 5.7, 0.6));
        clump = mossFbm(wp * patch_scale * 3.3 + float3(14.2, 8.1, 3.6));
        detail = mossFbm(wp * patch_scale * 10.5 + float3(9.1, 1.3, 4.4));
        fine = mossNoise(wp * patch_scale * 34.0 + float3(3.7, 6.1, 1.9));
        field += (clump - 0.5) * 0.34 + (detail - 0.5) * 0.16 + (fine - 0.5) * 0.06;
    }
    if (ground_bias > 0.001) {
        const float g = smoothstep(ground_height, 0.0, wp.y);
        field += g * ground_bias;
    }
    float edgeNoise = (detail - 0.5) * 0.16 + (fine - 0.5) * 0.06;
    float mask = smoothstep(threshold, threshold + 0.16, field + edgeNoise);
    float fringe = smoothstep(threshold - 0.14, threshold + 0.05, field) * smoothstep(0.55, 0.82, fine * 0.5 + detail * 0.5);
    mask = saturate(max(mask, fringe * 0.55));
    float flatTop = smoothstep(0.72, 0.96, abs(gn.y));
    float flatCut = mix(1.0, saturate(horizontal_growth), flatTop);
    float bottomCut = smoothstep(bottom_fade_center, bottom_fade_center + max(bottom_fade_range, 0.001), wp.y);
    mask *= flatCut * bottomCut;

    float lod = clamp(log2(max(f.pixel_world_size * tiling * texture_size, 1.0)), 0.0, 8.0) + texture_lod_bias;
    float3 wpSample = wp;
    float height;
    if (parallax) {
        const float3 vdir = normalize(f.view_dir);
        const float3 a = abs(gn);
        const float invTiling = 1.0 / tiling;
        float2 uvProj;
        float3 viewTS;
        if (a.z >= a.x && a.z >= a.y) {
            uvProj = wp.xy * tiling;
            viewTS = float3(vdir.x, vdir.y, dot(vdir, gn));
        } else if (a.x >= a.y) {
            uvProj = wp.zy * tiling;
            viewTS = float3(vdir.z, vdir.y, dot(vdir, gn));
        } else {
            uvProj = wp.xz * tiling;
            viewTS = float3(vdir.x, vdir.z, dot(vdir, gn));
        }
        float hProj;
        const float2 shifted = bmParallaxOcclusion(moss_height, uvProj, viewTS, parallax_height * tiling,
                                                    parallax_min_steps, parallax_max_steps, lod, parallax_contrast, hProj);
        const float2 duv = (shifted - uvProj) * invTiling;
        if (a.z >= a.x && a.z >= a.y) {
            wpSample.xy += duv;
        } else if (a.x >= a.y) {
            wpSample.zy += duv;
        } else {
            wpSample.xz += duv;
        }
        height = hProj;
    } else {
        height = mossTriScalar(moss_height, wp, bw, tiling, lod);
    }
    float ao = mossTriScalar(moss_ao, wpSample, bw, tiling, lod);
    float h = saturate((height - 0.5) * 3.0 + 0.5);
    float aoDetail = saturate((ao - 0.78) * 3.1);

    float3 rawColor = mossTriColor(moss_basecolor, wpSample, bw, tiling, lod);
    float lum = saturate(dot(rawColor, float3(0.2126, 0.7152, 0.0722)) * 6.0);
    float3 deepColor = float3(0.009, 0.018, 0.006);
    float3 midColor = float3(0.042, 0.072, 0.022);
    float3 tipColor = float3(0.100, 0.125, 0.048);
    float3 dryColor = float3(0.150, 0.135, 0.065);
    float3 baseColor = mix(deepColor, midColor, smoothstep(0.05, 0.55, lum));
    baseColor = mix(baseColor, tipColor, smoothstep(0.55, 1.0, lum) * (0.30 + 0.55 * h));
    baseColor = mix(baseColor, dryColor, smoothstep(0.60, 0.86, clump) * (1.0 - smoothstep(0.35, 0.70, h)) * 0.42);
    baseColor *= tint;
    baseColor *= mix(0.55, 1.15, h) * mix(0.84, 1.08, detail) * mix(0.94, 1.04, fine);
    baseColor = mix(baseColor, dirt_tint, (1.0 - smoothstep(0.08, 0.35, h)) * 0.35 * height_blend);

    float roughness = saturate(mossTriScalar(moss_roughness, wpSample, bw, tiling, lod) * roughness_scale);
    roughness = saturate(mix(0.97, 0.74, saturate(h * 0.55 + lum * 0.25 + detail * 0.20)) * roughness_scale);

    float3 worldNormal = l.normal;
    if (use_normal_map) {
        worldNormal = mossTriNormal(moss_normal, wpSample, gn, bw, tiling, normal_strength, lod);
        const float gs = 52.0;
        const float eps = 0.035;
        float n0 = mossNoise(wp * gs);
        float3 grad = float3(mossNoise(wp * gs + float3(eps, 0.0, 0.0)) - n0,
                             mossNoise(wp * gs + float3(0.0, eps, 0.0)) - n0,
                             mossNoise(wp * gs + float3(0.0, 0.0, eps)) - n0) / eps;
        grad -= gn * dot(grad, gn);
        worldNormal = normalize(worldNormal + grad * 0.42 * normal_strength);
    }

    float halo = smoothstep(threshold - 0.20, threshold - 0.02, field) * (1.0 - mask) * flatCut * bottomCut;
    l.albedo = l.albedo * mix(1.0, 0.72, halo * 0.65);
    float cover = smoothstep(0.08, 0.30, mask);
    float mossAo = saturate(mix(0.62, 1.0, h) * mix(0.82, 1.0, aoDetail));
    l.albedo = mix(l.albedo, baseColor * mix(0.80, 1.0, aoDetail), cover);
    l.roughness = mix(l.roughness, roughness, cover);
    l.metalness = mix(l.metalness, 0.0, cover);
    l.normal = normalize(mix(l.normal, worldNormal, cover));
    l.ambient_occlusion = mix(l.ambient_occlusion, mossAo, cover);
}
