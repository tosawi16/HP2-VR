#include "ReShade.fxh"
uniform float Strength < ui_type="slider"; ui_min=0.0; ui_max=0.018; ui_step=0.0005; > = 0.006;
uniform float Focus < ui_type="slider"; ui_min=0.001; ui_max=0.3; ui_step=0.001; > = 0.02;
uniform bool PreviewDepth = false;
uniform bool SwapEyes = false;

float4 HP2Pixel(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
    float eye = uv.x < 0.5 ? -1.0 : 1.0;
    if (SwapEyes) eye = -eye;
    float2 center = float2(frac(uv.x*2.0),uv.y);
    float2 sampleUV = center;
    float depth = ReShade::GetLinearizedDepth(center);
    if (PreviewDepth) return float4(depth.xxx/(depth+Focus),1.0);
    // Inverse warp. Limit parallax at disocclusions and keep both edges in frame.
    float fade = smoothstep(0.0,0.04,min(center.x,1.0-center.x));
    [unroll] for (int i=0;i<3;++i)
    {
        float disparity = (Focus-depth)/(Focus+depth);
        sampleUV.x = saturate(center.x + eye*Strength*fade*disparity);
        depth = ReShade::GetLinearizedDepth(sampleUV);
    }
    return float4(tex2D(ReShade::BackBuffer,sampleUV).rgb,1.0);
}
technique HP2Stereo
{
    pass { VertexShader = PostProcessVS; PixelShader = HP2Pixel; }
}
