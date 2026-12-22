// Motion of a character's pixels: where the same point of its skin was in the last picture, minus where
// it is now. Same units and signs as motion.hlsl.

cbuffer Character : register(b0)
{
    float4 Bones[210], OldBones[210];          // three rows for each bone
    row_major float4x4 Local, OldLocal;        // LocalToWorld, with the shift of its own frame
    row_major float4x4 View, OldView;          // the first one with jitter, the second one without
    float4 Origin, Extension;                  // of the mesh, whose positions are packed
    float2 Size, Jitter;
    uint Weapon;                               // 1: Stencil is there
    uint Held;                                 // 1: this is the weapon or the arms, which the stencil marks
};
Texture2D<float> Depth : register(t0);
Texture2D<uint2> Stencil : register(t1);

// In the order of the game's shaders for characters, because the game's own input layout is used:
// registers 0, 3 and 4 count (checked for each shader in skin_shader.c).
struct vertex
{
    float4 position : POSITION;
    float3 tangent : TANGENT;
    float4 normal : NORMAL;
    uint4 bone : BLENDINDICES;
    float4 weight : BLENDWEIGHT;
};
struct point_now { float4 at : SV_Position; float4 old : OLD; };

float4 row(uint4 i, float4 w, uint r) { return Bones[i.x + r] * w.x + Bones[i.y + r] * w.y + Bones[i.z + r] * w.z + Bones[i.w + r] * w.w; }
float4 old_row(uint4 i, float4 w, uint r) { return OldBones[i.x + r] * w.x + OldBones[i.y + r] * w.y + OldBones[i.z + r] * w.z + OldBones[i.w + r] * w.w; }

point_now body(vertex v)
{
    point_now o;
    uint4 i = v.bone * 3;
    float4 p = float4(v.position.xyz * Extension.xyz + Origin.xyz, 1);
    float4 q = float4(dot(p, row(i, v.weight, 0)), dot(p, row(i, v.weight, 1)), dot(p, row(i, v.weight, 2)), 1);
    float4 r = float4(dot(p, old_row(i, v.weight, 0)), dot(p, old_row(i, v.weight, 1)), dot(p, old_row(i, v.weight, 2)), 1);
    o.at = mul(mul(q, Local), View);
    o.old = mul(mul(r, OldLocal), OldView);
    return o;
}

float2 motion(point_now i) : SV_Target
{
    int3 pixel = int3(i.at.xy, 0);
    float slope = fwidth(i.at.z);
    if (Weapon && (Stencil.Load(pixel).g >> 7 & 1) != Held) discard;
    // Something else is in front, or this is not where the game has put it.
    if (abs(i.at.z - Depth.Load(pixel)) > 2e-6 + 0.1 * slope) discard;
    if (!(i.old.w > 0)) discard;
    float2 now = (i.at.xy - Jitter) / Size;
    return clamp((float2(i.old.x, -i.old.y) / i.old.w * 0.5 + 0.5 - now) * Size, -16000, 16000);
}

float4 picture(point_now i) : SV_Target
{
    return float4(0.18 * max(0, 1 + motion(i) / 32), 0.18, 1);
}
