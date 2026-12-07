#include "Object3d.hlsli"
#include "../common/CameraVisibility.hlsli"
#include "../common/AtmosphericHaze.hlsli"

static const int kMaxPointLights = 100;
static const int kMaxSpotLights = 100;

struct PixelShaderOutput
{
    float32_t4 color : SV_TARGET0;
};

struct Material
{
    float32_t4 color;
    int32_t enableLighting;
    float vegetationBrightness;
    float32_t2 padding1;
    float32_t4x4 uvTransform;
    int32_t selectedLighting;
    float32_t shininess;
    int32_t materialType;
    float32_t roughness;
    float32_t metallic;
    
    int32_t enableNormalMap;
    int32_t enableEnvMap;
    float envIntensity;
    float emissive;
    float time;
    float portalClipEnabled;
    float portalClipProgress;
    float32_t3 portalClipCenter;
    float portalClipEdgeWidth;
    float32_t3 portalClipNormal;
    float portalClipDissolve;
    float32_t4 portalClipColor;
};

struct Camera
{
    float32_t3 worldPosition;
    float visibilityPadding;
    float4 visibilityCenterRadius;
    float4 visibilityParameters;
};

struct PointLight
{
    float32_t4 color;
    float32_t3 position;
    float intensity;
    float radius;
    float decay;
    float32_t2 padding;
};

struct PointLightConstData
{
    PointLight lights[kMaxPointLights];
    int activeCount;
    float32_t3 padding;
};

struct SpotLight
{
    float32_t4 color;
    float32_t3 position;
    float intensity;
    float32_t3 direction;
    float distance;
    float decay;
    float cosAngle;
    float cosFalloffStart;
    float32_t padding;
};

struct SpotLightConstData
{
    SpotLight lights[kMaxSpotLights];
    int activeCount;
    float32_t3 padding;
};

ConstantBuffer<Material> gMaterial : register(b0);

// Specialized shader files supply a fixed material ID; the general shader reads the constant buffer.
#ifndef OBJECT3D_MATERIAL_TYPE
#define OBJECT3D_MATERIAL_TYPE gMaterial.materialType
#endif
ConstantBuffer<DirectionalLight> gDirectionalLight : register(b1);
ConstantBuffer<Camera> gCamera : register(b2);
ConstantBuffer<PointLightConstData> gPointLights : register(b3);
ConstantBuffer<SpotLightConstData> gSpotLights : register(b4);

cbuffer MeshMaterialConstants : register(b5)
{
    float4 gMeshBaseColorMultiplier;
    float gMeshRoughnessMultiplier;
    float gMeshMetallicOffset;
};

#define MATERIAL_COLOR (gMaterial.color * gMeshBaseColorMultiplier)
#define MATERIAL_ROUGHNESS saturate(gMaterial.roughness * gMeshRoughnessMultiplier)
#define MATERIAL_METALLIC saturate(gMaterial.metallic + gMeshMetallicOffset)

Texture2D<float32_t4> gTexture : register(t0);
TextureCube<float32_t4> gEnvTexture : register(t2);
SamplerState gSampler : register(s0);
Texture2D<float32_t4> gNormalMap : register(t3);
Texture2D<float32_t4> gOrmMap : register(t4);
Texture2D<float32_t> gShadowMap : register(t5);
SamplerState gShadowSampler : register(s1);

static const float PI = 3.14159265359;

float DistributionGGX(float3 N, float3 H, float roughness)
{
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0f);
    float NdotH2 = NdotH * NdotH;
    float num = a2;
    float denom = (NdotH2 * (a2 - 1.0f) + 1.0f);
    denom = PI * denom * denom;
    return num / max(denom, 0.0000001f);
}

float GeometrySchlickGGX(float NdotV, float roughness)
{
    float r = (roughness + 1.0f);
    float k = (r * r) / 8.0f;
    float num = NdotV;
    float denom = NdotV * (1.0f - k) + k;
    return num / max(denom, 0.0000001f);
}

float GeometrySmith(float3 N, float3 V, float3 L, float roughness)
{
    float NdotV = max(dot(N, V), 0.0f);
    float NdotL = max(dot(N, L), 0.0f);
    float ggx2 = GeometrySchlickGGX(NdotV, roughness);
    float ggx1 = GeometrySchlickGGX(NdotL, roughness);
    return ggx1 * ggx2;
}

float3 FresnelSchlick(float cosTheta, float3 F0)
{
    return F0 + (1.0f - F0) * pow(clamp(1.0f - cosTheta, 0.0f, 1.0f), 5.0f);
}

float3 BuildPrismSpectrum(float phase)
{
    float3 shiftedPhase = frac(phase.xxx + float3(0.00f, 0.67f, 0.33f));
    float3 spectrum = 0.56f + 0.44f * cos(6.2831853f * (shiftedPhase - 0.08f));
    return saturate(spectrum);
}

float3 CalcPBRLight(float3 L, float3 V, float3 N, float3 radiance, float3 albedo, float roughness, float metallic, float3 F0)
{
    float3 H = normalize(V + L);
    float NDF = DistributionGGX(N, H, roughness);
    float G = GeometrySmith(N, V, L, roughness);
    float3 F = FresnelSchlick(max(dot(H, V), 0.0f), F0);
    float3 numerator = NDF * G * F;
    float denominator = 4.0f * max(dot(N, V), 0.0f) * max(dot(N, L), 0.0f) + 0.0001f;
    float3 specular = numerator / denominator;

    float3 kS = F;
    float3 kD = float3(1.0f, 1.0f, 1.0f) - kS;
    kD *= 1.0f - metallic;

    float NdotL = max(dot(N, L), 0.0f);
    return (kD * albedo / PI + specular) * radiance * NdotL;
}

float Hash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float ValueNoise2D(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);

    float a = Hash21(i);
    float b = Hash21(i + float2(1.0f, 0.0f));
    float c = Hash21(i + float2(0.0f, 1.0f));
    float d = Hash21(i + float2(1.0f, 1.0f));

    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float3 BuildSlimeSoftTexture(float2 uv, float3 textureBase)
{
    // Keep the filter inside the current texel footprint so atlas islands never bleed into the body.
    float2 footprint = max(abs(ddx(uv)), abs(ddy(uv))) * 0.55f;
    footprint = clamp(footprint, float2(0.0005f, 0.0005f), float2(0.0035f, 0.0035f));

    float3 blurredColor = textureBase * 4.0f;
    blurredColor += gTexture.Sample(gSampler, saturate(uv + float2(footprint.x, 0.0f))).rgb;
    blurredColor += gTexture.Sample(gSampler, saturate(uv - float2(footprint.x, 0.0f))).rgb;
    blurredColor += gTexture.Sample(gSampler, saturate(uv + float2(0.0f, footprint.y))).rgb;
    blurredColor += gTexture.Sample(gSampler, saturate(uv - float2(0.0f, footprint.y))).rgb;
    blurredColor /= 8.0f;

    float maxChannel = max(max(textureBase.r, textureBase.g), textureBase.b);
    float minChannel = min(min(textureBase.r, textureBase.g), textureBase.b);
    float luminance = dot(textureBase, float3(0.299f, 0.587f, 0.114f));

    float preserveDark = 1.0f - smoothstep(0.035f, 0.17f, luminance);
    float preserveBright = smoothstep(0.88f, 0.98f, luminance) * smoothstep(0.72f, 0.92f, minChannel);
    float preserveDetail = saturate(max(preserveDark, preserveBright));

    float bodyMask = 1.0f - preserveDetail;
    return lerp(textureBase, blurredColor, bodyMask * 0.22f);
}

