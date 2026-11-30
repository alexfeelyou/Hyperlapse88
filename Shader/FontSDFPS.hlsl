#include "Sprite.hlsli"

Texture2D fontSdfTexture : register(t0);
SamplerState fontSdfSampler : register(s0);

// Analytical screen-space derivative SDF reconstruction for crisp edges at any pixel size
float4 main(VS_OUT pin) : SV_TARGET
{
	// Sample single-channel signed distance 
    const float distance = fontSdfTexture.Sample(fontSdfSampler, pin.texcoord).r;

	// Exact glyph contour threshold matching kSdfOnEdgeValue = 128 (128.0 / 255.0)
    static const float kEdgeThreshold = 128.0f / 255.0f;

	// Half screen-space derivative yields an exact ~1 physical pixel AA transition at any scale
    const float halfWidth = clamp(0.5f * fwidth(distance), 0.001f, 0.25f);
    const float alpha = smoothstep(kEdgeThreshold - halfWidth, kEdgeThreshold + halfWidth, distance);

	// Skip transparent padding pixels to save ROP blend bandwidth on 
    clip(alpha - 0.001f);

    return float4(pin.color.rgb, pin.color.a * alpha);
}