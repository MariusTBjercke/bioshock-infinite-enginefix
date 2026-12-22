// Motion of the camera, for every pixel: where the same point was in the last picture, minus where it
// is now, in pixels, +x right, +y down, without jitter (docs/dlaa-frame.md, section 7).

cbuffer Camera : register(b0)
{
    row_major float4x4 Reproject;   // clip position now to clip position then, both without jitter
    float2 Size;
    float2 Jitter;                  // pixels: the picture was moved by this much
    uint Weapon;                    // 1: Stencil is there
};
Texture2D<float> Depth : register(t0);
Texture2D<uint2> Stencil : register(t1);

float4 corner(uint i : SV_VertexID) : SV_Position
{
    return float4(i == 2 ? 3 : -1, i == 1 ? 3 : -1, 0, 1);
}

float2 motion(float4 at : SV_Position) : SV_Target
{
    int3 pixel = int3(at.xy, 0);
    // The weapon follows the camera: it stays where it is, and characters.hlsl adds its sway.
    if (Weapon && (Stencil.Load(pixel).g & 0x80)) return 0;
    float2 now = (at.xy - Jitter) / Size;
    float4 then = mul(float4(now.x * 2 - 1, 1 - now.y * 2, Depth.Load(pixel), 1), Reproject);
    if (!(then.w > 0)) return 0;    // was behind the camera
    return clamp((float2(then.x, -then.y) / then.w * 0.5 + 0.5 - now) * Size, -16000, 16000);
}

// The same to look at: grey is no motion; more red is motion to the right, more green down, 32 pixels
// double it.
float4 picture(float4 at : SV_Position) : SV_Target
{
    return float4(0.18 * max(0, 1 + motion(at) / 32), 0.18, 1);
}
