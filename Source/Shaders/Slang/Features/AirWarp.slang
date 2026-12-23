// Moving air that bends what is behind it, in the transparent pass of the main view
// (Engine::AirWarps, which has the same layouts). Each is a quad that faces the camera.
#include "Resources/DrawIndex.slang"
#include "ForwardPlus/ForwardFrame.slang"

struct WarpRecord
{
	float4 Center; // w: radius.
	float4 Params; // x: strength, below zero outward; y: twist; z: heat.
};

struct WarpConstants
{
	float2 Size; // Of the view, in pixels.
	float Time;
	float Reserved;
};

[[vk::push_constant]] ConstantBuffer<WarpConstants> Constants;

[[vk::binding(0, 2)]] StructuredBuffer<WarpRecord> Warps;
[[vk::binding(1, 2)]] Texture2D<float4> SceneColor;
[[vk::binding(2, 2)]] Texture2D<float> SceneDepth;
[[vk::binding(3, 2)]] SamplerState SceneSampler;

static const uint QuadCorner[6] = { 0, 1, 2, 0, 2, 3 };

struct VertexOutput
{
	float4 Position : SV_Position;
	float2 Corner : WARP_CORNER; // -1..1.
	nointerpolation uint Index : WARP_INDEX;
};

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	const uint corner = QuadCorner[vertexId % 6u];
	VertexOutput output;
	output.Corner = float2(corner == 1u || corner == 2u ? 1.0 : -1.0, corner >= 2u ? 1.0 : -1.0);
	output.Index = vertexId / 6u;
	const WarpRecord warp = Warps[output.Index];
	const float3 forward = Views[0].CameraForward;
	const float3 right = normalize(cross(forward, abs(forward.y) > 0.99 ? float3(1, 0, 0) : float3(0, 1, 0)));
	const float3 up = cross(right, forward);
	const float3 world = warp.Center.xyz + (right * output.Corner.x + up * output.Corner.y) * warp.Center.w;
	output.Position = ForwardProjectWorld(world, world).Position;
	return output;
}

[shader("fragment")]
ForwardTransparentTargets fragmentMain(VertexOutput input)
{
	const WarpRecord warp = Warps[input.Index];
	const float2 p = input.Corner;
	const float reach = length(p);
	const float away = distance(Views[0].CameraPosition, warp.Center.xyz);
	const float strength = warp.Params.x;
	const float flow = strength < 0.0 ? -1.0 : 1.0;

	// From how far around its middle to where on screen: the quad is flat and may be turned.
	const float2 alongX = ddx(p);
	const float2 alongY = ddy(p);
	const float turned = alongX.x * alongY.y - alongX.y * alongY.x;

	// Up close it would cover the whole view.
	const float mask = smoothstep(1.0, 0.5, reach) * smoothstep(0.5, 2.2, away);
	if (mask <= 0.0 || abs(turned) < 1.0e-12)
	{
		discard;
	}

	if (warp.Params.z > 0.0)
	{
		// Hot air: ripples that climb, wider ones carrying finer ones, a centimetre or two either way.
		// The pattern goes along with its source: tied to the world it would race past a moving one.
		const float2 metres = float2(p.x, p.y) * warp.Center.w;
		const float t = Constants.Time;
		const float wide = sin(metres.y * 9.0 - t * 4.0 + sin(metres.x * 7.0 + t * 1.3) * 1.4);
		const float fineWave = sin(metres.y * 21.0 - t * 7.0 + sin(metres.x * 15.0 - t * 1.9) * 1.8);
		const float across = sin(metres.x * 12.0 + t * 2.1 + sin(metres.y * 10.0 - t * 4.0) * 1.6);
		const float2 sway = float2(wide * 0.65 + fineWave * 0.35, across * 0.45) * warp.Params.x * warp.Params.z * 0.045 / warp.Center.w;
		const float2 shift = float2(sway.x * alongY.y - sway.y * alongY.x, sway.y * alongX.x - sway.x * alongX.y) / turned;
		const float2 from = saturate((input.Position.xy + clamp(shift, -6.0, 6.0)) / Constants.Size);
		const float2 at = SceneDepth.SampleLevel(SceneSampler, from, 0.0) > input.Position.z ? input.Position.xy / Constants.Size : from;
		const float soft = smoothstep(1.0, 0.35, reach) * smoothstep(0.5, 2.2, away);
		ForwardTransparentTargets hot;
		// Only the difference is added, so that a flame drawn before it still burns through.
		const float3 still = SceneColor.SampleLevel(SceneSampler, input.Position.xy / Constants.Size, 0.0).rgb;
		hot.Color = float4((min(SceneColor.SampleLevel(SceneSampler, at, 0.0).rgb, 64.0) - min(still, 64.0)) * soft, 0.0);
		hot.Indirect = float4(0.0, 0.0, 0.0, 0.0);
		hot.Reflectance = hot.Indirect;
		hot.Specular = hot.Indirect;
		return hot;
	}

	// Rings run inward (or out), bent by arms that turn around the middle.
	const float angle = atan2(p.y, p.x);
	const float arms = sin(angle * 3.0 + reach * 5.0 + Constants.Time * 3.2 * flow);
	const float rings = sin(reach * 19.0 + Constants.Time * 10.0 * flow + arms * 0.9);
	const float bend = saturate(abs(strength)) * mask;
	const float inner = saturate(1.0 - reach);
	const float turn = warp.Params.y * bend * 0.6 * inner * inner;
	const float2 spun = float2(p.x * cos(turn) - p.y * sin(turn), p.x * sin(turn) + p.y * cos(turn));
	const float2 outward = p / max(reach, 1.0e-3);
	const float2 offset = (spun - p) + outward * (bend * saturate(reach * 4.0) * (0.14 * flow * inner + 0.022 * rings + 0.014 * arms));
	const float2 pixels = float2(offset.x * alongY.y - offset.y * alongY.x, offset.y * alongX.x - offset.x * alongX.y) / turned;

	// What is in front of it stays where it is.
	const float2 here = input.Position.xy / Constants.Size;
	const float2 moved = saturate((input.Position.xy + clamp(pixels, -400.0, 400.0)) / Constants.Size);
	const float2 uv = SceneDepth.SampleLevel(SceneSampler, moved, 0.0) > input.Position.z ? here : moved;
	const float3 scene = SceneColor.SampleLevel(SceneSampler, uv, 0.0).rgb;
	const float shade = 1.0 + bend * 0.14 * rings * inner;

	const float cover = mask * saturate(abs(strength) * 2.0);
	ForwardTransparentTargets output;
	output.Color = float4(min(scene * shade, 64.0) * cover, cover);
	output.Indirect = float4(0.0, 0.0, 0.0, cover);
	output.Reflectance = output.Indirect;
	output.Specular = output.Indirect;
	return output;
}
