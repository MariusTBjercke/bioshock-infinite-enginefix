// Rigid things that moved. Each one is drawn by the game's own shader into a stencil, where its depth is
// the finished one. Then "motion" gives each marked pixel the movement of its thing.
// Same units and signs as motion.hlsl.

cbuffer Things : register(b0)
{
    float2 Size, Jitter;
    float4 Unused;
    row_major float4x4 Then[256];   // for each mark: clip position now to clip position then, without jitter
};
Texture2D<float> Depth : register(t0);
Texture2D<uint2> Mark : register(t1);

// The finished depth into a depth buffer of our own.
float depth(float4 at : SV_Position) : SV_Depth { return Depth.Load(int3(at.xy, 0)); }

float2 motion(float4 at : SV_Position) : SV_Target
{
    int3 pixel = int3(at.xy, 0);
    uint mark = Mark.Load(pixel).g;
    if (!mark) discard;
    float2 now = (at.xy - Jitter) / Size;
    float4 then = mul(float4(now.x * 2 - 1, 1 - now.y * 2, Depth.Load(pixel), 1), Then[mark]);
    if (!(then.w > 0)) discard;
    return clamp((float2(then.x, -then.y) / then.w * 0.5 + 0.5 - now) * Size, -16000, 16000);
}

float4 picture(float4 at : SV_Position) : SV_Target
{
    return float4(0.18 * max(0, 1 + motion(at) / 32), 0.18, 1);
}
