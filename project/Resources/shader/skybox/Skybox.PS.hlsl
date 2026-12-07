// Skybox.PS.hlsl
#include "Skybox.hlsli"
#include "../common/AtmosphericHaze.hlsli"

cbuffer SkyLighting : register(b1)
{
    DirectionalLight gSkyDirectionalLight;
};
// Cubemap texture.
TextureCube<float4> skyboxTexture : register(t0);
SamplerState smp : register(s0);

float4 main(VertexShaderOutput input) : SV_TARGET
{
    // Sample the cubemap with a 3D direction vector.
    float4 textureColor = skyboxTexture.Sample(smp, input.texcoord);
    
    if (gSkyDirectionalLight.atmosphericDensity > 0.0f)
    {
        float amount = AtmosphericSkyHazeAmount(gSkyDirectionalLight, input.texcoord);
        textureColor.rgb = lerp(textureColor.rgb, gSkyDirectionalLight.fogColor, amount);
    }

    return textureColor;
}