float3 BuildStylizedTerrainColor(float3 textureBase, float3 terrainTint, float3 N, float3 V, float3 worldPosition, float shadowFactor)
{
    float textureBlend = lerp(0.02f, 0.34f, MATERIAL_ROUGHNESS);
    float paintStrength = MATERIAL_METALLIC;
    float reliefStrength = saturate(gMaterial.envIntensity * 0.5f);

    float slope = saturate(N.y);
    float macroNoise = ValueNoise2D(worldPosition.xz * 0.022f);
    float detailNoise = ValueNoise2D(worldPosition.xz * 0.105f + macroNoise * 3.7f);
    float tinyNoise = ValueNoise2D(worldPosition.xz * 0.36f + detailNoise * 2.0f);
    float patchSource = saturate(macroNoise * 0.64f + detailNoise * 0.36f);
    float patchNoise = floor(patchSource * 5.0f) * 0.25f;

    float steepMask = 1.0f - smoothstep(0.28f, 0.70f, slope);
    float flatMask = smoothstep(0.52f, 0.92f, slope);
    float dryMask = smoothstep(0.68f, 0.96f, macroNoise) * flatMask;
    float shadePatch = (1.0f - patchNoise) * lerp(0.20f, 0.66f, paintStrength);
    float dappleMask = smoothstep(0.68f, 0.88f, detailNoise) * flatMask;

    float3 grassShadow = float3(0.10f, 0.25f, 0.04f);
    float3 grassBase = float3(0.30f, 0.57f, 0.13f);
    float3 grassLight = float3(0.55f, 0.74f, 0.22f);
    float3 earthBase = float3(0.43f, 0.27f, 0.11f);
    float3 rockBase = float3(0.31f, 0.33f, 0.27f);

    float3 palette = lerp(earthBase, grassBase, flatMask);
    palette = lerp(palette, rockBase, steepMask * lerp(0.58f, 0.82f, reliefStrength));
    palette = lerp(palette, grassLight, dryMask * lerp(0.18f, 0.34f, reliefStrength));
    palette = lerp(palette, grassShadow, shadePatch * lerp(0.25f, 0.42f, reliefStrength));
    palette = lerp(palette, grassLight, dappleMask * 0.08f * reliefStrength);

    // Dark warm tints select volcanic rock, while brighter warm tints keep the
    // sand palette. The two palettes share the same editor-facing material.
    float warmDelta = terrainTint.r - terrainTint.g;
    float tintMaximum = max(max(terrainTint.r, terrainTint.g), terrainTint.b);
    float volcanicMask = smoothstep(0.018f, 0.085f, warmDelta)
        * (1.0f - smoothstep(0.30f, 0.52f, tintMaximum));
    float sandMask = smoothstep(0.04f, 0.18f, warmDelta) * (1.0f - volcanicMask);
    float3 terrainRimColor = grassLight;
    [branch]
    if (volcanicMask > 0.001f)
    {
        float rockMacro = ValueNoise2D(worldPosition.xz * 0.038f + float2(3.7f, 8.9f));
        float rockDetail = ValueNoise2D(worldPosition.xz * 0.16f + rockMacro * 3.1f);
        float broadBand = floor(saturate(rockMacro * 0.72f + rockDetail * 0.28f) * 4.0f) / 3.0f;
        float heightBand = 0.5f + 0.5f * sin(worldPosition.y * 0.31f + rockMacro * 2.8f);

        float3 volcanicTint = max(terrainTint, float3(0.075f, 0.030f, 0.025f));
        float3 volcanicBase = lerp(float3(0.17f, 0.060f, 0.040f), volcanicTint * 1.18f, 0.42f);
        float3 volcanicShadow = volcanicBase * float3(0.43f, 0.48f, 0.54f);
        float3 volcanicLight = saturate(volcanicBase * 1.46f + float3(0.055f, 0.018f, 0.008f));
        float3 volcanicPalette = lerp(volcanicShadow, volcanicBase, 0.35f + broadBand * 0.48f);
        volcanicPalette = lerp(volcanicPalette, volcanicLight, heightBand * steepMask * 0.12f);
        volcanicPalette = lerp(volcanicPalette, volcanicLight, flatMask * smoothstep(0.58f, 0.92f, rockMacro) * 0.10f);

        float emberVein = smoothstep(0.955f, 0.995f, rockDetail)
            * smoothstep(0.45f, 0.88f, rockMacro)
            * lerp(0.40f, 1.0f, flatMask);
        volcanicPalette = lerp(volcanicPalette, float3(0.72f, 0.12f, 0.018f), emberVein * 0.12f);

        palette = lerp(palette, volcanicPalette, volcanicMask);
        terrainRimColor = lerp(grassLight, volcanicLight, volcanicMask);
    }
    else if (sandMask > 0.001f)
    {
        float sandMacro = ValueNoise2D(worldPosition.xz * 0.045f + float2(7.3f, 2.1f));
        float sandDetail = ValueNoise2D(worldPosition.xz * 0.34f + sandMacro * 4.0f);
        float sandGrain = ValueNoise2D(worldPosition.xz * 1.45f + sandDetail * 5.2f);
        float windRipple = 0.5f + 0.5f * sin(
            worldPosition.x * 0.58f +
            worldPosition.z * 0.19f +
            sandMacro * 3.2f);
        windRipple = smoothstep(0.28f, 0.82f, windRipple);

        float3 sandTint = saturate(max(terrainTint, float3(0.18f, 0.11f, 0.045f)));
        float3 sandBase = lerp(float3(0.56f, 0.36f, 0.16f), sandTint, 0.72f);
        float3 sandShadow = sandBase * float3(0.70f, 0.64f, 0.54f);
        float3 sandLight = saturate(sandBase * 1.17f + float3(0.075f, 0.058f, 0.026f));
        float sandValue = saturate(0.28f + sandMacro * 0.54f + sandDetail * 0.18f);
        float3 sandPalette = lerp(sandShadow, sandBase, sandValue);
        sandPalette = lerp(sandPalette, sandLight, windRipple * 0.13f * flatMask);
        sandPalette += (sandGrain - 0.5f) * 0.055f * flatMask;
        sandPalette = lerp(sandPalette, sandShadow, steepMask * 0.45f);

        palette = lerp(palette, sandPalette, sandMask);
        terrainRimColor = lerp(grassLight, sandLight, sandMask);
    }

    float3 accentColor = saturate(max(terrainTint, float3(0.02f, 0.02f, 0.02f)));
    float accentDelta = max(max(abs(accentColor.r - 1.0f), abs(accentColor.g - 1.0f)), abs(accentColor.b - 1.0f));
    float accentWeight = smoothstep(0.08f, 0.42f, accentDelta) * paintStrength;
    accentWeight *= 1.0f - volcanicMask * 0.78f;
    float accentPatch = saturate(dryMask * 0.45f + shadePatch * 0.42f + smoothstep(0.58f, 1.0f, tinyNoise) * 0.34f);
    palette = lerp(palette, lerp(palette, accentColor, 0.48f), accentWeight * accentPatch);

    float textureLuma = dot(textureBase, float3(0.299f, 0.587f, 0.114f));
    float textureValue = lerp(0.88f, 1.10f, smoothstep(0.12f, 0.92f, textureLuma));
    float3 textureHue = lerp(float3(textureLuma, textureLuma, textureLuma), textureBase, 0.28f);
    float3 textureDetail = palette * textureValue;
    textureDetail = lerp(textureDetail, saturate(textureHue * palette * 1.18f), textureBlend * 0.45f);

    float3 baseColor = lerp(palette, textureDetail, textureBlend);
    baseColor *= lerp(
        lerp(0.91f, 1.07f, patchNoise),
        lerp(0.80f, 1.13f, patchNoise),
        reliefStrength);
    baseColor += (tinyNoise - 0.5f) * 0.052f * paintStrength * reliefStrength;

    float baseLuma = dot(baseColor, float3(0.299f, 0.587f, 0.114f));
    baseColor = lerp(float3(baseLuma, baseLuma, baseLuma), baseColor, lerp(1.30f, 1.55f, reliefStrength));
    float sideShade = lerp(lerp(0.72f, 1.0f, slope), lerp(0.55f, 1.0f, slope), reliefStrength);
    baseColor *= sideShade;
    baseColor = saturate(baseColor);

    float3 L = normalize(-gDirectionalLight.direction);
    float NdotL = saturate(dot(N, L));
    float lightBand = (NdotL < 0.30f) ? 0.68f : ((NdotL < 0.68f) ? 0.92f : 1.10f);
    lightBand *= lerp(lerp(0.80f, 0.70f, reliefStrength), 1.0f, shadowFactor);

    float ambientLevel = max(max(gDirectionalLight.ambientColor.r, gDirectionalLight.ambientColor.g), gDirectionalLight.ambientColor.b);
    float ambientStrength = 0.40f + saturate(ambientLevel) * 0.22f;
    float directStrength = saturate(gDirectionalLight.intenssity * 0.72f);
    float3 lightTint = lerp(float3(1.0f, 1.0f, 1.0f), saturate(gDirectionalLight.color.rgb), 0.16f);
    float combinedLight = ambientStrength + lightBand * directStrength * 0.46f;
    float3 color = baseColor * combinedLight * lightTint;
    float3 localLight = float3(0.0f, 0.0f, 0.0f);

    for (int i = 0; i < gPointLights.activeCount; ++i)
    {
        PointLight pLight = gPointLights.lights[i];
        float3 Lp = pLight.position - worldPosition;
        float distance = length(Lp);
        if (distance >= pLight.radius)
        {
            continue;
        }
        Lp /= max(distance, 0.0001f);
        float attenuation = pow(saturate(-distance / pLight.radius + 1.0f), pLight.decay);
        float pointBand = (dot(N, Lp) > 0.18f) ? 1.0f : 0.38f;
        localLight += baseColor * pLight.color.rgb * min(pLight.intensity, 2.0f) * attenuation * pointBand * 0.11f;
    }

    for (int j = 0; j < gSpotLights.activeCount; ++j)
    {
        SpotLight sLight = gSpotLights.lights[j];
        float3 Ls = sLight.position - worldPosition;
        float distance = length(Ls);
        if (distance >= sLight.distance)
        {
            continue;
        }
        Ls /= max(distance, 0.0001f);
        float distanceFactor = pow(saturate(-distance / sLight.distance + 1.0f), sLight.decay);
        float angleCos = dot(-Ls, normalize(sLight.direction));
        float falloffFactor = saturate((angleCos - sLight.cosAngle) / (sLight.cosFalloffStart - sLight.cosAngle));
        float spotBand = (dot(N, Ls) > 0.18f) ? 1.0f : 0.38f;
        localLight += baseColor * sLight.color.rgb * min(sLight.intensity, 2.0f) * distanceFactor * falloffFactor * spotBand * 0.11f;
    }

    float rim = pow(1.0f - saturate(dot(N, V)), 3.0f) * slope * 0.026f;
    float3 rimColor = terrainRimColor * rim;

    return saturate(color + localLight + rimColor);
}

float SmoothBox(float2 p, float2 halfSize, float softness)
{
    float2 d = abs(p) - halfSize;
    float outside = max(d.x, d.y);
    return 1.0f - smoothstep(0.0f, softness, outside);
}

float BuildDashArrow(float2 uv, float time, float speed, float density)
{
    float cellY = frac(uv.y * density - time * speed);
    float2 p = float2(uv.x - 0.5f, cellY - 0.5f);

    float shaft = SmoothBox(p - float2(0.0f, -0.14f), float2(0.085f, 0.23f), 0.030f);

    float headY = p.y - 0.015f;
    float halfWidth = max(0.0f, (0.39f - headY) * 0.86f);
    float headSide = 1.0f - smoothstep(0.0f, 0.030f, abs(p.x) - halfWidth);
    float headVertical = smoothstep(0.015f, 0.075f, headY) * (1.0f - smoothstep(0.32f, 0.395f, headY));
    float head = headSide * headVertical;

    return saturate(max(shaft, head));
}

