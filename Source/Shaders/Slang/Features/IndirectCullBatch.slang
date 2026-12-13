// GPU culling of several draw lists in one dispatch per phase (Engine::IndirectCullBatch),
// three programs from one source:
//  - IndirectCullBatchReset (CULL_RESET=1): resets every list's draw arguments;
//  - IndirectCullBatchEarly (default): tests every item against every view's frustum and
//    appends it to its group's list for that view; a group's camera list (view 0) keeps only
//    the items visible last frame when the group uses occlusion;
//  - IndirectCullBatchLate (CULL_LATE=1): after the depth prepass, tests the camera items of
//    the occlusion groups against the HZB, appends the visible ones the early phase skipped
//    to their group's late list (view ViewCount), records every such item's visibility for
//    the next frame and resets the next frame's draw arguments (NextCounts).
// Items share one bounds and one command buffer. Each item's Min.w is face + 8 * group:
// face 0 none or 1..6 the normal +X, -X, +Y, -Y, +Z, -Z (Max.w the plane's w), group an
// index into Groups. Items with no vertices or instances are never drawn.
//
// Every list has a uint4 in Counts: (ClusterVertices, count, 0, 0). A command group's list
// holds draw commands (drawn with DrawIndirectCount, the count at .y); a cluster group's list
// holds clusters, slices of at most ClusterVertices vertices of the visible items, so the
// whole list is one DrawIndirect of those very arguments: ClusterVertices vertices times
// count instances (Features/IndirectCullClusters.slang maps a vertex back). An indexed quad
// group's list holds indexed draws over a static quad index buffer (Indexed).

#ifndef CULL_RESET
#define CULL_RESET 0
#endif
#ifndef CULL_LATE
#define CULL_LATE 0
#endif

struct CullBounds
{
	float4 Min;
	float4 Max;
};

struct CullView
{
	float4 Planes[6]; // xyz . p + w >= 0 inside.
	float4 Eye;		  // (centre, 1) for a perspective view, (unit direction towards the viewer, 0) orthographic.
};

// Flags of a group.
static const uint GroupCamera = 1u;		// Culled into the camera list.
static const uint GroupShadows = 2u;	// Also culled into every shadow tile's list.
static const uint GroupOcclusion = 4u;	// Camera list from last frame's visibility, late HZB test.
static const uint GroupFacePlanes = 8u; // The camera skips items whose face the eye is behind.
static const uint GroupIndexedQuads = 16u; // Lists of indexed quad draws (Indexed, 5 uints each).
static const uint GroupShadowFacePlanes = 32u; // Shadow views skip items whose face points away from the view.

struct CullGroup
{
	uint Base;			  // First record of the group's lists (in Arguments, or Clusters).
	uint Capacity;		  // Records per list.
	uint Flags;
	uint ClusterVertices; // 0: lists of draw commands; else lists of clusters of this many vertices.
};

#if CULL_LATE
#include "Features/HzbOcclusion.slang"

struct LateConstants
{
	HzbView View; // MipCount 0: no occlusion test. Reserved: NextCounts lists to reset.
	uint Count;
	uint ViewCount;
	uint Cut;
	uint Lists; // Lists per group (the views the buffers have room for, plus late).
	float3 Eye;
	uint GroupCount;
	float4 Limits; // x: the camera lists' farthest item distance (0: none).
};

[[vk::push_constant]] ConstantBuffer<LateConstants> Constants;
#else
struct EarlyConstants
{
	uint Count;
	uint ViewCount;
	uint Cut; // 1: no history (camera cut, first frame, occlusion off).
	uint Lists;
	float3 Eye;
	uint GroupCount;
	float4 Limits; // x: the camera lists' farthest item distance (0: none).
};

[[vk::push_constant]] ConstantBuffer<EarlyConstants> Constants;
#endif

bool InFrustum(CullView view, float3 center, float3 extent)
{
	for (uint p = 0; p < 6; ++p)
	{
		const float4 plane = view.Planes[p];
		if (dot(plane.xyz, center) + plane.w < -dot(abs(plane.xyz), extent))
		{
			return false;
		}
	}
	return true;
}

