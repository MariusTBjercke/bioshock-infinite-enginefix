// The static of the tears of this frame, put on the finished picture. It is what the static changes, so it is added.
cbuffer Tear : register(b0)
{
    float2 Scale;    // scene / picture
    int2 Size;       // of the scene, in the upper left corner
};
Texture2D<float4> Static : register(t0);

float4 corner(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); }

float4 same(float4 at : SV_Position) : SV_Target { return float4(Static.Load(int3(at.xy, 0)).rgb, 0); }

// Catmull-Rom, which keeps most of the grain when the scene is smaller.
float4 weights(float t)
{
    float t2 = t * t, t3 = t2 * t;
    return float4(-0.5 * t3 + t2 - 0.5 * t, 1.5 * t3 - 2.5 * t2 + 1, -1.5 * t3 + 2 * t2 + 0.5 * t, 0.5 * t3 - 0.5 * t2);
}

float4 larger(float4 at : SV_Position) : SV_Target
{
    float2 p = at.xy * Scale - 0.5;
    int2 first = int2(floor(p)) - 1;
    float4 x = weights(p.x - floor(p.x)), y = weights(p.y - floor(p.y));
    float3 sum = 0;
    for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++)
        sum += x[i] * y[j] * Static.Load(int3(clamp(first + int2(i, j), 0, Size - 1), 0)).rgb;
    return float4(sum, 0);
}

// Never below black: the picture under it is not exactly the one that the static was taken from.
float4 black() : SV_Target { return 0; }