float3 BuildDashPanelColor(float2 uv, float3 textureBase, float3 normal, float shadowFactor)
{
    float2 panelUv = frac(uv);
    float speed = lerp(1.85f, 3.15f, saturate(1.0f - MATERIAL_ROUGHNESS));
    float density = 1.72f;

    float topMask = smoothstep(0.22f, 0.68f, abs(normal.y));
    float lane = 1.0f - smoothstep(0.455f, 0.495f, abs(panelUv.x - 0.5f));
    float edgeDistance = min(min(panelUv.x, 1.0f - panelUv.x), min(panelUv.y, 1.0f - panelUv.y));
    float border = 1.0f - smoothstep(0.020f, 0.065f, edgeDistance);

    // Three synchronized arrow lanes remain readable across the full track width.
    float laneUvX = frac(panelUv.x * 3.0f);
    float arrow = BuildDashArrow(float2(laneUvX, panelUv.y), gMaterial.time, speed, density);
    float laneSeparator = 1.0f - smoothstep(0.015f, 0.045f, abs(frac(panelUv.x * 3.0f) - 0.5f));
    float trailA = pow(saturate(0.5f + 0.5f * sin((panelUv.y - gMaterial.time * speed) * 39.0f + panelUv.x * 8.0f)), 9.0f) * lane;
    float trailB = pow(saturate(0.5f + 0.5f * sin((panelUv.y - gMaterial.time * (speed * 1.32f)) * 23.0f - panelUv.x * 13.0f)), 12.0f) * lane;
    float sideRail = smoothstep(0.405f, 0.438f, abs(panelUv.x - 0.5f)) * (1.0f - smoothstep(0.465f, 0.492f, abs(panelUv.x - 0.5f)));
    float idlePulse = 0.88f + 0.12f * sin(gMaterial.time * 6.4f);

    // Emissive is also the short activation signal driven by GimmickDashPanel.
    float activation = saturate((gMaterial.emissive - 1.20f) * 0.34f);
    float activationPhase = frac(panelUv.y * 1.18f - gMaterial.time * 4.8f);
    float activationWave = 1.0f - smoothstep(0.02f, 0.19f, abs(activationPhase - 0.50f));

    float3 base = lerp(float3(0.017f, 0.010f, 0.014f), float3(0.155f, 0.031f, 0.006f), lane);
    base *= lerp(0.86f, 1.08f, dot(saturate(textureBase), float3(0.299f, 0.587f, 0.114f)));

    float3 panelTint = MATERIAL_COLOR.rgb;
#ifdef DASH_PANEL_STOP_PALETTE
    // Author the cool variant in the same palette space as the warm panel.
    panelTint = panelTint.bgr;
#endif
    float3 amber = lerp(float3(1.22f, 0.245f, 0.012f), panelTint * 1.36f, 0.22f);
    float3 gold = float3(1.85f, 0.78f, 0.055f);
    float3 hotCore = float3(2.55f, 2.06f, 0.72f);
    float glow = arrow * 2.90f + trailA * 0.62f + trailB * 0.36f + sideRail * 1.08f + border * 0.72f;
    float3 topColor = base + amber * glow * idlePulse;
    topColor += gold * (laneSeparator * 0.12f + arrow * trailA * 0.72f);
    topColor += hotCore * activationWave * activation * (0.48f + arrow * 1.25f);
    topColor *= lerp(0.78f, 1.0f, shadowFactor);

    float3 sideColor = float3(0.050f, 0.014f, 0.010f) * lerp(0.80f, 1.20f, textureBase);
    sideColor += amber * border * 0.20f;
    float emissiveGain = 1.0f + saturate(gMaterial.emissive - 1.0f) * 0.32f;
    float3 rgb = lerp(sideColor, topColor, topMask) * emissiveGain;
#ifdef DASH_PANEL_STOP_PALETTE
    return rgb.bgr;
#else
    return rgb;
#endif
}

#include "Object3d.MaterialVariants.hlsli"