// IndirectCullBatch::MaxDistance: the item's box lies wholly beyond it from the camera.
bool BeyondLimit(float3 center, float3 extent)
{
	const float limit = Constants.Limits.x;
	const float3 outside = max(abs(Constants.Eye - center) - extent, 0.0);
	return limit > 0.0 && dot(outside, outside) > limit * limit;
}

bool Drawable(uint4 command)
{
	return command.x != 0 && command.y != 0;
}

bool BehindFace(uint face, float planeW)
{
	if (face == 0 || face > 6)
	{
		return false;
	}
	const uint axis = (face - 1) / 2;
	const float side = (face & 1u) != 0 ? 1.0 : -1.0;
	return side * Constants.Eye[axis] + planeW < 0.0;
}

// IndirectCullGroup::ShadowFacePlanes: the face points away from a view's homogeneous eye.
// A point eye (w 1) is behind the plane n . p + planeW = 0; a direction towards the viewer
// (w 0) has n . d < 0.
bool FacesAway(CullView view, uint face, float planeW)
{
	if (face == 0 || face > 6)
	{
		return false;
	}
	const uint axis = (face - 1) / 2;
	const float side = (face & 1u) != 0 ? 1.0 : -1.0;
	return side * view.Eye[axis] + planeW * view.Eye.w < 0.0;
}

// The reset value of uint i of the count entries: (ClusterVertices, 0, 0, 0) per list.
uint ResetValue(StructuredBuffer<CullGroup> groups, uint i)
{
	return (i & 3u) == 0 ? groups[(i >> 2) / Constants.Lists].ClusterVertices : 0u;
}

#if CULL_RESET
[[vk::binding(0, 0)]] StructuredBuffer<CullGroup> Groups;
[[vk::binding(1, 0)]] RWStructuredBuffer<uint> Counts;

[shader("compute")]
[numthreads(64, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x < Constants.GroupCount * Constants.Lists * 4u)
	{
		Counts[id.x] = ResetValue(Groups, id.x);
	}
}
#else
[[vk::binding(0, 0)]] StructuredBuffer<CullBounds> Bounds;
[[vk::binding(1, 0)]] StructuredBuffer<uint4> Commands;
[[vk::binding(2, 0)]] StructuredBuffer<CullView> Views;
[[vk::binding(3, 0)]] StructuredBuffer<CullGroup> Groups;
#if CULL_LATE
[[vk::binding(4, 0)]] RWStructuredBuffer<uint> History; // 1: visible last frame.
#else
[[vk::binding(4, 0)]] StructuredBuffer<uint> History;
#endif
[[vk::binding(5, 0)]] RWStructuredBuffer<uint> Counts;
[[vk::binding(6, 0)]] RWStructuredBuffer<uint4> Arguments; // Command groups' lists.
[[vk::binding(7, 0)]] RWStructuredBuffer<uint4> Clusters;  // Cluster groups' lists.
// Indexed quad groups' lists: DrawIndexedIndirectCommand (index count, instance count, first
// index, vertex offset, first instance) per item, over a static quad index buffer.
[[vk::binding(8, 0)]] RWStructuredBuffer<uint> Indexed;

// Appends a visible item to list `list` of group `group`.
void Append(CullGroup g, uint group, uint list, uint4 command)
{
	const uint entry = (group * Constants.Lists + list) * 4u + 1u;
	const uint first = g.Base + list * g.Capacity;
	uint slot;
	if ((g.Flags & GroupIndexedQuads) != 0)
	{
		// A quad list of 6 vertices per quad: the same indices from 0, the vertex offset at
		// its first quad's first corner (4 corners per quad).
		InterlockedAdd(Counts[entry], 1u, slot);
		const uint at = (first + slot) * 5u;
		Indexed[at] = command.x;
		Indexed[at + 1u] = command.y;
		Indexed[at + 2u] = 0u;
		Indexed[at + 3u] = command.z / 6u * 4u;
		Indexed[at + 4u] = command.w;
		return;
	}
	if (g.ClusterVertices == 0)
	{
		InterlockedAdd(Counts[entry], 1u, slot);
		Arguments[first + slot] = command;
		return;
	}
	// Clusters: slices of the item's vertices, its first instance kept (instance count 1).
	const uint size = g.ClusterVertices;
	const uint clusters = (command.x + size - 1u) / size;
	InterlockedAdd(Counts[entry], clusters, slot);
	for (uint c = 0; c < clusters; ++c)
	{
		const uint offset = c * size;
		Clusters[first + slot + c] = uint4(min(size, command.x - offset), 1u, command.z + offset, command.w);
	}
}

