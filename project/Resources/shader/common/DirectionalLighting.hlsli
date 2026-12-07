#ifndef DIRECTIONAL_LIGHTING_HLSLI
#define DIRECTIONAL_LIGHTING_HLSLI

// Shared constant-buffer layout. Match DirectionalLight in Light.h.
struct DirectionalLight
{
    float4 color;
    float3 direction;
    float intenssity;
    float3 ambientColor;
    float fogStart;
    float fogEnd;
    float3 fogColor;
    float fogHeightMin;
    float fogHeightMax;
    float volumetricIntensity;
    int volumetricSteps;
    int enableFog;
    float atmosphericDensity;
    float2 padding3;
    float4x4 lightViewProj;
};

#endif
