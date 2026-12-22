// Stretches the upper left corner of a texture over a whole target, and sharpens a whole picture.

cbuffer Corner : register(b0)
{
    float2 Scale;     // corner / target
    float2 Shift;     // the jitter of the picture in the corner, in its pixels; taken out again
    int2 Size;        // of the corner
    float Sharpness;  // 0 to 1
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

// The picture is still linear light without an upper end. In this form it lies between 0 and 1.
float3 bounded(int2 at)
{
    float3 c = max(From.Load(int3(clamp(at, 0, Size - 1), 0)).rgb, 0);
    return c / (1 + max(c.r, max(c.g, c.b)));
}

// Takes some of the four neighbours away from each pixel: as much as goes without leaving 0 to 1, so strong
// edges get less than fine detail (the idea of AMD's RCAS). At most a quarter brighter than anything around
// it, or a small lamp would explode on the way back.
float4 sharpen(float4 at : SV_Position) : SV_Target
{
    int2 p = int2(at.xy);
    float4 was = From.Load(int3(p, 0));
    float3 e = bounded(p), a = bounded(p + int2(0, -1)), b = bounded(p + int2(-1, 0)), c = bounded(p + int2(1, 0)), d = bounded(p + int2(0, 1));
    float3 low = min(min(a, b), min(c, d)), high = max(max(a, b), max(c, d));
    float3 room = min(low / max(4 * high, 1e-6), (1 - high) / max(4 - 4 * low, 1e-6));
    float take = min(min(room.r, min(room.g, room.b)), 0.1875) * Sharpness;
    float3 s = max((e - take * (a + b + c + d)) / (1 - 4 * take), 0);
    float top = max(max(high.r, max(high.g, high.b)), max(e.r, max(e.g, e.b)));
    float most = 1.25 * top / (1 - top);
    float now = max(s.r, max(s.g, s.b)), limit = most / (1 + most);
    s *= min(1, limit / max(now, 1e-6));
    now = min(now, limit);
    return float4(s / (1 - now), was.a);
}