#if CULL_LATE
[[vk::binding(9, 0)]] Texture2D<float> Hzb;
[[vk::binding(10, 0)]] RWStructuredBuffer<uint> NextCounts; // Reset: View.Reserved lists.

[shader("compute")]
[numthreads(64, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	for (uint i = id.x * 4u; i < id.x * 4u + 4u; ++i)
	{
		if (i < Constants.View.Reserved * 4u)
		{
			NextCounts[i] = ResetValue(Groups, i);
		}
	}
	if (id.x >= Constants.Count)
	{
		return;
	}
	const CullBounds bounds = Bounds[id.x];
	const uint code = uint(bounds.Min.w);
	const uint group = code >> 3;
	if (group >= Constants.GroupCount)
	{
		return;
	}
	const CullGroup g = Groups[group];
	if ((g.Flags & (GroupCamera | GroupOcclusion)) != (GroupCamera | GroupOcclusion))
	{
		return;
	}
	const uint4 command = Commands[id.x];
	const float3 center = (bounds.Min.xyz + bounds.Max.xyz) * 0.5;
	const float3 extent = (bounds.Max.xyz - bounds.Min.xyz) * 0.5;
	const bool drawnEarly = Constants.Cut != 0 || History[id.x] != 0;
	const bool faced = (g.Flags & GroupFacePlanes) != 0 && BehindFace(code & 7u, bounds.Max.w);
	const bool visible = Drawable(command) && !faced && !BeyondLimit(center, extent) && InFrustum(Views[0], center, extent) && !HzbOccluded(Hzb, Constants.View, bounds.Min.xyz, bounds.Max.xyz);
	History[id.x] = visible ? 1u : 0u;
	if (!visible || drawnEarly)
	{
		return;
	}
	Append(g, group, Constants.ViewCount, command);
}
#else
[shader("compute")]
[numthreads(64, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= Constants.Count || id.y >= Constants.ViewCount)
	{
		return;
	}
	const CullBounds bounds = Bounds[id.x];
	const uint code = uint(bounds.Min.w);
	const uint group = code >> 3;
	if (group >= Constants.GroupCount)
	{
		return;
	}
	const CullGroup g = Groups[group];
	if ((g.Flags & (id.y == 0 ? GroupCamera : GroupShadows)) == 0)
	{
		return;
	}
	if (id.y == 0 && Constants.Cut == 0 && (g.Flags & GroupOcclusion) != 0 && History[id.x] == 0)
	{
		return;
	}
	const uint4 command = Commands[id.x];
	if (!Drawable(command))
	{
		return;
	}
	if (id.y == 0 && (g.Flags & GroupFacePlanes) != 0 && BehindFace(code & 7u, bounds.Max.w))
	{
		return;
	}
	if (id.y == 0 && BeyondLimit((bounds.Min.xyz + bounds.Max.xyz) * 0.5, (bounds.Max.xyz - bounds.Min.xyz) * 0.5))
	{
		return;
	}
	if (id.y != 0 && (g.Flags & GroupShadowFacePlanes) != 0 && FacesAway(Views[id.y], code & 7u, bounds.Max.w))
	{
		return;
	}
	if (!InFrustum(Views[id.y], (bounds.Min.xyz + bounds.Max.xyz) * 0.5, (bounds.Max.xyz - bounds.Min.xyz) * 0.5))
	{
		return;
	}
	Append(g, group, id.y, command);
}
#endif
#endif
