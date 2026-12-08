// Electric arcs (Engine::ElectricArcs) in the Forward+ transparent pass: each segment is a
// camera-facing ribbon, overlapping its neighbours a little so the joints of a jagged
// channel never gap, drawn additively (premultiplied colour, alpha 0). Across the ribbon a
// narrow core burns toward white over a wide glow in the arc's colour, so the arc reads as
// white-hot current in a coloured halo once bloom spreads it.
#include "Resources/DrawIndex.slang"
#include "ForwardPlus/ForwardFrame.slang"

struct ElectricArcConstants
{
	float4 Params; // x: radiance, y: glow width (ribbon / core), z: glow intensity, w: core sharpness.
};

[[vk::push_constant]] ConstantBuffer<ElectricArcConstants> Constants;

// Three float4 per segment: start xyz + core width (m), end xyz + intensity, colour rgb.
[[vk::binding(0, 2)]] StructuredBuffer<float4> Segments;

struct VertexOutput
{
	float4 Position : SV_Position;
	float Across : RIBBON_ACROSS; // -1..1 over the ribbon (glow) width.
	nointerpolation float4 Color : RIBBON_COLOR; // rgb: glow colour; a: intensity.
};

static const uint RibbonCorner[6] = { 0, 1, 2, 0, 2, 3 };

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	const uint segment = vertexId / 6u;
	const uint corner = RibbonCorner[vertexId % 6u];
	const float4 a = Segments[segment * 3u];
	const float4 b = Segments[segment * 3u + 1u];
	const float4 colour = Segments[segment * 3u + 2u];
	const float3 along = b.xyz - a.xyz;
	const float length = max(sqrt(dot(along, along)), 1.0e-5);
	const float3 direction = along / length;
	const float halfWidth = a.w * Constants.Params.y;
	// Each end pushed out by a share of the core width: the overlap hides the joints.
	const float3 p = (corner == 1u || corner == 2u) ? b.xyz + direction * a.w * 1.5 : a.xyz - direction * a.w * 1.5;
	float3 side = cross(along, p - Views[0].CameraPosition);
	side = dot(side, side) > 1.0e-12 ? normalize(side) : float3(1.0, 0.0, 0.0);
	const float across = corner >= 2u ? 1.0 : -1.0;
	const float3 world = p + side * (across * halfWidth);

	VertexOutput output;
	output.Position = ForwardProjectWorld(world, world).Position;
	output.Across = across;
	output.Color = float4(colour.rgb, b.w);
	return output;
}

[shader("fragment")]
ForwardTransparentTargets fragmentMain(VertexOutput input)
{
	const float x = input.Across;
	const float w = Constants.Params.y;
	const float core = exp(-x * x * w * w * Constants.Params.w);
	const float glow = exp(-x * x * 4.0) * Constants.Params.z;
	// The core burns white; its fringe and the glow carry the colour.
	const float3 hot = lerp(input.Color.rgb, float3(1.0, 1.0, 1.0), saturate(core * 1.4));
	const float3 radiance = Constants.Params.x * input.Color.a * (hot * core + input.Color.rgb * glow);
	ForwardTransparentTargets output;
	output.Color = float4(radiance, 0.0);
	output.Indirect = float4(0.0, 0.0, 0.0, 0.0);
	output.Reflectance = output.Indirect;
	output.Specular = output.Indirect;
	return output;
}
