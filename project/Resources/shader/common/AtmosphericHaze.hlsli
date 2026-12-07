#ifndef ATMOSPHERIC_HAZE_HLSLI
#define ATMOSPHERIC_HAZE_HLSLI

#include "DirectionalLighting.hlsli"

// Antiderivative of the density profile. Air below the lower bound is fully dense.
float AtmosphericHeightIntegral(float height)
{
    float rampHeight = saturate(height);
    return min(height, 0.0f) + rampHeight * (1.0f - 0.5f * rampHeight);
}

float AtmosphericOpacity(float density, float airLength)
{
    return 1.0f - exp(-density * airLength);
}

// Integrate the height-varying density along the visible part of the view ray.
float AtmosphericHazeAmount(DirectionalLight light, float3 eye, float3 worldPosition)
{
    float rayLength = length(worldPosition - eye);
    float intervalStart = max(light.fogStart, 0.0f);
    float intervalEnd = min(rayLength, light.fogEnd);
    if (intervalEnd <= intervalStart)
    {
        return 0.0f;
    }

    float heightRange = max(light.fogHeightMax - light.fogHeightMin, 0.01f);
    float initialHeight = (eye.y - light.fogHeightMin) / heightRange;
    float slope = (worldPosition.y - eye.y) / (rayLength * heightRange);
    float startHeight = initialHeight + intervalStart * slope;
    float endHeight = initialHeight + intervalEnd * slope;
    float heightDelta = endHeight - startHeight;

    // Near horizontal rays use the midpoint density to avoid subtractive cancellation.
    float averageDensity = 1.0f - saturate((startHeight + endHeight) * 0.5f);
    if (abs(heightDelta) > 0.001f)
    {
        averageDensity = saturate((AtmosphericHeightIntegral(endHeight)
            - AtmosphericHeightIntegral(startHeight)) / heightDelta);
    }
    return AtmosphericOpacity(light.atmosphericDensity, (intervalEnd - intervalStart) * averageDensity);
}

// The cubemap has no finite world position. Fade only shallow views into the shared haze color.
float AtmosphericSkyHazeAmount(DirectionalLight light, float3 direction)
{
    float horizon = 1.0f - smoothstep(0.0f, 0.24f, normalize(direction).y);
    float farLength = max(light.fogEnd - max(light.fogStart, 0.0f), 0.0f);
    return AtmosphericOpacity(light.atmosphericDensity, horizon * farLength);
}

#endif
