// MarbleRun::RingGlow: light that turns around the ring, drawn in the transparent pass.
#include "Resources/DrawIndex.slang"
#include "ForwardPlus/ForwardFrame.slang"

struct RingGlowConstants
{
	float4 Center; // xyz, w: time.
	float4 Right;  // xyz: to the edge, w: strength.
	float4 Up;	   // xyz: to the edge.
	float4 Color;  // rgb: radiance.
};

[[vk::push_constant]] ConstantBuffer<RingGlowConstants> Constants;

struct VertexOutput
{
	float4 Position : SV_Position;
	float2 Place : PLACE;
};

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	const float2 quad[6] = { float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1) };
	const float2 place = quad[vertexId];
	const float3 world = Constants.Center.xyz + Constants.Right.xyz * place.x + Constants.Up.xyz * place.y;
	VertexOutput output;
	output.Position = ForwardProjectWorld(world, world).Position;
	output.Place = place;
	return output;
}

[shader("fragment")]
ForwardTransparentTargets fragmentMain(VertexOutput input)
{
	const float radius = length(input.Place);
	const float angle = atan2(input.Place.y, input.Place.x);
	const float arms = 0.5 + 0.5 * sin(angle * 3.0 + radius * 9.0 - Constants.Center.w * 4.0);
	const float glow = saturate(1.0 - radius) * (0.35 + 0.65 * arms) * Constants.Right.w;
	ForwardLighting lit;
	lit.Radiance = Constants.Color.rgb * glow;
	lit.Indirect = float3(0.0, 0.0, 0.0);
	lit.Reflectance = float3(0.0, 0.0, 0.0);
	lit.Specular = float3(0.0, 0.0, 0.0);
	return ForwardTransparentWrite(lit, glow * 0.6);
}
