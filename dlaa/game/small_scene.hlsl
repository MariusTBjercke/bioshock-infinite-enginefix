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

// The game's own shader for heat haze and the like (318c5000c6939479), which moves the
// scene by up to a quarter of the TEXTURE. With the scene in a corner that is too far; here it is a quarter of the
// scene. The rest is the same: a place outside the scene is not moved.
cbuffer Distortion : register(b0) { float4 SceneColorRect; };
Texture2D<float4> Moves : register(t0);
Texture2D<float4> Scene : register(t1);
SamplerState SceneSampler : register(s0);
SamplerState MovesSampler : register(s1);
float4 distort(float2 at : TEXCOORD0) : SV_Target
{
    float4 m = Moves.Sample(MovesSampler, at);
    float2 to = at + (m.xy - m.zw) * float2(0.25, -0.25) * (SceneColorRect.zw - SceneColorRect.xy);
    if (any(to < SceneColorRect.xy) || any(to > SceneColorRect.zw)) to = at;
    return float4(Scene.Sample(SceneSampler, to).rgb, 0);
}

// The game's vertex shader for the first pass of the light shafts (7a03fde08a95596b). It takes the direction into the
// world from the place in the whole target, but the scene is only in a corner of it: then every pixel is somewhere
// else in the world, and the shafts are masked away. Here the place is the one in the scene.
cbuffer ScreenToWorld : register(b0) { float4 AlongX, AlongY, Middle; };
cbuffer Corner2 : register(b13) { float2 Grow; };   // target / corner
void rays(float2 at : POSITION, float2 uv : TEXCOORD0, out float2 to_uv : TEXCOORD0, out float4 direction : TEXCOORD1, out float4 position : SV_Position)
{
    float2 scene = (at - float2(-1, 1)) * Grow + float2(-1, 1);
    to_uv = uv;
    direction = AlongX * scene.x + AlongY * scene.y + Middle;
    position = float4(at, 0, 1);
}

// The picture is still linear light without an upper end. In this form it lies between 0 and 1.
float3 bounded(int2 at)
{
    float3 c = max(From.Load(int3(clamp(at, 0, Size - 1), 0)).rgb, 0);
    return c / (1 + max(c.r, max(c.g, c.b)));
}

float light(float3 c) { return dot(c, float3(0.25, 0.5, 0.25)); }

// Moves the brightness of each pixel away from the mean of the eight pixels up to two steps away. Two steps, because
// one of 3840 is too fine to be seen, and DLSS leaves little detail that fine. It may leave the range of its
// nearest neighbours by a quarter at most, so edges get no wide halo. The colour stays, only its brightness changes.
// At most a quarter brighter than anything around it, or a small lamp would explode on the way back.
float4 sharpen(float4 at : SV_Position) : SV_Target
{
    int2 p = int2(at.xy);
    float4 was = From.Load(int3(p, 0));
    float3 e = bounded(p), a = bounded(p + int2(0, -1)), b = bounded(p + int2(-1, 0)), c = bounded(p + int2(1, 0)), d = bounded(p + int2(0, 1));
    float y = light(e), ya = light(a), yb = light(b), yc = light(c), yd = light(d);
    float far = light(bounded(p + int2(0, -2))) + light(bounded(p + int2(-2, 0))) + light(bounded(p + int2(2, 0))) + light(bounded(p + int2(0, 2)));
    float low = min(y, min(min(ya, yb), min(yc, yd))), high = max(y, max(max(ya, yb), max(yc, yd)));
    float over = 0.25 * Sharpness * (high - low);
    float want = y + 1.5 * Sharpness * (y - (2 * (ya + yb + yc + yd) + far) / 12);
    want = max(clamp(want, low - over, high + over), 0.7 * low);
    float3 s = e * (want / max(y, 1e-6)), near = max(max(max(a, b), max(c, d)), e);
    float top = max(near.r, max(near.g, near.b));
    float most = 1.25 * top / (1 - top);
    float now = max(s.r, max(s.g, s.b)), limit = most / (1 + most);
    s *= min(1, limit / max(now, 1e-6));
    now = min(now, limit);
    return float4(s / (1 - now), was.a);
}
