// Stretches the upper left corner of a texture over a whole target.

cbuffer Corner : register(b0)
{
    float2 Scale;     // corner / target
    float2 Shift;     // the jitter of the picture in the corner, in its pixels; taken out again
    int2 Size;        // of the corner
};
Texture2D<float4> From : register(t0);

float2 place(float4 at) { return clamp(at.xy * Scale + Shift, 0.5, Size - 0.5); }

// For colours: the four pixels around, never one from outside the corner.
float4 blend(float4 at : SV_Position) : SV_Target
{
    float2 p = place(at) - 0.5, part = frac(p);
    int2 a = int2(p), b = min(a + 1, Size - 1);
    return lerp(lerp(From.Load(int3(a, 0)), From.Load(int3(b.x, a.y, 0)), part.x),
                lerp(From.Load(int3(a.x, b.y, 0)), From.Load(int3(b, 0)), part.x), part.y);
}

// For depth: a mix of two depths is the depth of nothing.
float4 closest(float4 at : SV_Position) : SV_Target
{
    return From.Load(int3(place(at), 0));
}
