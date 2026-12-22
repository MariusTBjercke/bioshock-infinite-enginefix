// Text on the screen, drawn by Windows into a picture (screen_text.c), over a dark box.

cbuffer Box : register(b0) { float2 Corner; };
Texture2D<float4> Letters : register(t0);

float4 corner(uint i : SV_VertexID) : SV_Position
{
    return float4(i == 2 ? 3 : -1, i == 1 ? 3 : -1, 0, 1);
}

float4 text(float4 at : SV_Position) : SV_Target
{
    float3 c = Letters.Load(int3(at.xy - Corner, 0)).rgb;
    return float4(c, lerp(0.7, 1, max(c.r, max(c.g, c.b))));   // blended as one, 1 - alpha
}
