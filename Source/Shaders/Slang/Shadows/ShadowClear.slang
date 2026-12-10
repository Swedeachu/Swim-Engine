// Clears one shadow-atlas tile to the far depth (reverse-Z 0) with a full-viewport triangle
// (the viewport and scissor are the tile), for the cascade cache: tiles that keep last
// frame's depth are loaded, only the tiles re-rendered this frame are cleared first
// (ShadowFrame::Atlas). Depth test Always, depth write on, no colour.
#include "Resources/DrawIndex.slang"

struct VertexOutput
{
	float4 Position : SV_Position;
};

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	static const float2 positions[3] = { float2(-1, -1), float2(3, -1), float2(-1, 3) };
	VertexOutput output;
	output.Position = float4(positions[vertexId], 0.0, 1.0);
	return output;
}

#if SHADOW_RESTORE
// SHADOW_RESTORE (ShadowRestore): writes the static layer's depth instead (the same texel of
// the static atlas, the scissor is the region). It restores a kept tile inside the depth pass,
// so the atlas stays a depth attachment: copying into it would decompress the whole atlas.
[[vk::binding(0, 0)]] Texture2D<float> StaticDepth;

[shader("fragment")]
float fragmentMain(float4 position : SV_Position) : SV_Depth
{
	return StaticDepth.Load(int3(int2(position.xy), 0));
}
#else
[shader("fragment")]
void fragmentMain()
{
}
#endif
