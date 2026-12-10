// Hierarchical depth reduction (item 50): one dispatch per run of up to four HZB mips. Each
// texel keeps the farthest depth of the 2x2 footprint below it (clipped at odd edges), so any
// HZB texel is a conservative "nothing is farther than this" bound for the depth texels it
// covers. A 16x16 group reduces its 16x16 texels of the first mip from Source, then each
// further mip from groupshared memory (8x8, 4x4, 2x2 texels): every texel's footprint lies
// inside the group's tile, so no group waits for another. Mirrors HzbReference::Reduce
// (Visibility/HzbPyramid.cpp); bindings follow HzbBindings.
struct HzbConstants
{
	uint SourceWidth;
	uint SourceHeight;
	uint FarthestIsMax; // 1 for forward depth; reverse-Z keeps the minimum.
	uint MipCount;		// 1..4: Destination, then Next, Next2, Next3.
	uint4 Widths;		// Per written mip.
	uint4 Heights;
};

[[vk::push_constant]] ConstantBuffer<HzbConstants> Constants;
[[vk::binding(0, 0)]] Texture2D<float> Source;
[[vk::binding(1, 0)]] [[vk::image_format("r32f")]] RWTexture2D<float> Destination;
[[vk::binding(2, 0)]] [[vk::image_format("r32f")]] RWTexture2D<float> Next;
[[vk::binding(3, 0)]] [[vk::image_format("r32f")]] RWTexture2D<float> Next2;
[[vk::binding(4, 0)]] [[vk::image_format("r32f")]] RWTexture2D<float> Next3;

groupshared float Tile[16][16];

float Farther(float a, float b)
{
	return Constants.FarthestIsMax != 0 ? max(a, b) : min(a, b);
}

[shader("compute")]
[numthreads(16, 16, 1)]
void computeMain(uint3 id : SV_DispatchThreadID, uint3 local : SV_GroupThreadID, uint3 group : SV_GroupID)
{
	float farthest = 0.0;

	if (id.x < Constants.Widths.x && id.y < Constants.Heights.x)
	{
		const uint sx = id.x * 2;
		const uint sy = id.y * 2;
		farthest = Source.Load(int3(int(sx), int(sy), 0));

		for (uint dy = 0; dy < 2; ++dy)
		{
			for (uint dx = 0; dx < 2; ++dx)
			{
				if (sx + dx < Constants.SourceWidth && sy + dy < Constants.SourceHeight)
				{
					farthest = Farther(farthest, Source.Load(int3(int(sx + dx), int(sy + dy), 0)));
				}
			}
		}

		Destination[id.xy] = farthest;
	}

	if (Constants.MipCount < 2)
	{
		return;
	}

	Tile[local.y][local.x] = farthest;

	// Mips 1..MipCount-1 of this dispatch: the group's tile halves each time.
	for (uint level = 1; level < 4; ++level)
	{
		if (level >= Constants.MipCount)
		{
			break; // Uniform: every thread leaves together.
		}

		GroupMemoryBarrierWithGroupSync();
		const uint size = 16u >> level;
		const uint2 texel = group.xy * size + local.xy;
		const uint previousWidth = Constants.Widths[level - 1];
		const uint previousHeight = Constants.Heights[level - 1];
		const bool active = local.x < size && local.y < size;
		float reduced = 0.0;

		if (active)
		{
			// The footprint's first texel is always inside the previous mip (it rounds up).
			reduced = Tile[local.y * 2][local.x * 2];

			for (uint dy = 0; dy < 2; ++dy)
			{
				for (uint dx = 0; dx < 2; ++dx)
				{
					if (texel.x * 2 + dx < previousWidth && texel.y * 2 + dy < previousHeight)
					{
						reduced = Farther(reduced, Tile[local.y * 2 + dy][local.x * 2 + dx]);
					}
				}
			}

			if (texel.x < Constants.Widths[level] && texel.y < Constants.Heights[level])
			{
				if (level == 1)
				{
					Next[texel] = reduced;
				}
				else if (level == 2)
				{
					Next2[texel] = reduced;
				}
				else
				{
					Next3[texel] = reduced;
				}
			}
		}

		GroupMemoryBarrierWithGroupSync();

		if (active)
		{
			Tile[local.y][local.x] = reduced;
		}
	}
}