PixelShaderOutput main(VertexShaderOutput input)
{
    ApplyCameraVisibilityDither(CameraVisibilityMask(input.worldPosition, normalize(input.normal),
        gCamera.worldPosition, gCamera.visibilityCenterRadius, gCamera.visibilityParameters), input.position.xy);

    PixelShaderOutput output;
    float4 transformedUV = mul(float32_t4(input.texcoord, 0.0f, 1.0f), gMaterial.uvTransform);
    float32_t4 textureColor = gTexture.Sample(gSampler, transformedUV.xy);

    if (OBJECT3D_MATERIAL_TYPE == 25)
    {
        textureColor.rgb = BuildSlimeSoftTexture(transformedUV.xy, textureColor.rgb);
    }

    if (gMaterial.portalClipEnabled > 0.5f && OBJECT3D_MATERIAL_TYPE != 4)
    {
        float clipProgress = saturate(gMaterial.portalClipProgress);
        float normalLength = max(length(gMaterial.portalClipNormal), 0.0001f);
        float3 clipNormal = gMaterial.portalClipNormal / normalLength;
        float signedDistance = dot(input.worldPosition - gMaterial.portalClipCenter, clipNormal);
        float clipLine = lerp(0.52f, -0.58f, clipProgress);
        float noise = (ValueNoise2D(input.worldPosition.xz * 8.0f + gMaterial.time * float2(1.65f, -1.10f)) - 0.5f) * max(gMaterial.portalClipDissolve, 0.0f);
        float edgeWidth = max(gMaterial.portalClipEdgeWidth, 0.02f);
        float clipDistance = signedDistance - (clipLine + noise);

        if (clipDistance > edgeWidth)
        {
            discard;
        }

        float portalEdge = 1.0f - smoothstep(0.0f, edgeWidth, abs(clipDistance));
        textureColor.rgb = lerp(textureColor.rgb, gMaterial.portalClipColor.rgb, portalEdge * saturate(gMaterial.portalClipColor.a));
        textureColor.a *= 1.0f - portalEdge * 0.22f;
    }
    
    if ((OBJECT3D_MATERIAL_TYPE == 0 || OBJECT3D_MATERIAL_TYPE == 25 || OBJECT3D_MATERIAL_TYPE == 27) && textureColor.a <= 0.5)
    {
        discard;
    }
    
    float shadowFactor = 1.0f;

    // W除算 (同次座標系からデカルト座標系へ)
    float3 shadowPos = input.shadowPosition.xyz / input.shadowPosition.w;
    
    // クリップ空間(-1 ～ 1) を UV空間(0 ～ 1) に変換
    float2 shadowUV = float2(
        (shadowPos.x + 1.0f) / 2.0f,
        (1.0f - shadowPos.y) / 2.0f // Yは上下反転
    );

    // 画面外を真っ黒にしないための範囲チェック
    if (shadowPos.z > 0.0f && shadowPos.z < 1.0f &&
        shadowUV.x > 0.0f && shadowUV.x < 1.0f &&
        shadowUV.y > 0.0f && shadowUV.y < 1.0f)
    {
        float bias = 0.005f;
        // The legacy bias spans about two metres over the 399m shadow depth range.
        // Garden receivers need a centimetre-scale bias to retain contact shadows.
        if (OBJECT3D_MATERIAL_TYPE >= 29 && OBJECT3D_MATERIAL_TYPE <= 34) {
            float grazing = 1.0f - saturate(dot(normalize(input.normal), normalize(-gDirectionalLight.direction)));
            bias = 0.00012f + grazing * 0.00018f;
        }
        shadowFactor = 0.0f;

        uint shadowMapWidth;
        uint shadowMapHeight;
        gShadowMap.GetDimensions(shadowMapWidth, shadowMapHeight);
        float2 texelSize = 1.0f / float2(shadowMapWidth, shadowMapHeight);
        float spread = 1.5f;

        for (int y = -1; y <= 1; ++y)
        {
            for (int x = -1; x <= 1; ++x)
            {
                // spread を掛けて、サンプリングする範囲を広げる
                float2 offset = float2(x, y) * texelSize * spread;
                float depthFromLight = gShadowMap.Sample(gShadowSampler, shadowUV + offset);
                
                if (shadowPos.z - bias <= depthFromLight)
                {
                    shadowFactor += 1.0f;
                }
            }
        }
        shadowFactor /= 9.0f;
    }
    
    float NdotL;
    float cos;
    
    switch (gMaterial.selectedLighting)
    {
        case 0: // None
            output.color = MATERIAL_COLOR * textureColor;
            break;

        case 1: // Lambert (Directional Only)
            cos = saturate(dot(normalize(input.normal), -gDirectionalLight.direction));
            output.color.rgb = MATERIAL_COLOR.rgb * textureColor.rgb * gDirectionalLight.color.rgb * cos * gDirectionalLight.intenssity;
            output.color.a = MATERIAL_COLOR.a * textureColor.a;
            break;

        case 2: // PBR (Cook-Torrance BRDF)
        {   
                float3 N = normalize(input.normal);
                float3 V = normalize(gCamera.worldPosition - input.worldPosition);

            // ===========================================================
            // ガラスシェーダー
            // ===========================================================
                if (OBJECT3D_MATERIAL_TYPE == 1)
                {
                    float NdotV = saturate(dot(N, V));
                    float iorRatio = 1.0f / 1.52f;
                    float3 IOR_RGB = float3(iorRatio * 0.99f, iorRatio, iorRatio * 1.01f);

                    float3 RefractR = refract(-V, N, IOR_RGB.r);
                    float3 RefractG = refract(-V, N, IOR_RGB.g);
                    float3 RefractB = refract(-V, N, IOR_RGB.b);

                    float3 envR = gEnvTexture.SampleLevel(gSampler, RefractR, 0.0f).rgb;
                    float3 envG = gEnvTexture.SampleLevel(gSampler, RefractG, 0.0f).rgb;
                    float3 envB = gEnvTexture.SampleLevel(gSampler, RefractB, 0.0f).rgb;
                
                    float3 refractionColor = float3(envR.r, envG.g, envB.b) * gMaterial.envIntensity;
                
                    float F0_glass = 0.04f;
                    float fresnel = F0_glass + (1.0f - F0_glass) * pow(1.0f - NdotV, 5.0f);
                    float darkRim = smoothstep(0.6f, 1.0f, 1.0f - pow(NdotV, 0.5f));

                    float3 ReflectVec = reflect(-V, N);
                    float3 reflectionColor = gEnvTexture.SampleLevel(gSampler, ReflectVec, 0.0f).rgb * gMaterial.envIntensity;

                    float3 L_Dir = normalize(-gDirectionalLight.direction);
                    float3 H_glass = normalize(L_Dir + V);
                    float NdotH_glass = saturate(dot(N, H_glass));

                    float specPowerPrimary = 8192.0f;
                    float3 specPrimary = float3(1.0f, 1.0f, 1.0f) * pow(NdotH_glass, specPowerPrimary) * 5.0f;

                    float3 N_Back = normalize(N + V * 0.2f);
                    float NdotH_Back = saturate(dot(N_Back, H_glass));
                    float specPowerSecondary = 512.0f;
                    float3 specSecondary = float3(1.0f, 1.0f, 1.0f) * pow(NdotH_Back, specPowerSecondary) * 1.0f;
                    float3 totalSpecular = specPrimary + specSecondary;

                    float internalFocus = saturate(dot(N, -L_Dir));
                    float caustic = smoothstep(0.9f, 1.0f, internalFocus);
                    float3 fakeCaustics = float3(1.0f, 0.9f, 0.7f) * caustic * 2.0f;

                    float3 bodyColor = lerp(refractionColor * (1.0f - darkRim * 0.8f), reflectionColor, fresnel);
                    output.color.rgb = bodyColor + totalSpecular + fakeCaustics;

                    float alphaBase = 0.02f;
                    output.color.a = saturate(alphaBase + fresnel + caustic * 0.5f + (totalSpecular.r * 0.5f));
                }
            // ===========================================================
            // 氷シェーダー
            // ===========================================================
                else if (OBJECT3D_MATERIAL_TYPE == 2)
                {
                    float NdotV = saturate(dot(N, V));
                    float iorRatio = 1.0f / 1.31f;
                    float3 IOR_RGB = float3(iorRatio * 0.96f, iorRatio, iorRatio * 1.04f);

                    float3 RefractR = refract(-V, N, IOR_RGB.r);
                    float3 RefractG = refract(-V, N, IOR_RGB.g);
                    float3 RefractB = refract(-V, N, IOR_RGB.b);

                    float3 envR = gEnvTexture.SampleLevel(gSampler, RefractR, 0.0f).rgb;
                    float3 envG = gEnvTexture.SampleLevel(gSampler, RefractG, 0.0f).rgb;
                    float3 envB = gEnvTexture.SampleLevel(gSampler, RefractB, 0.0f).rgb;
                
                    float3 refractionColor = float3(envR.r, envG.g, envB.b) * gMaterial.envIntensity;
                
                    float3 iceBaseColor = MATERIAL_COLOR.rgb * textureColor.rgb;
                    refractionColor = lerp(refractionColor, iceBaseColor, 0.4f);

                    float F0_ice = 0.02f;
                    float fresnel = F0_ice + (1.0f - F0_ice) * pow(1.0f - NdotV, 5.0f);
                    float3 ReflectVec = reflect(-V, N);
                
                    float3 reflectionColor = gEnvTexture.SampleLevel(gSampler, ReflectVec, 0.0f).rgb * gMaterial.envIntensity;

                    float3 L_Dir = normalize(-gDirectionalLight.direction);
                    float3 H = normalize(L_Dir + V);
                    float3 specular = float3(1.0f, 1.0f, 1.0f) * pow(saturate(dot(N, H)), 1024.0f) * 2.0f;

                    float3 bodyColor = lerp(refractionColor, reflectionColor, fresnel);
                    output.color.rgb = bodyColor + specular;
                    output.color.a = saturate(0.5f + fresnel + (specular.r * 0.5f));
                }
            // ===========================================================
            // ホログラム・バリア
            // ===========================================================
                else if (OBJECT3D_MATERIAL_TYPE == 3)
                {
                    float NdotV = saturate(dot(N, V));
                    float rimLight = pow(1.0f - NdotV, 3.0f);
                    float3 baseColor = MATERIAL_COLOR.rgb * textureColor.rgb;
                    float3 emission = baseColor * rimLight * 3.0f;
                    float3 frontColor = baseColor * 0.2f;
                
                    output.color.rgb = emission + frontColor;
                    output.color.a = saturate(rimLight * 2.0f + 0.1f) * MATERIAL_COLOR.a * textureColor.a;
                }
            // ===========================================================
            // 消滅 (Dissolve)
            // ===========================================================
                else if (OBJECT3D_MATERIAL_TYPE == 4)
                {
                    float progress = saturate(1.0f - MATERIAL_COLOR.a);
                    float3 baseColor = MATERIAL_COLOR.rgb * textureColor.rgb;
                    float3 L = normalize(-gDirectionalLight.direction);
                    float direct = saturate(dot(N, L));
                    float3 litBase = baseColor * (gDirectionalLight.ambientColor + gDirectionalLight.color.rgb * direct * gDirectionalLight.intenssity);

                    if (gMaterial.portalClipEnabled > 0.5f)
                    {
                        float portalProgress = saturate(max(progress, gMaterial.portalClipProgress));
                        float normalLength = max(length(gMaterial.portalClipNormal), 0.0001f);
                        float3 clipNormal = gMaterial.portalClipNormal / normalLength;
                        float signedDistance = dot(input.worldPosition - gMaterial.portalClipCenter, clipNormal);
                        float3 portalTangentOffset = input.worldPosition - gMaterial.portalClipCenter - clipNormal * signedDistance;
                        float radialDistance = length(portalTangentOffset);

                        float2 flowUvA = input.worldPosition.xz * 3.8f + gMaterial.time * float2(1.35f, -0.92f);
                        float2 flowUvB = input.worldPosition.xy * 5.4f - gMaterial.time * float2(0.74f, 1.18f);
                        float largeNoise = ValueNoise2D(flowUvA);
                        float fineNoise = Hash21(flowUvB * 4.9f + input.texcoord * 17.0f);
                        float strandNoise = saturate(0.5f + 0.5f * sin(radialDistance * 18.0f - signedDistance * 7.0f + gMaterial.time * 15.0f));
                        float dissolveNoise = saturate(largeNoise * 0.48f + fineNoise * 0.22f + strandNoise * 0.30f);

                        float planePull = smoothstep(-0.55f, 0.95f, signedDistance + portalProgress * 1.15f);
                        float radialPull = pow(saturate(1.0f - radialDistance * 0.58f), 1.7f);
                        float dissolveAmount = saturate(portalProgress * 1.08f + planePull * 0.25f + radialPull * portalProgress * 0.18f - 0.08f);

                        if (dissolveAmount >= 0.985f || dissolveNoise < dissolveAmount)
                        {
                            discard;
                        }

                        float edgeWidth = max(gMaterial.portalClipEdgeWidth, 0.045f);
                        float dissolveEdge = 1.0f - smoothstep(0.0f, edgeWidth, abs(dissolveNoise - dissolveAmount));
                        float planeEdge = 1.0f - smoothstep(0.0f, edgeWidth * 1.8f, abs(signedDistance + portalProgress * 0.38f));
                        float suctionLine = pow(strandNoise, 4.0f) * saturate(portalProgress * 1.25f);
                        float warmFlash = smoothstep(0.04f, 0.24f, portalProgress) * (1.0f - smoothstep(0.72f, 1.0f, portalProgress));

                        float3 coreWhite = float3(2.15f, 1.95f, 1.42f);
                        float3 portalGold = max(gMaterial.portalClipColor.rgb, float3(1.0f, 0.68f, 0.25f));
                        float3 edgeColor = lerp(coreWhite, portalGold * 2.15f, saturate(portalProgress * 1.15f));

                        output.color.rgb = litBase * lerp(1.0f, 0.42f, portalProgress);
                        output.color.rgb = lerp(output.color.rgb, coreWhite, warmFlash * 0.34f);
                        output.color.rgb += edgeColor * dissolveEdge * 3.8f;
                        output.color.rgb += portalGold * planeEdge * 1.6f;
                        output.color.rgb += portalGold * suctionLine * 0.85f;
                        output.color.rgb *= max(1.0f, gMaterial.emissive * 0.66f);
                        output.color.a = 1.0f;
                    }
                    else
                    {
                        float2 flowUv = input.worldPosition.xz * 2.35f;
                        flowUv += float2(gMaterial.time * 0.55f, -gMaterial.time * 0.37f);
                        float largeNoise = ValueNoise2D(flowUv);
                        float fineNoise = Hash21(flowUv * 5.7f + input.texcoord * 11.0f);
                        float dissolveNoise = saturate(largeNoise * 0.70f + fineNoise * 0.30f);
                        float threshold = saturate(MATERIAL_COLOR.a);

                        if (dissolveNoise > threshold)
                        {
                            discard;
                        }

                        float edgeWidth = lerp(0.055f, 0.16f, progress);
                        float edge = 1.0f - smoothstep(0.0f, edgeWidth, threshold - dissolveNoise);
                        float flash = smoothstep(0.02f, 0.18f, progress) * (1.0f - smoothstep(0.58f, 0.92f, progress));
                        float ring = pow(saturate(0.5f + 0.5f * sin((input.worldPosition.y * 7.0f) + gMaterial.time * 18.0f)), 5.0f) * (1.0f - progress);
                        float3 hotWhite = float3(1.95f, 1.95f, 1.72f);
                        float3 goldEdge = float3(2.5f, 1.12f, 0.22f);
                        float3 glow = lerp(hotWhite, goldEdge, saturate(progress * 1.25f));

                        output.color.rgb = litBase;
                        output.color.rgb = lerp(output.color.rgb, hotWhite, flash * 0.55f);
                        output.color.rgb += glow * edge * 2.8f;
                        output.color.rgb += goldEdge * ring * edge * 0.85f;
                        output.color.rgb *= max(1.0f, gMaterial.emissive * 0.72f);
                        output.color.a = 1.0f;
                    }
                }
            // ===========================================================
            // マグマ・覚醒 (Emissive)
            // ===========================================================
                else if (OBJECT3D_MATERIAL_TYPE == 5)
                {
                    float3 baseColor = MATERIAL_COLOR.rgb * textureColor.rgb;
                
                    float luminance = dot(baseColor, float3(0.299f, 0.587f, 0.114f));
                    float glowFactor = smoothstep(0.4f, 0.0f, luminance);
                    float3 glowColor = float3(2.5f, 0.8f, 0.0f) * MATERIAL_COLOR.rgb;

                    float NdotL = saturate(dot(normalize(input.normal), -gDirectionalLight.direction));
                    float3 litColor = baseColor * gDirectionalLight.color.rgb * NdotL;
                
                    output.color.rgb = litColor + (glowColor * glowFactor);
                    output.color.a = MATERIAL_COLOR.a * textureColor.a;
                }
            // ===========================================================
            // トゥーン調 (Cel Shaded)
            // ===========================================================
                else if (OBJECT3D_MATERIAL_TYPE == 6)
                {
                    float3 N = normalize(input.normal);
                    float3 L = normalize(-gDirectionalLight.direction);
                    float3 V = normalize(gCamera.worldPosition - input.worldPosition);
                
                    float NdotL = dot(N, L);
                    float celFactor = (NdotL > 0.0f) ? 1.0f : 0.3f;
                
                    float NdotV = saturate(dot(N, V));
                    float outline = (NdotV < 0.25f) ? 0.0f : 1.0f;
                
                    float3 baseColor = MATERIAL_COLOR.rgb * textureColor.rgb;
                    float3 finalColor = baseColor * gDirectionalLight.color.rgb * celFactor;
                
                    output.color.rgb = finalColor * outline;
                    output.color.a = MATERIAL_COLOR.a * textureColor.a;
                }
            // ===========================================================
            // Slime Soft
            // ===========================================================
                else if (OBJECT3D_MATERIAL_TYPE == 25)
                {
                    float3 ormColor = gOrmMap.Sample(gSampler, transformedUV.xy).rgb;
                    float materialRoughness = MATERIAL_ROUGHNESS;
                    float roughness = clamp(materialRoughness * lerp(1.0f, ormColor.g, 0.35f), 0.08f, 0.92f);
                    float metallic = MATERIAL_METALLIC * ormColor.b;
                    float ao = lerp(1.0f, ormColor.r, 0.22f);

                    // Ordinary slime uses roughness around 0.6, so roughness alone must not select the rigid branch.
                    float rigidFromMetal = smoothstep(0.16f, 0.48f, metallic);
                    float rigidFromHardSurface = smoothstep(0.74f, 0.92f, materialRoughness)
                        * smoothstep(0.06f, 0.24f, metallic);
                    float rigidRate = saturate(max(rigidFromMetal, rigidFromHardSurface));

                    float3 N = normalize(input.normal);
                    if (gMaterial.enableNormalMap == 1)
                    {
                        float3 T = normalize(input.tangent);
                        T = normalize(T - dot(T, N) * N);
                        float3 B = cross(N, T);
                        float3x3 TBN = float3x3(T, B, N);
                        float3 sampledNormal = gNormalMap.Sample(gSampler, transformedUV.xy).rgb * 2.0f - 1.0f;
                        float3 mappedNormal = normalize(mul(sampledNormal, TBN));
                        N = normalize(lerp(N, mappedNormal, lerp(0.34f, 0.82f, rigidRate)));
                    }

                    float3 L = normalize(-gDirectionalLight.direction);
                    float3 V = normalize(gCamera.worldPosition - input.worldPosition);
                    float3 H = normalize(L + V);
                    float3 baseColor = MATERIAL_COLOR.rgb * textureColor.rgb;
                    float NdotL = saturate(dot(N, L));
                    float NdotV = saturate(dot(N, V));
                    float NdotH = saturate(dot(N, H));

                    // A stable ambient floor keeps small characters readable without flattening the top light.
                    float ambientBrightness = dot(
                        saturate(gDirectionalLight.ambientColor),
                        float3(0.299f, 0.587f, 0.114f));
                    float bodyLight = 0.62f + ambientBrightness * 0.45f
                        + NdotL * 0.42f * max(gDirectionalLight.intenssity, 0.65f);
                    bodyLight *= lerp(0.86f, 1.0f, shadowFactor);
                    float3 ambientTint = lerp(
                        float3(1.0f, 1.0f, 1.0f),
                        saturate(gDirectionalLight.ambientColor * 2.2f),
                        0.14f);
                    float3 pearlBody = baseColor * ambientTint * bodyLight * lerp(1.0f, ao, 0.28f);

                    float rim = pow(1.0f - NdotV, 2.15f);
                    float pearlPhase = frac((1.0f - NdotV) * 0.82f
                        + dot(N, normalize(float3(0.64f, 0.27f, 0.72f))) * 0.16f
                        + input.worldPosition.y * 0.012f);
                    float3 pearlSpectrum = BuildPrismSpectrum(pearlPhase);
                    pearlBody += lerp(float3(0.40f, 0.78f, 1.0f), pearlSpectrum, 0.25f) * rim * 0.12f;

                    float softSpecPower = lerp(34.0f, 88.0f, saturate(1.0f - roughness));
                    float softSpec = pow(NdotH, softSpecPower);
                    pearlBody += float3(0.84f, 0.95f, 1.0f) * softSpec * 0.28f;

                    if (gMaterial.enableEnvMap == 1)
                    {
                        float3 reflectionDirection = reflect(-V, N);
                        float3 reflection = gEnvTexture.SampleLevel(
                            gSampler,
                            reflectionDirection,
                            lerp(0.4f, 4.2f, roughness)).rgb;
                        pearlBody += reflection * gMaterial.envIntensity * (0.045f + rim * 0.10f);
                    }

                    // Appearance animation drives emissive above one, producing a visible internal pulse.
                    float appearanceGlow = saturate((gMaterial.emissive - 1.0f) * 0.42f);
                    pearlBody += lerp(float3(0.16f, 0.72f, 1.0f), float3(1.0f, 0.34f, 0.82f), pearlPhase)
                        * appearanceGlow * (0.18f + rim * 0.28f);

                    // Crown stones, gold, and gems use their authored mesh roughness/metallic values.
                    float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), baseColor, metallic);
                    float3 radiance = gDirectionalLight.color.rgb * gDirectionalLight.intenssity;
                    float3 rigidColor = CalcPBRLight(L, V, N, radiance, baseColor, roughness, metallic, F0)
                        * shadowFactor;
                    rigidColor += baseColor * gDirectionalLight.ambientColor * ao * lerp(0.42f, 0.12f, metallic);
                    if (gMaterial.enableEnvMap == 1)
                    {
                        float3 reflectionDirection = reflect(-V, N);
                        float3 reflection = gEnvTexture.SampleLevel(
                            gSampler,
                            reflectionDirection,
                            lerp(0.2f, 5.0f, roughness)).rgb;
                        float3 fresnel = FresnelSchlick(NdotV, F0);
                        rigidColor += reflection * fresnel * gMaterial.envIntensity * (1.0f - roughness * 0.72f);
                    }

                    output.color.rgb = saturate(lerp(pearlBody, rigidColor, rigidRate));
                    output.color.a = MATERIAL_COLOR.a * textureColor.a;
                }
            // ===========================================================
            // Prism Crystal
            // ===========================================================
                else if (OBJECT3D_MATERIAL_TYPE == 27)
                {
                    float3 prismNormal = normalize(input.normal);
                    if (gMaterial.enableNormalMap == 1)
                    {
                        float3 tangent = normalize(input.tangent);
                        tangent = normalize(tangent - dot(tangent, prismNormal) * prismNormal);
                        float3 bitangent = cross(prismNormal, tangent);
                        float3x3 tangentBasis = float3x3(tangent, bitangent, prismNormal);
                        float3 sampledNormal = gNormalMap.Sample(gSampler, transformedUV.xy).rgb * 2.0f - 1.0f;
                        prismNormal = normalize(mul(sampledNormal, tangentBasis));
                    }

                    float3 viewDirection = normalize(gCamera.worldPosition - input.worldPosition);
                    float3 lightDirection = normalize(-gDirectionalLight.direction);
                    float3 halfDirection = normalize(lightDirection + viewDirection);
                    float viewFacing = saturate(dot(prismNormal, viewDirection));
                    float lightFacing = saturate(dot(prismNormal, lightDirection));
                    float fresnel = pow(1.0f - viewFacing, 2.35f);

                    float dispersion = lerp(0.010f, 0.034f, MATERIAL_METALLIC);
                    float eta = 1.0f / 1.48f;
                    float3 refractR = refract(-viewDirection, prismNormal, eta - dispersion);
                    float3 refractG = refract(-viewDirection, prismNormal, eta);
                    float3 refractB = refract(-viewDirection, prismNormal, eta + dispersion);
                    float mipLevel = lerp(0.0f, 4.5f, MATERIAL_ROUGHNESS);
                    float3 envR = gEnvTexture.SampleLevel(gSampler, refractR, mipLevel).rgb;
                    float3 envG = gEnvTexture.SampleLevel(gSampler, refractG, mipLevel).rgb;
                    float3 envB = gEnvTexture.SampleLevel(gSampler, refractB, mipLevel).rgb;
                    float3 dispersedRefraction = float3(envR.r, envG.g, envB.b) * gMaterial.envIntensity;

                    float3 reflectionDirection = reflect(-viewDirection, prismNormal);
                    float3 reflection = gEnvTexture.SampleLevel(gSampler, reflectionDirection, mipLevel * 0.55f).rgb;
                    reflection *= gMaterial.envIntensity;

                    float facetCoordinate = dot(prismNormal, normalize(float3(0.63f, 0.31f, 0.71f))) * 1.75f;
                    facetCoordinate += dot(input.worldPosition, float3(0.071f, 0.113f, 0.053f));
                    float spectrumPhase = frac(facetCoordinate * 0.43f + gMaterial.time * 0.018f);
                    float3 spectrum = BuildPrismSpectrum(spectrumPhase);
                    float facetBand = pow(saturate(0.5f + 0.5f * sin(facetCoordinate * 11.0f + gMaterial.time * 0.24f)), 7.0f);

                    float3 baseTint = saturate(MATERIAL_COLOR.rgb * textureColor.rgb);
                    float3 spectralBody = spectrum * (0.36f + baseTint * 0.82f);
                    float facetColorWeight = 0.20f + facetBand * 0.34f + fresnel * 0.08f;
                    float3 jewelTint = lerp(baseTint, spectralBody, saturate(facetColorWeight));
                    float ambientLevel = 0.28f + dot(saturate(gDirectionalLight.ambientColor), float3(0.16f, 0.24f, 0.10f));
                    float directLevel = lerp(0.18f, 0.66f, lightFacing) * saturate(gDirectionalLight.intenssity);
                    directLevel *= lerp(0.70f, 1.0f, shadowFactor);
                    float3 crystalBody = jewelTint * (ambientLevel + directLevel);
                    crystalBody = lerp(
                        crystalBody,
                        dispersedRefraction * (0.30f + baseTint * 0.74f),
                        0.10f + fresnel * 0.18f);

                    float specularPower = lerp(180.0f, 42.0f, MATERIAL_ROUGHNESS);
                    float sharpSpecular = pow(saturate(dot(prismNormal, halfDirection)), specularPower);
                    float3 spectralRim = spectrum * (fresnel * 0.92f + facetBand * (0.15f + fresnel * 0.30f));
                    float3 whiteGlint = float3(1.0f, 1.04f, 1.10f) * sharpSpecular * 0.82f;

                    output.color.rgb = crystalBody;
                    output.color.rgb += reflection * (0.04f + fresnel * 0.34f);
                    output.color.rgb += spectralRim * lerp(0.48f, 0.88f, MATERIAL_METALLIC);
                    output.color.rgb += whiteGlint;
                    output.color.rgb *= lerp(0.96f, 1.14f, saturate((gMaterial.emissive - 0.6f) * 0.72f));
                    output.color.a = MATERIAL_COLOR.a * textureColor.a;
                }
            // ===========================================================
            // Stylized terrain
            // ===========================================================
                else if (OBJECT3D_MATERIAL_TYPE == 23)
                {
                    float3 terrainNormal = normalize(input.normal);

                    if (gMaterial.enableNormalMap == 1)
                    {
                        float3 T = normalize(input.tangent);
                        T = normalize(T - dot(T, terrainNormal) * terrainNormal);
                        float3 B = cross(terrainNormal, T);
                        float3x3 TBN = float3x3(T, B, terrainNormal);
                        float3 normalMap = gNormalMap.Sample(gSampler, transformedUV.xy).rgb;
                        normalMap = normalMap * 2.0f - 1.0f;
                        float3 mappedNormal = normalize(mul(normalMap, TBN));
                        float terrainNormalStrength = lerp(0.0f, 0.42f, saturate(gMaterial.envIntensity * 0.5f));
                        terrainNormal = normalize(lerp(terrainNormal, mappedNormal, terrainNormalStrength));
                    }

                    float3 viewDir = normalize(gCamera.worldPosition - input.worldPosition);
                    float3 textureBase = saturate(textureColor.rgb);
                    output.color.rgb = BuildStylizedTerrainColor(textureBase, MATERIAL_COLOR.rgb, terrainNormal, viewDir, input.worldPosition, shadowFactor);
                    output.color.a = MATERIAL_COLOR.a * textureColor.a;
                }
            // ===========================================================
            // Dash panel
            // ===========================================================
                else if (OBJECT3D_MATERIAL_TYPE == 24)
                {
                    output.color = ShadeDashPanel(input, transformedUV.xy, textureColor, shadowFactor);
                }
            // ===========================================================
            // Laser beam
            // ===========================================================
                else if (OBJECT3D_MATERIAL_TYPE == 12)
                {
                    float2 uv = input.texcoord;
                    float radial = abs(uv.x - 0.5f) * 2.0f;
                    float core = 1.0f - smoothstep(0.0f, 0.22f, radial);
                    float innerGlow = 1.0f - smoothstep(0.08f, 0.58f, radial);
                    float outerGlow = 1.0f - smoothstep(0.20f, 1.0f, radial);
                    float strandA = 0.5f + 0.5f * sin(uv.y * 54.0f + radial * 8.0f);
                    float strandB = 0.5f + 0.5f * sin(uv.y * 31.0f - radial * 13.0f);
                    float shell = smoothstep(0.34f, 0.62f, radial) * (1.0f - smoothstep(0.78f, 1.0f, radial));
                    shell *= strandA * 0.65f + strandB * 0.45f;
                    float3 baseColor = MATERIAL_COLOR.rgb * textureColor.rgb;
                    float3 hotCore = lerp(float3(1.9f, 2.35f, 2.8f), baseColor * 2.2f, 0.38f);

                    output.color.rgb = (hotCore * core * 3.6f + baseColor * innerGlow * 2.6f + baseColor * outerGlow * 1.25f + baseColor * shell * 2.0f) * gMaterial.emissive;
                    output.color.a = saturate(MATERIAL_COLOR.a * (core + innerGlow * 0.55f + outerGlow * 0.28f + shell * 0.45f));
                }
            // ===========================================================
            // Surface decal (unlit alpha)
            // ===========================================================
                else if (OBJECT3D_MATERIAL_TYPE == 28)
                {
                    output.color = ShadeSurfaceDecal(textureColor);
                }
            // ===========================================================
            // 通常のPBRマテリアル
            // ===========================================================
                else
                {
                    float3 ormColor = gOrmMap.Sample(gSampler, transformedUV.xy).rgb;
                    float roughness = MATERIAL_ROUGHNESS * ormColor.g;
                    float metallic = MATERIAL_METALLIC * ormColor.b;
                
                    float3 N = normalize(input.normal);

                    if (gMaterial.enableNormalMap == 1)
                    {
                        float3 T = normalize(input.tangent);
                        T = normalize(T - dot(T, N) * N);
                        float3 B = cross(N, T);
                        float3x3 TBN = float3x3(T, B, N);
                        float3 normalMap = gNormalMap.Sample(gSampler, transformedUV.xy).rgb;
                        normalMap = normalMap * 2.0f - 1.0f;
                        N = normalize(mul(normalMap, TBN));
                    }

                    float3 albedo = MATERIAL_COLOR.rgb * textureColor.rgb;
                    float vegetationBrightness = saturate(gMaterial.vegetationBrightness);
                    float turfCoverage = 0.0f;
                    float foliageCoverage = 0.0f;
                    if (vegetationBrightness > 0.0f && (OBJECT3D_MATERIAL_TYPE == 0 || OBJECT3D_MATERIAL_TYPE == 34)) {
                        // Authored grass meshes and standalone shrubs opt in as whole objects.
                        foliageCoverage = 1.0f;
                        N = normalize(lerp(N, float3(0.0f, 1.0f, 0.0f), vegetationBrightness * 0.32f));
                    }
                    // A solid terrain block shades its upward face as turf and the other faces as earth.
                    if (OBJECT3D_MATERIAL_TYPE == 29 || OBJECT3D_MATERIAL_TYPE == 32 || (OBJECT3D_MATERIAL_TYPE == 36 && N.y > 0.5f)) {
                        // Soft painted turf evaluated before the normal PBR lighting.
                        // Blend rotated scales to avoid visible square noise cells.
                        float2 turfUV = float2(input.worldPosition.x * 0.83f - input.worldPosition.z * 0.56f,
                            input.worldPosition.x * 0.56f + input.worldPosition.z * 0.83f);
                        // Domain-warped, non-lattice patches avoid visible square interpolation cells.
                        float2 warped = turfUV * 0.14f;
                        warped += float2(sin(warped.y * 0.73f), sin(warped.x * 0.91f)) * 0.8f;
                        float broad = 0.5f + sin(warped.x + warped.y * 0.63f) * 0.18f
                            + sin(warped.y * 1.37f - warped.x * 0.41f + 2.3f) * 0.12f;
                        float detail = ValueNoise2D(input.worldPosition.xz * 1.4f);
                        float3 turf = lerp(float3(0.22f, 0.32f, 0.105f),
                            float3(0.31f, 0.42f, 0.16f), broad);
                        // A common sunny turf palette spans the floor materials while retaining their noise.
                        float3 sunnyTurf = lerp(float3(0.48f, 0.62f, 0.37f), float3(0.60f, 0.71f, 0.49f), broad);
                        float3 groundTurf = lerp(turf, sunnyTurf, vegetationBrightness) * (0.94f + detail * 0.12f);
                        // A white fallback leaves the old surface intact. The coastal map packs turf grain in R,
                        // sand grain in G and an inverse layer weight in B. Sample in world units across mesh seams.
                        float3 turfDetail = float3(0.5f, 0.5f, 1.0f);
                        if (vegetationBrightness > 0.0f) {
                            turfDetail = gTexture.Sample(gSampler, input.worldPosition.xz / 5.0f).rgb;
                        }
                        float coastalSurface = 1.0f - turfDetail.b;
                        float shoreVariation = (turfDetail.r - 0.5f) * 0.72f + (broad - 0.5f) * 0.16f;
                        float3 shoreTurf = float3(0.752f, 0.99f, 0.548f) + shoreVariation;
                        albedo = lerp(groundTurf, shoreTurf, coastalSurface) * MATERIAL_COLOR.rgb;
                        turfCoverage = 1.0f;
                        if (OBJECT3D_MATERIAL_TYPE == 32 || (OBJECT3D_MATERIAL_TYPE == 36 && gMaterial.envIntensity > 0.0f)) {
                            // UV cross-section defines the path; noise softens the soil/turf boundary.
                            float acrossPath = abs(input.texcoord.y - 0.5f) * 44.0f;
                            float edgeNoise = ValueNoise2D(input.worldPosition.xz * 0.65f);
                            float edgeDistance = acrossPath + (edgeNoise - 0.5f) * 1.1f - max(gMaterial.envIntensity, 1.0f);
                            float pathMask = 1.0f - smoothstep(-0.6f, 0.65f, edgeDistance);
                            float3 soil = lerp(float3(0.34f, 0.235f, 0.12f),
                                float3(0.51f, 0.385f, 0.22f), broad) * (0.94f + detail * 0.12f);
                            // A smoother worn center contrasts with darker granular path margins.
                            float worn = 1.0f - smoothstep(0.7f, max(gMaterial.envIntensity, 1.0f), acrossPath);
                            soil = lerp(soil * (0.88f + detail * 0.12f),
                                float3(0.49f, 0.37f, 0.22f) * (0.97f + broad * 0.06f), worn * 0.65f);
                            // The sand wears into the grass over two overlapping bands at the path edge.
                            float sandDetail = 0.5f;
                            if (vegetationBrightness > 0.0f) {
                                sandDetail = gTexture.Sample(gSampler, input.worldPosition.xz / 7.0f).g;
                            }
                            float sandVariation = (sandDetail - 0.5f) * 0.56f + (broad - 0.5f) * 0.12f;
                            float3 shoreSand = float3(1.05f, 1.015f, 0.752f) + sandVariation;
                            float shoulder = 1.0f - smoothstep(-0.32f, 1.15f, edgeDistance);
                            float center = 1.0f - smoothstep(-0.98f, 0.37f, edgeDistance);
                            float coastalPathMask = 0.44f * shoulder + 0.56f * center;
                            float3 groundSoil = lerp(soil, shoreSand, coastalSurface);
                            pathMask = lerp(pathMask, coastalPathMask, coastalSurface);
                            albedo = lerp(albedo, groundSoil * MATERIAL_COLOR.rgb, pathMask);
                            turfCoverage -= pathMask * (1.0f - coastalSurface);
                        }
                        metallic = 0.0f;
                        roughness = max(roughness, 0.85f);
                    }
                    if (OBJECT3D_MATERIAL_TYPE == 33 || (OBJECT3D_MATERIAL_TYPE == 36 && N.y <= 0.5f)) {
                        // Entrance soil sides: path-related earth colors, softly eroded strata.
                        float2 soilUV = float2(input.worldPosition.x + input.worldPosition.z, input.worldPosition.y);
                        float macro = ValueNoise2D(soilUV * float2(0.22f, 0.32f));
                        float grain = ValueNoise2D(soilUV * 5.0f);
                        float strata = sin(soilUV.y * 2.8f + macro * 2.2f) * 0.025f;
                        // Assimp flips OBJ V coordinates on import. Recover the authored depth
                        // so every island uses the same earth gradient regardless of altitude.
                        float soilDepth = input.texcoord.x > 0.5f ? 1.0f - input.texcoord.y : -input.worldPosition.y;
                        float depth = saturate(soilDepth / 13.0f);
                        float3 earth = lerp(float3(0.43f,0.315f,0.185f),float3(0.30f,0.205f,0.12f),depth);
                        earth *= 0.91f + macro * 0.15f + grain * 0.04f + strata;
                        float grassEdge = 1.0f - smoothstep(0.03f,0.32f + macro * 0.32f,soilDepth);
                        albedo = lerp(earth,float3(0.27f,0.40f,0.095f),grassEdge * 0.8f) * MATERIAL_COLOR.rgb;
                        roughness = 0.95f;
                        metallic = 0.0f;
                    }
                    if (OBJECT3D_MATERIAL_TYPE == 30) {
                        // Geometric blades retain opaque silhouettes and a soft root-to-tip gradient.
                        float tip = saturate(input.texcoord.y);
                        albedo = lerp(float3(0.09f, 0.18f, 0.045f),
                            float3(0.42f, 0.55f, 0.18f), tip) * MATERIAL_COLOR.rgb;
                        float3 sunnyBlade = lerp(float3(0.18f, 0.29f, 0.10f), float3(0.435f, 0.605f, 0.28f), tip);
                        albedo = lerp(albedo, sunnyBlade * MATERIAL_COLOR.rgb, vegetationBrightness);
                        foliageCoverage = lerp(0.42f, 1.0f, tip);
                        N = normalize(float3(N.x * 0.35f, abs(N.y) + 0.65f, N.z * 0.35f));
                        metallic = 0.0f;
                        roughness = max(roughness, 0.85f);
                    }
                    if (OBJECT3D_MATERIAL_TYPE == 31) {
                        float leafMask = step(0.5f, input.texcoord.y);
                        // Coplanar two-sided leaf triangles must agree on the visible side normal.
                        if (leafMask > 0.5f && dot(N, V) < 0.0f) N = -N;
                        float variation = ValueNoise2D(input.worldPosition.xz * 0.7f);
                        float3 leaves = lerp(float3(0.12f, 0.26f, 0.075f),
                            float3(0.38f, 0.51f, 0.16f), saturate(abs(N.y) * 0.3f + 0.5f + variation * 0.2f));
                        float3 sunnyLeaves = lerp(float3(0.22f, 0.35f, 0.125f), float3(0.41f, 0.53f, 0.235f), variation);
                        leaves = lerp(leaves, sunnyLeaves, vegetationBrightness);
                        foliageCoverage = leafMask;
                        float3 bark = lerp(float3(0.25f, 0.12f, 0.045f),
                            float3(0.40f, 0.23f, 0.10f), variation);
                        albedo = lerp(bark, leaves, leafMask) * MATERIAL_COLOR.rgb;
                        metallic = 0.0f;
                        // Keep bark matte while allowing broad leaf highlights from the editor roughness.
                        roughness = lerp(max(roughness, 0.85f), clamp(roughness, 0.45f, 1.0f), leafMask);
                    }

                    if (OBJECT3D_MATERIAL_TYPE == 35) {
                        // Object UVs keep the rock surface attached while the lift moves.
                        float2 uv = input.texcoord;
                        float macro = ValueNoise2D(uv * 0.29f);
                        float grain = ValueNoise2D(uv * 3.8f);
                        float2 p = uv * 0.30f + float2(macro, ValueNoise2D(uv * 0.31f + 17.0f)) * 0.65f;
                        float2 cell = floor(p), local = frac(p);
                        float nearest = 8.0f, second = 8.0f;
                        [unroll] for (int cy = -1; cy <= 1; ++cy) {
                            [unroll] for (int cx = -1; cx <= 1; ++cx) {
                                float2 offset = float2(cx, cy);
                                float2 seed = cell + offset;
                                float2 site = 0.15f + 0.7f * float2(Hash21(seed), Hash21(seed + 23.7f));
                                float distance = length(offset + site - local);
                                second = min(second, max(nearest, distance));
                                nearest = min(nearest, distance);
                            }
                        }
                        float edge = second - nearest;
                        float aa = max(fwidth(edge), 0.003f);
                        float fissure = 1.0f - smoothstep(0.012f, 0.034f + aa, edge);
                        float detailFade = 1.0f - smoothstep(0.10f, 0.40f, max(length(ddx(uv)), length(ddy(uv))));
                        grain = lerp(0.5f, grain, detailFade);
                        float relief = macro * 0.10f + grain * 0.006f - fissure * 0.018f;
                        // Surface-gradient bump mapping works on top and side UV islands.
                        float3 dpdx = ddx(input.worldPosition), dpdy = ddy(input.worldPosition);
                        float3 r1 = cross(dpdy, N), r2 = cross(N, dpdx);
                        float determinant = dot(dpdx, r1);
                        float3 gradient = (ddx(relief) * r1 + ddy(relief) * r2)
                            * sign(determinant) / max(abs(determinant), 0.00001f);
                        N = normalize(N - gradient);
                        float3 basalt = lerp(float3(0.22f, 0.255f, 0.29f), float3(0.40f, 0.435f, 0.47f), macro);
                        albedo = basalt * (0.94f + grain * 0.12f) * (1.0f - fissure * 0.30f) * MATERIAL_COLOR.rgb;
                        roughness = clamp(MATERIAL_ROUGHNESS + (grain - 0.5f) * 0.12f + fissure * 0.06f, 0.55f, 1.0f);
                        metallic = 0.0f;
                    }
                    float3 F0 = float3(0.04f, 0.04f, 0.04f);
                    F0 = lerp(F0, albedo, metallic);

                    float3 Lo = float3(0.0f, 0.0f, 0.0f);

                // 1. 平行光源
                    float3 L_dir = normalize(-gDirectionalLight.direction);
                
                // 【青みのある影のブレンド】
                // shadowFactorが 0.0(影) の時は青い光、1.0(日向) の時は本来の光(白) になるように補間する
                    float3 shadowTint = float3(0.15f, 0.25f, 0.5f);
                    float3 lightIntensity = lerp(shadowTint, float3(1.0f, 1.0f, 1.0f), shadowFactor);
                
                // 本来の光の強さに、青みを帯びたグラデーションを掛け合わせる
                    float3 radiance_dir = gDirectionalLight.color.rgb * gDirectionalLight.intenssity * lightIntensity;
                
                    Lo += CalcPBRLight(L_dir, V, N, radiance_dir, albedo, roughness, metallic, F0);
                    // Thin-leaf transmission is driven by sunlight, never by emission.
                    // Shadowing still suppresses it under the canopy; bark stays opaque.
                    if (OBJECT3D_MATERIAL_TYPE == 30 || OBJECT3D_MATERIAL_TYPE == 31) {
                        float leaf = OBJECT3D_MATERIAL_TYPE == 30 ? saturate(input.texcoord.y)
                            : step(0.5f, input.texcoord.y);
                        float backLight = saturate(dot(-N, L_dir));
                        float forwardLight = pow(saturate(dot(V, -L_dir)), 3.0f);
                        float transmission = (backLight * 0.22f + forwardLight * 0.12f)
                            * leaf * lerp(0.08f, 1.0f, shadowFactor);
                        Lo += albedo * float3(1.08f,1.04f,0.78f)
                            * gDirectionalLight.color.rgb * gDirectionalLight.intenssity * transmission;
                    }

                // 2. 点光源
                    for (int i = 0; i < gPointLights.activeCount; ++i)
                    {
                        PointLight pLight = gPointLights.lights[i];
                        float3 L_point = pLight.position - input.worldPosition;
                        float distance = length(L_point);
                        if (distance >= pLight.radius)
                        {
                            continue;
                        }
                        L_point /= max(distance, 0.0001f);
                        float attenuation = pow(saturate(-distance / pLight.radius + 1.0f), pLight.decay);
                        float3 radiance_point = pLight.color.rgb * pLight.intensity * attenuation;
                        Lo += CalcPBRLight(L_point, V, N, radiance_point, albedo, roughness, metallic, F0);
                    }

                // 3. スポットライト
                    for (int j = 0; j < gSpotLights.activeCount; ++j)
                    {
                        SpotLight sLight = gSpotLights.lights[j];
                        float3 L_spot = sLight.position - input.worldPosition;
                        float distance = length(L_spot);
                        if (distance >= sLight.distance)
                        {
                            continue;
                        }
                        L_spot /= max(distance, 0.0001f);
                        float distanceFactor = pow(saturate(-distance / sLight.distance + 1.0f), sLight.decay);
                        float angleCos = dot(-L_spot, normalize(sLight.direction));
                        float falloffFactor = saturate((angleCos - sLight.cosAngle) / (sLight.cosFalloffStart - sLight.cosAngle));
                        float3 radiance_spot = sLight.color.rgb * sLight.intensity * distanceFactor * falloffFactor;
                        Lo += CalcPBRLight(L_spot, V, N, radiance_spot, albedo, roughness, metallic, F0);
                    }

                // 4. 環境マップ (IBL)
                    float3 ambient = float3(0.0f, 0.0f, 0.0f);
                
                    if (gMaterial.enableEnvMap == 1)
                    {
                        float3 R = reflect(-V, N);
                        float3 envColor = gEnvTexture.Sample(gSampler, R).rgb;
                        envColor *= gMaterial.envIntensity;
                    
                        float3 F_ibl = FresnelSchlick(max(dot(N, V), 0.0f), F0);
                        float3 kS_ibl = F_ibl;
                        float3 kD_ibl = 1.0f - kS_ibl;
                        kD_ibl *= 1.0f - metallic;

                        float3 specular_ibl = envColor * F_ibl;
                        float3 diffuse_ibl = kD_ibl * albedo * gDirectionalLight.ambientColor;

                        ambient = diffuse_ibl + specular_ibl;
                    }
                    else
                    {
                        ambient = gDirectionalLight.ambientColor * albedo * (1.0f - metallic);
                    }

                    if (OBJECT3D_MATERIAL_TYPE >= 29 && OBJECT3D_MATERIAL_TYPE <= 34) {
                        // Keep indirect fill, but do not let it erase the shadowed side of foliage.
                        ambient *= lerp(0.78f, 1.0f, shadowFactor);
                    }
                    if (vegetationBrightness > 0.0f) {
                        // Sky fill keeps undersides readable and fades smoothly at the turf-to-dirt edge.
                        float turfFill = turfCoverage * lerp(0.32f, 0.18f, shadowFactor);
                        float foliageFill = foliageCoverage * lerp(0.47f, 0.24f, shadowFactor);
                        ambient += albedo * float3(1.0f, 1.0f, 0.91f) * vegetationBrightness * (turfFill + foliageFill);
                    }
                    output.color.rgb = Lo + ambient;
                    output.color.a = MATERIAL_COLOR.a * textureColor.a;
                }
            
                if (gDirectionalLight.enableFog != 0 && output.color.a > 0.0f)
                {
                // ===========================================================
                //  距離 ＋ ハイト（高さ）フォグ
                // ===========================================================
                    float3 fogColor = gDirectionalLight.fogColor;
                    float fogStart = gDirectionalLight.fogStart;
                    float fogEnd = gDirectionalLight.fogEnd;
                    float fogHeightMin = gDirectionalLight.fogHeightMin;
                    float fogHeightMax = gDirectionalLight.fogHeightMax;

                // ① 距離による霧の濃さ (0.0 ～ 1.0)
                    float distanceToCamera = length(input.worldPosition - gCamera.worldPosition);
                    float fogRange = max(fogEnd - fogStart, 0.01f);
                    float distanceFogFactor = saturate((distanceToCamera - fogStart) / fogRange);

                // ② 高さによる霧の濃さ (0.0 ～ 1.0)
                    float heightRange = max(fogHeightMax - fogHeightMin, 0.01f);
                    float heightFogFactor = 1.0f - saturate((input.worldPosition.y - fogHeightMin) / heightRange);

                // ③ 2つのフォグを掛け合わせる
                    float finalFogFactor = distanceFogFactor * heightFogFactor;

                // ピクセルの色とフォグの色を合成
                    // The legacy color fog yields to the atmosphere; God Rays remain independently usable.
                    if (gDirectionalLight.atmosphericDensity <= 0.0f)
                    {
                        output.color.rgb = lerp(output.color.rgb, fogColor, finalFogFactor);
                    }
                
                // ===========================================================
                // ボリューメトリックフォグ (光の筋 / ゴッドレイ) の計算
                // ===========================================================
                    if (gDirectionalLight.volumetricIntensity > 0.0f && gDirectionalLight.volumetricSteps > 0)
                    {
                        float3 rayStart = gCamera.worldPosition;
                        float3 rayEnd = input.worldPosition;
                        float3 rayDir = rayEnd - rayStart;
                        float rayLength = length(rayDir);
                        rayDir = normalize(rayDir);
    
                    // あまり遠くまでレイを飛ばすと処理が重い＆ノイズになるので、計算距離を制限
                        float maxDistance = min(rayLength, 50.0f); // 50m先まで計算
                        float stepSize = maxDistance / (float) gDirectionalLight.volumetricSteps;
    
                        float scattering = 0.0f;
    
                    // レイマーチング (空間を少しずつ進むループ)
                        for (int i = 0; i < gDirectionalLight.volumetricSteps; ++i)
                        {
                        // 現在のチェック地点のワールド座標
                            float3 currentPos = rayStart + rayDir * (stepSize * i);
        
                        // ワールド座標から、シャドウマップ上の座標に変換
                            float4 shadowPos = mul(float4(currentPos, 1.0f), gDirectionalLight.lightViewProj);
                            shadowPos.xyz /= shadowPos.w;
        
                        // UV座標系 (0.0 ~ 1.0) に変換
                            float2 shadowUV = float2(
                            (shadowPos.x + 1.0f) / 2.0f,
                            (1.0f - shadowPos.y) / 2.0f
                        );
        
                        // 画面外チェック
                            if (shadowPos.z > 0.0f && shadowPos.z < 1.0f &&
                            shadowUV.x > 0.0f && shadowUV.x < 1.0f &&
                            shadowUV.y > 0.0f && shadowUV.y < 1.0f)
                            {
                            // シャドウマップからその地点の深度を取得
                                float depthFromLight = gShadowMap.SampleLevel(gShadowSampler, shadowUV, 0);
            
                            // 日向なら、空気中の散乱光を加算
                                if (shadowPos.z - 0.005f <= depthFromLight)
                                {
                                    scattering += 1.0f;
                                }
                            }
                        }
    
                    // 平均化して、指定した強さを掛ける
                        scattering = (scattering / (float) gDirectionalLight.volumetricSteps) * gDirectionalLight.volumetricIntensity;
    
                    // 光の筋の色を加算合成
                        float3 godRayColor = gDirectionalLight.color.rgb * gDirectionalLight.intenssity;
    
                    // ※透明なピクセルには足さない
                        if (output.color.a > 0.0f)
                        {
                            output.color.rgb += godRayColor * scattering;
                        }
                    }
                }
            
                if (gMaterial.emissive > 1.0f)
                {
                // オブジェクト本来の色（光の影響なし）
                    float3 emissiveColor = MATERIAL_COLOR.rgb * textureColor.rgb;
    
                // 発光強度分だけ、最終出力カラーに加算する
                    output.color.rgb += emissiveColor * (gMaterial.emissive - 1.0f);
                }
                break;
            }
    }
  
    // Apply one height-aware haze after shading, including materials with their own lighting paths.
    if (gDirectionalLight.atmosphericDensity > 0.0f && output.color.a > 0.0f)
    {
        float amount = AtmosphericHazeAmount(gDirectionalLight, gCamera.worldPosition, input.worldPosition);
        output.color.rgb = lerp(output.color.rgb, gDirectionalLight.fogColor, amount);
    }
    return output;
}
