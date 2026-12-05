// The render mask (Engine::ScreenLooks, Features/RenderMask.h), three programs from one source:
//  - SceneMaskClear (MASK_PASS=0): empties the hash table of tagged object ids;
//  - SceneMaskTable (MASK_PASS=1): one thread per GPU scene row; a live row with a mask layer
//    (or the first-person overlay flag) inserts ObjectId + 1 -> layer by linear probing;
//  - SceneMask (MASK_PASS=2): one thread per pixel; the object id target's id is looked up
//    (untagged: World; ForwardMaskObject ids carry their layer), and pixels without geometry are Sky. Output: the layer index (r32ui).
#include "GpuScene/GpuSceneRecords.slang"

#ifndef MASK_PASS
#define MASK_PASS 2
#endif

static const uint MaskTableSize = 8192u; // Entries (key, layer); a power of two.
static const uint MaskProbes = 32u;
static const uint MaskLayerShift = 12u;
static const uint MaskLayerViewmodel = 1u;
static const uint MaskLayerSky = 8u;
static const uint MaskObjectKeyBase = 0xFFFFF1u; // ForwardMaskObjectBase + 1: feature geometry's layers.

struct SceneMaskConstants
{
	uint4 Size; // x: width (pixels) or rows; y: height.
};

[[vk::push_constant]] ConstantBuffer<SceneMaskConstants> Constants;

uint MaskSlot(uint key)
{
	key ^= key >> 16;
	key *= 0x7feb352du;
	key ^= key >> 15;
	key *= 0x846ca68bu;
	key ^= key >> 16;
	return key & (MaskTableSize - 1u);
}

#if MASK_PASS == 0
[[vk::binding(0, 0)]] RWStructuredBuffer<uint> Table;

[shader("compute")]
[numthreads(64, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x < MaskTableSize * 2u)
	{
		Table[id.x] = 0u;
	}
}
#elif MASK_PASS == 1
[[vk::binding(0, 0)]] StructuredBuffer<GpuInstanceRecord> Instances;
[[vk::binding(1, 0)]] RWStructuredBuffer<uint> Table;

[shader("compute")]
[numthreads(64, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= Constants.Size.x)
	{
		return;
	}

	const GpuInstanceRecord instance = Instances[id.x];

	if ((instance.Flags & GpuSceneFlagLive) == 0u)
	{
		return;
	}

	uint layer = (instance.Flags >> MaskLayerShift) & 7u;

	if (layer == 0u && (instance.Flags & GpuSceneFlagOverlay) != 0u)
	{
		layer = MaskLayerViewmodel;
	}

	if (layer == 0u)
	{
		return;
	}

	const uint key = instance.ObjectId + 1u;
	uint slot = MaskSlot(key);

	for (uint i = 0u; i < MaskProbes; ++i)
	{
		uint previous;
		InterlockedCompareExchange(Table[slot * 2u], 0u, key, previous);

		if (previous == 0u || previous == key)
		{
			Table[slot * 2u + 1u] = layer;
			return;
		}

		slot = (slot + 1u) & (MaskTableSize - 1u);
	}
}
#else
[[vk::binding(0, 0)]] Texture2D<float> ObjectId;
[[vk::binding(1, 0)]] Texture2D<float> Depth;
[[vk::binding(2, 0)]] StructuredBuffer<uint> Table;
[[vk::binding(3, 0)]] [[vk::image_format("r32ui")]] RWTexture2D<uint> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size.xy))
	{
		return;
	}

	uint layer = 0u;

	if (Depth.Load(int3(id.xy, 0)) <= 0.0)
	{
		layer = MaskLayerSky;
	}
	else
	{
		const uint key = uint(ObjectId.Load(int3(id.xy, 0)) + 0.5);

		if (key >= MaskObjectKeyBase && key < MaskObjectKeyBase + 8u)
		{
			layer = key - MaskObjectKeyBase;
		}
		else if (key != 0u)
		{
			uint slot = MaskSlot(key);

			for (uint i = 0u; i < MaskProbes; ++i)
			{
				const uint stored = Table[slot * 2u];

				if (stored == key)
				{
					layer = Table[slot * 2u + 1u];
					break;
				}

				if (stored == 0u)
				{
					break;
				}

				slot = (slot + 1u) & (MaskTableSize - 1u);
			}
		}
	}

	Output[id.xy] = layer;
}
#endif
