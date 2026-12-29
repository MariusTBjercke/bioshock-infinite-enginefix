// The dust of the light shafts of this frame, added to the finished picture. It is as large as that.
Texture2D<float4> Dust : register(t0);

float4 corner(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); }

float4 dust(float4 at : SV_Position) : SV_Target { return float4(Dust.Load(int3(at.xy, 0)).rgb, 0); }
